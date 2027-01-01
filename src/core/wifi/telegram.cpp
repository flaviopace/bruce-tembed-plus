#include "telegram.h"
#include "core/display.h"
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <atomic>
#include <globals.h>

#define TELEGRAM_QUEUE 10 // messages waiting for the WiFi: then the oldest is dropped
#define TELEGRAM_TEXT 224
#define TELEGRAM_TIMEOUT_MS 8000
#define TELEGRAM_TRIES 5
#define TELEGRAM_RETRY_MS 30000
#define TELEGRAM_STACK 10240 // the encrypted connection needs most of it

// The certificate authorities that come with the framework: the key of the bot goes only to Telegram.
extern const uint8_t ca_bundle_start[] asm("_binary_x509_crt_bundle_start");
extern const uint8_t ca_bundle_end[] asm("_binary_x509_crt_bundle_end");

static QueueHandle_t box = NULL;
static std::atomic<bool> running{false};

bool telegramConfigured() { return !bruceConfig.telegramToken.isEmpty() && !bruceConfig.telegramChat.isEmpty(); }

String telegramSignal(int rssi) {
    const char *quality = rssi >= -50 ? "strong" : rssi >= -65 ? "good" : "weak";
    return String("Signal ") + quality + " (" + String(rssi) + " dBm)";
}

// Returns the HTTP status, or a negative number without an answer.
static int telegram_send(const String &text) {
    WiFiClientSecure client;
    client.setCACertBundle(ca_bundle_start, ca_bundle_end - ca_bundle_start);
    HTTPClient http;
    http.setConnectTimeout(TELEGRAM_TIMEOUT_MS);
    http.setTimeout(TELEGRAM_TIMEOUT_MS);
    http.setReuse(false);
    if (!http.begin(client, "https://api.telegram.org/bot" + bruceConfig.telegramToken + "/sendMessage")) return -1;
    http.addHeader("Content-Type", "application/json");
    JsonDocument message;
    message["chat_id"] = bruceConfig.telegramChat;
    message["text"] = text;
    String body;
    serializeJson(message, body);
    const int status = http.POST(body);
    http.end();
    return status;
}

static void telegram_task(void *) {
    char line[TELEGRAM_TEXT];
    while (true) {
        String text;
        while (xQueueReceive(box, line, 0) == pdTRUE) text += (text.isEmpty() ? "" : "\n\n") + String(line);
        if (text.isEmpty()) {
            running = false;
            // A message queued in between has found the task still running: go on.
            if (uxQueueMessagesWaiting(box) == 0 || running.exchange(true)) break;
            continue;
        }
        for (int tries = 1; tries <= TELEGRAM_TRIES; tries++) {
            while (!WiFi.isConnected()) vTaskDelay(pdMS_TO_TICKS(1000));
            const unsigned long startedAt = millis();
            const int status = telegram_send(text);
            if (status == 200) {
                Serial.println("Telegram: sent in " + String(millis() - startedAt) + " ms");
                break;
            }
            Serial.println("Telegram: error " + String(status));
            // Refused, for example a wrong key: trying again does not help.
            if (status >= 400 && status < 500 && status != 429) break;
            vTaskDelay(pdMS_TO_TICKS(TELEGRAM_RETRY_MS));
        }
    }
    vTaskDelete(NULL);
}

void telegramNotify(const String &text) {
    if (!bruceConfig.telegram || !telegramConfigured()) return;
    if (box == NULL) box = xQueueCreate(TELEGRAM_QUEUE, TELEGRAM_TEXT);
    if (box == NULL) return;
    char line[TELEGRAM_TEXT];
    if (uxQueueSpacesAvailable(box) == 0) xQueueReceive(box, line, 0); // drops the oldest
    strlcpy(line, text.c_str(), sizeof(line));
    xQueueSend(box, line, 0);
    if (running.exchange(true)) return;
    // On the core of the WiFi, with the lowest priority: the radio tools run on the other one.
    if (xTaskCreatePinnedToCore(telegram_task, "telegram", TELEGRAM_STACK, NULL, 1, NULL, 0) != pdPASS) {
        running = false;
        Serial.println("Telegram: not enough memory");
    }
}

void telegramTest() {
    if (!telegramConfigured()) {
        displayError("Set it up from the PC", true);
        return;
    }
    if (!WiFi.isConnected()) {
        displayError("Connect to WiFi first", true);
        return;
    }
    displayTextLine("Sending..");
    const int status = telegram_send("T-Embed: test");
    Serial.println("Telegram: test " + String(status));
    if (status == 200) displaySuccess("Sent", true);
    else if (status == 401 || status == 404) displayError("Wrong bot key", true);
    else if (status == 400 || status == 403) displayError("Write to the bot first", true);
    else displayError("No answer (" + String(status) + ")", true);
}
