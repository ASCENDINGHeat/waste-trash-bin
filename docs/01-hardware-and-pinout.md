# 01 — W.A.S.T.E. Hardware & Pinout Reference (`YD-ESP32-23` / `ESP32-S3 N16R8`)

> [!NOTE]
> Hardware architecture and pin assignment reference for **W.A.S.T.E.** (**Waste Automation and Sensing Technology Engine**).

## 1. MCU & Development Board Overview
- **Board Model / Silkscreen**: `YD-ESP32-23` (VCC-GND Studio `YD-ESP32-S3` clone, 44-pin `ESP32-S3-DevKitC-1` form factor)
- **Reference Repositories**:
  - [`rtek1000/YD-ESP32-23`](https://github.com/rtek1000/YD-ESP32-23) — Pinout diagrams, `YD-ESP32-S3-SCH-V1.4.pdf` schematic, solder jumper notes, and hardware errata.
  - [`vcc-gnd/YD-ESP32-S3`](https://github.com/vcc-gnd/YD-ESP32-S3) — Manufacturer documentation and hardware specifications.
- **SoC & Module**: `ESP32-S3-WROOM-1-N16R8`
  - **CPU**: Dual-core 32-bit Xtensa LX7 @ up to 240 MHz + ULP Coprocessor (RISC-V / FSM)
  - **Internal Memory**: 384 KB ROM, 512 KB SRAM, 16 KB RTC SRAM
  - **External Flash (`N16`)**: **16 MB Quad SPI Flash** (3.3 V, 80 MHz QIO)
  - **External PSRAM (`R8`)**: **8 MB Octal SPI PSRAM** (3.3 V `AP_3v3`, 80 MHz DDR)
  - **Radio**: 2.4 GHz Wi-Fi (802.11b/g/n) + Bluetooth 5 (LE / NimBLE)

---

## 2. Board Connectors, Buttons & Solder Jumpers

### 2.1 Dual USB Type-C Ports
1. **`COM` / `UART` Port**: Connected to onboard **WCH CH343P** USB-to-UART bridge (`U0TXD = GPIO 43`, `U0RXD = GPIO 44`) with auto-download (`DTR`/`RTS`) circuitry.
2. **`USB` Port**: Connected directly to ESP32-S3 native USB Serial/JTAG & USB-OTG PHY (`D- = GPIO 19`, `D+ = GPIO 20`).

### 2.2 Onboard Solder Jumpers (Open by Default on Most Boards)
- **`RGB` Jumper**: Connects `GPIO 48` to the onboard **WS2812B Addressable RGB LED**. Must be bridged with a solder blob if the onboard RGB LED does not light up out of the box.
- **`IN-OUT` Jumper**: Bypasses the blocking diode between USB `VBUS` (5V) and the `5V` (`5VIN`) header pin.
  - When open, USB 5V does not feed the `5V` header pin (or may read low/3.3V on some clone revisions). Bridge `IN-OUT` to power 5V sensors from USB, or use a dedicated 5V rail with common `GND`.
- **`USB-OTG` Jumper**: Connects the 5V `VBUS` rails of both Type-C ports together when using the native `USB` port in OTG Host mode.

### 2.3 Reserved & Restricted Pins on `ESP32-S3 N16R8`
| GPIO Range | Status | Function / Restriction |
| :--- | :--- | :--- |
| `GPIO 26 – 32` | **DO NOT USE** | Internal SPI Flash & PSRAM signals (not broken out) |
| `GPIO 33 – 37` | **DO NOT USE** | **Reserved for 8 MB Octal SPI PSRAM (`R8`)**. Even though `GPIO 35`, `36`, and `37` are exposed on the pin headers, touching them will crash Octal PSRAM! |
| `GPIO 19, 20` | **Reserved** | Native USB `D-` (`19`) and `D+` (`20`) |
| `GPIO 43, 44` | **Reserved** | UART0 Console / CH343P (`TX = 43`, `RX = 44`) |
| `GPIO 0, 3, 45, 46` | **Strapping** | `GPIO 0` (BOOT button), `GPIO 3` (JTAG), `GPIO 45` (`VDD_SPI` voltage—must stay LOW at boot for 3.3V Octal PSRAM), `GPIO 46` (ROM log/boot) |
| `GPIO 48` | **Onboard RGB** | WS2812B NeoPixel RGB LED (via `RGB` solder jumper) |

---

## 3. Peripheral Pinout Assignment

> [!IMPORTANT]
> **Sensor Part Name Clarification (`HC-SR501` vs `HC-SR04`)**:
> In the initial prompt, the part numbers were written as `HC-SR04(out -> gpio 2), HC-SR501(trig -> gpio 5, echo -> gpio 18)`.
> Physically:
> - **`HC-SR501`** is the 3-pin **PIR Motion Sensor** (`VCC`, `OUT`, `GND` $\rightarrow$ `OUT` on **`GPIO 2`**).
> - **`HC-SR04`** is the 4-pin **Ultrasonic Distance Sensor** (`VCC`, `TRIG`, `ECHO`, `GND` $\rightarrow$ `TRIG` on **`GPIO 5`**, `ECHO` on **`GPIO 18`**).

| Peripheral | Role | Pin Label | ESP32-S3 Pin | Signal Type | ESP-IDF `^6.1` Driver Component |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **PIR Sensor (`HC-SR501`)** | Motion Trigger | `OUT` | **`GPIO 2`** (`RTC_GPIO2`) | Digital Input (3.3V HIGH on motion) | `esp_driver_gpio` (+ `esp_sleep` `ext0`) |
| **Ultrasonic (`HC-SR04`)** | Trash Level Trigger | `TRIG` | **`GPIO 5`** | Digital Output ($10\text{ }\mu\text{s}$ pulse) | `esp_driver_gpio` / `esp_driver_rmt` |
| **Ultrasonic (`HC-SR04`)** | Trash Level Echo | `ECHO` | **`GPIO 18`** | Digital Input (Pulse width) | `esp_driver_gpio` + `esp_timer` / `esp_driver_rmt` |
| **Micro Servo (`SG90`)** | Lid Actuator | `PWM` | **`GPIO 21`** | 50 Hz PWM Output ($600\text{–}2400\text{ }\mu\text{s}$, `XTAL` clock) | `esp_driver_ledc` |
| **I2C OLED (`SSD1306`)** | Dancing Cat GIF | `SCL` | **`GPIO 6`** | Shared `I2C_NUM_0` Clock (`200 kHz` default, `50–400 kHz` Kconfig, `0x3C`/`0x3D`) | `esp_driver_i2c` (`i2c_bus.c`) |
| **I2C OLED (`SSD1306`)** | Dancing Cat GIF | `SDA` | **`GPIO 7`** | Shared `I2C_NUM_0` Data (`200 kHz` default, `50–400 kHz` Kconfig, `0x3C`/`0x3D`) | `esp_driver_i2c` (`i2c_bus.c`) |
| **Battery Monitor (`INA219`)** | 1S SoC & Current | `SCL`/`SDA` | **`GPIO 6`/`7`** | Shared `I2C_NUM_0` (`0x40`..`0x4F` auto-detect, `100 kHz` / `50 kHz` fallback, `R100`) | `esp_driver_i2c` (`battery_ina219.c`) |
| **Onboard RGB (`WS2812B`)** | Bin & BLE Status | `DIN` | **`GPIO 48`** | RMT Addressable LED | `esp_driver_rmt` + `espressif/led_strip` |
| **5V Rail Gate (Optional)** | Battery Saver | `EN` | **`GPIO 4`** *(optional)* | Digital Output (HIGH = 5V ON) | `esp_driver_gpio` |

---

## 4. Electrical & Wiring Best Practices
1. **`HC-SR04` `ECHO` (`GPIO 18`) 5V Level Shifting**:
   - Standard 5V `HC-SR04` modules output $5\text{ V}$ on `ECHO`. Because ESP32-S3 GPIOs are $3.3\text{ V}$ only, place a simple resistor voltage divider ($1\text{ k}\Omega$ series from `ECHO` to `GPIO 18`, and $2\text{ k}\Omega$ from `GPIO 18` to `GND`) or use a $3.3\text{ V}$-compatible `HC-SR04P` / `RCWL-1601`.
2. **Servo 5V Decoupling (`SG90` on `GPIO 21`)**:
   - Place a **$470\text{ }\mu\text{F}\text{–}1000\text{ }\mu\text{F}$ electrolytic capacitor** across `5V` and `GND` near the `SG90` connector to prevent servo startup current spikes ($400\text{–}650\text{ mA}$) from dipping the 5V rail and false-triggering the `HC-SR501` PIR sensor or resetting the MCU.
3. **I2C Pull-Ups & Shared Bus Coordination (`GPIO 6` & `GPIO 7`)**:
   - `i2c_bus.c` enables internal pull-ups (`flags.enable_internal_pullup = true`), waits `100 ms` at boot for slave rails to settle, coordinates Core 0 (`INA219`) and Core 1 (`OLED`) via a recursive bus mutex, and runs `i2c_master_bus_reset()` on NACK/recovery.
   - OLED defaults to `200 kHz` (`CONFIG_SMARTBIN_OLED_I2C_FREQ_HZ`) for breadboard/shared-bus margin; lower to `100 kHz` on long/noisy jumper wires, or add external $4.7\text{ k}\Omega$ pull-ups to `3V3` if running at `400 kHz`.
4. **INA219 High-Side 1S Battery Wiring (`0x40`, `R100` Shunt)**:
   - Place the INA219 **between the 1S cell (or BMS `OUT+`) and the 5V boost converter input** so it measures the true `3.0V–4.2V` battery voltage and real battery-side current (including boost losses): `1S Battery (+) -> VIN+`, `VIN- -> Boost IN+`.
   - Power `INA219 VCC` from ESP32-S3 **`3V3`** (never `5V`, since ESP32-S3 I2C pins are 3.3V only) and tie `INA219 GND` to the common ground shared by the 1S battery `(-)` (BMS `OUT-`), boost `IN-`/`OUT-`, and MCU `GND`.
   - If the INA219 is not connected (e.g., USB-only bench testing), firmware gracefully disables battery telemetry (`battery_present: false`) and periodically re-probes every `15 s` for hot-plug/late-wake recovery.
