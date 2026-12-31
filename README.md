# ESP32-C3 Smart Wi-Fi Heating Thermostat

[![MCU: ESP32-C3 Super Mini](https://img.shields.io/badge/MCU-ESP32--C3%20Super%20Mini-E7352C.svg?logo=espressif&logoColor=white)](https://www.espressif.com/en/products/socs/esp32-c3)
[![Framework: Arduino](https://img.shields.io/badge/Framework-Arduino%20ESP32%20Core-00979D.svg?logo=arduino&logoColor=white)](https://github.com/espressif/arduino-esp32)
[![Cloud: Blynk IoT](https://img.shields.io/badge/Cloud-Blynk%20IoT-23C48E.svg)](https://blynk.io/)
[![Display: SSD1306 OLED](https://img.shields.io/badge/Display-SSD1306%20128x64%20I2C-blue.svg)](#oled-user-interface--local-controls)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)

A production-oriented, **offline-first smart digital heating thermostat** built around the **ESP32-C3 Super Mini** microcontroller, a **2-wire 10K NTC thermistor**, a **0.96-inch SSD1306 I2C OLED display**, **three independent tactile push buttons**, an **isolated 12V / 16A AC250V relay stage**, and **Blynk IoT** cloud telemetry & remote control.

Designed & Implemented by **Laith Qawasmeh**  
*M.Sc. Electrical Engineering | Embedded Systems & Power Electronics*

---

## Hardware Prototype & Live Interfaces

<p align="center">
  <img src="docs/images/hardware-implementation.jpg" alt="ESP32-C3 Smart Heating Thermostat Hardware Prototype" width="680">
  <br>
  <em>Figure 1: Assembled ESP32-C3 Super Mini Smart Heating Thermostat on a 70×90 mm prototype board showing the dual-color SSD1306 OLED, 12V/16A power relay, BC337 driver + 1N4007 flyback diode, 5V regulator, 10K NTC probe, and three independent push buttons (PLUS, MENU, MINUS).</em>
</p>

<table>
  <tr>
    <td align="center" width="52%">
      <img src="docs/images/oled-display.jpg" alt="SSD1306 OLED Thermostat Interface" height="360">
      <br>
      <em>Figure 2: Local 0.96&quot; SSD1306 OLED displaying live temperature, hysteresis thresholds (<code>H:22 / L:16</code>), setpoint, heating/relay status, and offline mode indicator.</em>
    </td>
    <td align="center" width="48%">
      <img src="docs/images/blynk-dashboard.jpg" alt="Blynk IoT Mobile Dashboard" height="360">
      <br>
      <em>Figure 3: Blynk IoT mobile app dashboard featuring live gauge, setpoint slider, remote heating system switch, relay state LED, sensor diagnostics, and temperature history chart.</em>
    </td>
  </tr>
</table>

---

## Key Engineering Features

- **Offline-First Local Regulation:** All temperature measurement, filtering, fault detection, OLED rendering, button handling, and relay control execute locally on the ESP32-C3. Wi-Fi or Blynk Cloud outages never interrupt heating control.
- **State-Based Asymmetric Hysteresis Controller:** Prevents relay chatter and thermal short-cycling using an exact **6.0 °C** asymmetric band ($T_{\text{LOW}} = T_{\text{SET}} - 4.0^\circ\text{C}$, $T_{\text{HIGH}} = T_{\text{SET}} + 2.0^\circ\text{C}$).
- **Noise-Immune 10K NTC Sensing:** 3.3V ratiometric divider on `ADC1_CH1` (Wi-Fi-safe), 100 nF hardware RC filter, 15-sample median impulse rejection, factory eFuse millivolt calibration (`analogReadMilliVolts`), and Exponential Moving Average (EMA) smoothing.
- **5-Mode Sensor Fault Protection:** Detects open-circuit (disconnected probe), short-circuit, impossible resistance, out-of-range temperature, and sudden step jumps (`>15 °C / 500 ms`). Immediately de-energizes the heating relay, displays the fault locally, reports it to Blynk, and recovers only after 5 consecutive valid readings.
- **Bidirectional Cloud & NVS Synchronization:** Persistent settings stored in ESP32 NVS (`Preferences`) with deferred flash writes to minimize wear. Tracks local offline adjustments so reconnecting to Blynk never overwrites newer physical button changes with stale cloud values.
- **Hardware & Firmware Fail-Safes:** Deterministic relay OFF on boot/reset via a 10 kΩ pull-down on the `BC337` base, ESP32-C3 hardware Task Watchdog Timer (10 s), primary 20 A mains fuse, and series thermal cutoff.

---

## System Architecture

```mermaid
flowchart TD
    subgraph Power["Power Supply Stage"]
        IN12["+12V DC Rail"] --> RELAY_COIL["12V 16A Relay Coil (C2=100uF, D1=1N4007)"]
        IN12 --> REG5["5V Regulator"] --> V5["ESP32-C3 5V Pin"]
        V5 --> LDO33["Onboard 3.3V LDO"] --> V33["3.3V Logic, OLED & NTC Divider"]
    end

    subgraph Sensing["3.3V Local Inputs"]
        NTC["10K NTC + 10K 1% Divider + 100nF"] -->|ADC1_CH1| GPIO1["GPIO1"]
        SW1["PLUS Button"] -->|INPUT_PULLUP| GPIO0["GPIO0"]
        SW2["MINUS Button"] -->|INPUT_PULLUP| GPIO3["GPIO3"]
        SW3["MENU Button"] -->|INPUT_PULLUP| GPIO4["GPIO4"]
    end

    subgraph Controller["ESP32-C3 Super Mini Firmware"]
        GPIO1 --> CORE["Asymmetric Hysteresis Controller\nFault Monitor + NVS Storage + Watchdog"]
        GPIO0 --> CORE
        GPIO3 --> CORE
        GPIO4 --> CORE
    end

    subgraph Outputs["Display & Isolated 220V AC Stage"]
        CORE -->|I2C 400 kHz| OLED["0.96-inch SSD1306 OLED"]
        CORE -->|GPIO10 Active-HIGH| Q1["BC337 NPN Driver (R2=1k, R3=10k)"]
        Q1 --> RELAY_COIL
        RELAY_COIL -.->|Galvanic Isolation| CONTACTS["Relay NO Contact + 20A Fuse + Thermal Cutoff"]
        CONTACTS --> HEATER["220V AC Heating Load"]
    end

    subgraph Cloud["2.4 GHz Wi-Fi & Blynk IoT"]
        CORE <-->|Non-Blocking Sync V0-V7| BLYNK["Blynk Cloud"]
        BLYNK <-->|iOS / Android| APP["Blynk Mobile Dashboard"]
    end
```

---

## Circuit Schematic & GPIO Allocation

<p align="center">
  <img src="docs/images/schematic.png" alt="ESP32-C3 Smart Heating Thermostat Circuit Schematic" width="850">
  <br>
  <em>Figure 4: Complete hardware schematic showing the 0.96&quot; SSD1306 OLED, 12V/16A AC250V relay driver with BC337 transistor and thermal cutoff, ESP32-C3 Super Mini with 3 independent push buttons, and 3.3V 10K NTC voltage divider.</em>
</p>

### ESP32-C3 Super Mini Pin Assignment

All 7 peripheral signals avoid ESP32-C3 boot strapping pins (`GPIO2`, `GPIO8`, `GPIO9`), internal SPI flash (`GPIO12–17`), native USB Serial/JTAG (`GPIO18–19`), UART0 bootloader TX/RX (`GPIO20–21`), and `ADC2` (`GPIO5`, which conflicts with Wi-Fi).

| GPIO | Board Label | Connected Peripheral | Mode | Electrical Notes |
|---|---|---|---|---|
| **GPIO1** | `1` | 10K NTC Voltage Divider (`Sensor`) | `INPUT` (`ADC1_CH1`, 11 dB) | Strictly **3.3V** supply (`1.65 V` @ 25 °C) + `100 nF` ceramic filter cap to GND |
| **GPIO10** | `10` | `BC337` Relay Driver (`Relay`) | `OUTPUT` (Active-HIGH) | `1 kΩ` base resistor + `10 kΩ` pull-down to GND guarantees relay OFF at boot/reset |
| **GPIO7** | `7` | SSD1306 OLED `SDA`\* | `I2C SDA` (400 kHz) | 3.3V logic; configurable via `OLED_SDA_PIN` in `config.h` |
| **GPIO6** | `6` | SSD1306 OLED `SCL`\* | `I2C SCL` (400 kHz) | 3.3V logic; configurable via `OLED_SCL_PIN` in `config.h` |
| **GPIO0** | `0` | `SW1` — **PLUS** (`+0.5 °C`) | `INPUT_PULLUP` | Independent momentary button to GND (Pressed = `LOW`, Released = `HIGH`) |
| **GPIO3** | `3` | `SW2` — **MINUS** (`-0.5 °C`) | `INPUT_PULLUP` | Independent momentary button to GND (Pressed = `LOW`, Released = `HIGH`) |
| **GPIO4** | `4` | `SW3` — **MENU** (Edit / Hold: ON-OFF) | `INPUT_PULLUP` | Independent momentary button to GND (Pressed = `LOW`, Released = `HIGH`) |

> **\*I2C Pin Note:** On the assembled prototype board (`config.h`), `OLED_SDA_PIN` is mapped to `GPIO7` and `OLED_SCL_PIN` to `GPIO6` to match the physical `GND-VCC-SCL-SDA` header orientation on the OLED module. If wiring strictly according to `docs/images/schematic.png` (`GPIO6 = SDA`, `GPIO7 = SCL`), simply swap `OLED_SDA_PIN` and `OLED_SCL_PIN` in `config.h`.

---

## Mandatory Asymmetric Hysteresis Control

For any configured setpoint $T_{\text{SET}}$ (`10.0 °C – 40.0 °C`, step `0.5 °C`):

$$T_{\text{LOW}} = T_{\text{SET}} - 4.0^\circ\text{C} \qquad\text{and}\qquad T_{\text{HIGH}} = T_{\text{SET}} + 2.0^\circ\text{C}$$

```cpp
if (currentTemperatureC <= thresholdLowC) {
    heaterRelayState = true;   // Turn heater ON
} else if (currentTemperatureC >= thresholdHighC) {
    heaterRelayState = false;  // Turn heater OFF
} else {
    // Retain previous relay state across the 6.0 °C hysteresis band
}
```

### Example Operating Table ($T_{\text{SET}} = 25.0^\circ\text{C} \implies T_{\text{LOW}} = 21.0^\circ\text{C},\ T_{\text{HIGH}} = 27.0^\circ\text{C}$)

| Measured Temperature | Heating Cycle ($19^\circ\text{C} \uparrow 29^\circ\text{C}$) | Cooling Cycle ($29^\circ\text{C} \downarrow 19^\circ\text{C}$) | Controller Action |
|---|---|---|---|
| $\le 21.0^\circ\text{C}$ ($T_{\text{LOW}}$) | **ON** | **Turns ON** | Energize relay |
| $21.1^\circ\text{C} \text{ – } 26.9^\circ\text{C}$ | **ON** *(Retained)* | **OFF** *(Retained)* | Hold previous state |
| $\ge 27.0^\circ\text{C}$ ($T_{\text{HIGH}}$) | **Turns OFF** | **OFF** | De-energize relay |

---

## OLED User Interface & Local Controls

- **`MENU` Short Press:** Enters or confirms `>> EDIT SETPOINT <<` mode (auto-saves after 8 s of inactivity).
- **`MENU` Long Press ($\ge 0.8\,\text{s}$):** Toggles local Heating System Enable/Disable with an OLED confirmation banner and immediate Blynk `V2`/`V3` update.
- **`PLUS` / `MINUS` Short Press:** Adjusts setpoint by `±0.5 °C` (hold for accelerated `200 ms` repeat).
- **Flicker-Free Updates:** A cached display shadow state ensures I2C redraws occur only when displayed values or banners change.

---

## Blynk IoT Virtual Pin Mapping

| Virtual Pin | Name | Type | Direction | Purpose |
|---|---|---|---|---|
| `V0` | Current Temperature | `Double` | ESP32 $\to$ Blynk | Live filtered NTC temperature (°C) |
| `V1` | Temperature Setpoint | `Double` | Bidirectional | Setpoint slider (`10.0 – 40.0 °C`, step `0.5`) |
| `V2` | Heating System Enable | `Integer (0/1)` | Bidirectional | Remote automatic heating enable/disable |
| `V3` | Actual Relay State | `Integer (0/1)` | ESP32 $\to$ Blynk | Real physical relay state telemetry (`0` = OFF, `1` = ON) |
| `V4` | Sensor Status | `String` | ESP32 $\to$ Blynk | `NORMAL` or active NTC fault diagnostic string |
| `V5` | Wi-Fi / Blynk Status | `String` | ESP32 $\to$ Blynk | Connectivity status (`ONLINE (WIFI+BLYNK)`) |
| `V6` | Lower Threshold | `Double` | ESP32 $\to$ Blynk | Calculated $T_{\text{LOW}} = T_{\text{SET}} - 4.0^\circ\text{C}$ |
| `V7` | Upper Threshold | `Double` | ESP32 $\to$ Blynk | Calculated $T_{\text{HIGH}} = T_{\text{SET}} + 2.0^\circ\text{C}$ |

See **[`docs/BLYNK_SETUP.md`](docs/BLYNK_SETUP.md)** for the complete step-by-step Blynk Console template, datastream, and mobile dashboard configuration guide.

---

## Bill of Materials (BOM)

| Ref | Component | Specification | Qty |
|---|---|---|---|
| `U1` | ESP32-C3 Super Mini | 32-bit RISC-V Wi-Fi MCU, 4 MB Flash, USB-C, 3.3V Logic | 1 |
| `RT` | 10K NTC Thermistor | 2-wire $10\,\text{k}\Omega$ @ 25 °C waterproof probe ($B \approx 3950\,\text{K}$) | 1 |
| `R1` | Precision Pull-Up Resistor | $10.0\,\text{k}\Omega$, 1% tolerance, 0.25 W Metal Film | 1 |
| `C1, C3` | Decoupling & ADC Filter Caps | $100\,\text{nF}$ X7R Ceramic (50 V) | 2 |
| `Display` | 0.96" OLED Module | SSD1306 128×64, I2C (`0x3C`), 3.3V | 1 |
| `SW1–SW3` | Tactile Push Buttons | Independent SPST-NO momentary switches (`PLUS`, `MINUS`, `MENU`) | 3 |
| `Q1` | Relay Driver Transistor | `BC337` NPN (45 V, 800 mA, TO-92) | 1 |
| `R2, R3` | Base Drive & Pull-Down Resistors | `1 kΩ` (base drive), `10 kΩ` (boot-safe pull-down), 0.25 W | 2 |
| `D1` | Flyback Clamp Diode | `1N4007` (1000 V, 1 A) | 1 |
| `Relay16A` | Power Relay | 12V DC coil, 16 A / 250V AC contact rating | 1 |
| `C2` | Relay Rail Reservoir Cap | $100\,\mu\text{F}$ (16 V+ Electrolytic) | 1 |
| `F1, F2` | Mains Safety Protection | 20 A Mains Fuse (`F1`) + Series Thermal Cutoff (`F2`) | 2 |
| `REG` | 5V Step-Down Regulator | 7805 (or isolated buck module) stepping 12V DC to 5V for ESP32-C3 | 1 |

---

## Repository Structure

```text
esp32-c3-smart-wifi-thermostat/
├── Digital_Heating_Thermostat.ino   # Complete modular non-blocking ESP32-C3 firmware
├── config.h                         # GPIO pinout, NTC constants, hysteresis & safety limits
├── secrets.example.h                # Safe template for Wi-Fi & Blynk credentials
├── README.md                        # Project overview, hardware design & quick start
├── LICENSE                          # MIT License
├── .gitignore                       # Excludes secrets.h and build artifacts
└── docs/
    ├── BLYNK_SETUP.md               # Blynk Console template, V0–V7 datastreams & dashboard guide
    ├── CALIBRATION_AND_TESTING.md   # NTC Beta calibration, hysteresis test plan & safety checklist
    └── images/
        ├── schematic.png            # Complete circuit schematic
        ├── hardware-implementation.jpg
        ├── oled-display.jpg
        └── blynk-dashboard.jpg
```

---

## Getting Started & Flashing

### 1. Prerequisites (Arduino IDE 2.x)
- **Board Package:** `esp32` by Espressif Systems (tested with **v3.3.12**)
- **Libraries (via Arduino Library Manager):**
  - `Blynk` (tested with **v1.4.0**)
  - `Adafruit SSD1306` (tested with **v2.5.17**)
  - `Adafruit GFX Library` (tested with **v1.13.0**)

### 2. Configure Private Credentials
Copy [`secrets.example.h`](secrets.example.h) to `secrets.h` in the same folder (automatically ignored by `.gitignore`) and fill in your credentials:

```cpp
#define BLYNK_TEMPLATE_ID   "YOUR_TEMPLATE_ID"
#define BLYNK_TEMPLATE_NAME "ESP32-C3 Smart Thermostat"
#define BLYNK_AUTH_TOKEN    "YOUR_DEVICE_AUTH_TOKEN"

#define WIFI_SSID           "YOUR_2_4GHZ_WIFI_SSID"
#define WIFI_PASSWORD       "YOUR_WIFI_PASSWORD"
```

> **Standalone Mode:** If placeholder credentials are left unchanged, the firmware automatically operates cleanly in offline standalone thermostat mode without blocking boot or control loops.

### 3. Board Settings & Upload
1. Open [`Digital_Heating_Thermostat.ino`](Digital_Heating_Thermostat.ino) in Arduino IDE.
2. Select **Tools → Board → esp32 → `ESP32C3 Dev Module`**.
3. Set **Tools → USB CDC On Boot → `Enabled`** *(required for USB-C Serial Monitor output on ESP32-C3 Super Mini)*.
4. Set **Flash Size → `4MB (32Mb)`**, **CPU Frequency → `160MHz (WiFi)`**, and click **Upload**.

For NTC Beta calibration and full bench validation procedures, see **[`docs/CALIBRATION_AND_TESTING.md`](docs/CALIBRATION_AND_TESTING.md)**.

---

## Electrical Safety Warning

> **WARNING — LETHAL 220V AC MAINS VOLTAGE:**
> - Never assemble or test 220V AC wiring on a solderless breadboard.
> - Maintain proper creepage/clearance ($\ge 6\,\text{mm}$) and galvanic isolation between the 220V AC relay contacts and all low-voltage electronics.
> - Always include a properly rated mains fuse (`F1`), protective earth continuity, an insulated flame-retardant enclosure, and an independent mechanical thermal cutoff (`F2`) in series with the heating load.
> - Perform all firmware, sensor fault, and hysteresis tests using a low-voltage test indicator before connecting mains power.

---

## License

This project is released under the **[MIT License](LICENSE)** — Copyright (c) 2026 Laith Qawasmeh.
