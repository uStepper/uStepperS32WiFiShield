#pragma once

#include <Arduino.h>
#include <HardwareSerial.h>

#include "modbus_rtu.h"

namespace s32 {

// Holding register addresses (standard profile + extended profile).
enum Reg : uint16_t {
  REG_ANGLE = 0,
  REG_DRIVER_RPM = 2,
  REG_ENCODER_RPM = 4,
  REG_MOTOR_STATE = 6,
  REG_STALL = 7,
  REG_TARGET_ANGLE = 8,
  REG_TARGET_RPM = 10,
  REG_REL_STEPS = 12,
  REG_REL_ANGLE = 14,
  REG_BRAKE_MODE = 16,
  REG_OP_MODE = 17,
  REG_MAX_ACCEL = 18,
  REG_MAX_VELOCITY = 20,
  REG_LOOP_MODE = 22,
  REG_STOP_HOLD = 23,
  REG_RUN_CURRENT = 24,
  REG_COMPLIANCE = 30,
  REG_TORQUE_LIMIT = 32,
  REG_YIELD_BAND = 34,
  REG_RESPONSE = 36,
  REG_KP = 37,
  REG_KD = 39,
  REG_KI = 41,
  REG_HOLD_ENTER = 43,
  REG_HOLD_EXIT = 45,
  REG_DIRECT_TORQUE = 47,
  REG_ZERO = 49,
  REG_OUTPUT_ENABLE = 50,
  REG_CLEAR_FAULT = 51,
  REG_TORQUE_POSITION = 52,
  REG_TORQUE = 54,
  REG_CURRENT = 56,
  REG_FULL_SCALE_CURRENT = 58,
  REG_EFFECTIVE_YIELD = 60,
  REG_TARGET_ERROR = 62,
  REG_POSITION_VELOCITY = 64,
  REG_TORQUE_STATUS = 66,
  REG_TORQUE_FAULT = 67,
  REG_OVERRUNS = 68,
  REG_CAL_FAULT = 69,

  REG_HOMING_VELOCITY = 80,
  REG_HOMING_DIRECTION = 82,
  REG_HOMING_THRESHOLD = 83,
  REG_HOMING_TIMEOUT = 84,
  REG_HOMING_CONTROL = 85,
  REG_HOMING_STATE = 86,
  REG_HOMING_RESULT = 87,

  REG_PROFILE = 70,
  REG_CAPS = 71,
  REG_STREAM_STATUS = 72,
  REG_STREAM_EPOCH = 73,
  REG_LAST_RESULT = 74,
  REG_LAST_OPCODE = 75,
  REG_INPUT_STATES = 76,
  REG_STREAM_TIMEOUT = 78,
  REG_INPUT_BASE = 90,
  REG_STREAM_TARGET = 100,
  REG_STREAM_CONTROL = 102,
  REG_STREAM_SEQ = 104,
  REG_TRAJ_CONTROL = 110,
  REG_TRAJ_STATE = 111,
  REG_TRAJ_FILL = 112,
  REG_TRAJ_CAPACITY = 113,
  REG_TRAJ_TOTAL = 114,
  REG_TRAJ_CONSUMED = 115,
  REG_TRAJ_UNDERRUNS = 116,
  REG_TRAJ_LAST_ERROR = 117,
  REG_TRAJ_SAMPLE_MS = 118,
  REG_TRAJ_SAMPLE = 120,
};

enum LoopMode : uint8_t {
  LOOP_OPEN = 0,
  LOOP_CLOSED = 1,
  LOOP_COMPLIANT = 2,
  LOOP_DIRECT_TORQUE = 3,
};

enum OpMode : uint16_t {
  OP_ABSOLUTE = 0,
  OP_SPEED = 1,
  OP_REL_STEPS = 2,
  OP_REL_ANGLE = 3,
  OP_DIRECT_TORQUE_LEGACY = 4,
};

enum Capability : uint16_t {
  CAP_TORQUE = 0x0001,
  CAP_STREAM = 0x0002,
  CAP_TRAJECTORY = 0x0004,
  CAP_IO = 0x0008,
  CAP_STREAM_MODES = 0x0010,
  CAP_HOMING = 0x0020,
};

enum HomingState : uint16_t {
  HOMING_IDLE = 0,
  HOMING_RUNNING = 1,
  HOMING_COMPLETED = 2,
  HOMING_FAILED = 3,
};

enum TrajState : uint16_t {
  TRAJ_IDLE = 0,
  TRAJ_ARMED = 1,
  TRAJ_PLAYING = 2,
  TRAJ_PAUSED = 3,
  TRAJ_COMPLETED = 4,
  TRAJ_UNDERRUN = 5,
  TRAJ_ERROR = 6,
};

inline float regsToFloat(uint16_t low, uint16_t high) {
  uint32_t bits = (uint32_t)low | ((uint32_t)high << 16);
  float value;
  memcpy(&value, &bits, sizeof(value));
  return value;
}

inline void floatToRegs(float value, uint16_t &low, uint16_t &high) {
  uint32_t bits;
  memcpy(&bits, &value, sizeof(bits));
  low = (uint16_t)(bits & 0xFFFF);
  high = (uint16_t)(bits >> 16);
}

struct State {
  // Link
  bool linkOk = false;
  bool everOk = false;
  bool v2 = false;
  uint16_t profile = 1;
  uint16_t caps = 0;
  uint32_t lastOkMs = 0;
  uint32_t okCount = 0;
  uint32_t errorCount = 0;
  uint32_t timeouts = 0;
  uint8_t lastException = 0;

  // Fast telemetry
  float angle = 0.0f;
  float driverRpm = 0.0f;
  float encoderRpm = 0.0f;
  uint16_t motorState = 0;
  uint16_t stall = 0;

  // Filtered display/telemetry velocity (see Client::poll). The raw values
  // above stay untouched for diagnostics and control decisions.
  float filteredVelocityRpm = 0.0f;

  // Extended fast telemetry
  uint16_t streamStatus = 0;
  uint16_t streamEpoch = 0;
  uint16_t lastResult = 0;
  uint16_t lastOpcode = 0;
  uint16_t inputMask = 0;
  uint16_t streamTimeoutMs = 300;
  uint16_t trajState = 0;
  uint16_t trajFill = 0;
  uint16_t trajCapacity = 0;
  uint16_t trajTotal = 0;
  uint16_t trajConsumed = 0;
  uint16_t trajUnderruns = 0;
  uint16_t trajLastError = 0;
  uint16_t trajSampleMs = 50;

  // Homing (profile 2, CAP_HOMING)
  uint16_t homingState = 0;
  uint16_t homingResult = 0;
  float homingVelocity = 40.0f;
  uint16_t homingDirection = 1;
  int16_t homingThreshold = 4;
  uint16_t homingTimeout = 60;

  // Slow configuration shadow
  float targetAngle = 0.0f;
  float targetRpm = 0.0f;
  float relativeSteps = 0.0f;
  float relativeAngle = 0.0f;
  uint16_t brakeMode = 0;
  uint16_t opMode = 0;
  float maxAccel = 0.0f;
  float maxVelocity = 0.0f;
  uint16_t loopMode = 0;
  uint16_t runCurrent = 0;
  float compliance = 0.0f;
  float torqueLimit = 0.0f;
  float yieldBand = 0.0f;
  uint16_t response = 0;
  float kp = 0.0f;
  float kd = 0.0f;
  float ki = 0.0f;
  float holdEnter = 0.0f;
  float holdExit = 0.0f;
  float directTorque = 0.0f;
  uint16_t outputEnable = 0;

  // Torque telemetry
  float torquePosition = 0.0f;
  float torque = 0.0f;
  float current = 0.0f;
  float fullScaleCurrent = 0.0f;
  float effectiveYieldBand = 0.0f;
  float targetError = 0.0f;
  float positionVelocity = 0.0f;
  uint16_t torqueStatus = 0;
  uint16_t torqueFault = 0;
  uint16_t overruns = 0;
  uint16_t calFault = 0;

  uint16_t inputCfg[4] = {0, 0, 0, 0};
  uint16_t inputCounter[4] = {0, 0, 0, 0};

  bool torqueCapable() const { return (caps & CAP_TORQUE) != 0; }
  bool streamCapable() const { return v2 && (caps & CAP_STREAM) != 0; }
  bool trajectoryCapable() const { return v2 && (caps & CAP_TRAJECTORY) != 0; }
  bool ioCapable() const { return v2 && (caps & CAP_IO) != 0; }
  bool homingCapable() const { return v2 && (caps & CAP_HOMING) != 0; }
  bool homingActive() const { return homingState == HOMING_RUNNING; }
  bool torqueReady() const { return torqueCapable() && (torqueStatus & 0x0001); }
  bool outputsEnabled() const { return (torqueStatus & 0x0002) != 0; }
  bool currentSaturated() const { return (torqueStatus & 0x0008) != 0; }
  bool overtemp() const { return (torqueStatus & 0x0010) != 0; }
  bool inTorqueMode() const { return loopMode == LOOP_COMPLIANT || loopMode == LOOP_DIRECT_TORQUE; }
  float position() const { return inTorqueMode() ? torquePosition : angle; }
  float velocity() const { return filteredVelocityRpm; }
  float velocityRaw() const { return inTorqueMode() ? (positionVelocity / 6.0f) : driverRpm; }
  float displacementTarget() const { return inTorqueMode() ? torquePosition : angle; }
};

class Client {
 public:
  void begin(HardwareSerial *port);
  void setPort(HardwareSerial *port) { port_ = port; }
  void poll(uint32_t now);

  State state;

  // Direct register access used by the web API, playback and RS485 gateway.
  bool read(uint16_t addr, uint16_t count, uint16_t *out);
  bool write(uint16_t addr, uint16_t value);
  bool writeMany(uint16_t addr, const uint16_t *values, uint16_t count);
  bool writeFloat(uint16_t addr, float value);
  bool writeFloatBlock(uint16_t addr, float value, uint16_t extraReg = 0xFFFF);

  // High-level commands
  bool setLoopMode(uint8_t mode);
  bool setOpMode(uint16_t mode);
  bool setBrakeMode(uint8_t mode);
  bool startHoming(float velocity, uint8_t direction, int16_t threshold, uint16_t timeoutSec);
  bool abortHoming();
  bool stopHold();
  bool freewheel();
  bool zeroPosition();
  bool clearFault();
  bool setOutputs(bool enabled);
  bool moveAbsolute(float degrees);
  bool moveRelative(float degrees);
  bool ensurePositionMode(bool preferCompliant);

  uint8_t lastProxyException() const { return master_.lastException(); }
  uint32_t ageMs(uint32_t now) const { return state.everOk ? (uint32_t)(now - state.lastOkMs) : 0xFFFFFFFFu; }

 private:
  HardwareSerial *port_ = nullptr;
  modbus::Master master_;
  uint32_t lastFastMs_ = 0;
  uint32_t lastSlowMs_ = 0;
  bool fastPolled_ = false;
  bool slowPolled_ = false;
  uint8_t profileProbeFailures_ = 0;

  bool filterInit_ = false;
  bool velocityZero_ = true;
  uint32_t lastFilterMs_ = 0;
  uint16_t lastFilterLoopMode_ = 0xFFFF;
  float velocityFilter_ = 0.0f;

  bool pollFast();
  bool pollSlow();
  void noteReadResult(bool ok);
};

}  // namespace s32
