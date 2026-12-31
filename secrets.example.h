/**
 * @file secrets.example.h
 * @brief Template for private Wi-Fi and Blynk IoT credentials.
 *
 * INSTRUCTIONS:
 * 1. Copy this file to `secrets.h` in the same sketch folder.
 * 2. Replace the placeholder strings below with your actual Blynk Template ID,
 *    Template Name, Device Auth Token, and 2.4 GHz Wi-Fi credentials.
 * 3. Never commit `secrets.h` to public version control (.gitignore excludes it).
 */

#ifndef SECRETS_H
#define SECRETS_H

// Blynk IoT Template and Device Credentials (from Blynk Console -> Devices)
#define BLYNK_TEMPLATE_ID   "YOUR_TEMPLATE_ID"
#define BLYNK_TEMPLATE_NAME "ESP32-C3 Smart Thermostat"
#define BLYNK_AUTH_TOKEN    "YOUR_DEVICE_AUTH_TOKEN"

// 2.4 GHz Wi-Fi Network Credentials (ESP32-C3 supports 2.4 GHz 802.11 b/g/n only)
#define WIFI_SSID           "YOUR_WIFI_SSID"
#define WIFI_PASSWORD       "YOUR_WIFI_PASSWORD"

#endif // SECRETS_H
