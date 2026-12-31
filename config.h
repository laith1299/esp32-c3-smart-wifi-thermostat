/**
 * @file config.h
 * @brief Hardware pin assignments, NTC thermistor constants, asymmetric hysteresis
 *        parameters, safety thresholds, and timing configuration for the
 *        ESP32-C3 Smart Wi-Fi Heating Thermostat.
 *
 * Target Hardware: ESP32-C3 Super Mini Development Board (3.3V Logic)
 */

#ifndef CONFIG_H
#define CONFIG_H

#include <Arduino.h>
#include "secrets.h"

// ============================================================================
// 1. ESP32-C3 SUPER MINI GPIO PIN ASSIGNMENTS (7 INDEPENDENT SIGNALS)
// ============================================================================
// Selected to avoid all ESP32-C3 strapping pins (GPIO2, GPIO8, GPIO9),
// internal SPI Flash pins (GPIO12-17), native USB Serial/JTAG pins (GPIO18-19),
// and UART0 bootloader pins (GPIO20-21).
// All pins are configurable here if adapting to another ESP32-C3 board variant.

#define NTC_ADC_PIN             1   // GPIO1 (ADC1_CH1) - 10K NTC Voltage Divider Input
#define RELAY_DRIVER_PIN        10  // GPIO10           - Relay Transistor Driver Output
#define OLED_SDA_PIN            7   // GPIO7            - SSD1306 I2C SDA (swap 6/7 if wiring matches schematic literally)
#define OLED_SCL_PIN            6   // GPIO6            - SSD1306 I2C SCL
#define BUTTON_PLUS_PIN         0   // GPIO0            - PLUS Button (INPUT_PULLUP, Active LOW)
#define BUTTON_MINUS_PIN        3   // GPIO3            - MINUS Button (INPUT_PULLUP, Active LOW)
#define BUTTON_MENU_PIN         4   // GPIO4            - MENU Button (INPUT_PULLUP, Active LOW)

// Relay Output Polarity Configuration
// Set RELAY_ACTIVE_HIGH to true for NPN BC337 transistor driver (HIGH = ON, LOW = OFF).
// Set to false only if using an opto-isolated relay module that is verified 3.3V Active-LOW
// AND connected to a pin that remains HIGH during reset (BC337 Active-HIGH is strongly preferred).
#define RELAY_ACTIVE_HIGH       true
#define RELAY_PIN_ON_STATE      (RELAY_ACTIVE_HIGH ? HIGH : LOW)
#define RELAY_PIN_OFF_STATE     (RELAY_ACTIVE_HIGH ? LOW  : HIGH)

// ============================================================================
// 2. NTC 10K THERMISTOR & ADC CONFIGURATION
// ============================================================================
// Circuit topology:
//   3.3V ---> [ 10kOhm 1% Fixed Resistor ] ---+---> ESP32-C3 GPIO1 (ADC1_CH1)
//                                             |
//                                      [ 10kOhm NTC ] + [ 100nF Cap to GND ]
//                                             |
//                                            GND
//
// Divider Equation (NTC on low side to GND):
//   R_NTC = R_FIXED * V_ADC / (V_SUPPLY - V_ADC)
//
// Beta Equation:
//   1/T = 1/T0 + (1/B) * ln(R_NTC / R0)
//   Temperature_C = T - 273.15

#define NTC_NOMINAL_RESISTANCE  10000.0f  // R0: Resistance at 25.0 C (Ohms)
#define NTC_NOMINAL_TEMPERATURE 25.0f     // T0: Nominal temperature (Celsius)
#define NTC_BETA                3950.0f   // Example Beta (K); verify against actual NTC datasheet!
#define NTC_FIXED_RESISTOR      10000.0f  // Series pull-up resistor value (Ohms, 1% metal film)
#define NTC_SUPPLY_VOLTAGE_MV   3300.0f   // 3.3V rail voltage in millivolts (measure with DMM to refine)
#define DEFAULT_TEMP_OFFSET_C   0.0f      // Single-point calibration offset in Celsius

// ADC Sampling & Filtering Configuration
#define ADC_RESOLUTION_BITS     12        // 12-bit SAR ADC (0 - 4095 counts)
#define ADC_MAX_COUNT           4095
#define NTC_SAMPLE_COUNT        15        // Odd number of samples per reading for median filtering
#define NTC_EMA_ALPHA           0.25f     // Exponential Moving Average smoothing factor (0.0 - 1.0)
#define NTC_READ_INTERVAL_MS    500UL     // Read & filter temperature every 500 ms

// ============================================================================
// 3. NTC SENSOR FAULT DETECTION & PROTECTION LIMITS
// ============================================================================
// Note: ESP32-C3 ADC1 with 11dB attenuation measures up to ~2500-2800 mV linear range,
// or up to ~3100 mV before saturation. At -25 C, a 10K NTC (B=3950) is ~130 kOhm
// (V_ADC ~ 3064 mV). At +110 C, a 10K NTC is ~510 Ohm (V_ADC ~ 160 mV).
#define FAULT_ADC_MIN_MV        80.0f     // Below 80 mV => NTC short-circuited to GND
#define FAULT_ADC_MAX_MV        3220.0f   // Above 3220 mV (or raw >= 4090) => NTC open / disconnected
#define FAULT_ADC_RAW_MIN       15        // Raw ADC count near 0 => Short circuit fault
#define FAULT_ADC_RAW_MAX       4080      // Raw ADC count near full scale => Open circuit fault
#define FAULT_MIN_RESISTANCE    200.0f    // Minimum plausible NTC resistance (Ohms)
#define FAULT_MAX_RESISTANCE    250000.0f // Maximum plausible NTC resistance (Ohms)
#define FAULT_MIN_TEMP_C        -20.0f    // Minimum plausible indoor/heating temperature (Celsius)
#define FAULT_MAX_TEMP_C        100.0f    // Maximum plausible temperature before sensor fault (Celsius)
#define FAULT_MAX_STEP_CHANGE_C 15.0f     // Max sudden jump between consecutive 500ms readings (Celsius)
#define FAULT_RECOVERY_READINGS 5         // Consecutive valid readings required to clear fault state

// ============================================================================
// 4. MANDATORY ASYMMETRIC HYSTERESIS HEATING CONTROL PARAMETERS
// ============================================================================
// CRITICAL REQUIREMENT:
//   T_HIGH = T_SET + 2.0 C  (Heater turns OFF at or above T_HIGH)
//   T_LOW  = T_SET - 4.0 C  (Heater turns ON at or below T_LOW)
//   Between T_LOW and T_HIGH: Retain previous relay state (6.0 C hysteresis band).
// DO NOT replace with symmetric hysteresis.

#define HYSTERESIS_HIGH_OFFSET  2.0f      // T_HIGH = T_SET + 2.0 C
#define HYSTERESIS_LOW_OFFSET   4.0f      // T_LOW  = T_SET - 4.0 C

// Setpoint Limits and Adjustment Step
#define SETPOINT_DEFAULT_C      25.0f     // Default temperature setpoint (Celsius)
#define SETPOINT_MIN_C          10.0f     // Minimum allowable setpoint (Celsius)
#define SETPOINT_MAX_C          40.0f     // Maximum allowable setpoint (Celsius)
#define SETPOINT_STEP_C         0.5f      // Button adjustment increment/decrement (Celsius)

// ============================================================================
// 5. PHYSICAL PUSH BUTTON & UI TIMING CONFIGURATION
// ============================================================================
#define BUTTON_DEBOUNCE_MS      40UL      // Software debounce time (ms)
#define BUTTON_LONG_PRESS_MS    800UL     // Hold duration to trigger long-press action (ms)
#define BUTTON_REPEAT_INTERVAL  200UL     // Accelerated repeat interval during PLUS/MINUS hold (ms)
#define MENU_EDIT_TIMEOUT_MS    8000UL    // Auto-confirm & exit setpoint edit mode after 8s inactivity
#define NVS_SAVE_DELAY_MS       3000UL    // Deferred NVS write delay to prevent flash wear

// ============================================================================
// 6. OLED DISPLAY CONFIGURATION (0.96" SSD1306 128x64 I2C)
// ============================================================================
#define OLED_SCREEN_WIDTH       128
#define OLED_SCREEN_HEIGHT      64
#define OLED_RESET_PIN          -1        // Shared MCU reset (-1)
#define OLED_I2C_ADDRESS        0x3C      // Standard SSD1306 128x64 I2C address
#define OLED_REFRESH_MIN_MS     100UL     // Minimum interval between display dirty-flag refreshes

// ============================================================================
// 7. WI-FI, BLYNK IoT, AND WATCHDOG CONFIGURATION
// ============================================================================
#define WIFI_CONNECT_TIMEOUT_MS 6000UL    // Initial startup Wi-Fi wait ceiling (non-blocking)
#define WIFI_RETRY_INTERVAL_MS  15000UL   // Background Wi-Fi reconnect attempt interval (ms)
#define BLYNK_RETRY_INTERVAL_MS 10000UL   // Background Blynk Cloud reconnect interval (ms)
#define BLYNK_TELEMETRY_MS      4000UL    // Periodic Blynk telemetry interval (3-5 seconds)
#define WDT_TIMEOUT_SECONDS     10        // Hardware Task Watchdog Timer timeout (seconds)

// Blynk Virtual Pin Assignments (Section 11)
#define VPIN_CURRENT_TEMP       V0        // Double: Live measured temperature (ESP32 -> Blynk)
#define VPIN_TEMP_SETPOINT      V1        // Double: Desired temperature setpoint (Both directions)
#define VPIN_SYSTEM_ENABLE      V2        // Integer (0/1): Heating System Enable (Both directions)
#define VPIN_RELAY_STATE        V3        // Integer (0/1): Actual Physical Relay State (ESP32 -> Blynk)
#define VPIN_SENSOR_STATUS      V4        // String: Sensor Diagnostic Status (ESP32 -> Blynk)
#define VPIN_CONN_STATUS        V5        // String: Wi-Fi / Blynk Status (ESP32 -> Blynk)
#define VPIN_THRESHOLD_LOW      V6        // Double: Lower Hysteresis Threshold T_LOW (ESP32 -> Blynk)
#define VPIN_THRESHOLD_HIGH     V7        // Double: Upper Hysteresis Threshold T_HIGH (ESP32 -> Blynk)

#endif // CONFIG_H
