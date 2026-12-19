#include "net_ble_mqtt.h"
#include "rgb_status.h"
#include "oled_dancing_cat.h"
#include "battery_ina219.h"
#include "trash_bin_fsm.h"
#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include <stdatomic.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "driver/gpio.h"
#include "mqtt_client.h"
#include "cJSON.h"
#include "lan_server.h"
#include "anim_storage.h"
#include "esp_http_client.h"
#include "esp_rom_crc.h"

/* NimBLE includes */
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static const char *TAG = "net_ble_mqtt";

#define BOOT_BUTTON_GPIO            GPIO_NUM_0
#define WIFI_MAX_RETRY              5
#define WIFI_BG_RETRY_INTERVAL_US   (60ULL * 1000000ULL) /* 60s background retry while in BLE failover */
#define PSRAM_RINGBUF_CAPACITY      256
#define WBIN_MAX_TOTAL_BYTES        (sizeof(wbin_header_t) + (size_t)WBIN_MAX_FRAMES * WBIN_FRAME_BYTES)

/* Custom BLE GATT UUIDs:
 * Service:  0xFF00
 * SSID:     0xFF01 (Read/Write)
 * PASS:     0xFF02 (Write)
 * MQTT URI: 0xFF03 (Read/Write)
 * APPLY:    0xFF04 (Write 0x01 to save & connect)
 * TELEM:    0xFF05 (Read/Notify JSON telemetry)
 * CMD:      0xFF06 (Write JSON remote command: open_lid, measure_now, configure)
 * UPLOAD:   0xFF07 (Write/Write Without Response for chunked .wbin animation stream)
 */
static const ble_uuid16_t s_svc_uuid             = BLE_UUID16_INIT(0xFF00);
static const ble_uuid16_t s_chr_ssid_uuid        = BLE_UUID16_INIT(0xFF01);
static const ble_uuid16_t s_chr_pass_uuid        = BLE_UUID16_INIT(0xFF02);
static const ble_uuid16_t s_chr_mqtt_uuid        = BLE_UUID16_INIT(0xFF03);
static const ble_uuid16_t s_chr_apply_uuid       = BLE_UUID16_INIT(0xFF04);
static const ble_uuid16_t s_chr_telem_uuid       = BLE_UUID16_INIT(0xFF05);
static const ble_uuid16_t s_chr_cmd_uuid         = BLE_UUID16_INIT(0xFF06);
static const ble_uuid16_t s_chr_anim_upload_uuid = BLE_UUID16_INIT(0xFF07);

static char s_device_id[32] = "smartbin_s3";
static char s_topic_telemetry[64];
static char s_topic_alert[64];
static char s_topic_status[64];
static char s_topic_cmd[64];

static net_cmd_callbacks_t s_cmd_cbs = {0};
static esp_mqtt_client_handle_t s_mqtt_client = NULL;
static esp_timer_handle_t s_wifi_retry_timer = NULL;
static esp_timer_handle_t s_reboot_timer = NULL;

static void reboot_timer_cb(void *arg)
{
    (void)arg;
    ESP_LOGW(TAG, "Executing scheduled reboot...");
    esp_restart();
}

void net_ble_mqtt_schedule_reboot(uint32_t delay_ms)
{
    if (delay_ms < 200U) {
        delay_ms = 200U;
    }
    if (s_reboot_timer == NULL) {
        const esp_timer_create_args_t args = {
            .callback = &reboot_timer_cb,
            .name = "sched_reboot",
        };
        if (esp_timer_create(&args, &s_reboot_timer) != ESP_OK) {
            esp_restart();
            return;
        }
    }
    esp_timer_stop(s_reboot_timer);
    esp_timer_start_once(s_reboot_timer, (uint64_t)delay_ms * 1000ULL);
}

static bool s_wifi_connected = false;
static bool s_mqtt_connected = false;
static bool s_ble_advertising = false;
static bool s_nimble_started = false;
static bool s_failover_warned = false;
static int s_wifi_retry_count = 0;
static uint16_t s_ble_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_telem_val_handle = 0;
static uint8_t s_ble_addr_type = BLE_OWN_ADDR_PUBLIC;

/* Live telemetry JSON string for BLE GATT read/notify */
static portMUX_TYPE s_telem_mux = portMUX_INITIALIZER_UNLOCKED;
static char s_latest_telem_json[512] = "{\"status\":\"booting\"}";
static SemaphoreHandle_t s_ringbuf_mux = NULL;
static smartbin_telemetry_t *s_psram_ringbuf = NULL;
static size_t s_ring_head = 0;
static size_t s_ring_tail = 0;
static size_t s_ring_count = 0;

/* BLE 0xFF07 Chunked Animation Upload Staging State & Worker Queue */
typedef struct {
    uint8_t *buf;
    size_t total_len;
} ble_anim_commit_job_t;

static uint8_t *s_ble_upload_buf = NULL;
static size_t s_ble_upload_received = 0;
static size_t s_ble_upload_total = 0;
static int64_t s_ble_upload_last_chunk_us = 0;
static QueueHandle_t s_ble_commit_queue = NULL;
static atomic_bool s_ble_commit_in_progress = false;
static atomic_bool s_fetch_anim_in_flight = false;

static bool wbin_validate_header(const wbin_header_t *hdr, size_t *out_total_len)
{
    if (hdr == NULL) {
        return false;
    }
    if (memcmp(hdr->magic, WBIN_MAGIC, 4) != 0) {
        return false;
    }
    if (hdr->num_frames < WBIN_MIN_FRAMES || hdr->num_frames > WBIN_MAX_FRAMES) {
        return false;
    }
    if (hdr->target_fps < WBIN_MIN_FPS || hdr->target_fps > WBIN_MAX_FPS) {
        return false;
    }
    uint32_t expected_payload = (uint32_t)hdr->num_frames * WBIN_FRAME_BYTES;
    if (hdr->payload_bytes != expected_payload) {
        return false;
    }
    size_t total_len = sizeof(wbin_header_t) + (size_t)hdr->payload_bytes;
    if (out_total_len != NULL) {
        *out_total_len = total_len;
    }
    return true;
}

static void ble_start_advertising(void);
static void ble_stop_advertising(void);
static void wifi_attempt_connect(void);

static void hud_sync_net(void)
{
    smartbin_config_t cfg_snap;
    app_config_get_snapshot(&cfg_snap);
    const char *display_id = (cfg_snap.device_name[0] != '\0') ? cfg_snap.device_name : s_device_id;
    oled_hud_set_network_state(
        display_id,
        s_wifi_connected,
        s_mqtt_connected,
        s_ble_advertising || (s_ble_conn_handle != BLE_HS_CONN_HANDLE_NONE),
        net_ble_mqtt_get_rssi()
    );
}

static const char *trigger_to_str(smartbin_trigger_t t)
{
    switch (t) {
        case TRIGGER_LID_CLOSE:  return "lid_close";
        case TRIGGER_PERIODIC:   return "periodic";
        case TRIGGER_REMOTE_CMD: return "remote_cmd";
        case TRIGGER_BOOT:       return "boot";
        default:                 return "unknown";
    }
}

static const char *lid_state_to_str(smartbin_lid_state_t st)
{
    switch (st) {
        case LID_STATE_CLOSED:    return "closed";
        case LID_STATE_OPENING:   return "opening";
        case LID_STATE_OPEN_HOLD: return "open";
        case LID_STATE_CLOSING:   return "closing";
        case LID_STATE_SETTLING:  return "settling";
        case LID_STATE_MEASURING: return "measuring";
        case LID_STATE_COOLDOWN:  return "cooldown";
        default:                  return "unknown";
    }
}

static bool format_telemetry_json(const smartbin_telemetry_t *t, char *out_buf, size_t out_len)
{
    if (out_buf == NULL || out_len == 0) {
        return false;
    }
    out_buf[0] = '\0';
    if (t == NULL) {
        return false;
    }
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return false;
    }
    cJSON_AddStringToObject(root, "device_id", s_device_id);
    cJSON_AddStringToObject(root, "trigger", trigger_to_str(t->trigger));
    cJSON_AddNumberToObject(root, "fill_percent", t->fill_percent);
    cJSON_AddNumberToObject(root, "distance_cm", ((int)(t->distance_cm * 10.0f + 0.5f)) / 10.0);
    cJSON_AddBoolToObject(root, "full_alert", t->full_alert);
    cJSON_AddStringToObject(root, "lid_state", lid_state_to_str(t->lid_state));
    cJSON_AddNumberToObject(root, "open_cycles", t->open_cycles);
    cJSON_AddNumberToObject(root, "wifi_rssi", t->wifi_rssi);
    cJSON_AddNumberToObject(root, "uptime_s", t->uptime_s);
    cJSON_AddBoolToObject(root, "battery_present", t->battery_present);
    cJSON_AddNumberToObject(root, "battery_pct", t->battery_pct);
    cJSON_AddNumberToObject(root, "battery_v", ((int)(t->battery_v * 100.0f + 0.5f)) / 100.0);
    cJSON_AddNumberToObject(root, "battery_ma", ((int)(t->battery_ma * 10.0f + (t->battery_ma >= 0.0f ? 0.5f : -0.5f))) / 10.0);
    cJSON_AddBoolToObject(root, "battery_charging", t->battery_charging);
    cJSON_AddBoolToObject(root, "battery_low", t->battery_low);

    char *printed = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (printed == NULL) {
        return false;
    }
    size_t printed_len = strlen(printed);
    if (printed_len >= out_len) {
        cJSON_free(printed);
        out_buf[0] = '\0';
        return false;
    }
    memcpy(out_buf, printed, printed_len + 1);
    cJSON_free(printed);
    return true;
}

/* ---------------- PSRAM Offline Ring Buffer ---------------- */

static void ringbuf_push(const smartbin_telemetry_t *item)
{
    if (s_psram_ringbuf == NULL || s_ringbuf_mux == NULL) {
        return;
    }
    xSemaphoreTake(s_ringbuf_mux, portMAX_DELAY);
    s_psram_ringbuf[s_ring_head] = *item;
    s_ring_head = (s_ring_head + 1) % PSRAM_RINGBUF_CAPACITY;
    if (s_ring_count == PSRAM_RINGBUF_CAPACITY) {
        s_ring_tail = (s_ring_tail + 1) % PSRAM_RINGBUF_CAPACITY; /* Overwrite oldest */
    } else {
        s_ring_count++;
    }
    xSemaphoreGive(s_ringbuf_mux);
}

static bool ringbuf_pop(smartbin_telemetry_t *out_item)
{
    if (s_psram_ringbuf == NULL || s_ringbuf_mux == NULL) {
        return false;
    }
    bool popped = false;
    xSemaphoreTake(s_ringbuf_mux, portMAX_DELAY);
    if (s_ring_count > 0) {
        *out_item = s_psram_ringbuf[s_ring_tail];
        s_ring_tail = (s_ring_tail + 1) % PSRAM_RINGBUF_CAPACITY;
        s_ring_count--;
        popped = true;
    }
    xSemaphoreGive(s_ringbuf_mux);
    return popped;
}

static void mqtt_flush_psram_ringbuf(void)
{
    if (!s_mqtt_connected || s_mqtt_client == NULL) {
        return;
    }
    smartbin_telemetry_t item;
    char json_buf[512];
    int flushed = 0;
    while (ringbuf_pop(&item)) {
        if (!format_telemetry_json(&item, json_buf, sizeof(json_buf))) {
            ESP_LOGW(TAG, "Failed to format buffered telemetry JSON; skipping publish");
            continue;
        }
        esp_mqtt_client_publish(s_mqtt_client, s_topic_telemetry, json_buf, 0, 1, 0);
        flushed++;
    }
    if (flushed > 0) {
        ESP_LOGI(TAG, "Flushed %d buffered telemetry records from PSRAM to MQTT", flushed);
    }
}

/* ---------------- MQTT Client & Command Handler ---------------- */

typedef struct {
    char url[256];
} anim_fetch_param_t;

static void anim_fetch_http_task(void *pvParameters)
{
    anim_fetch_param_t *param = (anim_fetch_param_t *)pvParameters;
    esp_http_client_handle_t client = NULL;
    uint8_t *staging_buf = NULL;
    bool http_opened = false;

    if (param == NULL) {
        atomic_store(&s_fetch_anim_in_flight, false);
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "Starting background MQTT fetch_anim from URL: %s", param->url);
    oled_hud_set_upload_progress(true, 0, "MQTT");

    esp_http_client_config_t config = {
        .url = param->url,
        .timeout_ms = 15000,
    };

    client = esp_http_client_init(&config);
    if (client == NULL) {
        ESP_LOGE(TAG, "Failed to initialize HTTP client for fetch_anim");
        goto cleanup;
    }

    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to open HTTP connection: %s", esp_err_to_name(err));
        goto cleanup;
    }
    http_opened = true;

    int content_len = esp_http_client_fetch_headers(client);
    int status_code = esp_http_client_get_status_code(client);
    if (status_code != 200) {
        ESP_LOGE(TAG, "MQTT fetch_anim unexpected HTTP status: %d", status_code);
        goto cleanup;
    }
    if (content_len < (int)sizeof(wbin_header_t) || content_len > (int)WBIN_MAX_TOTAL_BYTES) {
        ESP_LOGE(TAG, "Invalid content length for fetch_anim: %d bytes", content_len);
        goto cleanup;
    }

    size_t total_len = (size_t)content_len;
    staging_buf = (uint8_t *)heap_caps_malloc(total_len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (staging_buf == NULL) {
        staging_buf = (uint8_t *)heap_caps_malloc(total_len, MALLOC_CAP_8BIT);
    }
    if (staging_buf == NULL) {
        ESP_LOGE(TAG, "Failed to allocate %zu bytes in PSRAM for fetch_anim", total_len);
        goto cleanup;
    }

    size_t received = 0;
    while (received < total_len) {
        int read_len = esp_http_client_read(client, (char *)(staging_buf + received), (int)(total_len - received));
        if (read_len <= 0) {
            ESP_LOGE(TAG, "HTTP read error at %zu / %zu bytes", received, total_len);
            break;
        }
        received += (size_t)read_len;
        uint8_t pct = (uint8_t)((received * 100ULL) / total_len);
        oled_hud_set_upload_progress(true, pct, "MQTT");
    }

    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    client = NULL;
    http_opened = false;

    if (received == total_len) {
        wbin_header_t hdr;
        size_t expected_total = 0;
        memcpy(&hdr, staging_buf, sizeof(hdr));
        if (wbin_validate_header(&hdr, &expected_total) && total_len == expected_total) {
            uint32_t computed_crc = esp_rom_crc32_le(0, staging_buf + sizeof(wbin_header_t), hdr.payload_bytes);
            if (computed_crc == hdr.crc32) {
                ESP_LOGI(TAG, "MQTT fetch_anim verified successfully (CRC 0x%08" PRIx32 "), committing", computed_crc);
                esp_err_t commit_err = oled_anim_commit_and_reload(staging_buf, total_len);
                if (commit_err != ESP_OK) {
                    ESP_LOGE(TAG, "MQTT fetch_anim commit/reload failed: %s", esp_err_to_name(commit_err));
                }
            } else {
                ESP_LOGE(TAG, "MQTT fetch_anim CRC mismatch: computed 0x%08" PRIx32 " != header 0x%08" PRIx32,
                         computed_crc, hdr.crc32);
            }
        } else {
            ESP_LOGE(TAG, "MQTT fetch_anim invalid header (frames=%" PRIu16 ", fps=%u, payload=%" PRIu32 ", total=%zu)",
                     hdr.num_frames, (unsigned)hdr.target_fps, hdr.payload_bytes, total_len);
        }
    }

cleanup:
    if (client != NULL) {
        if (http_opened) {
            esp_http_client_close(client);
        }
        esp_http_client_cleanup(client);
    }
    oled_hud_set_upload_progress(false, 0, NULL);
    if (staging_buf != NULL) {
        heap_caps_free(staging_buf);
    }
    free(param);
    atomic_store(&s_fetch_anim_in_flight, false);
    vTaskDelete(NULL);
}

static void ble_anim_commit_task(void *arg)
{
    (void)arg;
    ble_anim_commit_job_t job;
    while (1) {
        if (xQueueReceive(s_ble_commit_queue, &job, portMAX_DELAY) == pdTRUE) {
            if (job.buf != NULL) {
                wbin_header_t hdr;
                size_t expected_total = 0;
                if (job.total_len >= sizeof(wbin_header_t)) {
                    memcpy(&hdr, job.buf, sizeof(hdr));
                    if (wbin_validate_header(&hdr, &expected_total) && job.total_len == expected_total) {
                        uint32_t computed_crc = esp_rom_crc32_le(0, job.buf + sizeof(wbin_header_t), hdr.payload_bytes);
                        if (computed_crc == hdr.crc32) {
                            ESP_LOGI(TAG, "BLE 0xFF07 stream complete (%zu bytes), CRC valid (0x%08" PRIx32 "), committing",
                                     job.total_len, computed_crc);
                            esp_err_t err = oled_anim_commit_and_reload(job.buf, job.total_len);
                            if (err != ESP_OK) {
                                ESP_LOGE(TAG, "BLE 0xFF07 commit/reload failed: %s", esp_err_to_name(err));
                            }
                        } else {
                            ESP_LOGE(TAG, "BLE 0xFF07 CRC mismatch: computed 0x%08" PRIx32 " != declared 0x%08" PRIx32,
                                     computed_crc, hdr.crc32);
                        }
                    } else {
                        ESP_LOGE(TAG, "BLE 0xFF07 invalid header on commit (frames=%" PRIu16 ", fps=%u, payload=%" PRIu32 ", total=%zu)",
                                 hdr.num_frames, (unsigned)hdr.target_fps, hdr.payload_bytes, job.total_len);
                    }
                }
                oled_hud_set_upload_progress(false, 0, NULL);
                heap_caps_free(job.buf);
            }
            atomic_store(&s_ble_commit_in_progress, false);
        }
    }
}

static void handle_mqtt_cmd_payload(const char *data, int len)
{
    if (data == NULL || len <= 0) {
        return;
    }
    cJSON *root = cJSON_ParseWithLength(data, (size_t)len);
    if (root == NULL) {
        ESP_LOGW(TAG, "Received invalid JSON on %s", s_topic_cmd);
        return;
    }

    const cJSON *cmd_item = cJSON_GetObjectItemCaseSensitive(root, "cmd");
    if (cJSON_IsString(cmd_item) && cmd_item->valuestring != NULL) {
        const char *cmd = cmd_item->valuestring;
        ESP_LOGI(TAG, "Executing remote MQTT command: %s", cmd);

        if (strcmp(cmd, "measure_now") == 0) {
            if (s_cmd_cbs.on_measure_now != NULL) {
                s_cmd_cbs.on_measure_now();
            }
        } else if (strcmp(cmd, "open_lid") == 0) {
            const cJSON *hold_item = cJSON_GetObjectItemCaseSensitive(root, "hold_s");
            uint8_t hold_s = app_config_get()->hold_open_s;
            if (cJSON_IsNumber(hold_item)) {
                int val = hold_item->valueint;
                if (val < 1) {
                    val = 1;
                } else if (val > 60) {
                    val = 60;
                }
                hold_s = (uint8_t)val;
            }
            if (s_cmd_cbs.on_open_lid != NULL) {
                s_cmd_cbs.on_open_lid(hold_s);
            }
        } else if (strcmp(cmd, "close_lid") == 0) {
            trash_bin_fsm_trigger_remote_close();
        } else if (strcmp(cmd, "servo_test") == 0) {
            const cJSON *angle_item = cJSON_GetObjectItemCaseSensitive(root, "angle");
            if (cJSON_IsNumber(angle_item) && angle_item->valueint >= 0 && angle_item->valueint <= 180) {
                trash_bin_fsm_trigger_servo_test((uint8_t)angle_item->valueint);
            }
        } else if (strcmp(cmd, "reset_cycles") == 0) {
            app_config_reset_cycles(app_config_get());
            ESP_LOGI(TAG, "Remote command reset open_cycles to 0");
        } else if (strcmp(cmd, "reset_battery_full") == 0) {
            battery_ina219_reset_full();
        } else if (strcmp(cmd, "reboot") == 0) {
            ESP_LOGW(TAG, "Remote command triggered device reboot");
            net_ble_mqtt_schedule_reboot(800);
        } else if (strcmp(cmd, "factory_reset") == 0) {
            ESP_LOGW(TAG, "Remote command triggered NVS factory reset + reboot");
            app_config_factory_reset();
            net_ble_mqtt_schedule_reboot(800);
        } else if (strcmp(cmd, "ble_provision") == 0) {
            ESP_LOGI(TAG, "Remote command activated BLE provisioning advertising");
            ble_start_advertising();
        } else if (strcmp(cmd, "reset_wifi") == 0) {
            smartbin_config_t *cfg = app_config_get();
            memset(cfg->wifi_ssid, 0, sizeof(cfg->wifi_ssid));
            memset(cfg->wifi_pass, 0, sizeof(cfg->wifi_pass));
            app_config_save(cfg);
            esp_wifi_disconnect();
            ble_start_advertising();
            oled_hud_show_warning(OLED_WARN_WIFI_RESET, "NVS WiFi cleared", "BLE Setup Active", 4000);
            ESP_LOGW(TAG, "Wi-Fi credentials cleared via remote command; BLE provisioning active");
        } else if (strcmp(cmd, "configure") == 0) {
            smartbin_config_apply_result_t res;
            esp_err_t apply_err = app_config_apply_json(root, &res);
            if (apply_err == ESP_OK) {
                smartbin_config_t cfg_snap;
                app_config_get_snapshot(&cfg_snap);
                if (s_cmd_cbs.on_config_updated != NULL) {
                    s_cmd_cbs.on_config_updated(&cfg_snap);
                }
                if (res.update_mqtt) {
                    net_ble_mqtt_reconfigure_mqtt();
                }
                hud_sync_net();
            } else {
                ESP_LOGW(TAG, "Remote configure rejected: %s",
                         res.error_code != NULL ? res.error_code : esp_err_to_name(apply_err));
            }
        } else if (strcmp(cmd, "fetch_anim") == 0) {
            const cJSON *url_item = cJSON_GetObjectItemCaseSensitive(root, "url");
            if (cJSON_IsString(url_item) && url_item->valuestring != NULL && strlen(url_item->valuestring) > 0) {
                bool expected = false;
                if (!atomic_compare_exchange_strong(&s_fetch_anim_in_flight, &expected, true)) {
                    ESP_LOGW(TAG, "fetch_anim already in progress; ignoring concurrent request");
                } else {
                    anim_fetch_param_t *param = (anim_fetch_param_t *)malloc(sizeof(anim_fetch_param_t));
                    if (param == NULL) {
                        ESP_LOGE(TAG, "Failed to allocate anim_fetch_param_t");
                        atomic_store(&s_fetch_anim_in_flight, false);
                    } else {
                        snprintf(param->url, sizeof(param->url), "%s", url_item->valuestring);
                        BaseType_t res = xTaskCreate(anim_fetch_http_task, "anim_fetch", 8192, param, 3, NULL);
                        if (res != pdPASS) {
                            ESP_LOGE(TAG, "Failed to spawn anim_fetch_http_task");
                            free(param);
                            atomic_store(&s_fetch_anim_in_flight, false);
                        }
                    }
                }
            } else {
                ESP_LOGW(TAG, "fetch_anim command missing valid 'url' property");
            }
        } else if (strcmp(cmd, "reset_anim") == 0) {
            ESP_LOGI(TAG, "MQTT command reset_anim: restoring compiled dancing cat mascot");
            oled_anim_reset_to_default();
        }
    }
    cJSON_Delete(root);
}

static void mqtt_event_handler(void *handler_args, esp_event_base_t base,
                               int32_t event_id, void *event_data)
{
    (void)handler_args;
    (void)base;
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            s_mqtt_connected = true;
            ESP_LOGI(TAG, "MQTT connected to broker; publishing online status & subscribing to %s", s_topic_cmd);
            esp_mqtt_client_publish(s_mqtt_client, s_topic_status, "online", 0, 1, 1);
            esp_mqtt_client_subscribe(s_mqtt_client, s_topic_cmd, 1);
            mqtt_flush_psram_ringbuf();
            ble_stop_advertising();
            hud_sync_net();
            break;

        case MQTT_EVENT_DISCONNECTED:
            s_mqtt_connected = false;
            ESP_LOGW(TAG, "MQTT disconnected from broker; enabling BLE GATT provisioning/failover");
            ble_start_advertising();
            hud_sync_net();
            break;

        case MQTT_EVENT_DATA:
            if (event->topic != NULL &&
                event->topic_len > 0 &&
                (size_t)event->topic_len == strlen(s_topic_cmd) &&
                memcmp(event->topic, s_topic_cmd, (size_t)event->topic_len) == 0) {
                handle_mqtt_cmd_payload(event->data, event->data_len);
            }
            break;

        default:
            break;
    }
}

static void mqtt_start_or_reconfigure(void)
{
    smartbin_config_t cfg_snap;
    app_config_get_snapshot(&cfg_snap);

    if (s_mqtt_client != NULL) {
        esp_mqtt_client_stop(s_mqtt_client);
        esp_mqtt_client_destroy(s_mqtt_client);
        s_mqtt_client = NULL;
        s_mqtt_connected = false;
    }

    if (!cfg_snap.mqtt_enabled || strlen(cfg_snap.mqtt_uri) == 0 || !s_wifi_connected) {
        hud_sync_net();
        return;
    }

    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = cfg_snap.mqtt_uri,
        .session.last_will = {
            .topic = s_topic_status,
            .msg = "offline",
            .msg_len = 7,
            .qos = 1,
            .retain = 1,
        },
    };

    s_mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
    if (s_mqtt_client != NULL) {
        esp_mqtt_client_register_event(s_mqtt_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
        esp_mqtt_client_start(s_mqtt_client);
    }
}

void net_ble_mqtt_reconfigure_mqtt(void)
{
    mqtt_start_or_reconfigure();
}

/* ---------------- NimBLE GATT Provisioning & Live Telemetry ---------------- */

static int gatt_chr_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                              struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    smartbin_config_t *cfg = app_config_get();
    uint16_t uuid16 = ble_uuid_u16(ctxt->chr->uuid);

    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        if (uuid16 == 0xFF01) {
            return os_mbuf_append(ctxt->om, cfg->wifi_ssid, strlen(cfg->wifi_ssid));
        } else if (uuid16 == 0xFF03) {
            return os_mbuf_append(ctxt->om, cfg->mqtt_uri, strlen(cfg->mqtt_uri));
        } else if (uuid16 == 0xFF05) {
            char telem_copy[sizeof(s_latest_telem_json)];
            taskENTER_CRITICAL(&s_telem_mux);
            memcpy(telem_copy, s_latest_telem_json, sizeof(telem_copy));
            taskEXIT_CRITICAL(&s_telem_mux);
            telem_copy[sizeof(telem_copy) - 1] = '\0';
            return os_mbuf_append(ctxt->om, telem_copy, strlen(telem_copy));
        }
    } else if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint16_t om_len = OS_MBUF_PKTLEN(ctxt->om);
        if (uuid16 == 0xFF01 && om_len < sizeof(cfg->wifi_ssid)) {
            memset(cfg->wifi_ssid, 0, sizeof(cfg->wifi_ssid));
            ble_hs_mbuf_to_flat(ctxt->om, cfg->wifi_ssid, sizeof(cfg->wifi_ssid) - 1, NULL);
            ESP_LOGI(TAG, "BLE GATT set Wi-Fi SSID: '%s'", cfg->wifi_ssid);
            return 0;
        } else if (uuid16 == 0xFF02 && om_len < sizeof(cfg->wifi_pass)) {
            memset(cfg->wifi_pass, 0, sizeof(cfg->wifi_pass));
            ble_hs_mbuf_to_flat(ctxt->om, cfg->wifi_pass, sizeof(cfg->wifi_pass) - 1, NULL);
            ESP_LOGI(TAG, "BLE GATT updated Wi-Fi password");
            return 0;
        } else if (uuid16 == 0xFF03 && om_len < sizeof(cfg->mqtt_uri)) {
            memset(cfg->mqtt_uri, 0, sizeof(cfg->mqtt_uri));
            ble_hs_mbuf_to_flat(ctxt->om, cfg->mqtt_uri, sizeof(cfg->mqtt_uri) - 1, NULL);
            ESP_LOGI(TAG, "BLE GATT set MQTT URI: '%s'", cfg->mqtt_uri);
            return 0;
        } else if (uuid16 == 0xFF04) {
            ESP_LOGI(TAG, "BLE GATT Apply triggered: saving NVS and connecting Wi-Fi");
            app_config_save(cfg);
            s_wifi_retry_count = 0;
            wifi_attempt_connect();
            return 0;
        } else if (uuid16 == 0xFF06 && om_len > 0 && om_len < 512) {
            char cmd_buf[512] = {0};
            uint16_t copied = 0;
            ble_hs_mbuf_to_flat(ctxt->om, cmd_buf, sizeof(cmd_buf) - 1, &copied);
            ESP_LOGI(TAG, "BLE GATT received remote command JSON: %s", cmd_buf);
            handle_mqtt_cmd_payload(cmd_buf, (int)copied);
            return 0;
        } else if (uuid16 == 0xFF07 && om_len > 0) {
            uint8_t chunk[512];
            uint16_t copied = 0;
            ble_hs_mbuf_to_flat(ctxt->om, chunk, sizeof(chunk), &copied);

            int64_t now_us = esp_timer_get_time();
            if (s_ble_upload_buf != NULL && (now_us - s_ble_upload_last_chunk_us > 10000000LL)) {
                /* Discard stale or abandoned upload after 10s of silence */
                ESP_LOGW(TAG, "BLE 0xFF07 upload timeout: discarding %zu bytes", s_ble_upload_received);
                heap_caps_free(s_ble_upload_buf);
                s_ble_upload_buf = NULL;
                s_ble_upload_received = 0;
                s_ble_upload_total = 0;
                oled_hud_set_upload_progress(false, 0, NULL);
            }

            if (s_ble_upload_buf == NULL) {
                if (atomic_load(&s_ble_commit_in_progress)) {
                    ESP_LOGW(TAG, "BLE 0xFF07 commit already in progress; rejecting new upload");
                    return BLE_ATT_ERR_INSUFFICIENT_RES;
                }
                if (copied < sizeof(wbin_header_t)) {
                    ESP_LOGE(TAG, "BLE 0xFF07 initial packet smaller than header (%u B)", copied);
                    return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
                }
                wbin_header_t hdr;
                size_t expected_total = 0;
                memcpy(&hdr, chunk, sizeof(hdr));
                if (!wbin_validate_header(&hdr, &expected_total)) {
                    ESP_LOGE(TAG, "BLE 0xFF07 invalid header (magic=%02X %02X %02X %02X, frames=%" PRIu16 ", fps=%u, payload=%" PRIu32 ")",
                             (unsigned char)hdr.magic[0], (unsigned char)hdr.magic[1],
                             (unsigned char)hdr.magic[2], (unsigned char)hdr.magic[3],
                             hdr.num_frames, (unsigned)hdr.target_fps, hdr.payload_bytes);
                    return BLE_ATT_ERR_UNLIKELY;
                }
                s_ble_upload_total = expected_total;
                s_ble_upload_buf = (uint8_t *)heap_caps_malloc(s_ble_upload_total, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                if (s_ble_upload_buf == NULL) {
                    s_ble_upload_buf = (uint8_t *)heap_caps_malloc(s_ble_upload_total, MALLOC_CAP_8BIT);
                }
                if (s_ble_upload_buf == NULL) {
                    ESP_LOGE(TAG, "BLE 0xFF07 failed to allocate %zu bytes in PSRAM", s_ble_upload_total);
                    s_ble_upload_total = 0;
                    return BLE_ATT_ERR_INSUFFICIENT_RES;
                }
                s_ble_upload_received = 0;
                oled_hud_set_upload_progress(true, 0, "BLE");
            }

            size_t to_copy = copied;
            if (s_ble_upload_received + to_copy > s_ble_upload_total) {
                to_copy = s_ble_upload_total - s_ble_upload_received;
            }
            memcpy(s_ble_upload_buf + s_ble_upload_received, chunk, to_copy);
            s_ble_upload_received += to_copy;
            s_ble_upload_last_chunk_us = now_us;

            uint8_t pct = (uint8_t)((s_ble_upload_received * 100ULL) / s_ble_upload_total);
            oled_hud_set_upload_progress(true, pct, "BLE");

            if (s_ble_upload_received >= s_ble_upload_total) {
                ble_anim_commit_job_t job = {
                    .buf = s_ble_upload_buf,
                    .total_len = s_ble_upload_total,
                };
                s_ble_upload_buf = NULL;
                s_ble_upload_received = 0;
                s_ble_upload_total = 0;

                bool expected = false;
                if (s_ble_commit_queue != NULL &&
                    atomic_compare_exchange_strong(&s_ble_commit_in_progress, &expected, true)) {
                    if (xQueueSend(s_ble_commit_queue, &job, 0) != pdTRUE) {
                        ESP_LOGE(TAG, "BLE 0xFF07 failed to enqueue commit job");
                        atomic_store(&s_ble_commit_in_progress, false);
                        oled_hud_set_upload_progress(false, 0, NULL);
                        heap_caps_free(job.buf);
                        return BLE_ATT_ERR_INSUFFICIENT_RES;
                    }
                } else {
                    ESP_LOGW(TAG, "BLE 0xFF07 commit worker busy or unavailable; dropping upload");
                    oled_hud_set_upload_progress(false, 0, NULL);
                    heap_caps_free(job.buf);
                    return BLE_ATT_ERR_INSUFFICIENT_RES;
                }
            }
            return 0;
        }
    }
    return BLE_ATT_ERR_UNLIKELY;
}

static const struct ble_gatt_svc_def s_gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &s_chr_ssid_uuid.u,
                .access_cb = gatt_chr_access_cb,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE,
            },
            {
                .uuid = &s_chr_pass_uuid.u,
                .access_cb = gatt_chr_access_cb,
                .flags = BLE_GATT_CHR_F_WRITE,
            },
            {
                .uuid = &s_chr_mqtt_uuid.u,
                .access_cb = gatt_chr_access_cb,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE,
            },
            {
                .uuid = &s_chr_apply_uuid.u,
                .access_cb = gatt_chr_access_cb,
                .flags = BLE_GATT_CHR_F_WRITE,
            },
            {
                .uuid = &s_chr_telem_uuid.u,
                .access_cb = gatt_chr_access_cb,
                .val_handle = &s_telem_val_handle,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
            },
            {
                .uuid = &s_chr_cmd_uuid.u,
                .access_cb = gatt_chr_access_cb,
                .flags = BLE_GATT_CHR_F_WRITE,
            },
            {
                .uuid = &s_chr_anim_upload_uuid.u,
                .access_cb = gatt_chr_access_cb,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {0}
        },
    },
    {0}
};

static int ble_gap_event_cb(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
        case BLE_GAP_EVENT_CONNECT:
            if (event->connect.status == 0) {
                s_ble_conn_handle = event->connect.conn_handle;
                s_ble_advertising = false; /* NimBLE stops advertising when central connects */
                ESP_LOGI(TAG, "BLE client connected (handle=%u)", s_ble_conn_handle);
            } else {
                s_ble_conn_handle = BLE_HS_CONN_HANDLE_NONE;
                s_ble_advertising = false;
                if (!s_wifi_connected) {
                    ble_start_advertising();
                }
            }
            hud_sync_net();
            break;

        case BLE_GAP_EVENT_DISCONNECT:
            ESP_LOGI(TAG, "BLE client disconnected");
            s_ble_conn_handle = BLE_HS_CONN_HANDLE_NONE;
            if (s_ble_upload_buf != NULL) {
                ESP_LOGW(TAG, "Cleaning up partial BLE upload on client disconnect");
                heap_caps_free(s_ble_upload_buf);
                s_ble_upload_buf = NULL;
                s_ble_upload_received = 0;
                s_ble_upload_total = 0;
                oled_hud_set_upload_progress(false, 0, NULL);
            }
            if (!s_wifi_connected) {
                ble_start_advertising();
            } else {
                rgb_status_set_ble_active(false);
            }
            hud_sync_net();
            break;

        case BLE_GAP_EVENT_ADV_COMPLETE:
            s_ble_advertising = false;
            if (!s_wifi_connected) {
                ble_start_advertising();
            }
            hud_sync_net();
            break;

        default:
            break;
    }
    return 0;
}

static void ble_start_advertising(void)
{
    if (!s_nimble_started) {
        ESP_LOGW(TAG, "Cannot start BLE advertising: NimBLE stack not synced yet");
        return;
    }
    if (s_ble_advertising) {
        return;
    }

    struct ble_hs_adv_fields fields = {0};
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    const char *name = ble_svc_gap_device_name();
    fields.name = (uint8_t *)name;
    fields.name_len = (uint8_t)strlen(name);
    fields.name_is_complete = 1;
    fields.uuids16 = (ble_uuid16_t[]){s_svc_uuid};
    fields.num_uuids16 = 1;
    fields.uuids16_is_complete = 1;

    int rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGW(TAG, "ble_gap_adv_set_fields returned rc=%d", rc);
    }

    struct ble_gap_adv_params adv_params = {0};
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;

    rc = ble_gap_adv_start(s_ble_addr_type, NULL, BLE_HS_FOREVER,
                           &adv_params, ble_gap_event_cb, NULL);
    if (rc == 0 || rc == BLE_HS_EALREADY) {
        s_ble_advertising = true;
        rgb_status_set_ble_active(true);
        hud_sync_net();
        ESP_LOGI(TAG, "BLE advertising active as '%s' (setup / Wi-Fi failover mode)", name);
    } else {
        s_ble_advertising = false;
        ESP_LOGE(TAG, "ble_gap_adv_start failed (rc=%d)", rc);
    }
}

static void ble_stop_advertising(void)
{
    if (s_ble_advertising) {
        ble_gap_adv_stop();
        s_ble_advertising = false;
    }
    if (s_ble_conn_handle == BLE_HS_CONN_HANDLE_NONE) {
        rgb_status_set_ble_active(false);
    }
    hud_sync_net();
}

static void ble_on_sync(void)
{
    ble_hs_id_infer_auto(0, &s_ble_addr_type);
    s_nimble_started = true;

    /* Start BLE advertising immediately if Wi-Fi is not yet connected */
    if (!s_wifi_connected) {
        ble_start_advertising();
    }
}

static void nimble_host_task(void *param)
{
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

/* ---------------- Wi-Fi STA & Failover Handler ---------------- */

static void wifi_attempt_connect(void)
{
    smartbin_config_t *cfg = app_config_get();
    if (strlen(cfg->wifi_ssid) == 0) {
        ESP_LOGW(TAG, "No Wi-Fi SSID configured; activating BLE initial provisioning");
        ble_start_advertising();
        return;
    }

    wifi_config_t wifi_cfg = {0};
    strncpy((char *)wifi_cfg.sta.ssid, cfg->wifi_ssid, sizeof(wifi_cfg.sta.ssid) - 1);
    strncpy((char *)wifi_cfg.sta.password, cfg->wifi_pass, sizeof(wifi_cfg.sta.password) - 1);
    wifi_cfg.sta.threshold.authmode = (strlen(cfg->wifi_pass) > 0) ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;

    esp_wifi_disconnect();
    esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg);
    esp_wifi_connect();
}

static void wifi_bg_retry_timer_cb(void *arg)
{
    (void)arg;
    if (!s_wifi_connected && strlen(app_config_get()->wifi_ssid) > 0) {
        ESP_LOGI(TAG, "Background Wi-Fi recovery check while in BLE failover mode...");
        s_wifi_retry_count = 0;
        esp_wifi_connect();
    }
}

static void boot_btn_show_info_modal(void)
{
    const char *short_id = (strncmp(s_device_id, "smartbin_", 9) == 0)
                               ? (s_device_id + 9)
                               : s_device_id;
    char line1[48];
    char line2[48];
    snprintf(line1, sizeof(line1), "BLE:%.13s", short_id);

    if (s_wifi_connected) {
        esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        esp_netif_ip_info_t ip_info;
        if (netif != NULL && esp_netif_get_ip_info(netif, &ip_info) == ESP_OK) {
            snprintf(line2, sizeof(line2), "IP:" IPSTR, IP2STR(&ip_info.ip));
        } else {
            snprintf(line2, sizeof(line2), "WiFi+BLE Active");
        }
    } else {
        snprintf(line2, sizeof(line2), "Ready to Pair!");
    }

    oled_hud_show_warning(OLED_WARN_BLE_ACTIVE, line1, line2, 3500);
}

static void boot_btn_task(void *arg)
{
    (void)arg;
    const TickType_t poll_delay = pdMS_TO_TICKS(50);

    gpio_reset_pin(BOOT_BUTTON_GPIO);
    gpio_config_t boot_btn_cfg = {
        .pin_bit_mask = (1ULL << BOOT_BUTTON_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&boot_btn_cfg);

    /* Wait until BOOT is released in case it was held during flashing/reset */
    while (gpio_get_level(BOOT_BUTTON_GPIO) == 0) {
        vTaskDelay(poll_delay);
    }

    uint32_t hold_ms = 0;
    uint8_t release_debounce = 0;
    bool reset_triggered = false;
    uint32_t last_warn_step = 0;

    while (1) {
        if (gpio_get_level(BOOT_BUTTON_GPIO) == 0) {
            release_debounce = 0;
            hold_ms += 50U;

            if (hold_ms == 100U) {
                oled_dancing_cat_notify_activity();
            }

            if (!reset_triggered && hold_ms >= 800U && hold_ms < 3000U) {
                uint32_t step = hold_ms / 500U;
                if (step != last_warn_step) {
                    last_warn_step = step;
                    uint32_t rem_ds = (3000U - hold_ms + 99U) / 100U;
                    char l2[48];
                    snprintf(l2, sizeof(l2), "Reset WiFi: %u.%us",
                             (unsigned)(rem_ds / 10U), (unsigned)(rem_ds % 10U));
                    oled_hud_show_warning(OLED_WARN_BLE_ACTIVE, "Keep holding BOOT", l2, 700);
                }
            } else if (!reset_triggered && hold_ms >= 3000U) {
                reset_triggered = true;
                ESP_LOGW(TAG, "BOOT button held 3s: clearing Wi-Fi NVS & enabling BLE setup!");

                smartbin_config_t *cfg = app_config_get();
                memset(cfg->wifi_ssid, 0, sizeof(cfg->wifi_ssid));
                memset(cfg->wifi_pass, 0, sizeof(cfg->wifi_pass));
                app_config_save(cfg);

                wifi_config_t empty_wifi_cfg = {0};
                esp_wifi_set_config(WIFI_IF_STA, &empty_wifi_cfg);

                s_wifi_connected = false;
                s_mqtt_connected = false;
                s_wifi_retry_count = 0;
                if (s_wifi_retry_timer != NULL) {
                    esp_timer_stop(s_wifi_retry_timer);
                }
                esp_wifi_disconnect();
                lan_server_stop();

                ble_start_advertising();
                hud_sync_net();
                oled_hud_show_warning(OLED_WARN_WIFI_RESET, "NVS WiFi cleared", "BLE Setup Active", 4000);
            }
        } else if (hold_ms > 0U) {
            release_debounce++;
            if (release_debounce >= 2U) {
                if (!reset_triggered && hold_ms >= 100U) {
                    oled_dancing_cat_notify_activity();
                    ble_start_advertising();
                    hud_sync_net();
                    boot_btn_show_info_modal();
                    ESP_LOGI(TAG, "BOOT button short press: BLE provisioning & status modal active");
                }
                hold_ms = 0U;
                release_debounce = 0U;
                reset_triggered = false;
                last_warn_step = 0U;
            }
        }
        vTaskDelay(poll_delay);
    }
}

static void wifi_ip_event_handler(void *arg, esp_event_base_t event_base,
                                  int32_t event_id, void *event_data)
{
    (void)arg;
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        wifi_attempt_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        s_wifi_connected = false;
        s_mqtt_connected = false;

        /* Stop local LAN HTTP server and mDNS service while disconnected (unless SoftAP is active) */
        if (!app_config_get()->softap_enabled) {
            lan_server_stop();
        }

        if (strlen(app_config_get()->wifi_ssid) > 0 && s_wifi_retry_count < WIFI_MAX_RETRY) {
            s_wifi_retry_count++;
            ESP_LOGW(TAG, "Wi-Fi disconnected; retry %d/%d", s_wifi_retry_count, WIFI_MAX_RETRY);
            esp_wifi_connect();
        } else {
            ESP_LOGW(TAG, "Wi-Fi unavailable; switching to BLE failover mode");
            ble_start_advertising();
            if (!s_failover_warned && strlen(app_config_get()->wifi_ssid) > 0) {
                s_failover_warned = true;
                oled_hud_show_warning(OLED_WARN_WIFI_FAILOVER,
                                      "BLE Mode Active",
                                      "Buffering in PSRAM",
                                      3500);
            }
            if (s_wifi_retry_timer != NULL) {
                esp_timer_stop(s_wifi_retry_timer);
                esp_timer_start_once(s_wifi_retry_timer, WIFI_BG_RETRY_INTERVAL_US);
            }
        }
        hud_sync_net();
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        ESP_LOGI(TAG, "Wi-Fi connected! IP: " IPSTR, IP2STR(&event->ip_info.ip));
        s_wifi_connected = true;
        s_wifi_retry_count = 0;
        s_failover_warned = false;

        /* Start local LAN HTTP REST server & mDNS service */
        lan_server_start();

        /* Enable Wi-Fi Modem Sleep to drop idle draw from ~105mA to ~15mA */
        esp_wifi_set_ps(WIFI_PS_MAX_MODEM);

        if (s_wifi_retry_timer != NULL) {
            esp_timer_stop(s_wifi_retry_timer);
        }
        hud_sync_net();
        /* Keep BLE advertising active until MQTT_EVENT_CONNECTED succeeds */
        mqtt_start_or_reconfigure();
    }
}

esp_err_t net_ble_mqtt_init(const net_cmd_callbacks_t *cbs)
{
    if (cbs != NULL) {
        s_cmd_cbs = *cbs;
    }

    /* Derive unique device ID and MQTT topics from factory MAC */
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(s_device_id, sizeof(s_device_id), "smartbin_s3_%02x%02x%02x", mac[3], mac[4], mac[5]);
    snprintf(s_topic_telemetry, sizeof(s_topic_telemetry), "smartbin/%s/telemetry", s_device_id);
    snprintf(s_topic_alert, sizeof(s_topic_alert), "smartbin/%s/alert", s_device_id);
    snprintf(s_topic_status, sizeof(s_topic_status), "smartbin/%s/status", s_device_id);
    snprintf(s_topic_cmd, sizeof(s_topic_cmd), "smartbin/%s/cmd", s_device_id);
    hud_sync_net();

    /* Allocate 256-entry offline telemetry ring buffer in 8 MB Octal PSRAM */
    s_ringbuf_mux = xSemaphoreCreateMutex();
    size_t rb_bytes = sizeof(smartbin_telemetry_t) * PSRAM_RINGBUF_CAPACITY;
    s_psram_ringbuf = (smartbin_telemetry_t *)heap_caps_malloc(rb_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_psram_ringbuf == NULL) {
        s_psram_ringbuf = (smartbin_telemetry_t *)heap_caps_malloc(rb_bytes, MALLOC_CAP_8BIT);
    }

    const esp_timer_create_args_t retry_timer_args = {
        .callback = &wifi_bg_retry_timer_cb,
        .name = "wifi_bg_retry",
    };
    esp_timer_create(&retry_timer_args, &s_wifi_retry_timer);

    /* Start worker queue & task for offloaded BLE 0xFF07 flash commits */
    s_ble_commit_queue = xQueueCreate(1, sizeof(ble_anim_commit_job_t));
    if (s_ble_commit_queue != NULL) {
        BaseType_t q_task_ok = xTaskCreatePinnedToCore(
            ble_anim_commit_task,
            "ble_anim_commit",
            4096,
            NULL,
            3,
            NULL,
            0
        );
        if (q_task_ok != pdPASS) {
            ESP_LOGE(TAG, "Failed to create ble_anim_commit_task");
            vQueueDelete(s_ble_commit_queue);
            s_ble_commit_queue = NULL;
        }
    }

    /* Start dedicated Core 0 FreeRTOS task for onboard BOOT button (GPIO 0) */
    xTaskCreatePinnedToCore(
        boot_btn_task,
        "boot_btn_task",
        4096,
        NULL,
        4,
        NULL,
        0
    );

    /* Initialize TCP/IP stack and Wi-Fi STA (plus optional fallback SoftAP) */
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    smartbin_config_t init_cfg;
    app_config_get_snapshot(&init_cfg);
    if (init_cfg.softap_enabled) {
        esp_netif_create_default_wifi_ap();
    }

    wifi_init_config_t wifi_init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wifi_init_cfg));

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_ip_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_ip_event_handler, NULL));

    if (init_cfg.softap_enabled) {
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
        wifi_config_t ap_cfg = {0};
        snprintf((char *)ap_cfg.ap.ssid, sizeof(ap_cfg.ap.ssid), "WASTE-%02X%02X%02X", mac[3], mac[4], mac[5]);
        ap_cfg.ap.ssid_len = (uint8_t)strlen((char *)ap_cfg.ap.ssid);
        ap_cfg.ap.channel = 1;
        ap_cfg.ap.max_connection = 4;
        ap_cfg.ap.authmode = WIFI_AUTH_OPEN;
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_cfg));
        ESP_LOGI(TAG, "Fallback SoftAP enabled: SSID='%s' (IP 192.168.4.1)", (char *)ap_cfg.ap.ssid);
    } else {
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    }
    ESP_ERROR_CHECK(esp_wifi_start());

    if (init_cfg.softap_enabled && init_cfg.lan_enabled) {
        lan_server_start();
    }

    /* Initialize NimBLE stack for initial setup & Wi-Fi failover */
    ESP_ERROR_CHECK(nimble_port_init());
    ble_hs_cfg.sync_cb = ble_on_sync;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set(s_device_id);
    ble_gatts_count_cfg(s_gatt_svcs);
    ble_gatts_add_svcs(s_gatt_svcs);
    nimble_port_freertos_init(nimble_host_task);

    ESP_LOGI(TAG, "Network Manager initialized (Device ID: %s)", s_device_id);
    return ESP_OK;
}

esp_err_t net_ble_mqtt_publish_telemetry(const smartbin_telemetry_t *telemetry)
{
    if (telemetry == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    hud_sync_net();

    char json_buf[sizeof(s_latest_telem_json)];
    if (!format_telemetry_json(telemetry, json_buf, sizeof(json_buf))) {
        ESP_LOGW(TAG, "Failed to format telemetry JSON; skipping publish");
        if (!s_mqtt_connected || s_mqtt_client == NULL) {
            ringbuf_push(telemetry);
        }
        return ESP_ERR_NO_MEM;
    }

    taskENTER_CRITICAL(&s_telem_mux);
    memcpy(s_latest_telem_json, json_buf, sizeof(s_latest_telem_json));
    taskEXIT_CRITICAL(&s_telem_mux);

    /* Notify connected BLE GATT client if any (works offline!) */
    if (s_ble_conn_handle != BLE_HS_CONN_HANDLE_NONE && s_telem_val_handle != 0) {
        struct os_mbuf *om = ble_hs_mbuf_from_flat(json_buf, strlen(json_buf));
        if (om != NULL) {
            ble_gatts_notify_custom(s_ble_conn_handle, s_telem_val_handle, om);
        }
    }

    /* Publish via MQTT if connected, or store in PSRAM ring buffer if offline */
    if (s_mqtt_connected && s_mqtt_client != NULL) {
        esp_mqtt_client_publish(s_mqtt_client, s_topic_telemetry, json_buf, 0, 1, 0);
        if (telemetry->full_alert) {
            esp_mqtt_client_publish(s_mqtt_client, s_topic_alert,
                                    "{\"alert\":\"bin_full\",\"fill_percent\":100}", 0, 1, 1);
        } else if (telemetry->fill_percent < 20) {
            esp_mqtt_client_publish(s_mqtt_client, s_topic_alert,
                                    "{\"alert\":\"cleared\"}", 0, 1, 1);
        }
        ESP_LOGI(TAG, "Published MQTT telemetry: %s", json_buf);
    } else {
        ringbuf_push(telemetry);
        ESP_LOGW(TAG, "MQTT offline; buffered telemetry in PSRAM: %s", json_buf);
    }
    return ESP_OK;
}

bool net_ble_mqtt_is_connected(void)
{
    return s_mqtt_connected;
}

int8_t net_ble_mqtt_get_rssi(void)
{
    if (!s_wifi_connected) {
        return -127;
    }
    int rssi = -127;
    if (esp_wifi_sta_get_rssi(&rssi) == ESP_OK) {
        return (int8_t)rssi;
    }
    return -127;
}
