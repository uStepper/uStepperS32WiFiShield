#pragma once

#include <Arduino.h>
#include <vector>

#include "job_store.h"
#include "s32_client.h"

struct InputSetting {
  uint16_t cfg = 0;
};

struct Settings {
  bool configured = false;
  String name = "uStepper motor";
  String password;
  String staSsid;
  String staPass;

  bool rs485Enabled = true;
  uint32_t rs485Baud = 9600;
  uint8_t rs485Unit = 1;

  float maxVelocity = 500.0f;
  float maxAcceleration = 100.0f;
  uint16_t runCurrent = 0xFFFF;  // sentinel: leave the S32 default untouched

  float homingVelocity = 40.0f;
  uint16_t homingDirection = 1;   // 0 = CCW, 1 = CW
  int16_t homingThreshold = 4;    // StallGuard threshold -64..63
  uint16_t homingTimeout = 60;    // seconds, 1..600

  uint16_t stiffness = 2;
  float complianceTorque = 20.0f;
  float torqueLimit = 100.0f;
  float yieldBand = 2.0f;
  bool manualGains = false;
  float kp = 0.35f;
  float kd = 0.02f;
  float ki = 0.0f;

  uint16_t inputCfg[4] = {0, 0, 0, 0};
};

enum MotionOwner : uint8_t {
  OWNER_NONE = 0,
  OWNER_GUI = 1,
  OWNER_PLAYBACK = 2,
  OWNER_RS485 = 3,
  OWNER_HOMING = 4,
};

struct PlaybackInfo {
  bool active = false;
  bool paused = false;
  String jobId;
  uint32_t total = 0;
  uint32_t consumed = 0;
  float speed = 1.0f;
  bool repeat = false;
  String error;
};

struct RecordInfo {
  bool active = false;
  uint32_t count = 0;
  uint32_t startedMs = 0;
  bool overflow = false;
  String error;
};

struct Rs485Stats {
  uint32_t framesRx = 0;
  uint32_t framesTx = 0;
  uint32_t exceptions = 0;
  uint32_t crcErrors = 0;
  uint32_t timeouts = 0;
  uint32_t lastActivityMs = 0;
};

extern Settings g_settings;
extern s32::Client g_s32;
extern PlaybackInfo g_playback;
extern RecordInfo g_record;
extern Rs485Stats g_rs485;
extern String g_apSsid;
extern String g_hostname;
extern bool g_sessionAuth;

void appBegin();
void appLoop();

// Session / setup
const String &appToken();
String appMacString();
bool appCheckPassword(const String &password);
bool appSetup(const String &name, const String &password, const String &wifiSsid,
              const String &wifiPass, String &error);
bool appChangeNetwork(const String &name, const String &newPassword,
                      const String &wifiSsid, const String &wifiPass, String &error);
bool appFactoryReset(bool eraseJobs);
void appRequestApRestart();

// Status and stream input from the browser
String appStatusJson();
bool appSetStream(uint16_t control, float value, String &error);
void appStopStream(bool sendStop);
bool appMotionMoving();

// Manual control
bool appSetLoopMode(int mode, String &error);
bool appSetMotionMode(int mode, String &error);
bool appSetBrakeMode(int mode, String &error);
bool appStartHoming(String &error);
bool appAbortHoming(String &error);
bool appMove(float value, bool relative, String &error);
bool appStopHold(String &error);
bool appFreewheel(String &error);
bool appZero(String &error);
bool appClearFault(String &error);
bool appApplyConfig(const String &body, String &error);
bool appSetInputConfig(int index, uint16_t cfg, String &error);
bool appSaveRs485(bool enabled, uint32_t baud, uint8_t unit, String &error);

// Recording and playback
bool appStartRecording(String &error);
bool appStopRecording(const String &name, String &resultId, String &error);
bool appStartPlayback(const String &jobId, float speed, bool repeat, String &error);
bool appPausePlayback(bool pause, String &error);
bool appStopPlayback(String &error);
bool appPrepareForUpdate(String &error);

// RS485 gateway configuration hook and counters
void rs485Reinit();
void appServiceRs485();
bool appRs485TxBusy();
