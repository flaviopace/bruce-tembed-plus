#include "wifi_auto.h"
#include "core/display.h"
#include "webInterface.h"
#include "wifi_common.h"
#include <esp_wifi.h>
#include <globals.h>

#define AUTO_EVERY_MS 5000            // between two checks
#define AUTO_EVERY_SCREEN_OFF_MS 60000 // nobody is looking: spares the battery
#define AUTO_RETRY_MS 60000           // after a network that did not let us in
#define AUTO_CHANNEL_MIN_MS 20        // listening time on each channel. A phone answers within a few ms
#define AUTO_CHANNEL_MAX_MS 40
#define AUTO_SCAN_TIMEOUT_MS 4000
#define AUTO_CONNECT_TIMEOUT_MS 12000
#define AUTO_LOST_MS 10000 // out of range for this long: turns the WiFi off and goes back to checking

enum WifiAutoState { AUTO_IDLE, AUTO_SCANNING, AUTO_CONNECTING };
static volatile WifiAutoState state = AUTO_IDLE;
static volatile bool paused = false;
static unsigned long since = 0;     // start of the current state
static unsigned long waitMs = 2000; // after `since`, before the next check
static unsigned long lostAt = 0;
static unsigned long startMs = 0; // to turn the WiFi on
static bool timed = false;        // the cost of a check was printed

static void auto_off(unsigned long nextCheck) {
    if (state == AUTO_SCANNING) esp_wifi_scan_stop();
    WiFi.scanDelete();
    if (state == AUTO_CONNECTING) WiFi.disconnect(false, true);
    WiFi.mode(WIFI_OFF);
    state = AUTO_IDLE;
    since = millis();
    waitMs = nextCheck;
}

static unsigned long auto_every() { return isScreenOff ? AUTO_EVERY_SCREEN_OFF_MS : AUTO_EVERY_MS; }

// Joins the strongest saved network of the scan.
static bool auto_join(int networks) {
    int best = -1;
    for (int i = 0; i < networks; i++) {
        const String ssid = WiFi.SSID(i);
        if (!bruceConfig.hasWifiCredential(ssid)) continue;
        // Saved with a password but now open: not the same network.
        if (WiFi.encryptionType(i) == WIFI_AUTH_OPEN && !bruceConfig.getWifiPassword(ssid).isEmpty()) continue;
        if (best < 0 || WiFi.RSSI(i) > WiFi.RSSI(best)) best = i;
    }
    if (best < 0) return false;
    const String ssid = WiFi.SSID(best);
    const String password = bruceConfig.getWifiPassword(ssid);
    Serial.println("WiFi auto: joining " + ssid);
    WiFi.begin(ssid.c_str(), password.isEmpty() ? NULL : password.c_str(), WiFi.channel(best), WiFi.BSSID(best));
    return true;
}

void wifiAutoTick() {
    if (!bruceConfig.wifiAuto || paused) {
        if (state != AUTO_IDLE) auto_off(0);
        if (paused && WiFi.isConnected()) paused = false; // connected again by hand
        return;
    }
    const unsigned long elapsed = millis() - since;

    switch (state) {
        case AUTO_IDLE: {
            if (WiFi.isConnected()) {
                lostAt = 0;
                return;
            }
            const wifi_mode_t mode = WiFi.getMode();
            if (mode == WIFI_MODE_STA && !server) {
                // The hotspot was turned off, or a tool left the WiFi on.
                if (lostAt == 0) lostAt = millis();
                if (millis() - lostAt < AUTO_LOST_MS) return;
                Serial.println("WiFi auto: network lost");
                lostAt = 0;
                wifiDisconnect();
                drawStatusBar();
                since = millis();
                waitMs = auto_every();
                return;
            }
            lostAt = 0;
            if (mode != WIFI_MODE_NULL || elapsed < waitMs || bruceConfig.wifi.empty()) return;

            since = millis();
            WiFi.setScanActiveMinTime(AUTO_CHANNEL_MIN_MS);
            const int started = WiFi.scanNetworks(true, false, false, AUTO_CHANNEL_MAX_MS);
            WiFi.setScanActiveMinTime(100); // the default, for the tools
            startMs = millis() - since;
            state = AUTO_SCANNING;
            if (started == WIFI_SCAN_FAILED) {
                Serial.println("WiFi auto: cannot scan");
                auto_off(AUTO_RETRY_MS);
            }
            return;
        }
        case AUTO_SCANNING: {
            const int networks = WiFi.scanComplete();
            if (networks == WIFI_SCAN_RUNNING && elapsed < AUTO_SCAN_TIMEOUT_MS) return;
            if (networks > 0 && auto_join(networks)) {
                WiFi.scanDelete();
                state = AUTO_CONNECTING;
                since = millis();
                return;
            }
            const unsigned long scanned = millis();
            auto_off(auto_every());
            if (!timed) {
                timed = true;
                Serial.printf(
                    "WiFi auto: a check takes %lu ms, the menu waits %lu + %lu ms\n",
                    elapsed,
                    startMs,
                    millis() - scanned
                );
            }
            return;
        }
        case AUTO_CONNECTING:
            if (WiFi.isConnected()) {
                state = AUTO_IDLE;
                wifiConnectedInBackground();
                Serial.println("WiFi auto: connected");
                drawStatusBar();
            } else if (elapsed > AUTO_CONNECT_TIMEOUT_MS) {
                Serial.println("WiFi auto: cannot join");
                auto_off(AUTO_RETRY_MS);
            }
            return;
    }
}

void wifiAutoStop() {
    if (state != AUTO_IDLE) auto_off(auto_every());
}

void wifiAutoPause() {
    paused = true;
    // From the serial task: the main menu has to drop its check first.
    for (int i = 0; i < 100 && state != AUTO_IDLE; i++) vTaskDelay(pdMS_TO_TICKS(10));
}

void wifiAutoResume() {
    paused = false;
    waitMs = 0;
}
