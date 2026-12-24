// Benchmark RS485 Modbus master for the second WiFi shield (COM71).
// Listens on USB CDC for simple line commands and transmits Modbus RTU on
// the onboard RS485 port (RX=5, TX=6, DE=4, 9600 8N1 by default).
//
//   R <unit> <addr> <count>      FC03 read
//   W <unit> <addr> <value>      FC06 write single
//   M <unit> <addr> <v1> <v2>..  FC16 write multiple
//   RAW <hex bytes>              send arbitrary frame
//   PING                         prints PONG
//
// Replies are printed as "RSP <hex>" or "RSP TIMEOUT".
#include <HardwareSerial.h>

static const int PIN_RX = 5;
static const int PIN_TX = 6;
static const int PIN_DE = 4;
static const uint32_t RS_BAUD = 9600;

uint16_t crc16(const uint8_t *d, size_t n) {
  uint16_t c = 0xFFFF;
  for (size_t i = 0; i < n; i++) {
    c ^= d[i];
    for (uint8_t b = 0; b < 8; b++) c = (c & 1) ? (c >> 1) ^ 0xA001 : (c >> 1);
  }
  return c;
}

void printHex(const uint8_t *d, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (d[i] < 16) Serial.print('0');
    Serial.print(d[i], HEX);
  }
}

void sendFrame(uint8_t *frame, size_t len, bool addCrc) {
  if (addCrc) {
    uint16_t c = crc16(frame, len);
    frame[len++] = c & 0xFF;
    frame[len++] = c >> 8;
  }
  while (Serial1.available()) Serial1.read();
  digitalWrite(PIN_DE, HIGH);
  delayMicroseconds(50);
  Serial1.write(frame, len);
  Serial1.flush();
  delayMicroseconds(80);
  digitalWrite(PIN_DE, LOW);
  while (Serial1.available()) Serial1.read(); // discard local echo

  uint8_t rsp[300];
  size_t n = 0;
  uint32_t start = millis();
  uint32_t lastByte = 0;
  while (millis() - start < 600) {
    while (Serial1.available() && n < sizeof(rsp)) {
      rsp[n++] = Serial1.read();
      lastByte = millis();
    }
    if (n > 0 && millis() - lastByte > 30) break;
    delay(1);
  }
  if (n == 0) {
    Serial.println("RSP TIMEOUT");
  } else {
    Serial.print("RSP ");
    printHex(rsp, n);
    Serial.println();
  }
}

int hexNibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

void handleLine(String line) {
  line.trim();
  if (line.length() == 0) return;
  if (line == "PING") { Serial.println("PONG"); return; }
  if (line.startsWith("RAW ")) {
    String hex = line.substring(4);
    uint8_t f[260];
    size_t p = 0;
    for (size_t i = 0; i + 1 < hex.length() && p < sizeof(f); i += 2) {
      int hi = hexNibble(hex[i]), lo = hexNibble(hex[i + 1]);
      if (hi < 0 || lo < 0) break;
      f[p++] = (hi << 4) | lo;
    }
    if (p) sendFrame(f, p, false);
    return;
  }

  char cmd = line[0];
  String rest = line.substring(1);
  rest.trim();
  if (cmd == 'R' && rest.length() > 0) {
    int unit, addr, count;
    if (sscanf(rest.c_str(), "%d %d %d", &unit, &addr, &count) == 3) {
      uint8_t f[8] = {(uint8_t)unit, 3, (uint8_t)(addr >> 8), (uint8_t)addr, (uint8_t)(count >> 8), (uint8_t)count};
      sendFrame(f, 6, true);
    } else Serial.println("ERR ARGS");
    return;
  }
  if (cmd == 'W' && rest.length() > 0) {
    int unit, addr, value;
    if (sscanf(rest.c_str(), "%d %d %d", &unit, &addr, &value) == 3) {
      uint8_t f[8] = {(uint8_t)unit, 6, (uint8_t)(addr >> 8), (uint8_t)addr, (uint8_t)(value >> 8), (uint8_t)value};
      sendFrame(f, 6, true);
    } else Serial.println("ERR ARGS");
    return;
  }
  if (cmd == 'M' && rest.length() > 0) {
    int vals[64];
    int n = 0;
    char *tok = strtok((char *)rest.c_str(), " ");
    while (tok && n < 64) { vals[n++] = atoi(tok); tok = strtok(nullptr, " "); }
    if (n >= 3) {
      int unit = vals[0], addr = vals[1], count = n - 2;
      uint8_t f[260];
      size_t p = 0;
      f[p++] = unit; f[p++] = 16; f[p++] = addr >> 8; f[p++] = addr & 0xFF;
      f[p++] = count >> 8; f[p++] = count & 0xFF; f[p++] = count * 2;
      for (int i = 0; i < count; i++) { f[p++] = vals[2 + i] >> 8; f[p++] = vals[2 + i] & 0xFF; }
      sendFrame(f, p, true);
    } else Serial.println("ERR ARGS");
    return;
  }
  Serial.println("ERR CMD");
}

void setup() {
  Serial.begin(115200);
  delay(300);
  pinMode(PIN_DE, OUTPUT);
  digitalWrite(PIN_DE, LOW);
  Serial1.begin(RS_BAUD, SERIAL_8N1, PIN_RX, PIN_TX);
  Serial.println("RS485 TEST MASTER READY");
}

void loop() {
  static String line;
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c == '\n') { handleLine(line); line = ""; }
    else if (line.length() < 200) line += c;
  }
}
