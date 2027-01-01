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

#define POSITION_UPDATES 20      // latest messages of the chat to look at: a text may come after the position
#define POSITION_REMINDER "GPS is off. To see where you are: attach > Location > Share live location"
#define POSITION_LATE_MS 120000  // a message that waited longer for the WiFi: the phone may have moved since
#define POSITION_MAX_AGE_S 43200 // 12 hours: after that it says nothing about where the phone is


// The certificate authorities that come with the framework: the key of the bot goes only to Telegram.
extern const uint8_t ca_bundle_start[] asm("_binary_x509_crt_bundle_start");
extern const uint8_t ca_bundle_end[] asm("_binary_x509_crt_bundle_end");

struct Message {
    unsigned long at; // when it was queued
    char text[TELEGRAM_TEXT];
};

static QueueHandle_t box = NULL;
static std::atomic<bool> running{false};
static std::atomic<bool> remindPosition{true}; // the next message says when the phone does not share it

bool telegramConfigured() { return !bruceConfig.telegramToken.isEmpty() && !bruceConfig.telegramChat.isEmpty(); }

String telegramSignal(int rssi) {
    const char *quality = rssi >= -50 ? "strong" : rssi >= -65 ? "good" : "weak";
    return String("Signal ") + quality + " (" + String(rssi) + " dBm)";
}

// Where the phone is, when its owner shares the live location in the chat of the bot.
struct PhonePosition {
    double latitude = 0, longitude = 0;
    int accuracy = 0;     // meters, 0 = unknown
    long long at = 0;     // seconds since 1970, UTC. 0 = not shared
    long long liveUntil = 0; // the phone goes on updating it until then. 0 = it does not
};

// The newest position among the messages received by the bot. Only from `chat`: anybody can write to a bot.
static PhonePosition latest_position(const String &updates, const String &chat) {
    JsonDocument filter;
    for (const char *kind : {"message", "edited_message"}) {
        JsonObject wanted = filter["result"][0][kind].to<JsonObject>();
        wanted["chat"]["id"] = true;
        wanted["date"] = true;
        wanted["edit_date"] = true;
        for (const char *field : {"latitude", "longitude", "horizontal_accuracy", "live_period"})
            wanted["location"][field] = true;
    }
    PhonePosition best;
    JsonDocument doc;
    if (deserializeJson(doc, updates, DeserializationOption::Filter(filter))) return best;
    for (JsonObject update : doc["result"].as<JsonArray>()) {
        for (const char *kind : {"message", "edited_message"}) {
            JsonObject message = update[kind];
            if (message["location"].isNull() || message["chat"]["id"].as<String>() != chat) continue;
            // A live location is a message that the phone keeps editing.
            const long long at = message["edit_date"] | message["date"].as<long long>();
            if (at <= best.at) continue;
            best.latitude = message["location"]["latitude"];
            best.longitude = message["location"]["longitude"];
            best.accuracy = lroundf(message["location"]["horizontal_accuracy"] | 0.f);
            best.at = at;
            // Missing when the sharing was stopped, or for a position sent once.
            const long long period = message["location"]["live_period"] | 0LL;
            best.liveUntil = period > 0 ? message["date"].as<long long>() + period : 0;
        }
    }
    return best;
}

// "Fri, 01 Jan 2027 17:21:10 GMT", the date of an answer: the clock of the board may be wrong.
static long long http_date(const String &date) {
    int day, year, hour, minute, second;
    char name[4] = "";
    if (sscanf(date.c_str(), "%*[^,], %d %3s %d %d:%d:%d", &day, name, &year, &hour, &minute, &second) != 6) return 0;
    const char *months = "JanFebMarAprMayJunJulAugSepOctNovDec";
    const char *found = strstr(months, name);
    if (!found) return 0;
    const int month = (found - months) / 3 + 1;
    // Days since 1970: the year starts in March, so that the leap day is the last one.
    const int y = year - (month <= 2), m = (month + 9) % 12;
    const long long days = 365LL * y + y / 4 - y / 100 + y / 400 + (153 * m + 2) / 5 + day - 1 - 719468;
    return days * 86400 + hour * 3600 + minute * 60 + second;
}

// `late`: what the message is about happened a while ago.
static String position_text(const PhonePosition &phone, long long now, bool late) {
    if (phone.at == 0) return "";
    const long long age = now > phone.at ? now - phone.at : 0;
    if (now > 0 && age > POSITION_MAX_AGE_S) return "";
    String text = late ? "Position when sent: " : "Position: ";
    if (now <= 0) text += "last one shared";
    else if (age < 60) text += "now";
    else if (age < 3600) text += String((int)(age / 60)) + " min ago";
    else text += String((int)(age / 3600)) + " h ago";
    if (phone.accuracy > 0) text += ", +/- " + String(phone.accuracy) + " m";
    return text + "\nhttps://maps.google.com/?q=" + String(phone.latitude, 6) + "," + String(phone.longitude, 6);
}

// Adds where the phone is, when it is shared, or once how to share it. Nothing of it is stored or printed.
static String with_position(HTTPClient &http, WiFiClientSecure &client, const String &api, const String &text, bool late) {
    if (!http.begin(client, api + "/getUpdates?offset=-" + String(POSITION_UPDATES))) return text;
    const char *wanted[] = {"Date"};
    http.collectHeaders(wanted, 1);
    String position;
    if (http.GET() == 200) {
        const String updates = http.getString();
        const PhonePosition phone = latest_position(updates, bruceConfig.telegramChat);
        const long long now = http_date(http.header("Date"));
        position = position_text(phone, now, late);
        if (phone.liveUntil > now) remindPosition = true; // for when it ends
        else if (remindPosition.exchange(false))
            position += String(position.isEmpty() ? "" : "\n") + POSITION_REMINDER;
    }
    http.end();
    return position.isEmpty() ? text : text + "\n" + position;
}

// Returns the HTTP status, or a negative number without an answer.
static int telegram_send(const String &text, bool late = false) {
    WiFiClientSecure client;
    client.setCACertBundle(ca_bundle_start, ca_bundle_end - ca_bundle_start);
    HTTPClient http;
    http.setConnectTimeout(TELEGRAM_TIMEOUT_MS);
    http.setTimeout(TELEGRAM_TIMEOUT_MS);
    http.setReuse(true); // one encrypted connection for both requests
    const String api = "https://api.telegram.org/bot" + bruceConfig.telegramToken;
    JsonDocument message;
    message["chat_id"] = bruceConfig.telegramChat;
    message["text"] = with_position(http, client, api, text, late);
    String body;
    serializeJson(message, body);
    if (!http.begin(client, api + "/sendMessage")) return -1;
    http.addHeader("Content-Type", "application/json");
    const int status = http.POST(body);
    http.end();
    client.stop();
    return status;
}

static void telegram_task(void *) {
    Message message;
    while (true) {
        String text;
        unsigned long oldest = 0;
        while (xQueueReceive(box, &message, 0) == pdTRUE) {
            if (text.isEmpty()) oldest = message.at;
            else text += "\n\n";
            text += message.text;
        }
        if (text.isEmpty()) {
            running = false;
            // A message queued in between has found the task still running: go on.
            if (uxQueueMessagesWaiting(box) == 0 || running.exchange(true)) break;
            continue;
        }
        for (int tries = 1; tries <= TELEGRAM_TRIES; tries++) {
            while (!WiFi.isConnected()) vTaskDelay(pdMS_TO_TICKS(1000));
            const unsigned long startedAt = millis();
            const int status = telegram_send(text, startedAt - oldest > POSITION_LATE_MS);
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
    if (box == NULL) box = xQueueCreate(TELEGRAM_QUEUE, sizeof(Message));
    if (box == NULL) return;
    Message message;
    if (uxQueueSpacesAvailable(box) == 0) xQueueReceive(box, &message, 0); // drops the oldest
    message.at = millis();
    strlcpy(message.text, text.c_str(), sizeof(message.text));
    xQueueSend(box, &message, 0);
    if (running.exchange(true)) return;
    // On the core of the WiFi, with the lowest priority: the radio tools run on the other one.
    if (xTaskCreatePinnedToCore(telegram_task, "telegram", TELEGRAM_STACK, NULL, 1, NULL, 0) != pdPASS) {
        running = false;
        Serial.println("Telegram: not enough memory");
    }
}

void telegramRemindPosition() { remindPosition = true; }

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
    telegramRemindPosition();
    const int status = telegram_send("T-Embed: test");
    Serial.println("Telegram: test " + String(status));
    if (status == 200) displaySuccess("Sent", true);
    else if (status == 401 || status == 404) displayError("Wrong bot key", true);
    else if (status == 400 || status == 403) displayError("Write to the bot first", true);
    else displayError("No answer (" + String(status) + ")", true);
}
