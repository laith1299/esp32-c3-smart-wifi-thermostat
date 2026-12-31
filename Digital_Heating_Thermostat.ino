/**
 * ============================================================================
 * PROJECT: ESP32-C3 SMART WI-FI HEATING THERMOSTAT
 * ============================================================================
 * Target MCU      : ESP32-C3 Super Mini (3.3V Logic, RISC-V 160MHz)
 * Temp Sensor     : 10K NTC Thermistor (2-wire, 3.3V Voltage Divider on GPIO1/ADC1_CH1)
 * Display         : 0.96" SSD1306 128x64 I2C OLED (SDA=GPIO7, SCL=GPIO6; configurable in config.h)
 * User Input      : 3 Independent Push Buttons (PLUS=GPIO0, MINUS=GPIO3, MENU=GPIO4)
 * Actuator        : 12V Relay via BC337 NPN Transistor Driver (GPIO10, Active-HIGH)
 * Cloud Platform  : Blynk IoT (V0..V7 Datastreams, Non-Blocking Offline-First)
 * Control Logic   : State-Based Asymmetric Hysteresis:
 *                   - T_LOW  = T_SET - 4.0 C (Heater ON when T <= T_LOW)
 *                   - T_HIGH = T_SET + 2.0 C (Heater OFF when T >= T_HIGH)
 *                   - Retain previous state when T_LOW < T < T_HIGH (6.0 C band)
 * ============================================================================
 */

// 1. Load Configuration and Private Credentials BEFORE Blynk headers
#include "config.h"

// 2. System & Third-Party Libraries
#include <Wire.h>
#include <WiFi.h>
#include <Preferences.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <BlynkSimpleEsp32.h>
#include <esp_task_wdt.h>
#include <math.h>

// ============================================================================
// ENUMERATIONS & DATA STRUCTURES
// ============================================================================

enum SensorFaultCode : uint8_t {
    FAULT_NONE = 0,
    FAULT_OPEN_CIRCUIT,        // NTC disconnected / ADC near 3.3V full scale
    FAULT_SHORT_CIRCUIT,       // NTC shorted / ADC near 0V
    FAULT_IMPOSSIBLE_RES,      // Calculated resistance outside physical bounds
    FAULT_IMPLAUSIBLE_TEMP,    // Calculated temperature outside [-20C, +100C]
    FAULT_ABNORMAL_STEP        // Sudden implausible temperature jump (>15C/500ms)
};

enum MenuMode : uint8_t {
    MODE_NORMAL_VIEW = 0,      // Normal thermostat dashboard screen
    MODE_EDIT_SETPOINT         // Active setpoint adjustment mode (MENU pressed)
};

struct ButtonState {
    uint8_t  pin;
    bool     lastRawLevel;
    bool     stablePressed;
    bool     longPressFired;
    uint32_t lastDebounceTimeMs;
    uint32_t pressStartTimeMs;
    uint32_t lastRepeatTimeMs;
};

// ============================================================================
// GLOBAL INSTANCES & SYSTEM STATE VARIABLES
// ============================================================================

Adafruit_SSD1306 display(OLED_SCREEN_WIDTH, OLED_SCREEN_HEIGHT, &Wire, OLED_RESET_PIN);
Preferences      preferences;
BlynkTimer       blynkTimer;

// Temperature Measurement & Filtering State
static uint16_t        latestAdcRaw           = 2048;
static float           latestAdcVoltageMv     = 1650.0f;
static float           latestNtcResistanceOhm = 10000.0f;
static float           rawTemperatureC        = 25.0f;
static float           currentTemperatureC    = 25.0f;
static float           previousValidTempC     = 25.0f;
static float           tempCalibrationOffsetC = DEFAULT_TEMP_OFFSET_C;
static bool            emaInitialized         = false;
static bool            sensorValidated        = false;
static uint8_t         validReadingStreak     = 0;
static SensorFaultCode currentFault           = FAULT_NONE;
static SensorFaultCode lastReportedFault      = FAULT_NONE;
static uint32_t        lastNtcReadMs          = 0;

// Thermostat Control & Asymmetric Hysteresis State
static float           tempSetpointC          = SETPOINT_DEFAULT_C;
static float           thresholdLowC          = SETPOINT_DEFAULT_C - HYSTERESIS_LOW_OFFSET;
static float           thresholdHighC         = SETPOINT_DEFAULT_C + HYSTERESIS_HIGH_OFFSET;
static bool            heatingSystemEnabled   = true;
static bool            heaterRelayState       = false; // Physical relay state (ALWAYS false on boot)

// User Interface & Button State
static MenuMode        currentMenuMode        = MODE_NORMAL_VIEW;
static uint32_t        lastMenuActivityMs     = 0;
static uint32_t        statusBannerUntilMs    = 0;
static char            statusBannerText[22]   = "";
static bool            oledInitialized        = false;
static bool            displayDirty           = true;
static uint32_t        lastDisplayUpdateMs    = 0;

static ButtonState     btnPlus  = { BUTTON_PLUS_PIN,  HIGH, false, false, 0, 0, 0 };
static ButtonState     btnMinus = { BUTTON_MINUS_PIN, HIGH, false, false, 0, 0, 0 };
static ButtonState     btnMenu  = { BUTTON_MENU_PIN,  HIGH, false, false, 0, 0, 0 };

// Non-Volatile Storage (NVS) Deferred Save State
static bool            nvsSavePending         = false;
static uint32_t        nvsChangeTimestampMs   = 0;
static bool            localModifiedOffline   = false;

// Wi-Fi & Blynk Cloud State
static bool            wifiCredentialsValid   = false;
static bool            blynkCredentialsValid  = false;
static bool            wasBlynkConnected      = false;
static bool            isSyncingState         = false;
static bool            pendingRemoteSetpoint  = false;
static float           incomingRemoteSetpoint = SETPOINT_DEFAULT_C;
static bool            pendingRemoteEnable    = false;
static bool            incomingRemoteEnable   = true;
static uint32_t        lastWifiAttemptMs      = 0;
static uint32_t        lastBlynkAttemptMs     = 0;

// Cached Display Shadow State (prevents unnecessary full-screen redraws)
static float           dispLastTempC          = -999.0f;
static float           dispLastSetpointC      = -999.0f;
static bool            dispLastHeatingEn      = false;
static bool            dispLastRelayState     = false;
static bool            dispLastWifiConn       = false;
static bool            dispLastBlynkConn      = false;
static SensorFaultCode dispLastFault          = FAULT_NONE;
static MenuMode        dispLastMenuMode       = MODE_NORMAL_VIEW;
static bool            dispLastBannerActive   = false;

// ============================================================================
// FUNCTION PROTOTYPES (SECTION 17 MANDATORY MODULAR ARCHITECTURE)
// ============================================================================
void  initializeHardware();
void  initializeDisplay();
void  initializeWiFi();
void  initializeBlynk();

void  initializeNTC();
void  readNTC();
float calculateNTCResistance(float adcMv);
float calculateTemperature(float resistanceOhm);
float filterTemperature(float newSampleC);
bool  detectSensorFault(uint16_t rawAdc, float adcMv, float resistanceOhm, float unfiltTempC);

void  initializeButtons();
void  readButtons();
void  processMenu(bool menuShortPress, bool menuLongPress);
void  updateSetpoint(float deltaC, bool fromLocalButton);

void  calculateThresholds();
void  controlHeatingRelay();

void  processBlynkCommands();
void  syncBlynkState();
void  sendBlynkTelemetry();

void  loadSettings();
void  saveSettings();

void  updateDisplay();
void  handleSystemErrors();

// Helper Prototypes
static void        setPhysicalRelayOutput(bool turnOn);
static const char* getFaultDescription(SensorFaultCode fault);
static void        showTemporaryBanner(const char* message, uint32_t durationMs);
static float       clampAndSnapSetpoint(float candidateC);

// ============================================================================
// BLYNK IoT CALLBACK HANDLERS (SECTION 11)
// ============================================================================

/**
 * @brief Invoked automatically when the ESP32-C3 establishes a connection
 *        to the Blynk Cloud server. Triggers state reconciliation.
 */
BLYNK_CONNECTED() {
    syncBlynkState();
}

/**
 * @brief V1 Callback: Remote Temperature Setpoint Slider changed in Blynk App.
 */
BLYNK_WRITE(VPIN_TEMP_SETPOINT) {
    if (isSyncingState && localModifiedOffline) {
        // Ignore stale cloud callback if local physical buttons were changed while offline
        return;
    }
    incomingRemoteSetpoint = param.asFloat();
    pendingRemoteSetpoint  = true;
}

/**
 * @brief V2 Callback: Remote Heating System Enable/Disable Switch changed in Blynk App.
 */
BLYNK_WRITE(VPIN_SYSTEM_ENABLE) {
    if (isSyncingState && localModifiedOffline) {
        return;
    }
    incomingRemoteEnable = (param.asInt() != 0);
    pendingRemoteEnable  = true;
}

// ============================================================================
// ARDUINO SETUP & MAIN LOOP
// ============================================================================

void setup() {
    // STEP 1: Immediately lock physical relay output to OFF before anything else
    initializeHardware();

    // STEP 2: Load saved setpoint, system enable state, and offline dirty flag from NVS
    loadSettings();
    calculateThresholds();

    // STEP 3: Initialize peripheral subsystems
    initializeNTC();
    initializeButtons();
    initializeDisplay();

    // STEP 4: Take initial NTC readings so first valid temperature is ready before control
    for (uint8_t i = 0; i < FAULT_RECOVERY_READINGS; i++) {
        readNTC();
        delay(20);
    }
    controlHeatingRelay();
    updateDisplay();

    // STEP 5: Initialize non-blocking Wi-Fi and Blynk IoT state machines
    initializeWiFi();
    initializeBlynk();

    Serial.println(F("=========================================================="));
    Serial.println(F(" ESP32-C3 Smart Wi-Fi Heating Thermostat Initialized"));
    Serial.printf (" Setpoint: %.1f C | T_LOW: %.1f C | T_HIGH: %.1f C\n",
                   tempSetpointC, thresholdLowC, thresholdHighC);
    Serial.printf (" Heating Enabled: %s | Initial Relay: OFF\n",
                   heatingSystemEnabled ? "YES" : "NO");
    Serial.println(F("=========================================================="));
}

void loop() {
    // Feed Hardware Watchdog Timer
    esp_task_wdt_reset();

    uint32_t nowMs = millis();

    // 1. Poll physical buttons (non-blocking software debounce + long-press repeat)
    readButtons();

    // 2. Periodic NTC temperature sampling, filtering, fault detection & heating control
    if (nowMs - lastNtcReadMs >= NTC_READ_INTERVAL_MS) {
        lastNtcReadMs = nowMs;
        readNTC();

        if (currentFault != FAULT_NONE) {
            handleSystemErrors();
        } else {
            controlHeatingRelay();
        }
    }

    // 3. Process any incoming Blynk commands queued by BLYNK_WRITE callbacks
    processBlynkCommands();

    // 4. Maintain non-blocking Wi-Fi & Blynk Cloud connectivity
    if (wifiCredentialsValid) {
        if (WiFi.status() != WL_CONNECTED) {
            if (wasBlynkConnected) {
                wasBlynkConnected = false;
                displayDirty = true;
            }
            if (nowMs - lastWifiAttemptMs >= WIFI_RETRY_INTERVAL_MS) {
                lastWifiAttemptMs = nowMs;
                Serial.println(F("[WiFi] Attempting non-blocking reconnection..."));
                WiFi.disconnect();
                WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
                displayDirty = true;
            }
        } else if (blynkCredentialsValid) {
            if (Blynk.connected()) {
                if (!wasBlynkConnected) {
                    wasBlynkConnected = true;
                    displayDirty = true;
                }
                Blynk.run();
            } else {
                if (wasBlynkConnected) {
                    wasBlynkConnected = false;
                    displayDirty = true;
                }
                if (nowMs - lastBlynkAttemptMs >= BLYNK_RETRY_INTERVAL_MS) {
                    lastBlynkAttemptMs = nowMs;
                    Serial.println(F("[Blynk] Wi-Fi up; attempting non-blocking cloud connect..."));
                    Blynk.connect(1200); // Short 1.2s timeout keeps local control responsive
                    displayDirty = true;
                }
            }
        }
    }

    // 5. Run scheduled BlynkTimer tasks (periodic telemetry every 4 seconds)
    blynkTimer.run();

    // 6. Commit deferred NVS settings if modified and settled
    if (nvsSavePending && (nowMs - nvsChangeTimestampMs >= NVS_SAVE_DELAY_MS)) {
        saveSettings();
    }

    // 7. Refresh SSD1306 OLED only when state changes (prevents flicker & I2C overhead)
    updateDisplay();
}

// ============================================================================
// MODULE 1: HARDWARE, DISPLAY, WI-FI, AND BLYNK INITIALIZATION
// ============================================================================

void initializeHardware() {
    // Configure Relay Pin to deterministic OFF level BEFORE setting pinMode OUTPUT
    digitalWrite(RELAY_DRIVER_PIN, RELAY_PIN_OFF_STATE);
    pinMode(RELAY_DRIVER_PIN, OUTPUT);
    digitalWrite(RELAY_DRIVER_PIN, RELAY_PIN_OFF_STATE);
    heaterRelayState = false;

    // Initialize USB Serial / JTAG debug output
    Serial.begin(115200);
    delay(50);

    // Initialize I2C bus on dedicated ESP32-C3 pins (configured in config.h)
    Wire.begin(OLED_SDA_PIN, OLED_SCL_PIN);
    Wire.setClock(400000UL); // 400 kHz Fast-Mode I2C for crisp, low-latency OLED updates

    // Configure ESP32-C3 Hardware Task Watchdog Timer (WDT) for fail-safe recovery
#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
    esp_task_wdt_config_t wdtConfig = {
        .timeout_ms     = WDT_TIMEOUT_SECONDS * 1000,
        .idle_core_mask = (1 << portNUM_PROCESSORS) - 1,
        .trigger_panic  = true
    };
    if (esp_task_wdt_status(NULL) == ESP_ERR_NOT_FOUND) {
        esp_task_wdt_init(&wdtConfig);
        esp_task_wdt_add(NULL);
    }
#else
    esp_task_wdt_init(WDT_TIMEOUT_SECONDS, true);
    esp_task_wdt_add(NULL);
#endif
}

void initializeDisplay() {
    if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_I2C_ADDRESS)) {
        Serial.println(F("[OLED] ERROR: SSD1306 allocation/I2C handshake failed at 0x3C!"));
        oledInitialized = false;
        return;
    }

    oledInitialized = true;
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);

    // Boot splash screen
    display.drawRect(0, 0, 128, 64, SSD1306_WHITE);
    display.setTextSize(1);
    display.setCursor(10, 10);
    display.println(F("SMART THERMOSTAT"));
    display.setCursor(16, 26);
    display.println(F("ESP32-C3 + BLYNK"));
    display.setCursor(16, 44);
    display.println(F("RELAY: SAFE OFF"));
    display.display();
    delay(400);
    displayDirty = true;
}

void initializeWiFi() {
    // Check if user has replaced placeholder credentials in secrets.h
    wifiCredentialsValid = (strlen(WIFI_SSID) > 0) &&
                           (strcmp(WIFI_SSID, "YOUR_WIFI_SSID") != 0);

    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);

    if (!wifiCredentialsValid) {
        Serial.println(F("[WiFi] Notice: Placeholder WIFI_SSID detected in secrets.h."));
        Serial.println(F("[WiFi] Running in standalone offline thermostat mode."));
        return;
    }

    Serial.printf("[WiFi] Connecting to 2.4GHz SSID: %s\n", WIFI_SSID);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    lastWifiAttemptMs = millis();

    // Non-blocking bounded wait at startup while feeding watchdog
    uint32_t startWaitMs = millis();
    while (WiFi.status() != WL_CONNECTED && (millis() - startWaitMs < WIFI_CONNECT_TIMEOUT_MS)) {
        esp_task_wdt_reset();
        delay(100);
    }

    if (WiFi.status() == WL_CONNECTED) {
        Serial.print(F("[WiFi] Connected! IP Address: "));
        Serial.println(WiFi.localIP());
    } else {
        Serial.println(F("[WiFi] Timeout reached. Continuing in offline mode (auto-retry active)."));
    }
}

void initializeBlynk() {
    blynkCredentialsValid = (strlen(BLYNK_AUTH_TOKEN) > 0) &&
                            (strcmp(BLYNK_AUTH_TOKEN, "YOUR_DEVICE_AUTH_TOKEN") != 0) &&
                            (strcmp(BLYNK_TEMPLATE_ID, "YOUR_TEMPLATE_ID") != 0);

    // Schedule periodic telemetry timer (every 4000 ms)
    blynkTimer.setInterval(BLYNK_TELEMETRY_MS, sendBlynkTelemetry);

    if (!blynkCredentialsValid) {
        Serial.println(F("[Blynk] Notice: Placeholder BLYNK_AUTH_TOKEN detected in secrets.h."));
        Serial.println(F("[Blynk] Cloud features paused until credentials are configured."));
        return;
    }

    // Configure Blynk without blocking (never use Blynk.begin which blocks offline boot)
    Blynk.config(BLYNK_AUTH_TOKEN);

    if (WiFi.status() == WL_CONNECTED) {
        lastBlynkAttemptMs = millis();
        Blynk.connect(2000);
    }
}

// ============================================================================
// MODULE 2: NTC 10K TEMPERATURE MEASUREMENT, FILTERING & FAULT PROTECTION
// ============================================================================

void initializeNTC() {
    pinMode(NTC_ADC_PIN, INPUT);
    analogReadResolution(ADC_RESOLUTION_BITS);
    // 11dB attenuation configures ESP32-C3 ADC1 for full 0..~3100mV input span
    // and activates factory eFuse calibration inside analogReadMilliVolts()
    analogSetPinAttenuation(NTC_ADC_PIN, ADC_11db);
}

void readNTC() {
    uint16_t rawSamples[NTC_SAMPLE_COUNT];
    uint32_t mvSamples[NTC_SAMPLE_COUNT];

    // Collect multiple rapid samples for median impulse-noise rejection
    for (uint8_t i = 0; i < NTC_SAMPLE_COUNT; i++) {
        rawSamples[i] = analogRead(NTC_ADC_PIN);
        mvSamples[i]  = analogReadMilliVolts(NTC_ADC_PIN);
        delayMicroseconds(250);
    }

    // Insertion sort both arrays to extract the true median sample
    for (uint8_t i = 1; i < NTC_SAMPLE_COUNT; i++) {
        uint16_t keyRaw = rawSamples[i];
        uint32_t keyMv  = mvSamples[i];
        int8_t   j      = i - 1;
        while (j >= 0 && mvSamples[j] > keyMv) {
            rawSamples[j + 1] = rawSamples[j];
            mvSamples[j + 1]  = mvSamples[j];
            j--;
        }
        rawSamples[j + 1] = keyRaw;
        mvSamples[j + 1]  = keyMv;
    }

    uint8_t midIdx = NTC_SAMPLE_COUNT / 2;
    latestAdcRaw       = rawSamples[midIdx];
    latestAdcVoltageMv = (float)mvSamples[midIdx];

    // Calculate NTC resistance and raw temperature
    latestNtcResistanceOhm = calculateNTCResistance(latestAdcVoltageMv);
    rawTemperatureC        = calculateTemperature(latestNtcResistanceOhm);

    // Run comprehensive fault detection before accepting the reading
    if (detectSensorFault(latestAdcRaw, latestAdcVoltageMv, latestNtcResistanceOhm, rawTemperatureC)) {
        sensorValidated    = false;
        validReadingStreak = 0;
        displayDirty       = true;
        return;
    }

    // Valid reading obtained: apply Exponential Moving Average (EMA) filter
    currentTemperatureC = filterTemperature(rawTemperatureC);
    previousValidTempC  = currentTemperatureC;

    if (validReadingStreak < FAULT_RECOVERY_READINGS) {
        validReadingStreak++;
    }

    // Resume normal operation only after FAULT_RECOVERY_READINGS consecutive valid samples
    if (validReadingStreak >= FAULT_RECOVERY_READINGS) {
        if (currentFault != FAULT_NONE || !sensorValidated) {
            Serial.println(F("[NTC] Sensor readings validated and stable. Normal control active."));
            displayDirty = true;
        }
        currentFault    = FAULT_NONE;
        sensorValidated = true;
    }
}

float calculateNTCResistance(float adcMv) {
    // Guard against division by zero if ADC approaches or equals supply rail
    if (adcMv <= 1.0f) {
        return 0.0f;
    }
    if (adcMv >= (NTC_SUPPLY_VOLTAGE_MV - 5.0f)) {
        return 999999.0f;
    }
    // Divider Equation: R_NTC = R_FIXED * V_ADC / (V_SUPPLY - V_ADC)
    return NTC_FIXED_RESISTOR * (adcMv / (NTC_SUPPLY_VOLTAGE_MV - adcMv));
}

float calculateTemperature(float resistanceOhm) {
    if (resistanceOhm <= 0.0f) {
        return -273.15f;
    }
    // Beta Equation: 1/T = 1/T0 + (1/B) * ln(R / R0)
    const float T0_Kelvin = NTC_NOMINAL_TEMPERATURE + 273.15f; // 298.15 K
    float invT = (1.0f / T0_Kelvin) + (logf(resistanceOhm / NTC_NOMINAL_RESISTANCE) / NTC_BETA);
    if (invT <= 0.0f) {
        return -273.15f;
    }
    float tempKelvin  = 1.0f / invT;
    float tempCelsius = (tempKelvin - 273.15f) + tempCalibrationOffsetC;
    return tempCelsius;
}

float filterTemperature(float newSampleC) {
    if (!emaInitialized) {
        emaInitialized = true;
        return newSampleC;
    }
    return (NTC_EMA_ALPHA * newSampleC) + ((1.0f - NTC_EMA_ALPHA) * currentTemperatureC);
}

bool detectSensorFault(uint16_t rawAdc, float adcMv, float resistanceOhm, float unfiltTempC) {
    // 1. Check for short circuit / ADC near 0V
    if (rawAdc <= FAULT_ADC_RAW_MIN || adcMv <= FAULT_ADC_MIN_MV) {
        currentFault = FAULT_SHORT_CIRCUIT;
        return true;
    }

    // 2. Check for open circuit (disconnected NTC) / ADC near full scale
    if (rawAdc >= FAULT_ADC_RAW_MAX || adcMv >= FAULT_ADC_MAX_MV) {
        currentFault = FAULT_OPEN_CIRCUIT;
        return true;
    }

    // 3. Check for impossible NTC resistance values
    if (resistanceOhm < FAULT_MIN_RESISTANCE || resistanceOhm > FAULT_MAX_RESISTANCE) {
        currentFault = FAULT_IMPOSSIBLE_RES;
        return true;
    }

    // 4. Check for implausible ambient/heating temperature values
    if (isnan(unfiltTempC) || unfiltTempC < FAULT_MIN_TEMP_C || unfiltTempC > FAULT_MAX_TEMP_C) {
        currentFault = FAULT_IMPLAUSIBLE_TEMP;
        return true;
    }

    // 5. Check for sudden abnormal step change between consecutive readings
    if (emaInitialized && sensorValidated) {
        if (fabsf(unfiltTempC - previousValidTempC) > FAULT_MAX_STEP_CHANGE_C) {
            currentFault = FAULT_ABNORMAL_STEP;
            return true;
        }
    }

    return false;
}

void handleSystemErrors() {
    // IMMEDIATELY force heating relay OFF on any sensor fault
    if (heaterRelayState) {
        setPhysicalRelayOutput(false);
        Serial.println(F("[SAFETY] Heating relay forced OFF due to NTC sensor fault!"));
    } else {
        setPhysicalRelayOutput(false);
    }

    displayDirty = true;

    // Report new fault state immediately to Serial and Blynk Cloud if connected
    if (currentFault != lastReportedFault) {
        lastReportedFault = currentFault;
        Serial.printf("[FAULT] Sensor Fault Detected: %s (Raw=%u, mV=%.0f, R=%.0f Ohm)\n",
                      getFaultDescription(currentFault), latestAdcRaw,
                      latestAdcVoltageMv, latestNtcResistanceOhm);

        if (blynkCredentialsValid && Blynk.connected()) {
            Blynk.virtualWrite(VPIN_RELAY_STATE, 0);
            Blynk.virtualWrite(VPIN_SENSOR_STATUS, getFaultDescription(currentFault));
        }
    }
}

// ============================================================================
// MODULE 3: THREE INDEPENDENT PHYSICAL PUSH BUTTONS & MENU INTERFACE
// ============================================================================

void initializeButtons() {
    // Strictly independent digital GPIO inputs with internal pull-ups (Active LOW)
    pinMode(BUTTON_PLUS_PIN,  INPUT_PULLUP);
    pinMode(BUTTON_MINUS_PIN, INPUT_PULLUP);
    pinMode(BUTTON_MENU_PIN,  INPUT_PULLUP);
}

static void pollSingleButton(ButtonState &btn, bool &shortPressOut, bool &longPressOut, bool &repeatTickOut) {
    shortPressOut = false;
    longPressOut  = false;
    repeatTickOut = false;

    uint32_t nowMs   = millis();
    bool     rawLow  = (digitalRead(btn.pin) == LOW); // Active LOW: pressed = LOW

    if (rawLow != btn.lastRawLevel) {
        btn.lastDebounceTimeMs = nowMs;
        btn.lastRawLevel       = rawLow;
    }

    if ((nowMs - btn.lastDebounceTimeMs) >= BUTTON_DEBOUNCE_MS) {
        if (rawLow && !btn.stablePressed) {
            // Button just transitioned to pressed
            btn.stablePressed    = true;
            btn.longPressFired   = false;
            btn.pressStartTimeMs = nowMs;
            btn.lastRepeatTimeMs = nowMs;
        } else if (!rawLow && btn.stablePressed) {
            // Button just transitioned to released
            btn.stablePressed = false;
            if (!btn.longPressFired) {
                shortPressOut = true;
            }
        } else if (rawLow && btn.stablePressed) {
            // Button is being held down
            if (!btn.longPressFired && (nowMs - btn.pressStartTimeMs >= BUTTON_LONG_PRESS_MS)) {
                btn.longPressFired   = true;
                btn.lastRepeatTimeMs = nowMs;
                longPressOut         = true;
            } else if (btn.longPressFired && (nowMs - btn.lastRepeatTimeMs >= BUTTON_REPEAT_INTERVAL)) {
                btn.lastRepeatTimeMs = nowMs;
                repeatTickOut        = true;
            }
        }
    }
}

void readButtons() {
    bool plusShort,  plusLong,  plusRepeat;
    bool minusShort, minusLong, minusRepeat;
    bool menuShort,  menuLong,  menuRepeat;

    pollSingleButton(btnPlus,  plusShort,  plusLong,  plusRepeat);
    pollSingleButton(btnMinus, minusShort, minusLong, minusRepeat);
    pollSingleButton(btnMenu,  menuShort,  menuLong,  menuRepeat);

    // Process MENU button actions (short press toggles edit mode; long press toggles system enable)
    if (menuShort || menuLong) {
        processMenu(menuShort, menuLong);
    }

    // Process PLUS button (+0.5 C step on short press, accelerated repeat on hold)
    if (plusShort || plusLong || plusRepeat) {
        currentMenuMode    = MODE_EDIT_SETPOINT;
        lastMenuActivityMs = millis();
        updateSetpoint(+SETPOINT_STEP_C, true);
    }

    // Process MINUS button (-0.5 C step on short press, accelerated repeat on hold)
    if (minusShort || minusLong || minusRepeat) {
        currentMenuMode    = MODE_EDIT_SETPOINT;
        lastMenuActivityMs = millis();
        updateSetpoint(-SETPOINT_STEP_C, true);
    }

    // Auto-confirm and exit edit mode after inactivity timeout
    if (currentMenuMode == MODE_EDIT_SETPOINT &&
        (millis() - lastMenuActivityMs >= MENU_EDIT_TIMEOUT_MS)) {
        currentMenuMode = MODE_NORMAL_VIEW;
        showTemporaryBanner("SETPOINT SAVED", 1500);
        if (nvsSavePending) {
            saveSettings();
        }
        displayDirty = true;
    }
}

void processMenu(bool menuShortPress, bool menuLongPress) {
    lastMenuActivityMs = millis();

    if (menuLongPress) {
        // Long press on MENU toggles local Heating System Enable/Disable
        heatingSystemEnabled = !heatingSystemEnabled;
        currentMenuMode      = MODE_NORMAL_VIEW;

        if (!heatingSystemEnabled) {
            setPhysicalRelayOutput(false);
            showTemporaryBanner("HEATING DISABLED", 2000);
            Serial.println(F("[UI] Local MENU long-press: Heating System DISABLED (Relay OFF)."));
        } else {
            // Reinitialize safely with relay OFF first, then evaluate hysteresis
            setPhysicalRelayOutput(false);
            controlHeatingRelay();
            showTemporaryBanner("HEATING ENABLED", 2000);
            Serial.println(F("[UI] Local MENU long-press: Heating System ENABLED."));
        }

        // Flag for NVS storage and sync with Blynk
        nvsSavePending       = true;
        nvsChangeTimestampMs = millis();
        if (!Blynk.connected()) {
            localModifiedOffline = true;
        } else {
            Blynk.virtualWrite(VPIN_SYSTEM_ENABLE, heatingSystemEnabled ? 1 : 0);
            Blynk.virtualWrite(VPIN_RELAY_STATE,   heaterRelayState ? 1 : 0);
        }
        displayDirty = true;
        return;
    }

    if (menuShortPress) {
        if (currentMenuMode == MODE_NORMAL_VIEW) {
            currentMenuMode = MODE_EDIT_SETPOINT;
            Serial.println(F("[UI] Entered Setpoint Adjustment Mode."));
        } else {
            currentMenuMode = MODE_NORMAL_VIEW;
            showTemporaryBanner("SETPOINT CONFIRMED", 1500);
            if (nvsSavePending) {
                saveSettings();
            }
            Serial.printf("[UI] Confirmed Setpoint: %.1f C\n", tempSetpointC);
        }
        displayDirty = true;
    }
}

void updateSetpoint(float deltaC, bool fromLocalButton) {
    float newSetpoint = clampAndSnapSetpoint(tempSetpointC + deltaC);

    if (fabsf(newSetpoint - tempSetpointC) < 0.01f) {
        displayDirty = true;
        return;
    }

    tempSetpointC = newSetpoint;
    calculateThresholds();
    controlHeatingRelay();

    nvsSavePending       = true;
    nvsChangeTimestampMs = millis();
    displayDirty         = true;

    Serial.printf("[SETPOINT] Updated to %.1f C (T_LOW=%.1f C, T_HIGH=%.1f C)\n",
                  tempSetpointC, thresholdLowC, thresholdHighC);

    if (fromLocalButton) {
        if (blynkCredentialsValid && Blynk.connected()) {
            Blynk.virtualWrite(VPIN_TEMP_SETPOINT,  tempSetpointC);
            Blynk.virtualWrite(VPIN_THRESHOLD_LOW,  thresholdLowC);
            Blynk.virtualWrite(VPIN_THRESHOLD_HIGH, thresholdHighC);
            Blynk.virtualWrite(VPIN_RELAY_STATE,    heaterRelayState ? 1 : 0);
        } else {
            localModifiedOffline = true;
        }
    }
}

// ============================================================================
// MODULE 4: MANDATORY ASYMMETRIC HYSTERESIS HEATING CONTROLLER (SECTION 9)
// ============================================================================

void calculateThresholds() {
    // Mandatory Asymmetric Offsets:
    // T_HIGH = T_SET + 2.0 C
    // T_LOW  = T_SET - 4.0 C
    thresholdHighC = tempSetpointC + HYSTERESIS_HIGH_OFFSET;
    thresholdLowC  = tempSetpointC - HYSTERESIS_LOW_OFFSET;
}

void controlHeatingRelay() {
    // Safety Gate 1: Never energize relay if sensor is unvalidated or faulted
    if (!sensorValidated || currentFault != FAULT_NONE) {
        if (heaterRelayState) {
            setPhysicalRelayOutput(false);
        }
        return;
    }

    // Safety Gate 2: Never energize relay if Heating System is disabled (locally or remotely)
    if (!heatingSystemEnabled) {
        if (heaterRelayState) {
            setPhysicalRelayOutput(false);
        }
        return;
    }

    // Mandatory State-Based Asymmetric Hysteresis Logic:
    // - Turn ON at or below T_LOW (T_SET - 4.0 C)
    // - Turn OFF at or above T_HIGH (T_SET + 2.0 C)
    // - Strictly retain previous relay state when T_LOW < temperature < T_HIGH
    bool previousRelayState = heaterRelayState;

    if (currentTemperatureC <= thresholdLowC) {
        heaterRelayState = true;
    } else if (currentTemperatureC >= thresholdHighC) {
        heaterRelayState = false;
    } else {
        // Retain previous relay state inside the 6.0 C hysteresis band
    }

    setPhysicalRelayOutput(heaterRelayState);

    if (heaterRelayState != previousRelayState) {
        displayDirty = true;
        Serial.printf("[CONTROL] Relay transitioned to %s (Temp=%.2f C, T_LOW=%.1f C, T_HIGH=%.1f C)\n",
                      heaterRelayState ? "ON" : "OFF",
                      currentTemperatureC, thresholdLowC, thresholdHighC);

        if (blynkCredentialsValid && Blynk.connected()) {
            Blynk.virtualWrite(VPIN_RELAY_STATE, heaterRelayState ? 1 : 0);
        }
    }
}

static void setPhysicalRelayOutput(bool turnOn) {
    heaterRelayState = turnOn;
    digitalWrite(RELAY_DRIVER_PIN, turnOn ? RELAY_PIN_ON_STATE : RELAY_PIN_OFF_STATE);
}

// ============================================================================
// MODULE 5: BLYNK IoT COMMAND PROCESSING, SYNC & TELEMETRY (SECTIONS 10-12)
// ============================================================================

void processBlynkCommands() {
    // 1. Handle remote setpoint slider change (V1)
    if (pendingRemoteSetpoint) {
        pendingRemoteSetpoint = false;

        float validatedSetpoint = clampAndSnapSetpoint(incomingRemoteSetpoint);
        tempSetpointC           = validatedSetpoint;
        localModifiedOffline    = false;

        calculateThresholds();
        controlHeatingRelay();
        saveSettings(); // Immediately persist confirmed remote change to NVS

        showTemporaryBanner("BLYNK SETPOINT", 1500);
        displayDirty = true;

        Serial.printf("[BLYNK] Remote Setpoint Accepted: %.1f C (T_LOW=%.1f C, T_HIGH=%.1f C)\n",
                      tempSetpointC, thresholdLowC, thresholdHighC);

        if (Blynk.connected()) {
            // Echo back the clamped/accepted setpoint and updated thresholds
            Blynk.virtualWrite(VPIN_TEMP_SETPOINT,  tempSetpointC);
            Blynk.virtualWrite(VPIN_THRESHOLD_LOW,  thresholdLowC);
            Blynk.virtualWrite(VPIN_THRESHOLD_HIGH, thresholdHighC);
            Blynk.virtualWrite(VPIN_RELAY_STATE,    heaterRelayState ? 1 : 0);
        }
    }

    // 2. Handle remote heating system ON/OFF switch (V2)
    if (pendingRemoteEnable) {
        pendingRemoteEnable  = false;
        localModifiedOffline = false;

        if (!incomingRemoteEnable) {
            // Remote OFF: Immediately force relay OFF and disable automatic heating
            heatingSystemEnabled = false;
            setPhysicalRelayOutput(false);
            showTemporaryBanner("REMOTE HEAT: OFF", 2000);
            Serial.println(F("[BLYNK] Remote Command: Heating System DISABLED. Relay forced OFF."));
        } else {
            // Remote ON: Safely reinitialize with relay OFF, then evaluate hysteresis
            heatingSystemEnabled = true;
            setPhysicalRelayOutput(false);
            controlHeatingRelay();
            showTemporaryBanner("REMOTE HEAT: ON", 2000);
            Serial.println(F("[BLYNK] Remote Command: Heating System ENABLED (Hysteresis Active)."));
        }

        saveSettings();
        displayDirty = true;

        if (Blynk.connected()) {
            Blynk.virtualWrite(VPIN_SYSTEM_ENABLE, heatingSystemEnabled ? 1 : 0);
            Blynk.virtualWrite(VPIN_RELAY_STATE,   heaterRelayState ? 1 : 0);
        }
    }
}

void syncBlynkState() {
    Serial.println(F("[BLYNK] Connected to Blynk Cloud. Running state reconciliation..."));
    isSyncingState = true;

    if (localModifiedOffline) {
        // Local physical buttons modified settings while offline -> Local is authoritative
        Serial.println(F("[SYNC] Local settings modified while offline; pushing local state to Blynk."));
        localModifiedOffline = false;
        saveSettings();
        Blynk.virtualWrite(VPIN_TEMP_SETPOINT,  tempSetpointC);
        Blynk.virtualWrite(VPIN_SYSTEM_ENABLE,  heatingSystemEnabled ? 1 : 0);
    } else {
        // Request latest server values for V1 and V2
        Blynk.syncVirtual(VPIN_TEMP_SETPOINT, VPIN_SYSTEM_ENABLE);
    }

    // Always publish actual physical telemetry and thresholds on connection
    sendBlynkTelemetry();
    isSyncingState = false;
    displayDirty   = true;
}

void sendBlynkTelemetry() {
    if (!blynkCredentialsValid || !Blynk.connected()) {
        return;
    }

    if (sensorValidated && currentFault == FAULT_NONE) {
        Blynk.virtualWrite(VPIN_CURRENT_TEMP, currentTemperatureC);
    }
    Blynk.virtualWrite(VPIN_TEMP_SETPOINT,  tempSetpointC);
    Blynk.virtualWrite(VPIN_SYSTEM_ENABLE,  heatingSystemEnabled ? 1 : 0);
    Blynk.virtualWrite(VPIN_RELAY_STATE,    heaterRelayState ? 1 : 0);
    Blynk.virtualWrite(VPIN_SENSOR_STATUS,  getFaultDescription(currentFault));
    Blynk.virtualWrite(VPIN_CONN_STATUS,    "ONLINE (WIFI+BLYNK)");
    Blynk.virtualWrite(VPIN_THRESHOLD_LOW,  thresholdLowC);
    Blynk.virtualWrite(VPIN_THRESHOLD_HIGH, thresholdHighC);

    lastReportedFault = currentFault;
}

// ============================================================================
// MODULE 6: NON-VOLATILE SETTINGS STORAGE (ESP32 NVS PREFERENCES)
// ============================================================================

void loadSettings() {
    if (!preferences.begin("thermostat", true)) { // Read-only mode
        Serial.println(F("[NVS] No existing namespace found; using safe factory defaults."));
        tempSetpointC          = SETPOINT_DEFAULT_C;
        heatingSystemEnabled   = true;
        tempCalibrationOffsetC = DEFAULT_TEMP_OFFSET_C;
        localModifiedOffline   = false;
        return;
    }

    float storedSetpoint = preferences.getFloat("setpoint", SETPOINT_DEFAULT_C);
    bool  storedEnable   = preferences.getBool("sys_en",    true);
    float storedOffset   = preferences.getFloat("cal_ofs",  DEFAULT_TEMP_OFFSET_C);
    bool  storedOffline  = preferences.getBool("dirty_off", false);
    preferences.end();

    // Validate stored values and apply safe defaults if corrupted
    if (isnan(storedSetpoint) || storedSetpoint < SETPOINT_MIN_C || storedSetpoint > SETPOINT_MAX_C) {
        tempSetpointC = SETPOINT_DEFAULT_C;
    } else {
        tempSetpointC = clampAndSnapSetpoint(storedSetpoint);
    }

    if (isnan(storedOffset) || storedOffset < -10.0f || storedOffset > 10.0f) {
        tempCalibrationOffsetC = DEFAULT_TEMP_OFFSET_C;
    } else {
        tempCalibrationOffsetC = storedOffset;
    }

    heatingSystemEnabled = storedEnable;
    localModifiedOffline = storedOffline;

    // CRITICAL SAFETY RULE: Never restore relay ON state from NVS. Relay starts OFF.
    setPhysicalRelayOutput(false);
}

void saveSettings() {
    nvsSavePending = false;

    if (!preferences.begin("thermostat", false)) { // Read-write mode
        Serial.println(F("[NVS] ERROR: Failed to open NVS namespace for writing!"));
        return;
    }

    // Only write keys that actually changed to preserve flash endurance
    float curStoredSetpoint = preferences.getFloat("setpoint", -999.0f);
    if (fabsf(curStoredSetpoint - tempSetpointC) > 0.01f) {
        preferences.putFloat("setpoint", tempSetpointC);
    }

    bool curStoredEnable = preferences.getBool("sys_en", !heatingSystemEnabled);
    if (curStoredEnable != heatingSystemEnabled) {
        preferences.putBool("sys_en", heatingSystemEnabled);
    }

    float curStoredOffset = preferences.getFloat("cal_ofs", -999.0f);
    if (fabsf(curStoredOffset - tempCalibrationOffsetC) > 0.01f) {
        preferences.putFloat("cal_ofs", tempCalibrationOffsetC);
    }

    bool curStoredOffline = preferences.getBool("dirty_off", !localModifiedOffline);
    if (curStoredOffline != localModifiedOffline) {
        preferences.putBool("dirty_off", localModifiedOffline);
    }

    preferences.end();
    Serial.printf("[NVS] Settings saved (Setpoint=%.1f C, Enabled=%d, OfflineDirty=%d)\n",
                  tempSetpointC, heatingSystemEnabled ? 1 : 0, localModifiedOffline ? 1 : 0);
}

// ============================================================================
// MODULE 7: SSD1306 128x64 OLED USER INTERFACE (SECTION 7)
// ============================================================================

void updateDisplay() {
    if (!oledInitialized) {
        return;
    }

    uint32_t nowMs        = millis();
    bool     wifiConn     = (WiFi.status() == WL_CONNECTED);
    bool     blynkConn    = (wifiConn && blynkCredentialsValid && Blynk.connected());
    bool     bannerActive = (nowMs < statusBannerUntilMs);

    // Check if any displayed parameter has meaningfully changed
    if (!displayDirty &&
        fabsf(currentTemperatureC - dispLastTempC) < 0.05f &&
        fabsf(tempSetpointC - dispLastSetpointC) < 0.05f &&
        heatingSystemEnabled == dispLastHeatingEn &&
        heaterRelayState == dispLastRelayState &&
        wifiConn == dispLastWifiConn &&
        blynkConn == dispLastBlynkConn &&
        currentFault == dispLastFault &&
        currentMenuMode == dispLastMenuMode &&
        bannerActive == dispLastBannerActive) {
        return;
    }

    if (nowMs - lastDisplayUpdateMs < OLED_REFRESH_MIN_MS) {
        return;
    }
    lastDisplayUpdateMs = nowMs;
    displayDirty        = false;

    // Update shadow cache
    dispLastTempC        = currentTemperatureC;
    dispLastSetpointC    = tempSetpointC;
    dispLastHeatingEn    = heatingSystemEnabled;
    dispLastRelayState   = heaterRelayState;
    dispLastWifiConn     = wifiConn;
    dispLastBlynkConn    = blynkConn;
    dispLastFault        = currentFault;
    dispLastMenuMode     = currentMenuMode;
    dispLastBannerActive = bannerActive;

    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);

    // ------------------------------------------------------------------------
    // TOP HEADER BAR (Y = 0..10): Title & Setpoint Edit Mode Indicator
    // ------------------------------------------------------------------------
    display.setTextSize(1);
    display.setCursor(0, 1);
    if (currentMenuMode == MODE_EDIT_SETPOINT) {
        display.fillRect(0, 0, 128, 10, SSD1306_WHITE);
        display.setTextColor(SSD1306_BLACK);
        display.setCursor(8, 1);
        display.print(F(">> EDIT SETPOINT <<"));
        display.setTextColor(SSD1306_WHITE);
    } else if (bannerActive) {
        display.fillRect(0, 0, 128, 10, SSD1306_WHITE);
        display.setTextColor(SSD1306_BLACK);
        display.setCursor(4, 1);
        display.print(statusBannerText);
        display.setTextColor(SSD1306_WHITE);
    } else {
        display.print(F("SMART THERMOSTAT"));
        display.drawFastHLine(0, 10, 128, SSD1306_WHITE);
    }

    // ------------------------------------------------------------------------
    // MIDDLE REGION (Y = 13..39): Current Temperature OR Sensor Fault Alert
    // ------------------------------------------------------------------------
    if (currentFault != FAULT_NONE) {
        display.drawRect(0, 12, 128, 28, SSD1306_WHITE);
        display.setTextSize(1);
        display.setCursor(6, 15);
        display.print(F("! SENSOR FAULT !"));
        display.setCursor(6, 27);
        display.print(getFaultDescription(currentFault));
    } else {
        // Large Current Temperature Readout
        display.setTextSize(2);
        display.setCursor(4, 14);
        char tempBuf[12];
        snprintf(tempBuf, sizeof(tempBuf), "%5.1f", currentTemperatureC);
        display.print(tempBuf);
        display.setTextSize(1);
        display.print(F(" o"));
        display.setTextSize(2);
        display.print(F("C"));

        // Right-side Hysteresis Band Mini-Summary
        display.setTextSize(1);
        display.setCursor(92, 14);
        display.printf("H:%.0f", thresholdHighC);
        display.setCursor(92, 23);
        display.printf("L:%.0f", thresholdLowC);
    }

    // ------------------------------------------------------------------------
    // SETPOINT ROW (Y = 34..43)
    // ------------------------------------------------------------------------
    display.setTextSize(1);
    display.setCursor(0, 34);
    if (currentMenuMode == MODE_EDIT_SETPOINT) {
        display.printf("SET: [ %.1f C ] +/-", tempSetpointC);
    } else {
        display.printf("SET: %.1f C  (CURRENT)", tempSetpointC);
    }

    display.drawFastHLine(0, 44, 128, SSD1306_WHITE);

    // ------------------------------------------------------------------------
    // BOTTOM STATUS BAR (Y = 46..63): Heating, Relay, Wi-Fi & Blynk Status
    // ------------------------------------------------------------------------
    display.setCursor(0, 46);
    display.printf("HEATING: %-3s RELAY: %-3s",
                   heatingSystemEnabled ? "ON" : "OFF",
                   heaterRelayState     ? "ON" : "OFF");

    display.setCursor(0, 56);
    if (blynkConn) {
        display.print(F("WIFI:OK   BLYNK:ONLINE"));
    } else if (wifiConn) {
        display.print(F("WIFI:OK   BLYNK:RETRY"));
    } else {
        display.print(F("WIFI:OFF  LOCAL MODE"));
    }

    display.display();
}

// ============================================================================
// UTILITY FUNCTIONS
// ============================================================================

static float clampAndSnapSetpoint(float candidateC) {
    if (isnan(candidateC)) {
        return SETPOINT_DEFAULT_C;
    }
    // Snap to nearest 0.5 C increment
    float snapped = roundf(candidateC / SETPOINT_STEP_C) * SETPOINT_STEP_C;
    if (snapped < SETPOINT_MIN_C) {
        snapped = SETPOINT_MIN_C;
    }
    if (snapped > SETPOINT_MAX_C) {
        snapped = SETPOINT_MAX_C;
    }
    return snapped;
}

static const char* getFaultDescription(SensorFaultCode fault) {
    switch (fault) {
        case FAULT_NONE:             return "NORMAL";
        case FAULT_OPEN_CIRCUIT:     return "ERR: NTC DISCONNECTED";
        case FAULT_SHORT_CIRCUIT:    return "ERR: NTC SHORTED";
        case FAULT_IMPOSSIBLE_RES:   return "ERR: INVALID OHMS";
        case FAULT_IMPLAUSIBLE_TEMP: return "ERR: TEMP OUT OF RANGE";
        case FAULT_ABNORMAL_STEP:    return "ERR: SUDDEN TEMP JUMP";
        default:                     return "ERR: SENSOR FAULT";
    }
}

static void showTemporaryBanner(const char* message, uint32_t durationMs) {
    strncpy(statusBannerText, message, sizeof(statusBannerText) - 1);
    statusBannerText[sizeof(statusBannerText) - 1] = '\0';
    statusBannerUntilMs = millis() + durationMs;
    displayDirty        = true;
}
