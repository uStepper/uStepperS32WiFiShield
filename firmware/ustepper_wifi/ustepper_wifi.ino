// uStepper S32 WiFi Shield - unified browser GUI and RS485 Modbus gateway.
// Everything (including the web application) is linked into one firmware
// image; user settings and recordings live in the separate data partition.
#include "src/app.h"
#include "src/config.h"

void setup() { appBegin(); }
void loop() { appLoop(); }
