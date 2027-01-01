#ifndef __RF_HISTORY_H__
#define __RF_HISTORY_H__

#include <Arduino.h>

// What Frequency Finder and Scan/copy found, with the time, in two small files: the latest session and
// the one before. The older one is deleted only when a new session finds something.

// A tool was opened: its first signal starts a new file.
void rf_history_begin(const char *tool);
// Notes a signal in memory. The same frequency is one line until it stays silent for 10 minutes, even when
// other signals are heard in between. `rssi` 0 = unknown. `range` (what was being searched) and `details` are
// only for the message on the phone.
void rf_history_add(
    float mhz, int rssi, const String &range, const String &protocol = "", const String &details = ""
);
// Writes what was noted. Separate, because writing the flash while a signal is arriving could lose it.
void rf_history_flush();
// Date and time as in the history.
String rf_history_time();
// Shows both sessions on the screen.
void rf_history_show();

#endif
