#ifndef __WIFI_AUTO_H__
#define __WIFI_AUTO_H__

// WiFi > Auto Connect: while the main menu is open, looks now and then for a saved network (for example the
// hotspot of a phone) and joins it. In between the WiFi is off, to spare the battery. Nothing happens inside
// the tools: they find the WiFi either connected or off.

// One short step, called by the loop of the main menu. Never waits.
void wifiAutoTick();
// The main menu is closing: drops a check that is not finished.
void wifiAutoStop();
// WiFi turned off by the user: no checks until the next connection made by hand, or a restart.
void wifiAutoPause();
// Auto Connect was just enabled: checks at once.
void wifiAutoResume();

#endif
