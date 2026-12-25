#include "modbus_rtu.h"

namespace modbus {

uint16_t crc16(const uint8_t *data, size_t len) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (uint8_t bit = 0; bit < 8; bit++) {
      if (crc & 1) {
        crc = (crc >> 1) ^ 0xA001;
      } else {
        crc >>= 1;
      }
    }
  }
  return crc;
}

void appendCrc(uint8_t *frame, size_t lenWithoutCrc) {
  uint16_t crc = crc16(frame, lenWithoutCrc);
  frame[lenWithoutCrc] = (uint8_t)(crc & 0xFF);
  frame[lenWithoutCrc + 1] = (uint8_t)(crc >> 8);
}

bool checkCrc(const uint8_t *frame, size_t len) {
  if (len < 4) return false;
  uint16_t got = (uint16_t)frame[len - 2] | ((uint16_t)frame[len - 1] << 8);
  return crc16(frame, len - 2) == got;
}

void Master::begin(HardwareSerial *port, uint8_t unitId, uint32_t timeoutMs) {
  port_ = port;
  unitId_ = unitId;
  timeoutMs_ = timeoutMs;
  lastException_ = 0;
}

bool Master::exchange(const uint8_t *request, size_t requestLen, uint8_t *response,
                      size_t responseCapacity, size_t &responseLen) {
  responseLen = 0;
  lastException_ = 0;
  if (!port_) return false;

  while (port_->available()) port_->read();
  port_->write(request, requestLen);
  port_->flush();

  const uint32_t start = millis();
  size_t expected = 0;
  while ((uint32_t)(millis() - start) <= timeoutMs_) {
    while (port_->available() && responseLen < responseCapacity) {
      response[responseLen++] = (uint8_t)port_->read();
    }
    if (responseLen >= 3 && expected == 0) {
      if (response[1] & 0x80) {
        expected = 5;
      } else if (response[1] == 0x03 || response[1] == 0x04) {
        expected = 5u + response[2];
      } else {
        expected = 8;
      }
    }
    if (expected != 0 && responseLen >= expected) {
      responseLen = expected;
      break;
    }
    delay(0);
  }

  if (expected == 0 || responseLen < expected) return false;
  if (!checkCrc(response, responseLen)) return false;
  if (response[0] != unitId_) return false;
  if (response[1] & 0x80) {
    lastException_ = response[2];
    return false;
  }
  if (response[0] != request[0] || response[1] != request[1]) return false;
  return true;
}

bool Master::readHolding(uint16_t addr, uint16_t count, uint16_t *out) {
  if (!out || count == 0 || count > 125) return false;
  uint8_t req[8] = {unitId_, 0x03, (uint8_t)(addr >> 8), (uint8_t)addr,
                    (uint8_t)(count >> 8), (uint8_t)count, 0, 0};
  appendCrc(req, 6);
  uint8_t resp[260];
  size_t respLen = 0;
  if (!exchange(req, sizeof(req), resp, sizeof(resp), respLen)) return false;
  if (resp[1] != 0x03 || resp[2] != count * 2 || respLen != (size_t)(5 + count * 2)) {
    return false;
  }
  for (uint16_t i = 0; i < count; i++) {
    out[i] = ((uint16_t)resp[3 + i * 2] << 8) | resp[4 + i * 2];
  }
  return true;
}

bool Master::writeSingle(uint16_t addr, uint16_t value) {
  uint8_t req[8] = {unitId_, 0x06, (uint8_t)(addr >> 8), (uint8_t)addr,
                    (uint8_t)(value >> 8), (uint8_t)value, 0, 0};
  appendCrc(req, 6);
  uint8_t resp[16];
  size_t respLen = 0;
  if (!exchange(req, sizeof(req), resp, sizeof(resp), respLen)) return false;
  return respLen == 8 && memcmp(req, resp, 6) == 0;
}

bool Master::writeMultiple(uint16_t addr, const uint16_t *values, uint16_t count) {
  if (!values || count == 0 || count > 123) return false;
  uint8_t req[260];
  req[0] = unitId_;
  req[1] = 0x10;
  req[2] = (uint8_t)(addr >> 8);
  req[3] = (uint8_t)addr;
  req[4] = (uint8_t)(count >> 8);
  req[5] = (uint8_t)count;
  req[6] = (uint8_t)(count * 2);
  for (uint16_t i = 0; i < count; i++) {
    req[7 + i * 2] = (uint8_t)(values[i] >> 8);
    req[8 + i * 2] = (uint8_t)(values[i] & 0xFF);
  }
  const size_t bodyLen = 7 + count * 2;
  appendCrc(req, bodyLen);
  uint8_t resp[16];
  size_t respLen = 0;
  if (!exchange(req, bodyLen + 2, resp, sizeof(resp), respLen)) return false;
  return respLen == 8 && resp[0] == unitId_ && resp[1] == 0x10 &&
         resp[2] == req[2] && resp[3] == req[3] && resp[4] == req[4] &&
         resp[5] == req[5];
}

}  // namespace modbus
