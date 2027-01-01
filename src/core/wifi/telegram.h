#ifndef __TELEGRAM_H__
#define __TELEGRAM_H__

#include <Arduino.h>

// RF > Config > Telegram: a message on the phone when a radio tool finds something, and when the board joins a
// WiFi. It goes only to the chat in the configuration. The key of the bot and the chat are stored only on the
// board: tools/telegram_setup.py writes them there.
// When the phone shares its live location in that chat, every message ends with the position and a map link. The
// board asks for it while sending and does not keep it.

// Key and chat are both set.
bool telegramConfigured();
// Queues a message and returns at once: a task sends it while the radio goes on working. Without WiFi it waits
// for the next connection; after a power off it is lost. Never put the code of a remote in `text`.
void telegramNotify(const String &text);
// "Signal good (-54 dBm)", for a radio signal. A remote held at about 1 m reads around -50.
String telegramSignal(int rssi);
// The next message says how to share the position, if the phone is not sharing it.
void telegramRemindPosition();
// Sends a message now and shows the result.
void telegramTest();

#endif
