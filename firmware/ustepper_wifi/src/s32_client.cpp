#include "s32_client.h"

#include "config.h"

namespace s32 {

void Client::begin(HardwareSerial *port) {
  port_ = port;
  master_.begin(port_, S32_UNIT_ID, S32_WRITE_TIMEOUT_MS);
}

void Client::noteReadResult(bool ok) {
  if (ok) {
    state.okCount++;
    state.lastOkMs = millis();
    state.everOk = true;
  } else {
    state.errorCount++;
  }
}

bool Client::read(uint16_t addr, uint16_t count, uint16_t *out) {
  return master_.readHolding(addr, count, out);
}

bool Client::write(uint16_t addr, uint16_t value) {
  return master_.writeSingle(addr, value);
}

bool Client::writeMany(uint16_t addr, const uint16_t *values, uint16_t count) {
  return master_.writeMultiple(addr, values, count);
}

bool Client::writeFloat(uint16_t addr, float value) {
  uint16_t lo, hi;
  floatToRegs(value, lo, hi);
  return master_.writeMultiple(addr, (uint16_t[]){lo, hi}, 2);
}

bool Client::writeFloatBlock(uint16_t addr, float value, uint16_t extraReg) {
  uint16_t lo, hi;
  floatToRegs(value, lo, hi);
  uint16_t regs[3] = {lo, hi, extraReg};
  return master_.writeMultiple(addr, regs, 3);
}

bool Client::pollFast() {
  uint16_t regs[18];
  bool ok = master_.readHolding(REG_ANGLE, 8, regs);
  if (!ok) {
    // One immediate retry avoids flickering the link indicator on a single
    // corrupted frame, while still keeping the loop responsive.
    ok = master_.readHolding(REG_ANGLE, 8, regs);
  }
  if (!ok) {
    state.linkOk = false;
    state.lastException = master_.lastException();
    state.timeouts++;
    state.errorCount++;
    return false;
  }

  state.angle = regsToFloat(regs[0], regs[1]);
  state.driverRpm = regsToFloat(regs[2], regs[3]);
  state.encoderRpm = regsToFloat(regs[4], regs[5]);
  state.motorState = regs[6];
  state.stall = regs[7];
  state.linkOk = true;
  state.everOk = true;
  state.lastOkMs = millis();
  state.okCount++;

  // Extended block. A v1 sketch answers with illegal-address exception 2;
  // that is a valid capability result, not a communication failure.
  if (state.v2 || profileProbeFailures_ < 3) {
    if (master_.readHolding(REG_PROFILE, 9, regs)) {
      profileProbeFailures_ = 0;
      state.v2 = regs[0] >= 2;
      state.profile = regs[0] >= 2 ? regs[0] : 1;
      state.caps = state.v2 ? regs[1] : 0;
      state.streamStatus = regs[2];
      state.streamEpoch = regs[3];
      state.lastResult = regs[4];
      state.lastOpcode = regs[5];
      state.inputMask = regs[6];
      state.streamTimeoutMs = regs[8];
    } else if (master_.lastException() == modbus::EX_ILLEGAL_ADDRESS) {
      state.v2 = false;
      state.profile = 1;
      state.caps = 0;
      profileProbeFailures_ = 3;
    } else {
      // Extended read timed out while the standard block works. Keep running
      // with the last known extended capabilities.
      profileProbeFailures_++;
    }
  }

  if (state.v2) {
    if (master_.readHolding(REG_TRAJ_CONTROL, 9, regs)) {
      state.trajState = regs[1];
      state.trajFill = regs[2];
      state.trajCapacity = regs[3];
      state.trajTotal = regs[4];
      state.trajConsumed = regs[5];
      state.trajUnderruns = regs[6];
      state.trajLastError = regs[7];
      state.trajSampleMs = regs[8];
    }
  }
  return true;
}

bool Client::pollSlow() {
  uint16_t regs[20];
  if (!master_.readHolding(REG_TARGET_ANGLE, 17, regs)) return false;
  state.targetAngle = regsToFloat(regs[0], regs[1]);
  state.targetRpm = regsToFloat(regs[2], regs[3]);
  state.relativeSteps = regsToFloat(regs[4], regs[5]);
  state.relativeAngle = regsToFloat(regs[6], regs[7]);
  state.brakeMode = regs[8];
  state.opMode = regs[9];
  state.maxAccel = regsToFloat(regs[10], regs[11]);
  state.maxVelocity = regsToFloat(regs[12], regs[13]);
  state.loopMode = regs[14];
  state.runCurrent = regs[16];

  if (master_.readHolding(REG_COMPLIANCE, 7, regs)) {
    state.compliance = regsToFloat(regs[0], regs[1]);
    state.torqueLimit = regsToFloat(regs[2], regs[3]);
    state.yieldBand = regsToFloat(regs[4], regs[5]);
    state.response = regs[6];
  }
  if (master_.readHolding(REG_DIRECT_TORQUE, 5, regs)) {
    state.directTorque = regsToFloat(regs[0], regs[1]);
    // 47..51: direct torque lo/hi, zero command (49), outputs enable (50),
    // clear-fault command (51).
    state.outputEnable = regs[3];
  }
  if (state.torqueCapable() || state.inTorqueMode()) {
    if (master_.readHolding(REG_TORQUE_POSITION, 18, regs)) {
      state.torquePosition = regsToFloat(regs[0], regs[1]);
      state.torque = regsToFloat(regs[2], regs[3]);
      state.current = regsToFloat(regs[4], regs[5]);
      state.fullScaleCurrent = regsToFloat(regs[6], regs[7]);
      state.effectiveYieldBand = regsToFloat(regs[8], regs[9]);
      state.targetError = regsToFloat(regs[10], regs[11]);
      state.positionVelocity = regsToFloat(regs[12], regs[13]);
      state.torqueStatus = regs[14];
      state.torqueFault = regs[15];
      state.overruns = regs[16];
      state.calFault = regs[17];
    }
  } else if (master_.readHolding(REG_TORQUE_STATUS, 4, regs)) {
    // Keep torque-ready/fault/calibration diagnostics visible on non-torque
    // sketches and when TORQUE boot calibration failed.
    state.torqueStatus = regs[0];
    state.torqueFault = regs[1];
    state.overruns = regs[2];
    state.calFault = regs[3];
  }
  if (state.v2) {
    if (master_.readHolding(REG_RESPONSE, 7, regs)) {
      // 36..42: response, Kp, Kd, Ki
      state.response = regs[0];
      state.kp = regsToFloat(regs[1], regs[2]);
      state.kd = regsToFloat(regs[3], regs[4]);
      state.ki = regsToFloat(regs[5], regs[6]);
    }
    if (master_.readHolding(REG_HOLD_ENTER, 4, regs)) {
      state.holdEnter = regsToFloat(regs[0], regs[1]);
      state.holdExit = regsToFloat(regs[2], regs[3]);
    }
    if (master_.readHolding(REG_INPUT_BASE, 8, regs)) {
      for (uint8_t i = 0; i < 4; i++) {
        state.inputCfg[i] = regs[i * 2];
        state.inputCounter[i] = regs[i * 2 + 1];
      }
    }
    if (state.homingCapable() && master_.readHolding(REG_HOMING_VELOCITY, 8, regs)) {
      state.homingVelocity = regsToFloat(regs[0], regs[1]);
      state.homingDirection = regs[2];
      state.homingThreshold = (int16_t)regs[3];
      state.homingTimeout = regs[4];
      state.homingState = regs[6];
      state.homingResult = regs[7];
    }
  }
  return true;
}

void Client::poll(uint32_t now) {
  if (!fastPolled_ || (uint32_t)(now - lastFastMs_) >= POLL_FAST_MS) {
    lastFastMs_ = now;
    fastPolled_ = true;
    pollFast();
  }
  if (state.linkOk && (!slowPolled_ || (uint32_t)(now - lastSlowMs_) >= POLL_SLOW_MS)) {
    lastSlowMs_ = now;
    slowPolled_ = true;
    pollSlow();
  }

  // Compliant hold and its 4 Hz torque telemetry carry position/velocity
  // dither. Keep the reported velocity responsive during real moves, but use
  // a hysteresis zero band and low-pass filter so a holding shaft reads 0 RPM.
  const float raw = state.velocityRaw();
  if (!state.linkOk) {
    filterInit_ = false;
    velocityZero_ = true;
    velocityFilter_ = 0.0f;
    state.filteredVelocityRpm = 0.0f;
    return;
  }
  const bool torqueMode = state.inTorqueMode();
  const float enterBand = torqueMode ? 2.0f : 0.75f;
  const float exitBand = torqueMode ? 1.0f : 0.35f;
  if (!filterInit_ || state.loopMode != lastFilterLoopMode_) {
    filterInit_ = true;
    lastFilterLoopMode_ = state.loopMode;
    lastFilterMs_ = now;
    velocityZero_ = fabsf(raw) < enterBand;
    velocityFilter_ = velocityZero_ ? 0.0f : raw;
  } else if (velocityZero_) {
    if (fabsf(raw) >= enterBand) {
      velocityZero_ = false;
      velocityFilter_ = raw;
      lastFilterMs_ = now;
    } else {
      velocityFilter_ = 0.0f;
    }
  } else {
    const uint32_t dt = now - lastFilterMs_;
    if (dt >= 10) {
      lastFilterMs_ = now;
      // Exponential low-pass with a ~150 ms time constant, scaled by dt.
      const float dtf = (float)dt;
      const float alpha = dtf / (150.0f + dtf);
      velocityFilter_ += alpha * (raw - velocityFilter_);
    }
    if (fabsf(velocityFilter_) < exitBand && fabsf(raw) < enterBand) {
      velocityFilter_ = 0.0f;
      velocityZero_ = true;
    }
  }
  if (!isfinite(velocityFilter_)) {
    velocityFilter_ = 0.0f;
    velocityZero_ = true;
  }
  state.filteredVelocityRpm = velocityFilter_;
}

bool Client::setLoopMode(uint8_t mode) {
  if (mode > LOOP_DIRECT_TORQUE) return false;
  if (mode == LOOP_COMPLIANT || mode == LOOP_DIRECT_TORQUE) {
    // Torque modes require outputs to be enabled; this is harmless if already on.
    write(REG_OUTPUT_ENABLE, 1);
  }
  return write(REG_LOOP_MODE, mode);
}

bool Client::setOpMode(uint16_t mode) {
  if (mode > OP_DIRECT_TORQUE_LEGACY) return false;
  return write(REG_OP_MODE, mode);
}

bool Client::setBrakeMode(uint8_t mode) {
  if (mode > 3) return false;
  return write(REG_BRAKE_MODE, mode);
}

bool Client::startHoming(float velocity, uint8_t direction, int16_t threshold,
                         uint16_t timeoutSec) {
  if (!state.homingCapable()) return false;
  uint16_t lo, hi;
  floatToRegs(velocity, lo, hi);
  uint16_t regs[5] = {lo, hi, (uint16_t)(direction ? 1 : 0),
                      (uint16_t)threshold, (uint16_t)timeoutSec};
  if (!writeMany(REG_HOMING_VELOCITY, regs, 5)) return false;
  if (!write(REG_HOMING_CONTROL, 1)) return false;
  state.homingState = HOMING_RUNNING;
  return true;
}

bool Client::abortHoming() {
  if (!state.homingCapable()) return false;
  return write(REG_HOMING_CONTROL, 2);
}

bool Client::stopHold() {
  bool ok = write(REG_STOP_HOLD, 1);
  if (state.v2) {
    write(REG_STREAM_CONTROL, 0);
  }
  return ok;
}

bool Client::freewheel() {
  // Brake mode 0 also aborts a running homing inside the S32.
  bool ok = write(REG_BRAKE_MODE, 0);
  if (state.torqueCapable()) {
    write(REG_OUTPUT_ENABLE, 0);
  }
  return ok;
}

bool Client::zeroPosition() { return write(REG_ZERO, 1); }
bool Client::clearFault() { return write(REG_CLEAR_FAULT, 1); }
bool Client::setOutputs(bool enabled) { return write(REG_OUTPUT_ENABLE, enabled ? 1 : 0); }

bool Client::ensurePositionMode(bool preferCompliant) {
  bool ok = true;
  if (preferCompliant && state.torqueReady()) {
    if (state.loopMode != LOOP_COMPLIANT) ok = setLoopMode(LOOP_COMPLIANT) && ok;
    if (state.opMode != OP_ABSOLUTE) ok = setOpMode(OP_ABSOLUTE) && ok;
    if (!state.outputsEnabled()) ok = setOutputs(true) && ok;
    return ok;
  }
  uint8_t target = (state.loopMode == LOOP_COMPLIANT) ? LOOP_COMPLIANT : LOOP_CLOSED;
  if (state.loopMode != target) ok = setLoopMode(target) && ok;
  if (state.opMode != OP_ABSOLUTE) ok = setOpMode(OP_ABSOLUTE) && ok;
  return ok;
}

bool Client::moveAbsolute(float degrees) {
  if (!state.linkOk) return false;
  return writeFloat(REG_TARGET_ANGLE, degrees);
}

bool Client::moveRelative(float degrees) {
  if (!state.linkOk) return false;
  uint16_t lo, hi;
  floatToRegs(degrees, lo, hi);
  // Write relative-angle lo/hi, the unchanged brake mode and operation mode
  // in one FC16 transaction, so the S32 never observes a mixed float when
  // mode 3 is already selected from an earlier move.
  uint16_t brake = state.brakeMode;
  if (!read(REG_BRAKE_MODE, 1, &brake)) return false;
  uint16_t regs[4] = {lo, hi, brake, OP_REL_ANGLE};
  return writeMany(REG_REL_ANGLE, regs, 4);
}

}  // namespace s32
