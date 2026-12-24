#ifndef __RF_REMOTES_H__
#define __RF_REMOTES_H__

#include <Arduino.h>

// "My Remotes": the signals saved in /BruceRF, listed by name and sent with one click.
void rf_my_remotes();

// Turns a typed name into a safe file name, without extension. Empty when nothing is left.
String rf_remote_file_name(String name);

#endif
