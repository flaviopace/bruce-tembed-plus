#include "rf_alert.h"
#include "core/display.h"
#include "core/led_control.h"
#include "core/settings.h"
#include <globals.h>

void RfAlert::found() {
    const bool dark = dimmer || isScreenOff;
    if (!active) {
        active = true;
        wasDark = dark;
        ledAlert(true);
        Serial.println("Alert: on");
    }
    foundAt = wokeAt = previousMillis = millis();
    if (dark) { // not wakeUpScreen(): its 200 ms pause could miss the signal
        isScreenOff = false;
        dimmer = false;
        getBrightness();
    }
}

void RfAlert::tick() {
    if (!active || millis() - foundAt < RF_ALERT_MS) return;
    const bool untouched = previousMillis == wokeAt;
    stop();
    if (wasDark && untouched) {
        dimmer = true;
        isScreenOff = true;
        turnOffDisplay();
    }
}

void RfAlert::stop() {
    if (!active) return;
    active = false;
    ledAlert(false);
    Serial.println("Alert: off after " + String(millis() - foundAt) + " ms");
}
