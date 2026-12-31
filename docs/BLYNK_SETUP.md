# Blynk IoT Cloud & Mobile Dashboard Setup Guide

This guide walks through configuring the **Blynk IoT Console** and **Blynk Mobile App (iOS / Android)** to connect with the ESP32-C3 Smart Wi-Fi Heating Thermostat.

---

## 1. Create a Blynk Template

1. Sign in to [Blynk Console](https://blynk.cloud/) and ensure **Developer Mode** is enabled in your profile settings.
2. Navigate to **Developer Zone → My Templates → + New Template**.
3. Configure:
   - **Name:** `ESP32-C3 Smart Thermostat`
   - **Hardware:** `ESP32`
   - **Connection Type:** `WiFi`
4. Click **Done**.

---

## 2. Create Virtual Pin Datastreams (`V0` – `V7`)

Open the **Datastreams** tab in your Template and create all 8 Virtual Pins with the exact data types and ranges below:

| Pin | Name | Data Type | Units | Min | Max | Default | Decimals | Sync / History |
|---|---|---|---|---|---|---|---|---|
| `V0` | Current Temperature | `Double` | `°C` | `-20` | `100` | `25.0` | `0.1` | Save raw values: **ON** |
| `V1` | Temperature Setpoint | `Double` | `°C` | `10` | `40` | `25.0` | `0.1` | Sync with latest server value: **ON** |
| `V2` | Heating System Enable | `Integer` | None | `0` | `1` | `1` | — | Sync with latest server value: **ON** |
| `V3` | Actual Relay State | `Integer` | None | `0` | `1` | `0` | — | Save raw values: **ON** |
| `V4` | Sensor Status | `String` | None | — | — | `NORMAL` | — | — |
| `V5` | Wi-Fi Status | `String` | None | — | — | `ONLINE` | — | — |
| `V6` | Lower Threshold | `Double` | `°C` | `6` | `36` | `21.0` | `0.1` | Save raw values: **ON** |
| `V7` | Upper Threshold | `Double` | `°C` | `12` | `42` | `27.0` | `0.1` | Save raw values: **ON** |

---

## 3. Build the Mobile Dashboard

In the **Blynk IoT Mobile App**, edit the template dashboard and add the following widgets:

| Widget | Datastream(s) | Recommended Configuration |
|---|---|---|
| **Gauge** | `V0` | Min `-20`, Max `100`, Suffix `°C` |
| **Value Display** | `V5` | Title `WiFi Status` |
| **Value Display** | `V4` | Title `Sensor Status` |
| **Value Display** | `V0` | Title `Current Temperature`, formatting `/pin.#/ °C` |
| **Slider** | `V1` | Min `10.0`, Max `40.0`, Step `0.5`, **Send on Release: ON** |
| **LED** | `V3` | Title `Relay Status` (`0` = OFF, `1` = Energized) |
| **Segmented Switch** | `V2` | Title `Heating System Enable` (`0` = OFF, `1` = ON) |
| **SuperChart** | `V1`, `V0`, `V6`, `V7` | Title `Temperature History Chart` (plots Setpoint, Live Temp, $T_{\text{LOW}}$, $T_{\text{HIGH}}$) |

<p align="center">
  <img src="images/blynk-dashboard.jpg" alt="Configured Blynk Mobile Dashboard" width="320">
</p>

---

## 4. Provision Device Credentials

1. Click **Save And Apply** on your Template.
2. Go to **Devices → + New Device → From template** and choose `ESP32-C3 Smart Thermostat`.
3. Copy `BLYNK_TEMPLATE_ID`, `BLYNK_TEMPLATE_NAME`, and `BLYNK_AUTH_TOKEN` into your local `secrets.h` file (copied from `secrets.example.h`).
4. **Never commit `secrets.h`** to a public repository (`.gitignore` excludes it automatically).

---

## 5. Offline State Reconciliation Behavior

- **Online edits:** Moving the `V1` slider or toggling `V2` updates the ESP32-C3 immediately, saves to NVS, and updates the OLED.
- **Offline edits:** If Wi-Fi drops and you change the setpoint or heating enable locally using the physical buttons, the ESP32-C3 sets a persistent `localModifiedOffline` flag in NVS.
- **Reconnection:** Upon reconnecting to Blynk Cloud, if `localModifiedOffline` is set, the ESP32-C3 pushes the newer local settings to Blynk (`V1`, `V2`) instead of allowing stale cloud values to overwrite them.
- **Safe Remote Control:** Turning `V2` **OFF** immediately forces the relay OFF. Turning `V2` **ON** re-enables automatic hysteresis safely with the relay initialized OFF until temperature reaches $\le T_{\text{LOW}}$.
