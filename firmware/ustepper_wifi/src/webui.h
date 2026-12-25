#pragma once

#include <Arduino.h>

void webBegin();
void webLoop();
bool webHasClients();
void webBroadcastStatus(const String &json);
void webBroadcastError(const String &message);
void webBroadcastRelease(const String &message);
