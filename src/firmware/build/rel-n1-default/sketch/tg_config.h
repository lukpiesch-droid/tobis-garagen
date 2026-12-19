#line 1 "/home/claude/tobi/firmware/TobiGarage/tg_config.h"
// Garage Tobi – feste Einstellungen
#pragma once
#include <stdint.h>

#define TG_PRODUCT "tobi-garage"
#define TG_VERSION "13.3.6"
#define TG_FW_MARKER "TGFWID:tobi-garage:"

// Welcher ESP32? 1 = Haupttor, 2 = Nebentore (beim Bauen gesetzt)
#ifndef TG_NODE
#define TG_NODE 1
#endif

#define TG_GATES 4
#define TG_MAX_DEVICES 40
#define TG_MAX_CODES 20
#define TG_LOG_RAM 200

// WLAN-Zugangspunkt (Notweg) – Passwort wird bei der Einrichtung neu gesetzt
// Nur Nr. 1 sendet "Tobias" (192.168.4.1). Nr. 2 hat ein eigenes Notweg-WLAN "Tobias 2",
// ebenfalls 192.168.4.1, aber mit eigenem Adressbereich für die Handys (.100 statt .10). (Gemeinsames WLAN mit 20-dB-Umschaltung, V13.0.6, ist abgeschaltet: TG_STEER_DB 0)
#if TG_NODE == 2
#define TG_AP_SSID "Tobias"
#define TG_AP_IP 192, 168, 4, 1
#define TG_AP_LEASE 192, 168, 4, 100
#else
#define TG_AP_SSID "Tobias"
#define TG_AP_IP 192, 168, 4, 1
#define TG_AP_LEASE 192, 168, 4, 10
#endif
#define TG_STEER_DB 0
// Fernzugriff: EMQX Cloud Serverless (Deployment "tunnel-tor"), Geräte TLS 8883, Handy WSS 8084
#define TG_MQTT_HOST "c4b17aa1.aka.eu-central-1.emqxsl.com"
#define TG_MQTT_PORT 8883
#define TG_MQTT_WSS_PORT 8084
#define TG_AP_DEFAULT_PASS "garage-tobi"

// Internet-Update
#define TG_MANIFEST_URL "https://lukpiesch-droid.github.io/tobis-garagen/firmware/manifest.json"

// Zeitzone Italien/Deutschland
#define TG_TZ "CET-1CEST,M3.5.0,M10.5.0/3"

// Tore: Besitzer-ESP32 und Ausgang (low-aktiv)
struct GateDef {
  uint8_t node;
  uint8_t pin;
  const char* name;
};
static const GateDef TG_GATE_DEF[TG_GATES] = {
    {1, 26, "Haupttor"},
    {2, 27, "Werkzeuggarage"},
    {2, 23, "Magazin"},
    {2, 25, "Garage Manuela"},
};
// Neue Gäste dürfen standardmäßig alle Tore außer Garage Manuela
#define TG_GUEST_DEFAULT_GATES 0x07
#define TG_ALL_GATES 0x0F

// Erlaubte Eingänge für Endlagen-Sensoren (Kontakt "Tor zu" gegen GND, interner Pull-up)
static const int8_t TG_SENSOR_PINS[] = {4, 13, 14, 16, 17, 18, 19, 21, 22, 32, 33};

#define TG_PULSE_DEFAULT_MS 800
#define TG_LOCKOUT_MS 900
#define TG_RUN_DEFAULT_S 20
#define TG_PBKDF_ITER 20000
