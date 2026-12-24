#ifndef __CLIENTS_H__
#define __CLIENTS_H__

#include <WiFi.h>

void telnet_setup();

#if !defined(FORK_SLIM)
void ssh_setup(String host = "");

void ssh_loop(void *pvParameters);
#endif

char *stringTochar(const String &s);

#endif
