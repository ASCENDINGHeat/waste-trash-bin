# 03 — W.A.S.T.E. Connectivity: BLE Setup/Failover & MQTT Protocol

## 1. Network Lifecycle & Automatic BLE Failover

**W.A.S.T.E.** (**Waste Automation and Sensing Technology Engine**) uses a unified **Network Manager** that coordinates **Wi-Fi STA**, **NimBLE (Bluetooth Low Energy)**, and **MQTT (`esp-mqtt`)**:

```mermaid
stateDiagram-v2
    [*] --> CHECK_NVS
    CHECK_NVS --> BLE_PROVISIONING : No saved Wi-Fi SSID in NVS
    CHECK_NVS --> WIFI_CONNECTING : Saved credentials found
    WIFI_CONNECTING --> WIFI_ONLINE : IP_EVENT_STA_GOT_IP
    WIFI_CONNECTING --> BLE_FAILOVER : Failed after 5 retries
    WIFI_ONLINE --> MQTT_CONNECTED : MQTT Broker Connected (Flush PSRAM Buffer)
    WIFI_ONLINE --> BLE_FAILOVER : Wi-Fi lost for > 30s
    BLE_PROVISIONING --> WIFI_CONNECTING : New credentials written via BLE GATT
    BLE_FAILOVER --> WIFI_CONNECTING : New BLE credentials OR 60s background retry
    MQTT_CONNECTED --> WIFI_ONLINE : Broker disconnected (auto-reconnect)
```

---

## 2. Bluetooth Low Energy (`NimBLE`) Specification

### 2.1 Why `NimBLE` on ESP-IDF `^6.1`
- Uses $< 50\%$ of the RAM required by Bluedroid and integrates cleanly with ESP32-S3 Octal PSRAM (`CONFIG_BT_NIMBLE_ENABLED=y`).
- Active in three scenarios:
  1. **Initial Setup**: First boot when NVS (`net_cfg` namespace) has no Wi-Fi credentials.
  2. **Wi-Fi Failover**: Automatically starts advertising (`smartbin_s3_<mac6>`) whenever Wi-Fi fails to connect after 5 attempts or stays disconnected for $> 30\text{ seconds}$.
  3. **Onboard `BOOT` (`GPIO 0`) Button Task (`boot_btn_task`)**: Polled on Core 0 at `50 ms` with `100 ms` release debounce:
     - **Short press ($< 3\text{ s}$)**: Starts BLE GATT advertising even if Wi-Fi is already connected and displays an `OLED_WARN_BLE_ACTIVE` (`[i] BLE & STATUS`) modal showing the BLE short ID and current IP (or `Ready to Pair!`).
     - **Hold countdown ($0.8\text{–}2.9\text{ s}$)**: Updates the OLED with a live `Reset WiFi: X.Xs` countdown modal.
     - **Long hold ($\ge 3.0\text{ s}$)**: Clears NVS Wi-Fi credentials, stops the LAN HTTP server, switches to BLE advertising, and pops `[i] WIFI CLEARED` (`OLED_WARN_WIFI_RESET`).

### 2.2 BLE GATT Custom Service (`UUID: 0xFF00` / 128-bit UUID)
Provides both **Configuration (Provisioning)** and **Live Offline Telemetry**:

| Characteristic | UUID Offset | Properties | Format / Purpose |
| :--- | :--- | :--- | :--- |
| **Wi-Fi SSID** | `0xFF01` | `Read`, `Write` | UTF-8 string (max 32 bytes) — stored in NVS |
| **Wi-Fi Password** | `0xFF02` | `Write` | UTF-8 string (max 64 bytes) — stored in NVS |
| **MQTT Broker URI** | `0xFF03` | `Read`, `Write` | UTF-8 string (e.g. `mqtt://192.168.1.10:1883`) — stored in NVS |
| **Apply & Connect** | `0xFF04` | `Write` | Write `0x01` to save to NVS and trigger immediate Wi-Fi connection attempt |
| **Live Bin Telemetry** | `0xFF05` | `Read`, `Notify` | JSON (`fill_percent`, `distance_cm`, `lid_state`, `open_cycles`) so the user's phone can monitor the trash bin over BLE even when Wi-Fi is down! |
| **Remote Command JSON** | `0xFF06` | `Write` | Accepts the same JSON command payloads as `smartbin/<id>/cmd` (`open_lid`, `measure_now`, `configure`) directly over BLE! |
| **Custom Animation Stream** | `0xFF07` | `Write`, `Write Without Response` | Raw 244-byte chunked `.wbin` animation stream with live OLED upload progress HUD display and IEEE 802.3 CRC32 verification |

---

## 3. MQTT Telemetry Protocol (`esp-mqtt`)

### 3.1 Topic Hierarchy
Using `<device_id>` derived from the ESP32-S3 factory MAC address (e.g., `smartbin_s3_a1b2c3`):

| Topic | Direction | QoS | Retain | Description |
| :--- | :--- | :--- | :--- | :--- |
| `smartbin/<device_id>/telemetry` | Publish | `1` | `false` | Published after every lid close measurement and every periodic ultrasonic check |
| `smartbin/<device_id>/alert` | Publish | `1` | `true` | Published when `fill_percent >= 95%` (cleared when emptied `< 20%`) |
| `smartbin/<device_id>/status` | Publish / LWT | `1` | `true` | `"online"` on connect; Last Will & Testament (LWT) `"offline"` on unexpected drop |
| `smartbin/<device_id>/cmd` | Subscribe | `1` | `false` | Remote JSON commands (open lid, measure now, calibrate, set periodic interval) |

### 3.2 Telemetry JSON Payload (`smartbin/<device_id>/telemetry`)
Built using the `espressif/cjson` managed component:
```json
{
  "device_id": "smartbin_s3_a1b2c3",
  "trigger": "lid_close",
  "fill_percent": 75,
  "distance_cm": 15.0,
  "full_alert": false,
  "lid_state": "closed",
  "open_cycles": 42,
  "wifi_rssi": -58,
  "uptime_s": 3600,
  "battery_present": true,
  "battery_pct": 84,
  "battery_v": 3.92,
  "battery_ma": 142.5,
  "battery_charging": false,
  "battery_low": false
}
```
- `"trigger"` values: `"lid_close"`, `"periodic"`, `"remote_cmd"`, or `"boot"`.

### 3.3 Remote Command JSON Payloads (`smartbin/<device_id>/cmd`)
- **Trigger immediate ultrasonic measurement**:
  ```json
  {"cmd": "measure_now"}
  ```
- **Remote lid open / close / live servo test**:
  ```json
  {"cmd": "open_lid", "hold_s": 5}
  {"cmd": "close_lid"}
  {"cmd": "servo_test", "angle": 120}
  ```
- **Maintenance & system actions**:
  ```json
  {"cmd": "reset_cycles"}
  {"cmd": "reset_battery_full"}
  {"cmd": "reboot"}
  {"cmd": "factory_reset"}
  ```
- **Download and flash custom `.wbin` animation from URL**:
  ```json
  {"cmd": "fetch_anim", "url": "http://192.168.1.50:8000/custom_animation.wbin"}
  ```
- **Reset custom animation back to default mascot**:
  ```json
  {"cmd": "reset_anim"}
  ```
- **Update runtime configuration (partial JSON diffs persisted to NVS via shared `app_config_apply_json()`)**:
  Any subset of the 32 fields below may be sent over MQTT (`cmd: "configure"`), BLE GATT `0xFF06` (512-byte buffer, automatically batched by the Companion App), or LAN `POST /api/config`:

  | Category | Fields & Valid Ranges | Apply Mode |
  | :--- | :--- | :--- |
  | **Lid & Servo** | `servo_open_angle` (`30–180°`), `servo_closed_angle` (`0–90°`), `hold_open_s` (`1–60 s`), `max_stuck_open_s` (`5–120 s`), `pir_enabled` (`bool`), `servo_close_speed` (`fast` / `normal` / `slow`) | Hot-apply |
  | **Sensor & Alerts** | `full_cm` (`2–300 cm`), `empty_cm` (`> full_cm`), `periodic_interval_s` (`30–86400 s`), `full_alert_pct` (`70–100%`), `near_full_pct` (`50–95%`, `< full_alert_pct`), `settle_delay_ms` (`200–2000 ms`), `ultra_samples` (`3` / `5` / `7`) | Hot-apply |
  | **OLED & RGB LED** | `oled_sleep_timeout_s` (`0–3600 s`), `oled_ui_mode` (`hud_mascot` / `split_dashboard` / `mascot_only`), `oled_contrast` (`0–255`), `oled_flip_180` (`bool`), `oled_invert` (`bool`), `rgb_enabled` (`bool`), `rgb_brightness_pct` (`0–100%`), `rgb_hold_s` (`1–30 s`) | Hot-apply |
  | **Power & Battery** | `batt_capacity_mah` (`100–20000 mAh`), `batt_low_pct` (`5–50%`), `deep_sleep_enabled` (`bool`), `deep_sleep_idle_s` (`15–300 s`), `ina219_shunt_mohm` (`10–1000 mΩ`) | Hot-apply (`ina219_shunt_mohm` sets `reboot_required`) |
  | **Network & System** | `device_name` (sanitized mDNS/HUD name), `mqtt_enabled` (`bool`), `mqtt_uri` (string), `lan_enabled` (`bool`), `lan_port` (`80` or `1024–65535`), `softap_enabled` (`bool`, `WASTE-<MAC>` APSTA fallback) | Sets `reboot_required: true` (MQTT URI/toggle also reconfigures at runtime) |

  Example partial update:
  ```json
  {
    "cmd": "configure",
    "full_cm": 10.0,
    "empty_cm": 30.0,
    "hold_open_s": 3,
    "oled_contrast": 220,
    "rgb_brightness_pct": 80
  }
  ```

---

## 4. Offline Telemetry Ring Buffer (PSRAM)
- When Wi-Fi or the MQTT broker is unreachable during a lid-close event or periodic check:
  1. `open_cycles` is incremented and committed to `NVS` (`nvs_flash`).
  2. Up to **256 telemetry records** are queued in a ring buffer allocated in the **8 MB Octal PSRAM**.
  3. As soon as `MQTT_EVENT_CONNECTED` fires, queued records are published in chronological order before normal operation resumes.


---

## 5. Connecting to Flespi MQTT Broker (`mqtt.flespi.io`)

**Flespi** provides a fast, free cloud MQTT 3.1.1 / 5.0 broker (`mqtt.flespi.io`) with a built-in web MQTT Board for inspecting topics in real time.

### Step 1 — Get Your Flespi Token
1. Sign in at **[flespi.io](https://flespi.io/)** (GitHub / Google login supported).
2. In the left sidebar, go to **Access Control → Tokens**.
3. Copy your **Master Token** (or click **`+`** to create a Standard Token).
   - It is a 64-character string (e.g., `a1B2c3D4e5F6...`).
   - Do **not** include the `FlespiToken ` prefix when embedding it in an `mqtt://` URI (or if you paste it into the W.A.S.T.E. Companion App's **Flespi Token** box, the app automatically strips any `FlespiToken ` prefix for you).

### Step 2 — Format the Flespi Broker URI
Flespi authenticates using your token as the **MQTT Username** (with an empty password). Both the **ESP32-S3 (`esp-mqtt`)** and the **W.A.S.T.E. Flutter Companion App** natively support embedding the token directly in the URI:

```text
mqtt://<YOUR_FLESPI_TOKEN>@mqtt.flespi.io:1883
```

### Step 3 — Provision the ESP32-S3 & Connect the Companion App

#### Option A: Via the W.A.S.T.E. Flutter Companion App (No Re-flashing Needed)
1. Power on the `YD-ESP32-23` (`ESP32-S3`). If Wi-Fi is not yet configured, the onboard RGB LED (`GPIO 48`) glows **Blue** and advertises **`smartbin_s3_<mac6>`** over BLE (short-press **`BOOT` (`GPIO 0`)** anytime to enable BLE advertising and show the BLE short ID on the OLED).
2. Open the **W.A.S.T.E. Companion App** and tap the **Antenna icon (`Connections (LAN, MQTT, BLE)`)** or the transport status badge in the top-right corner.
3. Under **1. Local LAN HTTP (`:80` / mDNS)** *(once on the same Wi-Fi)*:
   - Enter the node's IP or tap **`Use .local`** / **`Find .local`**, then tap **`Connect LAN`**.
4. Under **2. MQTT Broker**:
   - Tap **`Flespi Preset`** (sets `mqtt://mqtt.flespi.io:1883`).
   - Paste your 64-character token into **`Flespi Token / MQTT Username`**.
   - Tap **`Connect MQTT`** — the phone app automatically builds `mqtt://<TOKEN>@mqtt.flespi.io:1883` and connects using MQTT 3.1.1.
5. Under **3. Direct BLE GATT (`0xFF00`)**:
   - Tap **`Scan BLE`** and tap **`Connect`** next to `smartbin_s3_<mac6>`.
6. Under **4. Provision ESP32-S3 NVS over BLE**:
   - Enter your **2.4 GHz Wi-Fi SSID** and **Password**.
   - Tap **`Write to ESP32-S3 NVS & Connect Wi-Fi`** — this writes your Wi-Fi credentials (`0xFF01`/`0xFF02`) and the full Flespi token URI (`0xFF03`) into the ESP32-S3's NVS flash and triggers immediate connection (`0xFF04`).

#### Option B: Compile Default into Firmware (`idf.py menuconfig`)
If building locally, you can also set the default broker URI in **`Kconfig.projbuild`**:
```text
idf.py menuconfig
  -> W.A.S.T.E. Smart Trash Bin Configuration (ESP32-S3 N16R8)
  -> Default MQTT Broker URI: mqtt://<YOUR_FLESPI_TOKEN>@mqtt.flespi.io:1883
```

### Step 4 — Verify Live Telemetry in Flespi's Web Dashboard
1. In your browser, open **[MQTT Board (flespi.io)](https://flespi.io/mqtt-board)** (or click **MQTT → MQTT Board** inside the Flespi panel).
2. Add a **Subscriber** with topic filter:
   ```text
   smartbin/#
   ```
3. You will immediately see:
   - `smartbin/smartbin_s3_xxxxxx/status` $\rightarrow$ `"online"` (retained)
   - `smartbin/smartbin_s3_xxxxxx/telemetry` $\rightarrow$ Live JSON after every lid closure or 15-minute periodic ultrasonic ping.
4. To test remote commands directly from Flespi's **Publisher** tab, publish to `smartbin/smartbin_s3_xxxxxx/cmd`:
   - Open lid for 5 seconds: `{"cmd":"open_lid","hold_s":5}`
   - Trigger ultrasonic measurement: `{"cmd":"measure_now"}`


---

## 6. Tri-Mode Connectivity Architecture (`LAN + MQTT + BLE`) — Implemented in `v2.0.0`

In **W.A.S.T.E. v2.0.0**, the communication layer operates as a **Tri-Mode Automatic Transport Architecture**, providing high-bandwidth local transfers, reliable cloud telemetry, and routerless offline resilience:

```mermaid
flowchart TD
    APP["W.A.S.T.E. Flutter Companion App"]

    subgraph Transports["Tri-Mode Automatic Transport Router"]
        LAN["Priority 1: Local LAN (esp_http_server + mDNS _waste._tcp) - Sub-10ms REST & Fast .wbin Upload"]
        MQTT["Priority 2: Cloud MQTT (esp-mqtt / Flespi) - WAN Telemetry & Remote Commands Anywhere"]
        BLE["Priority 3: Direct BLE GATT (NimBLE Service 0xFF00) - Offline Telemetry & 0xFF07 Streaming"]
    end

    MCU["ESP32-S3 N16R8 (W.A.S.T.E. Firmware)"]

    APP <-->|"Priority 1 (Same Wi-Fi Subnet)"| LAN
    APP <-->|"Priority 2 (Remote WAN / Cellular)"| MQTT
    APP <-->|"Priority 3 (Direct / No Wi-Fi)"| BLE

    LAN <--> MCU
    MQTT <--> MCU
    BLE <--> MCU
```

### Transport Role Comparison

| Transport | Bandwidth / Latency | Primary Use Cases |
| :--- | :--- | :--- |
| **LAN (`esp_http_server` + `mDNS`)** | $\sim 500\text{ KB/s}$ (`< 10 ms` latency) | Instant `85 KB` custom `.wbin` uploads (`POST /api/oled/upload` in `< 0.3s`), zero-latency local REST control, telemetry without internet |
| **MQTT (`esp-mqtt` / Flespi)** | $\sim 10\text{ KB/s}$ (`50–150 ms` latency) | Remote monitoring over cellular (`4G/5G`), retained full-bin alerts, cloud history, remote actuation, background URL animation download (`fetch_anim`) |
| **BLE GATT (`NimBLE` `0xFF00`–`0xFF07`)** | $\sim 15\text{–}25\text{ KB/s}$ (`244B` MTU) | Initial Wi-Fi/MQTT NVS provisioning, offline failover telemetry, and routerless chunked `.wbin` animation upload (`~4.5s`) |

---

### 6.1 mDNS Service Discovery (`_waste._tcp`)

When connected to Wi-Fi STA, the firmware initializes mDNS responder services via `mdns_init()`:
- **Service Name**: `_waste`
- **Protocol**: `_tcp`
- **Port**: `80`
- **Hostname**: `smartbin_s3_<mac6>` (e.g. `smartbin_s3_a1b2c3.local`)
- **TXT Records**:
  - `version=2.0.0`
  - `proto=v2`
  - `device_id=smartbin_s3_<mac6>`
  - `type=receptacle`

The Flutter Companion App uses mDNS network service discovery to automatically locate W.A.S.T.E. receptacles on the local subnet without requiring users to find or configure IP addresses manually.

---

### 6.2 Local LAN HTTP REST Server (`esp_http_server`) Endpoints

The embedded HTTP server operates on `lan_port` (default `80`, configurable to `80` or `1024–65535`, toggleable via `lan_enabled`) and is launched automatically upon `IP_EVENT_STA_GOT_IP`. When `softap_enabled` is `true`, the node also brings up a fallback `WIFI_MODE_APSTA` access point (`WASTE-<MAC>`).

| Method | URI Path | Request Payload | Response Schema | Description |
| :--- | :--- | :--- | :--- | :--- |
| **`GET`** | `/api/status` | None | JSON object | Returns live telemetry, node health, animation state, and all 32 NVS config fields (`app_config_append_to_json`) |
| **`POST`** | `/api/oled/upload` | Raw binary `.wbin` stream | `{"status":"ok","frames":N,"target_fps":F,"crc32":"0x..."}` | Streams `.wbin` into PSRAM, verifies CRC32, and writes to `anim_data` partition |
| **`POST`** | `/api/oled/reset` | Optional JSON / empty | `{"status":"ok","animation":"default"}` | Erases custom animation from flash; restores compiled mascot |
| **`POST`** | `/api/lid` | `{"action":"open","hold_s":5}` or `{"action":"close"}` | `{"status":"ok","lid_state":"opening"}` / `{"status":"ok","lid_state":"closing"}` | Triggers FSM remote lid open (with clamped `1..60` s hold) or remote close |
| **`POST`** | `/api/measure` | Optional JSON / empty | `{"status":"ok","message":"measurement_triggered"}` | Triggers immediate median ultrasonic distance measurement (`ultra_samples` pings) |
| **`POST`** | `/api/config` | Partial JSON config object | `{"status":"ok","reboot_required":false}` | Validates, persists to NVS, and hot-applies any subset of the 32 config fields (`app_config_apply_json`) |
| **`POST`** | `/api/action` | `{"action":"servo_test","angle":120}` or `reset_cycles`, `reset_battery_full`, `reboot`, `factory_reset` | `{"status":"ok","action":"..."}` | Executes hardware/maintenance actions (live servo angle preview, counter/SoC resets, deferred reboot, NVS factory reset) |

#### Detailed JSON Schemas

1. **`GET /api/status` Response**:
   ```json
   {
     "status": "ok",
     "device_id": "smartbin_s3_a1b2c3",
     "ip": "192.168.1.42",
     "trigger": "lid_close",
     "fill_percent": 75,
     "distance_cm": 15.0,
     "full_alert": false,
     "lid_state": "closed",
     "wifi_rssi": -58,
     "uptime_s": 3600,
     "open_cycles": 42,
     "anim_custom": true,
     "anim_source": "custom",
     "anim_frames": 85,
     "periodic_interval_s": 900,
     "oled_sleep_timeout_s": 60,
     "oled_ui_mode": "hud_mascot",
     "battery_present": true,
     "battery_pct": 84,
     "battery_v": 3.92,
     "battery_ma": 142.5,
     "battery_charging": false,
     "battery_low": false,
     "batt_capacity_mah": 2400,
     "batt_low_pct": 15
   }
   ```

2. **`POST /api/oled/upload`**:
   - Content-Type: `application/octet-stream`
   - Body: Raw `.wbin` (`WGF1`) binary container.
   - Response (`200 OK`):
     ```json
     {
       "status": "ok",
       "frames": 85,
       "target_fps": 15,
       "crc32": "0xcbf43926"
     }
     ```
   - Errors: `400 Bad Request` if magic header is not `"WGF1"`, if frame count exceeds 512, or if CRC32 check fails; `413 Payload Too Large` if size exceeds `524,304` bytes.

3. **`POST /api/config` Request & Response**:
   Accepts any partial subset of the 32 fields listed in § 3.3 and returns:
   ```json
   {
     "status": "ok",
     "reboot_required": false
   }
   ```
   When `reboot_required` is `true` (e.g., `device_name`, `lan_enabled`, `lan_port`, `softap_enabled`, or `ina219_shunt_mohm` changed), the Companion App prompts the user to trigger `POST /api/action` with `{"action":"reboot"}`.

---

### 6.3 BLE GATT Characteristic `0xFF07` Streaming Specification

Characteristic `0xFF07` enables routerless custom animation uploads directly over Bluetooth Low Energy:
- **Service UUID**: `0000ff00-0000-1000-8000-00805f9b34fb`
- **Characteristic UUID**: `0000ff07-0000-1000-8000-00805f9b34fb`
- **GATT Properties**: `WRITE`, `WRITE_NO_RSP`
- **Negotiated MTU**: Up to 247 bytes (chunk payload up to 244 bytes).

#### Upload Session Protocol:
1. **Header Chunk**: The first chunk starts with the 16-byte `wbin_header_t` (`magic = "WGF1"`, `num_frames`, `target_fps`, `flags`, `payload_bytes`, and expected `crc32`).
2. **Streaming Transfer**: Subsequent chunks deliver the raw SSD1306 vertical page bytes. Staging buffer tracks received bytes:
   $$\text{Progress \%} = \frac{\text{bytes\_received} \times 100}{16 + \text{payload\_bytes}}$$
3. **Live Visual HUD Feedback**: On every chunk received, the firmware invokes:
   ```c
   oled_hud_set_upload_progress(true, percent, "BLE");
   ```
   Rendering a live progress bar overlay (`"UPLOADING GIF: XX%"`) on Core 1 without stalling BLE throughput.
4. **Final Verification & Flash Commit**: Once all expected bytes are received, IEEE 802.3 CRC32 is computed over the payload. If verified, the payload is committed to `anim_data` flash via `anim_storage_save_from_buffer` and dynamically swapped into the PSRAM frame cache.

---

### 6.4 MQTT Animation Extension Commands

To allow remote animation provisioning over cloud infrastructure, `smartbin/<device_id>/cmd` supports two animation commands:

1. **`fetch_anim` (Background HTTP URL Download)**:
   ```json
   {
     "cmd": "fetch_anim",
     "url": "http://192.168.1.50:8000/holiday_theme.wbin"
   }
   ```
   - Core 0 spawns a background `esp_http_client` task.
   - Streams the `.wbin` file from the specified URL into PSRAM staging buffer.
   - Updates OLED progress overlay (`"UPLOADING GIF: XX%"` with `"MQTT"` badge).
   - Validates `WGF1` header and IEEE 802.3 CRC32, erases flash sector, and commits the animation.

2. **`reset_anim` (Restore Default Mascot)**:
   ```json
   {
     "cmd": "reset_anim"
   }
   ```
   - Invokes `oled_anim_reset_to_default()`, which erases `anim_data` via `anim_storage_erase()` and immediately restores the compiled 85-frame Hololive Risu / Dancing Cat mascot (`dancing_cat_frames.h`).
