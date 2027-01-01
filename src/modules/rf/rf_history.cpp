#include "rf_history.h"
#include "core/display.h"
#include "core/scrollableTextArea.h"
#include "core/utils.h"
#include "core/wifi/telegram.h"
#include <LittleFS.h>
#include <globals.h>

#define HISTORY_DIR "/BruceRF"
#define HISTORY_LAST HISTORY_DIR "/history_last.txt"
#define HISTORY_PREV HISTORY_DIR "/history_prev.txt"
#define HISTORY_MAX_LINES 200 // for each session, about 10 KB
#define HISTORY_SAME_MHZ 0.05f
#define HISTORY_BREAK_MS 600000 // silent for this long (10 min), then heard again: a new line
#define HISTORY_SIGNALS 16      // remembered at the same time, so that alternating ones do not repeat

static const char *historyTool = "";
static bool historyNew = true; // nothing written yet in this session
static int historyLines = 0;

// The signals of this session. A fixed transmitter is always on the air: it must not fill the file.
struct HeardSignal {
    float mhz = 0.f;
    int rssi = 0;
    unsigned long heardAt = 0;
    String notes; // what its lines already say, as "|CAME|RAW|"
};
static HeardSignal heard[HISTORY_SIGNALS];

static struct {
    bool pending = false;
    float mhz = 0.f;
    int rssi = 0;
    String when, range, protocol, details;
} entry;

// "~" when the clock was only restored at power on: the time spent off is missing.
String rf_history_time() {
    if (!clock_set) {
        const unsigned long s = millis() / 1000;
        char text[24];
        snprintf(text, sizeof(text), "on for %02lu:%02lu:%02lu", s / 3600, s / 60 % 60, s % 60);
        return text;
    }
#if defined(HAS_RTC)
    return String(timeStr);
#else
    return (clock_estimated ? "~" : "") + rtc.getTime("%d/%m %H:%M:%S");
#endif
}

void rf_history_begin(const char *tool) {
    rf_history_flush();
    historyTool = tool;
    historyNew = true;
    historyLines = 0;
    for (HeardSignal &signal : heard) signal = HeardSignal();
}

void rf_history_add(
    float mhz, int rssi, const String &range, const String &protocol, const String &details
) {
    HeardSignal *known = nullptr;
    HeardSignal *oldest = heard; // or a free one
    for (HeardSignal &signal : heard) {
        if (signal.mhz > 0 && fabsf(signal.mhz - mhz) < HISTORY_SAME_MHZ &&
            millis() - signal.heardAt < HISTORY_BREAK_MS) {
            known = &signal;
            break;
        }
        if (oldest->mhz > 0 && (signal.mhz <= 0 || signal.heardAt < oldest->heardAt)) oldest = &signal;
    }
    const bool isNew = known == nullptr;
    if (isNew) {
        known = oldest;
        *known = HeardSignal();
        known->mhz = mhz;
        known->notes = "|";
    }
    known->heardAt = millis();
    if (rssi != 0) known->rssi = rssi;

    // The likely real frequency of a harmonic ("* maybe ...") changes a little each time: noted once.
    const String note = (protocol.startsWith("*") ? String("*") : protocol) + "|";
    const bool isNoted = protocol.isEmpty() || known->notes.indexOf("|" + note) >= 0;
    if (!isNew && isNoted) return;
    if (!isNoted) known->notes += note;

    // Decoded after it was heard: completes the line, or adds one if that was already written.
    if (!isNew && entry.pending && entry.mhz == known->mhz) {
        entry.protocol = protocol;
        entry.details = details;
        return;
    }
    rf_history_flush();
    entry.mhz = known->mhz;
    entry.rssi = known->rssi;
    entry.when = rf_history_time();
    entry.range = range;
    entry.protocol = protocol;
    entry.details = details;
    entry.pending = true;
}

void rf_history_flush() {
    if (!entry.pending) return;
    entry.pending = false;
    if (historyLines >= HISTORY_MAX_LINES) return;

    if (historyNew) {
        if (!LittleFS.exists(HISTORY_DIR)) LittleFS.mkdir(HISTORY_DIR);
        if (LittleFS.exists(HISTORY_LAST)) {
            LittleFS.remove(HISTORY_PREV);
            LittleFS.rename(HISTORY_LAST, HISTORY_PREV);
        }
    }
    File file = LittleFS.open(HISTORY_LAST, historyNew ? FILE_WRITE : FILE_APPEND);
    if (!file) {
        Serial.println("History: cannot write");
        return;
    }
    historyNew = false;
    String line = entry.when + " " + historyTool + " " + String(entry.mhz, 2) + " MHz";
    if (entry.rssi != 0) line += " " + String(entry.rssi) + " dBm";
    if (!entry.protocol.isEmpty()) line += " " + entry.protocol;
    file.println(line);
    if (++historyLines == HISTORY_MAX_LINES) file.println("(full)");
    file.close();
    Serial.println("History: " + line);

    // The same signal is one line, so it is also one message.
    String message = String(strcmp(historyTool, "Scan") == 0 ? "Scan/copy" : "Frequency Finder") + ": " +
                     String(entry.mhz, 2) + " MHz\nRange: " + entry.range;
    if (entry.rssi != 0) message += "\n" + telegramSignal(entry.rssi);
    if (!entry.details.isEmpty()) message += "\n" + entry.details;
    else if (!entry.protocol.isEmpty()) message += "\n" + entry.protocol;
    telegramNotify(message + "\n" + entry.when);
}

static void history_section(ScrollableTextArea &area, const char *title, const char *path) {
    area.addLine(title);
    File file = LittleFS.exists(path) ? LittleFS.open(path, FILE_READ) : File();
    if (!file) {
        area.addLine("  nothing");
        return;
    }
    while (file.available()) {
        String line = file.readStringUntil('\n');
        line.trim();
        if (line.length()) area.addLine(line);
    }
    file.close();
}

void rf_history_show() {
    rf_history_flush();
    ScrollableTextArea area = ScrollableTextArea("RF HISTORY");
    history_section(area, "LAST SESSION", HISTORY_LAST);
    area.addLine("");
    history_section(area, "PREVIOUS SESSION", HISTORY_PREV);
    if (!clock_set || clock_estimated) {
        area.addLine("");
        area.addLine("Clock not exact: connect WiFi, or Config > Clock");
    }
    area.show();
}
