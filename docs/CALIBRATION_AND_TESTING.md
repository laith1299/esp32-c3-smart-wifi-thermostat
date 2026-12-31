# NTC Calibration, Bench Validation & Safety Commissioning Guide

---

## 1. NTC 10K Thermistor Calibration

Two-wire 10K NTC probes vary in Beta coefficient ($B_{25/50}$ or $B_{25/85}$ is commonly `3380 K`, `3435 K`, `3950 K`, or `3977 K`). Perform this three-step calibration in `config.h` for best accuracy:

### Step 1: Measure Actual 3.3V Rail and Reference Resistor
1. Measure the DC voltage between the ESP32-C3 `3.3` and `G` pins with a multimeter (e.g., `3.285 V` = `3285 mV`) and set `NTC_SUPPLY_VOLTAGE_MV` in `config.h`.
2. Measure the exact resistance of `R1` ($10\,\text{k}\Omega$ 1%) before soldering and update `NTC_FIXED_RESISTOR`.

### Step 2: Determine True Beta ($B$) via Two-Point Bath
If your thermistor datasheet is unavailable:
1. Measure NTC resistance $R_1$ at steady room temperature $T_1$ ($T_{1K} = T_1 + 273.15\,\text{K}$) alongside a reference thermometer.
2. Measure NTC resistance $R_2$ in warm water at $T_2 \approx 50^\circ\text{C}$ ($T_{2K} = T_2 + 273.15\,\text{K}$).
3. Calculate:
   $$B = \frac{\ln(R_1 / R_2)}{\frac{1}{T_{1K}} - \frac{1}{T_{2K}}}$$
4. Update `#define NTC_BETA` in `config.h`.

### Step 3: Single-Point Offset Trim
Compare the steady-state OLED readout ($T_{\text{OLED}}$) against a calibrated reference thermometer ($T_{\text{ref}}$) near your target operating temperature and set:
```cpp
#define DEFAULT_TEMP_OFFSET_C   (T_ref - T_OLED)
```

---

## 2. Bench Validation Plan (Low-Voltage Test Load First)

Always validate all test cases below using a low-voltage LED or multimeter across the relay `COM`/`NO` contacts before connecting 220V AC mains.

| Test ID | Verification Area | Procedure | Expected Result |
|---|---|---|---|
| **HW-01** | 3.3V Logic Safety | Measure `GPIO0`, `GPIO1`, `GPIO3`, `GPIO4`, `GPIO6`, `GPIO7`, `GPIO10` | No GPIO ever exceeds `3.3V`. |
| **HW-02** | Boot-Safe Relay OFF | Hold `RST` button on ESP32-C3 while powered | `R3` (10 kΩ pull-down) keeps `BC337` base at `0.0 V`; relay stays OFF. |
| **HW-03** | NTC Divider Accuracy | Replace NTC with a `10.0 kΩ` 1% test resistor | `GPIO1` reads `~1.65 V`; OLED reads `25.0 °C`. |
| **FLT-01** | NTC Open-Circuit Fault | Disconnect one NTC wire while relay is ON | Relay drops OFF within `500 ms`; OLED & Blynk `V4` show `ERR: NTC DISCONNECTED`. |
| **FLT-02** | NTC Short-Circuit Fault | Short NTC terminals to GND while relay is ON | Relay drops OFF within `500 ms`; OLED & Blynk `V4` show `ERR: NTC SHORTED`. |
| **FLT-03** | Fault Auto-Recovery | Reconnect valid 10K NTC probe | Fault clears after 5 consecutive valid readings (`2.5 s`). |
| **HYS-01** | Asymmetric Hysteresis | Set `T_SET = 25.0 °C`; sweep temp `19 → 29 → 19 °C` | Turns ON at `≤ 21.0 °C`, stays ON until `≥ 27.0 °C`, turns OFF at `≥ 27.0 °C`, stays OFF until `≤ 21.0 °C`. |
| **BTN-01** | Local Push Buttons | Test short/long presses on `PLUS`, `MINUS`, `MENU` | `±0.5 °C` step, long-press repeat, `MENU` hold toggles heating ON/OFF. |
| **IOT-01** | Offline Resilience | Disconnect Wi-Fi, change setpoint locally, reconnect Wi-Fi | Local regulation continues uninterrupted; local setpoint pushes to Blynk on reconnect. |
| **PWR-01** | Power-Cycle Recovery | Cut power while relay is ON; reapply power | Relay boots OFF; NVS restores setpoint and enable state; resumes safely after sensor validation. |

---

## 3. Mains Safety & Commissioning Checklist

- [ ] Complete galvanic isolation ($\infty\,\Omega$) verified between 220V AC terminals and low-voltage `GND`.
- [ ] Minimum `6 mm` creepage/clearance maintained between mains traces and low-voltage circuitry.
- [ ] Primary mains fuse (`F1`, 20 A or sized to heater load) installed on the Live (`L`) line.
- [ ] Independent mechanical thermal cutoff (`F2`) wired in series with the heating element.
- [ ] Relay coil `1N4007` flyback diode polarity verified (cathode stripe to `+12V`).
- [ ] Assembly enclosed in a flame-retardant insulated enclosure with strain-relieved mains wiring.
