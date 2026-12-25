#pragma once

#include <Arduino.h>
#include <HardwareSerial.h>

// Minimal, strict Modbus RTU frame helpers and master used for the fixed
// ESP32-C3 -> S32 link. Only the function codes needed by the shield are
// implemented: 03 (read holding), 06 (write single), 16 (write multiple).
namespace modbus {

uint16_t crc16(const uint8_t *data, size_t len);
void appendCrc(uint8_t *frame, size_t lenWithoutCrc);
bool checkCrc(const uint8_t *frame, size_t len);

enum Exception : uint8_t {
  EX_ILLEGAL_FUNCTION = 0x01,
  EX_ILLEGAL_ADDRESS = 0x02,
  EX_ILLEGAL_VALUE = 0x03,
  EX_SLAVE_FAILURE = 0x04,
  EX_SLAVE_BUSY = 0x06,
  EX_GATEWAY_FAILURE = 0x0B,
};

class Master {
 public:
  void begin(HardwareSerial *port, uint8_t unitId, uint32_t timeoutMs = 60);
  void setTimeoutMs(uint32_t timeoutMs) { timeoutMs_ = timeoutMs; }
  uint8_t unitId() const { return unitId_; }
  uint8_t lastException() const { return lastException_; }

  bool readHolding(uint16_t addr, uint16_t count, uint16_t *out);
  bool writeSingle(uint16_t addr, uint16_t value);
  bool writeMultiple(uint16_t addr, const uint16_t *values, uint16_t count);

 private:
  HardwareSerial *port_ = nullptr;
  uint8_t unitId_ = 1;
  uint32_t timeoutMs_ = 60;
  uint8_t lastException_ = 0;

  bool exchange(const uint8_t *request, size_t requestLen, uint8_t *response,
                size_t responseCapacity, size_t &responseLen);
};

}  // namespace modbus
