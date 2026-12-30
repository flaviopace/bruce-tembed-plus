#include "rf_history.h"
#include "core/display.h"
#include "core/scrollableTextArea.h"
#include "core/utils.h"
#include <LittleFS.h>
#include <globals.h>

#define HISTORY_DIR "/BruceRF"
#define HISTORY_LAST HISTORY_DIR "/history_last.txt"
#define HISTORY_PREV HISTORY_DIR "/history_prev.txt"
#define HISTORY_MAX_LINES 200 // for each session, about 10 KB
#define HISTORY_SAME_MHZ 0.05f
#define HISTORY_BREAK_MS 10000 // heard again after this long: a new line

static const char *historyTool = "";
static bool historyNew = true; // nothing written yet in this session
static int historyLines = 0;

static struct {
    bool pending = false;
    float mhz = 0.f;
    int rssi = 0;
    unsigned long heardAt = 0;
    String when, protocol;
} entry;

// "~" when the clock was only restored at power on: the time spent off is missing.
static String history_time() {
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
    entry.mhz = 0.f;
}

void rf_history_add(float mhz, int rssi, const String &protocol) {
    const bool same = entry.mhz > 0 && fabsf(entry.mhz - mhz) < HISTORY_SAME_MHZ &&
                      millis() - entry.heardAt < HISTORY_BREAK_MS;
    if (same) {
        entry.heardAt = millis();
        // Decoded after it was heard: completes the line, or adds one if that was already written.
        if (protocol.isEmpty() || protocol == entry.protocol) return;
        entry.protocol = protocol;
        if (entry.pending) return;
        entry.when = history_time();
        entry.pending = true;
        return;
    }
    rf_history_flush();
    entry.mhz = mhz;
    entry.rssi = rssi;
    entry.heardAt = millis();
    entry.when = history_time();
    entry.protocol = protocol;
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
