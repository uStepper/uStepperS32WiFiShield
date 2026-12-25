#include "app.h"

#include <ArduinoJson.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <esp_mac.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <WiFi.h>

#include "config.h"
#include "modbus_rtu.h"
#include "webui.h"

HardwareSerial SerialS32(0);
HardwareSerial SerialRs485(1);

static Preferences prefs;
static DNSServer dnsServer;

Settings g_settings;
s32::Client g_s32;
PlaybackInfo g_playback;
RecordInfo g_record;
Rs485Stats g_rs485;
String g_apSsid;
String g_hostname;
bool g_sessionAuth = true;

static String g_token;
static bool g_wifiStarted = false;
static bool g_mdnsStarted = false;
static bool g_apRestartPending = false;
static uint32_t g_apRestartAt = 0;
static bool g_resetPending = false;
static bool g_resetEraseJobs = false;
static uint32_t g_resetAt = 0;

// ---------------------------------------------------------------------------
// Settings / identity / WiFi
// ---------------------------------------------------------------------------
static void loadSettings() {
  prefs.begin(SETTINGS_NAMESPACE, false);
  g_settings.configured = prefs.getBool("cfg", false);
  g_settings.name = prefs.getString("name", "uStepper motor");
  g_settings.password = prefs.getString("pass", "");
  g_settings.staSsid = prefs.getString("staSsid", "");
  g_settings.staPass = prefs.getString("staPass", "");
  g_settings.rs485Enabled = prefs.getBool("rs485En", true);
  g_settings.rs485Baud = prefs.getUInt("rs485Baud", 9600);
  g_settings.rs485Unit = (uint8_t)prefs.getUChar("rs485Unit", 1);

  g_settings.maxVelocity = prefs.getFloat("maxVel", 500.0f);
  g_settings.maxAcceleration = prefs.getFloat("maxAcc", 100.0f);
  g_settings.runCurrent = prefs.getUShort("runCur", 0xFFFF);
  g_settings.homingVelocity = prefs.getFloat("homeVel", 40.0f);
  g_settings.homingDirection = prefs.getUShort("homeDir", 1);
  g_settings.homingThreshold = (int16_t)prefs.getShort("homeThr", 4);
  g_settings.homingTimeout = prefs.getUShort("homeTmo", 60);
  g_settings.stiffness = prefs.getUShort("stiff", 2);
  g_settings.complianceTorque = prefs.getFloat("compTq", 20.0f);
  g_settings.torqueLimit = prefs.getFloat("tqLim", 100.0f);
  g_settings.yieldBand = prefs.getFloat("yield", 2.0f);
  g_settings.manualGains = prefs.getBool("manualG", false);
  g_settings.kp = prefs.getFloat("kp", 0.35f);
  g_settings.kd = prefs.getFloat("kd", 0.02f);
  g_settings.ki = prefs.getFloat("ki", 0.0f);

  char key[8];
  for (uint8_t i = 0; i < 4; i++) {
    snprintf(key, sizeof(key), "in%u", i);
    g_settings.inputCfg[i] = prefs.getUShort(key, 0);
  }
  prefs.end();
}

static void persistSettings() {
  prefs.begin(SETTINGS_NAMESPACE, false);
  prefs.putBool("cfg", g_settings.configured);
  prefs.putString("name", g_settings.name);
  prefs.putString("pass", g_settings.password);
  prefs.putString("staSsid", g_settings.staSsid);
  prefs.putString("staPass", g_settings.staPass);
  prefs.putBool("rs485En", g_settings.rs485Enabled);
  prefs.putUInt("rs485Baud", g_settings.rs485Baud);
  prefs.putUChar("rs485Unit", g_settings.rs485Unit);
  prefs.putFloat("maxVel", g_settings.maxVelocity);
  prefs.putFloat("maxAcc", g_settings.maxAcceleration);
  prefs.putUShort("runCur", g_settings.runCurrent);
  prefs.putFloat("homeVel", g_settings.homingVelocity);
  prefs.putUShort("homeDir", g_settings.homingDirection);
  prefs.putShort("homeThr", g_settings.homingThreshold);
  prefs.putUShort("homeTmo", g_settings.homingTimeout);
  prefs.putUShort("stiff", g_settings.stiffness);
  prefs.putFloat("compTq", g_settings.complianceTorque);
  prefs.putFloat("tqLim", g_settings.torqueLimit);
  prefs.putFloat("yield", g_settings.yieldBand);
  prefs.putBool("manualG", g_settings.manualGains);
  prefs.putFloat("kp", g_settings.kp);
  prefs.putFloat("kd", g_settings.kd);
  prefs.putFloat("ki", g_settings.ki);
  char key[8];
  for (uint8_t i = 0; i < 4; i++) {
    snprintf(key, sizeof(key), "in%u", i);
    prefs.putUShort(key, g_settings.inputCfg[i]);
  }
  prefs.end();
}

static void readBaseMac(uint8_t out[6]) {
  // IDF returns the factory MAC in human order, unlike the packed eFuse
  // value (whose low bytes are reversed).
  if (esp_read_mac(out, ESP_MAC_WIFI_STA) != ESP_OK) {
    uint64_t v = ESP.getEfuseMac();
    for (int i = 0; i < 6; i++) {
      out[i] = (uint8_t)((v >> (8 * i)) & 0xFF);
    }
  }
}

String appMacString() {
  uint8_t mac[6];
  readBaseMac(mac);
  char buf[18];
  snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  return String(buf);
}

static void makeIdentity() {
  uint8_t mac[6];
  readBaseMac(mac);
  char suffix[7];
  snprintf(suffix, sizeof(suffix), "%02X%02X%02X", mac[3], mac[4], mac[5]);
  g_apSsid = "uStepper-" + String(suffix);
  g_hostname = "ustepper-" + String(suffix);
  g_hostname.toLowerCase();
}

static void makeToken() {
  char buf[33];
  snprintf(buf, sizeof(buf), "%08lx%08lx%08lx%08lx",
           (unsigned long)esp_random(), (unsigned long)esp_random(),
           (unsigned long)esp_random(), (unsigned long)esp_random());
  g_token = String(buf);
}

static void startWifi() {
  const bool useSta = g_settings.staSsid.length() > 0;
  if (g_wifiStarted) {
    WiFi.softAPdisconnect(true);
    WiFi.disconnect(true, false);
  }
  WiFi.persistent(false);
  WiFi.mode(useSta ? WIFI_AP_STA : WIFI_AP);
  delay(100);
  IPAddress ip(AP_IP_ADDR);
  IPAddress gw(AP_GATEWAY_ADDR);
  IPAddress mask(AP_SUBNET_ADDR);
  WiFi.softAPConfig(ip, gw, mask);
  const char *password = (g_settings.configured && g_settings.password.length() >= 8)
                             ? g_settings.password.c_str()
                             : nullptr;
  bool apOk = WiFi.softAP(g_apSsid.c_str(), password, 6, 0, 4);
  Serial.printf("[wifi] AP %s (%s) ip=%s\n", g_apSsid.c_str(), apOk ? "ok" : "FAILED",
                WiFi.softAPIP().toString().c_str());

  if (useSta) {
    WiFi.begin(g_settings.staSsid.c_str(), g_settings.staPass.length() ? g_settings.staPass.c_str() : nullptr);
  }

  dnsServer.stop();
  dnsServer.start(DNS_PORT, "*", ip);

  if (g_mdnsStarted) {
    MDNS.end();
    g_mdnsStarted = false;
  }
  if (MDNS.begin(g_hostname.c_str())) {
    MDNS.addService("http", "tcp", 80);
    g_mdnsStarted = true;
  }
  g_wifiStarted = true;
}

static void scheduleApRestart(uint32_t delayMs = 1200) {
  g_apRestartPending = true;
  g_apRestartAt = millis() + delayMs;
}

const String &appToken() { return g_token; }

bool appCheckPassword(const String &password) {
  if (!g_settings.configured) return false;
  if (password.length() != g_settings.password.length()) return false;
  uint8_t diff = 0;
  for (size_t i = 0; i < password.length(); i++) {
    diff |= (uint8_t)(password[i] ^ g_settings.password[i]);
  }
  return diff == 0;
}

void appRequestApRestart() { scheduleApRestart(250); }

bool appSetup(const String &name, const String &password, const String &wifiSsid,
              const String &wifiPass, String &error) {
  if (g_settings.configured) {
    error = "Device is already configured";
    return false;
  }
  if (password.length() < 8 || password.length() > 63) {
    error = "Password must be 8 to 63 characters";
    return false;
  }
  if (wifiSsid.length() > 32 || wifiPass.length() > 64) {
    error = "Wi-Fi details are too long";
    return false;
  }
  g_settings.name = jobs::sanitizeName(name);
  g_settings.password = password;
  g_settings.staSsid = wifiSsid;
  g_settings.staPass = wifiPass;
  g_settings.configured = true;
  persistSettings();
  scheduleApRestart(1400);
  return true;
}

bool appChangeNetwork(const String &name, const String &newPassword,
                      const String &wifiSsid, const String &wifiPass, String &error) {
  if (!g_settings.configured) {
    error = "Device is not configured";
    return false;
  }
  if (newPassword.length() > 0 && (newPassword.length() < 8 || newPassword.length() > 63)) {
    error = "Password must be 8 to 63 characters";
    return false;
  }
  if (wifiSsid.length() > 32 || wifiPass.length() > 64) {
    error = "Wi-Fi details are too long";
    return false;
  }
  bool changed = false;
  String cleanName = jobs::sanitizeName(name);
  if (cleanName != g_settings.name) {
    g_settings.name = cleanName;
    changed = true;
  }
  if (newPassword.length() > 0 && newPassword != g_settings.password) {
    g_settings.password = newPassword;
    changed = true;
  }
  if (wifiSsid != g_settings.staSsid || wifiPass != g_settings.staPass) {
    g_settings.staSsid = wifiSsid;
    g_settings.staPass = wifiPass;
    changed = true;
  }
  if (changed) {
    persistSettings();
    scheduleApRestart(700);
  }
  return true;
}

bool appFactoryReset(bool eraseJobs) {
  // Stop motion and release the driver before clearing ownership/settings so
  // the S32 cannot keep executing a stream, trajectory or speed command while
  // the ESP32 restarts into setup mode.
  if (g_s32.state.linkOk) {
    String stopError;
    if (!appStopHold(stopError) || !appFreewheel(stopError)) return false;
  }
  g_settings.configured = false;
  g_settings.name = "uStepper motor";
  g_settings.password = "";
  g_settings.staSsid = "";
  g_settings.staPass = "";
  g_settings.rs485Enabled = true;
  g_settings.rs485Baud = 9600;
  g_settings.rs485Unit = 1;
  g_settings.maxVelocity = 500.0f;
  g_settings.maxAcceleration = 100.0f;
  g_settings.runCurrent = 0xFFFF;
  g_settings.homingVelocity = 40.0f;
  g_settings.homingDirection = 1;
  g_settings.homingThreshold = 4;
  g_settings.homingTimeout = 60;
  g_settings.stiffness = 2;
  g_settings.complianceTorque = 20.0f;
  g_settings.torqueLimit = 100.0f;
  g_settings.yieldBand = 2.0f;
  g_settings.manualGains = false;
  g_settings.kp = 0.35f;
  g_settings.kd = 0.02f;
  g_settings.ki = 0.0f;
  for (uint8_t i = 0; i < 4; i++) g_settings.inputCfg[i] = 0;
  persistSettings();
  if (eraseJobs) {
    File dir = LittleFS.open(JOBS_DIR);
    if (dir && dir.isDirectory()) {
      File entry = dir.openNextFile();
      while (entry) {
        String p = entry.name();
        entry.close();
        if (p.indexOf('/') < 0) p = String(JOBS_DIR) + "/" + p;
        LittleFS.remove(p);
        entry = dir.openNextFile();
      }
      dir.close();
    }
  }
  g_resetPending = true;
  g_resetEraseJobs = eraseJobs;
  g_resetAt = millis() + 600;
  return true;
}

static String staIpString() {
  return WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : String("");
}

// ---------------------------------------------------------------------------
// Shared runtime state (stream, owner, recording, playback, RS485)
// ---------------------------------------------------------------------------
struct StreamState {
  bool active = false;
  uint16_t control = 0;
  float value = 0.0f;
  uint32_t lastUpdateMs = 0;
  uint32_t lastSentMs = 0;
  uint16_t seq = 0;
};
static StreamState g_stream;

static void delayKeepRs485(uint32_t ms);

static MotionOwner g_owner = OWNER_NONE;
static uint32_t g_ownerSetMs = 0;
static uint32_t g_rs485LeaseUntil = 0;

static bool g_cfgApplied = false;
static uint32_t g_linkUpSince = 0;
static bool g_lastLinkOk = false;
static uint8_t g_inputSeen[4] = {0, 0, 0, 0};
static bool g_inputSeenValid = false;

static uint32_t g_recStartMs = 0;
static uint32_t g_recLastMs = 0;
static RecordInfo g_rec;
static std::vector<JobSample> g_recSamples;
static String g_lastJobId;

// Telemetry filter: compliant hold makes tiny corrective moves and its S32
// position-reached flag/velocity carry dither. Keep the public moving flag
// based on real shaft displacement, a significant filtered velocity, an active
// stream/replay/homing, or a clearly non-zero compliant target error, with
// dwell on both edges. Tiny hold corrections are ignored even on older S32
// firmware whose raw motorState still chatters.
struct MotionFilter {
  bool havePos = false;
  float windowRefPos = 0.0f;
  uint32_t windowStartMs = 0;
  uint32_t lastPhysicalMs = 0;
  uint32_t lastActivityMs = 0;
  bool moving = false;
};
static MotionFilter g_motionFilter;

static void updateMotionFilter(uint32_t now) {
  const s32::State &s = g_s32.state;
  if (!s.linkOk) {
    g_motionFilter.havePos = false;
    g_motionFilter.moving = false;
    g_motionFilter.lastPhysicalMs = now;
    g_motionFilter.lastActivityMs = now;
    return;
  }
  if (!g_motionFilter.havePos) {
    g_motionFilter.havePos = true;
    g_motionFilter.windowRefPos = s.position();
    g_motionFilter.windowStartMs = now;
    g_motionFilter.lastPhysicalMs = now;
    g_motionFilter.lastActivityMs = now;
  } else {
    const uint32_t dt = now - g_motionFilter.windowStartMs;
    if (dt >= 300) {
      const float pos = s.position();
      const float net = fabsf(pos - g_motionFilter.windowRefPos);
      const float speedDegPerSec = net * 1000.0f / (float)dt;
      // Compare net displacement over 300 ms. Compliant-hold dither returns
      // near its start point; a real move at 1 RPM travels 1.8 deg (6 deg/s).
      if (net >= 1.0f && speedDegPerSec >= 6.0f) {
        g_motionFilter.lastPhysicalMs = now;
        g_motionFilter.lastActivityMs = now;
      }
      g_motionFilter.windowRefPos = pos;
      g_motionFilter.windowStartMs = now;
    }
    if (fabsf(s.velocity()) >= 5.0f) {
      g_motionFilter.lastPhysicalMs = now;
      g_motionFilter.lastActivityMs = now;
    }
  }
  if (s.homingActive() || g_owner == OWNER_HOMING) {
    g_motionFilter.lastActivityMs = now;
  }
  // A real compliant target move has a large target error before the 4 Hz
  // torque position snapshot catches up. Holding at target stays below this.
  if (g_owner != OWNER_NONE && s.loopMode == s32::LOOP_COMPLIANT &&
      fabsf(s.targetError) >= 2.0f) {
    g_motionFilter.lastActivityMs = now;
  }
  const bool commandedActive = g_stream.active ||
      (g_playback.active && !g_playback.paused) ||
      s.homingActive() || g_owner == OWNER_HOMING;
  const bool activity = (uint32_t)(now - g_motionFilter.lastActivityMs) <= 350;
  g_motionFilter.moving = commandedActive || activity;
}

bool appMotionMoving() { return g_motionFilter.moving; }

struct PlaybackRuntime {
  Job job;
  uint32_t originActual = 0;
  float originActualPos = 0.0f;
  float originRecordedPos = 0.0f;
  uint32_t feedIndex = 0;
  uint32_t totalSamples = 0;
  uint16_t sampleIntervalMs = 50;
  uint16_t sampleSeq = 0;
  uint32_t lastFeedMs = 0;
  uint32_t startedMs = 0;
  bool pauseSent = false;
  bool starting = false;
  uint32_t lastRepeatMs = 0;
};
static PlaybackRuntime g_pb;

static uint32_t nowMs() { return millis(); }

static bool configuredAndLinked(String &error) {
  if (!g_settings.configured) {
    error = "Complete device setup first";
    return false;
  }
  if (!g_s32.state.linkOk) {
    error = "No response from the uStepper S32";
    return false;
  }
  return true;
}

static bool motionBlockedByRs485(uint32_t now) {
  if (g_owner != OWNER_RS485) return false;
  if (g_playback.active || g_stream.active) return false;
  if ((int32_t)(g_rs485LeaseUntil - now) > 0) return true;
  return appMotionMoving();
}

static bool gatesSatisfied() {
  if (!g_s32.state.v2) return true;
  for (uint8_t i = 0; i < 4; i++) {
    uint16_t cfg = g_s32.state.inputCfg[i];
    if ((cfg & 1) && (((cfg >> 2) & 7) == 4)) {
      if ((g_s32.state.inputMask & (1u << i)) == 0) return false;
    }
  }
  return true;
}

static bool holdInputActive() {
  if (!g_s32.state.v2 || !g_s32.state.ioCapable()) return false;
  for (uint8_t i = 0; i < 4; i++) {
    uint16_t cfg = g_s32.state.inputCfg[i];
    if ((cfg & 1) && (((cfg >> 2) & 7) == 1) && (g_s32.state.inputMask & (1u << i))) {
      return true;
    }
  }
  return false;
}

static void clearOwnerIfIdle(uint32_t now) {
  if (g_playback.active || g_stream.active) return;
  const bool rawIdle = g_s32.state.motorState == 0;
  const bool motionIdle = (uint32_t)(now - g_motionFilter.lastPhysicalMs) > 450;
  if (g_owner == OWNER_GUI) {
    if ((uint32_t)(now - g_ownerSetMs) > 500 && (rawIdle || motionIdle)) {
      g_owner = OWNER_NONE;
    }
  } else if (g_owner == OWNER_RS485) {
    if ((int32_t)(g_rs485LeaseUntil - now) < 0 && (rawIdle || motionIdle)) {
      g_owner = OWNER_NONE;
    }
  } else if (g_owner == OWNER_PLAYBACK && !g_playback.active) {
    g_owner = OWNER_NONE;
  } else if (g_owner == OWNER_HOMING && !g_s32.state.homingActive()) {
    g_owner = OWNER_NONE;
  }
}

static bool takeManualControl(uint32_t now, String &error) {
  if (!configuredAndLinked(error)) return false;
  if (g_s32.state.homingActive() || g_owner == OWNER_HOMING) {
    error = "Homing is running. Wait for it to finish or stop it first.";
    return false;
  }
  if (g_playback.active) {
    error = "Stop replay before controlling the motor manually";
    return false;
  }
  if (motionBlockedByRs485(now)) {
    error = "The RS485 master is currently controlling motion";
    return false;
  }
  if (holdInputActive()) {
    error = "A Hold input is active; release the contact first";
    return false;
  }
  if (g_stream.active) {
    appStopStream(true);
    // Another controller (Home Assistant, a one-shot REST call or homing)
    // is taking over. Tell the browser to release its held control instead of
    // re-sending the old stream on the next tick.
    webBroadcastRelease("Live control stopped by another controller. Release the control before starting again.");
  }
  g_owner = OWNER_GUI;
  g_ownerSetMs = now;
  return true;
}

static bool refreshModeCache() {
  uint16_t regs[2] = {0, 0};
  bool ok = false;
  if (g_s32.read(s32::REG_BRAKE_MODE, 2, regs)) {
    g_s32.state.brakeMode = regs[0];
    g_s32.state.opMode = regs[1];
    ok = true;
  }
  uint16_t loop = 0;
  if (g_s32.read(s32::REG_LOOP_MODE, 1, &loop)) {
    g_s32.state.loopMode = loop;
    ok = true;
  }
  return ok;
}

// ---------------------------------------------------------------------------
// Motor configuration / inputs
// ---------------------------------------------------------------------------
static void applyMotorSettings() {
  if (!g_s32.state.linkOk) return;
  if (!g_settings.configured) {
    // Setup mode: never apply motion settings; release any residual motion.
    if (g_s32.state.v2) {
      g_s32.write(s32::REG_STREAM_CONTROL, 0);
      g_s32.write(s32::REG_TRAJ_CONTROL, 5);
    }
    g_s32.freewheel();
    return;
  }
  g_s32.writeFloat(s32::REG_MAX_VELOCITY, g_settings.maxVelocity);
  g_s32.writeFloat(s32::REG_MAX_ACCEL, g_settings.maxAcceleration);
  if (g_settings.runCurrent != 0xFFFF) {
    g_s32.write(s32::REG_RUN_CURRENT, g_settings.runCurrent);
  }
  if (g_s32.state.homingCapable()) {
    g_s32.writeFloat(s32::REG_HOMING_VELOCITY, g_settings.homingVelocity);
    g_s32.write(s32::REG_HOMING_DIRECTION, g_settings.homingDirection);
    g_s32.write(s32::REG_HOMING_THRESHOLD, (uint16_t)g_settings.homingThreshold);
    g_s32.write(s32::REG_HOMING_TIMEOUT, g_settings.homingTimeout);
  }
  if (g_s32.state.torqueCapable()) {
    g_s32.writeFloat(s32::REG_COMPLIANCE, g_settings.complianceTorque);
    g_s32.writeFloat(s32::REG_TORQUE_LIMIT, g_settings.torqueLimit);
    g_s32.writeFloat(s32::REG_YIELD_BAND, g_settings.yieldBand);
    if (g_settings.manualGains) {
      // Manual gains replace the preset; keep all three persisted values.
      g_s32.write(s32::REG_RESPONSE, 0);
      g_s32.writeFloat(s32::REG_KP, g_settings.kp);
      g_s32.writeFloat(s32::REG_KD, g_settings.kd);
      g_s32.writeFloat(s32::REG_KI, g_settings.ki);
    } else {
      uint16_t level = g_settings.stiffness;
      if (level < 1) level = 1;
      if (level > 5) level = 5;
      g_s32.write(s32::REG_RESPONSE, level);
    }
  }
  if (g_s32.state.ioCapable()) {
    for (uint8_t i = 0; i < 4; i++) {
      g_s32.write(s32::REG_INPUT_BASE + i * 2, g_settings.inputCfg[i]);
    }
  }
  delay(20);
  g_s32.poll(millis() + 1000);
  for (uint8_t i = 0; i < 4; i++) g_inputSeen[i] = (uint8_t)g_s32.state.inputCounter[i];
  g_inputSeenValid = true;
}

// ---------------------------------------------------------------------------
// Stream handling
// ---------------------------------------------------------------------------
static bool sendStreamBlock(uint16_t control, float value) {
  uint16_t lo, hi;
  s32::floatToRegs(value, lo, hi);
  uint16_t regs[5] = {lo, hi, control, 0, ++g_stream.seq};
  return g_s32.writeMany(s32::REG_STREAM_TARGET, regs, 5);
}

static void stopStreamInternal(bool sendStop) {
  if (g_stream.active && sendStop && g_s32.state.linkOk) {
    sendStreamBlock(0, g_stream.value);
  }
  g_stream.active = false;
  g_stream.control = 0;
  if (g_owner == OWNER_GUI) g_owner = OWNER_NONE;
}

void appStopStream(bool sendStop) { stopStreamInternal(sendStop); }

bool appSetStream(uint16_t control, float value, String &error) {
  uint32_t now = millis();
  if (!configuredAndLinked(error)) return false;
  if (g_s32.state.homingActive() || g_owner == OWNER_HOMING) {
    error = "Homing is running. Wait for it to finish or stop it first.";
    return false;
  }
  if (control == 0) {
    stopStreamInternal(true);
    return true;
  }
  if (control < 1 || control > 3) {
    error = "Unknown stream control";
    return false;
  }
  if (g_playback.active) {
    error = "Stop replay first";
    return false;
  }
  if (!g_s32.state.streamCapable()) {
    error = "The connected S32 firmware does not support live control";
    return false;
  }
  if (holdInputActive()) {
    error = "A Hold input is active; release the contact first";
    return false;
  }
  if (motionBlockedByRs485(now)) {
    error = "The RS485 master is currently controlling motion";
    return false;
  }
  if (!isfinite(value)) {
    error = "Invalid setpoint";
    return false;
  }
  if (control == 3) {
    if (!g_s32.state.torqueCapable()) {
      error = "Direct torque requires compliant S32 firmware";
      return false;
    }
    value = constrain(value, -100.0f, 100.0f);
  }
  // Mode validity is checked by the S32 after the mode write that preceded
  // this stream. That avoids rejecting a drag based on a stale 250 ms shadow
  // of the loop-mode register.
  if (control == 2) {
    float lim = g_s32.state.maxVelocity > 1.0f ? g_s32.state.maxVelocity : 500.0f;
    value = constrain(value, -lim, lim);
  } else if (control == 1) {
    value = constrain(value, -36000.0f, 36000.0f);
  }
  if (!g_stream.active || g_stream.control != control) {
    g_stream.lastSentMs = 0;
  }
  g_stream.active = true;
  g_stream.control = control;
  g_stream.value = value;
  g_stream.lastUpdateMs = now;
  g_owner = OWNER_GUI;
  g_ownerSetMs = now;
  return true;
}

static void updateStream(uint32_t now) {
  if (!g_stream.active) return;
  if ((uint32_t)(now - g_stream.lastUpdateMs) > STREAM_STALE_MS) {
    stopStreamInternal(true);
    return;
  }
  if (g_stream.lastSentMs != 0 && (uint32_t)(now - g_stream.lastSentMs) < STREAM_PERIOD_MS) return;
  g_stream.lastSentMs = now;
  if (!g_s32.state.linkOk) {
    stopStreamInternal(false);
    return;
  }
  if (!sendStreamBlock(g_stream.control, g_stream.value)) {
    // Keep trying; the stale timeout will end the stream if the link stays down.
  }
}

// ---------------------------------------------------------------------------
// Recording
// ---------------------------------------------------------------------------
bool appStartRecording(String &error) {
  if (!configuredAndLinked(error)) return false;
  if (g_s32.state.homingActive() || g_owner == OWNER_HOMING) {
    error = "Wait for homing to finish before recording";
    return false;
  }
  if (g_playback.active) {
    error = "Stop replay before recording";
    return false;
  }
  g_recSamples.clear();
  g_recSamples.reserve(256);
  g_rec.active = true;
  g_rec.count = 0;
  g_rec.startedMs = millis();
  g_recLastMs = g_rec.startedMs - (g_rec.startedMs % (1000 / JOB_SAMPLE_RATE_HZ));
  g_rec.error = "";
  g_rec.overflow = false;
  g_record.active = true;
  g_record.count = 0;
  g_record.startedMs = g_rec.startedMs;
  g_record.overflow = false;
  g_record.error = "";
  return true;
}

bool appStopRecording(const String &name, String &resultId, String &error) {
  if (g_recSamples.empty()) {
    error = "No positions have been captured";
    g_record.active = false;
    g_record.error = error;
    g_rec.active = false;
    return false;
  }
  Job job;
  job.id = jobs::makeId();
  job.name = jobs::sanitizeName(name);
  time_t nowSec = time(nullptr);
  if (nowSec > 1700000000) {
    char buf[24];
    struct tm tmBuf;
    gmtime_r(&nowSec, &tmBuf);
    strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tmBuf);
    job.created = buf;
  }
  job.sampleRateHz = JOB_SAMPLE_RATE_HZ;
  job.samples = g_recSamples;
  if (!jobs::save(job, &error)) {
    g_record.error = error;
    return false;
  }
  resultId = job.id;
  g_lastJobId = job.id;
  prefs.begin(SETTINGS_NAMESPACE, false);
  prefs.putString("lastJob", g_lastJobId);
  prefs.end();
  g_recSamples.clear();
  g_recSamples.shrink_to_fit();
  g_rec.active = false;
  g_rec.overflow = false;
  g_rec.error = "";
  g_record.active = false;
  g_record.count = 0;
  g_record.overflow = false;
  g_record.error = "";
  return true;
}

static void updateRecording(uint32_t now) {
  g_record.active = g_rec.active;
  g_record.count = (uint32_t)g_recSamples.size();
  g_record.overflow = g_rec.overflow;
  if (!g_rec.active) return;
  const uint32_t period = 1000 / JOB_SAMPLE_RATE_HZ;
  if ((uint32_t)(now - g_recLastMs) < period) return;
  g_recLastMs = now;
  if (!g_s32.state.linkOk) return;
  if (g_recSamples.size() >= JOB_MAX_SAMPLES) {
    g_rec.active = false;
    g_rec.overflow = true;
    g_rec.error = "Maximum recording length reached. Press Stop to save.";
    g_record.error = g_rec.error;
    return;
  }
  JobSample s;
  s.tMs = (uint32_t)((uint32_t)(now - g_rec.startedMs) / period) * period;
  if (!g_recSamples.empty() && s.tMs <= g_recSamples.back().tMs) {
    s.tMs = g_recSamples.back().tMs + period;
  }
  s.pos = g_s32.state.position();
  g_recSamples.push_back(s);
}

// ---------------------------------------------------------------------------
// Playback
// ---------------------------------------------------------------------------
static float jobPositionAt(const Job &job, uint32_t tMs) {
  if (job.samples.empty()) return 0.0f;
  if (tMs <= job.samples.front().tMs) return job.samples.front().pos;
  if (tMs >= job.samples.back().tMs) return job.samples.back().pos;
  // Recordings are short and sampled at 20 Hz; a linear scan is cheap.
  for (size_t i = 1; i < job.samples.size(); i++) {
    const JobSample &b = job.samples[i];
    if (tMs <= b.tMs) {
      const JobSample &a = job.samples[i - 1];
      uint32_t span = b.tMs - a.tMs;
      if (span == 0) return b.pos;
      float f = (float)(tMs - a.tMs) / (float)span;
      return a.pos + (b.pos - a.pos) * f;
    }
  }
  return job.samples.back().pos;
}

static bool feedPlaybackSample(const Job &job, PlaybackRuntime &pb, uint32_t index) {
  uint32_t tMs = index * (1000 / JOB_SAMPLE_RATE_HZ);
  float sampled = jobPositionAt(job, tMs);
  float target = pb.originActualPos + (sampled - pb.originRecordedPos);
  if (target > 36000.0f) target = 36000.0f;
  if (target < -36000.0f) target = -36000.0f;
  uint16_t lo, hi;
  s32::floatToRegs(target, lo, hi);
  pb.sampleSeq++;
  uint16_t regs[4] = {lo, hi, pb.sampleSeq, 0};
  return g_s32.writeMany(s32::REG_TRAJ_SAMPLE, regs, 4);
}

static bool startPlaybackInternal(const Job &job, float speed, bool repeat, String &error);

static void stopPlaybackInternal(bool sendAbort, const String &message = "") {
  if (sendAbort && g_s32.state.linkOk && g_s32.state.trajectoryCapable()) {
    g_s32.write(s32::REG_TRAJ_CONTROL, 5);
  }
  g_playback.active = false;
  g_playback.paused = false;
  if (g_owner == OWNER_PLAYBACK) g_owner = OWNER_NONE;
  if (message.length()) g_playback.error = message;
}

static bool startPlaybackInternal(const Job &job, float speed, bool repeat, String &error) {
  if (!configuredAndLinked(error)) return false;
  if (g_s32.state.homingActive() || g_owner == OWNER_HOMING) {
    error = "Wait for homing to finish before replaying";
    return false;
  }
  if (!g_s32.state.trajectoryCapable()) {
    error = "The connected S32 firmware does not support buffered replay";
    return false;
  }
  if (g_rec.active) {
    error = "Stop recording before replaying";
    return false;
  }
  if (!gatesSatisfied()) {
    error = "A required input condition is not active";
    return false;
  }
  if (holdInputActive()) {
    error = "A Hold input is active; release the contact first";
    return false;
  }
  if (motionBlockedByRs485(millis())) {
    error = "The RS485 master is currently controlling motion";
    return false;
  }
  if (g_stream.active) stopStreamInternal(true);
  if (speed < 0.25f - 0.001f || speed > 2.0f + 0.001f) {
    error = "Playback speed must be between 0.25x and 2x";
    return false;
  }

  if (!g_s32.ensurePositionMode(true)) {
    error = "Could not select a position mode";
    return false;
  }
  delayKeepRs485(90);
  g_s32.poll(millis() + 1000);

  const uint32_t period = 1000 / JOB_SAMPLE_RATE_HZ;
  uint32_t duration = job.durationMs();
  if (duration > 120000UL) {
    error = "Recording is longer than 2 minutes";
    return false;
  }
  // End-inclusive fixed grid: a partial final interval still gets a sample
  // that holds/interpolates to the last recorded endpoint.
  uint32_t total = (duration + period - 1) / period + 1;
  if (total < 1 || total > 2401) total = 1;
  uint16_t interval = (uint16_t)lroundf((float)period / speed);
  if (interval < 10) interval = 10;
  if (interval > 1000) interval = 1000;

  // Arm, then set total (arm clears total), then preload samples, then start.
  if (!g_s32.write(s32::REG_TRAJ_CONTROL, 1)) {
    error = "Could not arm the playback buffer";
    return false;
  }
  delayKeepRs485(40);
  if (!g_s32.write(s32::REG_TRAJ_TOTAL, (uint16_t)total) ||
      !g_s32.write(s32::REG_TRAJ_SAMPLE_MS, interval)) {
    g_s32.write(s32::REG_TRAJ_CONTROL, 5);
    error = "Could not configure the playback buffer";
    return false;
  }

  // Continue the sequence counter from whatever is in the S32 write window;
  // this guarantees the first new sample differs from the value captured at arm.
  uint16_t currentSeq = 0;
  bool haveCurrentSeq = g_s32.read(s32::REG_TRAJ_SAMPLE + 2, 1, &currentSeq);

  g_pb = PlaybackRuntime{};
  g_pb.job = job;
  g_pb.originActualPos = g_s32.state.position();
  g_pb.originRecordedPos = job.samples.front().pos;
  g_pb.totalSamples = total;
  g_pb.sampleIntervalMs = interval;
  g_pb.sampleSeq = haveCurrentSeq ? currentSeq : 0;
  g_pb.feedIndex = 0;

  uint32_t prefill = total < PLAYBACK_PREBUFFER ? total : PLAYBACK_PREBUFFER;
  for (uint32_t i = 0; i < prefill; i++) {
    if (!feedPlaybackSample(job, g_pb, i)) {
      g_s32.write(s32::REG_TRAJ_CONTROL, 5);
      error = "Could not preload the trajectory";
      return false;
    }
    g_pb.feedIndex = i + 1;
  }
  if (!g_s32.write(s32::REG_TRAJ_CONTROL, 2)) {
    g_s32.write(s32::REG_TRAJ_CONTROL, 5);
    error = "Could not start playback";
    return false;
  }

  g_playback.active = true;
  g_playback.paused = false;
  g_playback.jobId = job.id;
  g_playback.total = total;
  g_playback.consumed = 0;
  g_playback.speed = speed;
  g_playback.repeat = repeat;
  g_playback.error = "";
  g_pb.lastFeedMs = millis();
  g_pb.lastRepeatMs = millis();
  g_pb.pauseSent = false;
  g_owner = OWNER_PLAYBACK;
  g_ownerSetMs = millis();

  g_lastJobId = job.id;
  prefs.begin(SETTINGS_NAMESPACE, false);
  prefs.putString("lastJob", g_lastJobId);
  prefs.end();
  return true;
}

bool appStartPlayback(const String &jobId, float speed, bool repeat, String &error) {
  Job job;
  if (!jobs::load(jobId, job, &error)) return false;
  return startPlaybackInternal(job, speed, repeat, error);
}

bool appPausePlayback(bool pause, String &error) {
  if (!g_playback.active) {
    error = "No replay is running";
    return false;
  }
  if (g_playback.paused == pause) return true;
  if (!g_s32.write(s32::REG_TRAJ_CONTROL, pause ? 3 : 4)) {
    error = "Could not reach the S32";
    return false;
  }
  g_playback.paused = pause;
  g_pb.pauseSent = true;
  return true;
}

bool appStopPlayback(String &error) {
  if (g_playback.active) {
    if (!g_s32.state.linkOk || !g_s32.write(s32::REG_TRAJ_CONTROL, 5)) {
      error = "The S32 did not acknowledge the replay stop";
      return false;
    }
    stopPlaybackInternal(false);
    return true;
  } else if (g_s32.state.linkOk && g_s32.state.trajectoryCapable()) {
    // Harmless if nothing is playing; ensures a dangling trajectory stops too.
    if (!g_s32.write(s32::REG_TRAJ_CONTROL, 5)) {
      error = "The S32 did not acknowledge the replay stop";
      return false;
    }
  }
  return true;
}

static void updatePlayback(uint32_t now) {
  if (!g_playback.active) return;

  if (!g_s32.state.linkOk) {
    g_playback.active = false;
    g_playback.error = "Lost connection to the S32";
    if (g_owner == OWNER_PLAYBACK) g_owner = OWNER_NONE;
    return;
  }
  if (!gatesSatisfied()) {
    stopPlaybackInternal(true, "An input condition was released");
    return;
  }
  if (g_playback.paused) {
    if (!g_pb.pauseSent) {
      g_s32.write(s32::REG_TRAJ_CONTROL, 3);
      g_pb.pauseSent = true;
    }
    return;
  }
  g_pb.pauseSent = false;

  const uint16_t state = g_s32.state.trajState;
  g_playback.consumed = g_s32.state.trajConsumed;
  g_playback.total = g_s32.state.trajTotal ? g_s32.state.trajTotal : g_pb.totalSamples;

  if (state == s32::TRAJ_UNDERRUN || state == s32::TRAJ_ERROR) {
    g_playback.active = false;
    g_playback.error = state == s32::TRAJ_UNDERRUN ? "Playback ran out of buffered samples"
                                                    : "The S32 rejected or stopped playback";
    if (g_owner == OWNER_PLAYBACK) g_owner = OWNER_NONE;
    return;
  }

  if (state == s32::TRAJ_COMPLETED) {
    if (g_playback.repeat) {
      if ((uint32_t)(now - g_pb.lastRepeatMs) > 120) {
        String err;
        float speed = g_playback.speed;
        Job job = g_pb.job;
        stopPlaybackInternal(false);
        startPlaybackInternal(job, speed, true, err);
        if (err.length()) g_playback.error = err;
      }
      return;
    }
    g_playback.active = false;
    if (g_owner == OWNER_PLAYBACK) g_owner = OWNER_NONE;
    return;
  }

  // Some external command (modbus stop, input hold) cleared the trajectory.
  if ((state == s32::TRAJ_IDLE || state == s32::TRAJ_ARMED) &&
      (uint32_t)(now - g_pb.startedMs) > 800 && g_pb.startedMs != 0) {
    g_playback.active = false;
    g_playback.error = "Playback was stopped by an external command or input";
    if (g_owner == OWNER_PLAYBACK) g_owner = OWNER_NONE;
    return;
  }
  if (g_pb.startedMs == 0) g_pb.startedMs = now;

  if (state == s32::TRAJ_PLAYING || state == s32::TRAJ_PAUSED || state == s32::TRAJ_ARMED) {
    if (g_pb.feedIndex < g_pb.totalSamples &&
        g_s32.state.trajFill < PLAYBACK_BUFFER_LOW &&
        (uint32_t)(now - g_pb.lastFeedMs) >= 50) {
      g_pb.lastFeedMs = now;
      uint32_t room = g_s32.state.trajFill < g_s32.state.trajCapacity
                          ? g_s32.state.trajCapacity - g_s32.state.trajFill
                          : 0;
      uint32_t slots = room;
      if (slots > 8) slots = 8;
      for (uint32_t k = 0; k < slots && g_pb.feedIndex < g_pb.totalSamples; k++) {
        if (!feedPlaybackSample(g_pb.job, g_pb, g_pb.feedIndex)) break;
        g_pb.feedIndex++;
      }
    }
  }
}

// ---------------------------------------------------------------------------
// High-level commands
// ---------------------------------------------------------------------------
bool appSetLoopMode(int mode, String &error) {
  if (mode < 0 || mode > 3) { error = "Unknown loop mode"; return false; }
  if (mode == s32::LOOP_COMPLIANT || mode == s32::LOOP_DIRECT_TORQUE) {
    if (!g_s32.state.torqueCapable()) {
      error = "Compliant and Direct torque need compliant S32 firmware";
      return false;
    }
    if (!g_s32.state.torqueReady()) {
      error = "Compliant and Direct torque need a successful torque calibration";
      return false;
    }
  }
  if (!takeManualControl(millis(), error)) return false;
  // Stop any existing motion without leaving a pending stream or move.
  g_s32.write(s32::REG_STOP_HOLD, 1);
  g_s32.write(s32::REG_STREAM_CONTROL, 0);
  delayKeepRs485(40);
  if (!g_s32.setLoopMode((uint8_t)mode)) {
    error = "The S32 rejected the loop mode";
    return false;
  }
  delayKeepRs485(40);
  uint16_t actual = 0xFFFF;
  if (!g_s32.read(s32::REG_LOOP_MODE, 1, &actual) || actual != (uint16_t)mode) {
    error = "The S32 did not switch to that loop mode";
    return false;
  }
  g_s32.state.loopMode = actual;
  return true;
}

bool appSetMotionMode(int mode, String &error) {
  if (!(mode == s32::OP_ABSOLUTE || mode == s32::OP_SPEED || mode == s32::OP_REL_ANGLE)) {
    error = "Unknown motion mode";
    return false;
  }
  if (!takeManualControl(millis(), error)) return false;
  refreshModeCache();
  const s32::State &s = g_s32.state;
  if (s.loopMode == s32::LOOP_DIRECT_TORQUE) {
    error = "Motion mode is not used in Direct torque. Select Closed loop or Compliant first.";
    return false;
  }
  if (mode == s32::OP_SPEED) {
    // Preload zero speed so selecting Speed cannot start with a stale RPM.
    if (!g_s32.writeFloat(s32::REG_TARGET_RPM, 0.0f)) {
      error = "Could not prepare speed mode";
      return false;
    }
    delayKeepRs485(20);
    if (!g_s32.setOpMode(s32::OP_SPEED)) {
      error = "Could not select Speed";
      return false;
    }
  } else if (mode == s32::OP_ABSOLUTE) {
    if (s.opMode == s32::OP_SPEED) {
      g_s32.writeFloat(s32::REG_TARGET_RPM, 0.0f);
      delayKeepRs485(30);
    }
    if (s.opMode != s32::OP_ABSOLUTE) {
      // Preload the current position so the switch cannot jump to an old angle.
      if (!g_s32.writeFloat(s32::REG_TARGET_ANGLE, s.position())) {
        error = "Could not prepare Absolute Angle mode";
        return false;
      }
      delayKeepRs485(20);
    }
    if (!g_s32.setOpMode(s32::OP_ABSOLUTE)) {
      error = "Could not select Absolute Angle";
      return false;
    }
  } else {
    if (s.opMode == s32::OP_SPEED) {
      g_s32.writeFloat(s32::REG_TARGET_RPM, 0.0f);
      delayKeepRs485(30);
    }
    if (!g_s32.setOpMode(s32::OP_REL_ANGLE)) {
      error = "Could not select Relative Angle";
      return false;
    }
  }
  delayKeepRs485(40);
  uint16_t actual = 0xFFFF;
  if (!g_s32.read(s32::REG_OP_MODE, 1, &actual) || actual != (uint16_t)mode) {
    error = "The S32 did not switch to that motion mode";
    return false;
  }
  g_s32.state.opMode = actual;
  return true;
}

bool appSetBrakeMode(int mode, String &error) {
  if (mode < 0 || mode > 3) { error = "Unknown brake mode"; return false; }
  refreshModeCache();
  const bool torqueLoop = g_s32.state.loopMode == s32::LOOP_COMPLIANT ||
                          g_s32.state.loopMode == s32::LOOP_DIRECT_TORQUE;
  if (torqueLoop && (mode == 1 || mode == 2)) {
    error = "Cool brake and Hard brake are not available in Compliant or Direct torque";
    return false;
  }
  if (mode == 3 && !g_s32.state.torqueReady()) {
    error = "Compliant stop needs a successful torque calibration";
    return false;
  }
  if (!takeManualControl(millis(), error)) return false;
  if (!g_s32.setBrakeMode((uint8_t)mode)) {
    error = "The S32 rejected the brake mode";
    return false;
  }
  delayKeepRs485(40);
  uint16_t actual = 0xFFFF;
  if (!g_s32.read(s32::REG_BRAKE_MODE, 1, &actual) || actual != (uint16_t)mode) {
    error = "The S32 did not accept that brake mode";
    return false;
  }
  g_s32.state.brakeMode = actual;
  return true;
}

bool appStartHoming(String &error) {
  if (!configuredAndLinked(error)) return false;
  if (!g_s32.state.homingCapable()) {
    error = "Homing needs extended S32 firmware with homing support";
    return false;
  }
  if (!takeManualControl(millis(), error)) return false;
  g_owner = OWNER_HOMING;
  g_ownerSetMs = millis();
  if (!g_s32.startHoming(g_settings.homingVelocity, (uint8_t)g_settings.homingDirection,
                         g_settings.homingThreshold, g_settings.homingTimeout)) {
    g_owner = OWNER_NONE;
    error = "Could not start homing";
    return false;
  }
  g_s32.state.homingState = s32::HOMING_RUNNING;
  g_s32.state.homingResult = 0;
  delayKeepRs485(90);
  uint16_t regs[2] = {s32::HOMING_IDLE, 0};
  if (g_s32.read(s32::REG_HOMING_STATE, 2, regs)) {
    g_s32.state.homingState = regs[0];
    g_s32.state.homingResult = regs[1];
    if (regs[0] == s32::HOMING_FAILED) {
      g_owner = OWNER_NONE;
      if (regs[1] == 1) error = "Homing settings are outside the allowed range";
      else if (regs[1] == 5) error = "A Hold input is active. Release the contact first.";
      else if (regs[1] == 4) error = "An input condition is open";
      else error = "The S32 rejected the homing start";
      return false;
    }
  }
  return true;
}

bool appAbortHoming(String &error) {
  if (!configuredAndLinked(error)) return false;
  if (!g_s32.state.homingCapable()) {
    error = "Homing is not supported by this S32 firmware";
    return false;
  }
  if (!g_s32.abortHoming()) {
    error = "The S32 did not accept the homing abort";
    return false;
  }
  delayKeepRs485(60);
  g_s32.state.homingState = s32::HOMING_FAILED;
  g_s32.state.homingResult = 6;
  if (g_owner == OWNER_HOMING) g_owner = OWNER_NONE;
  return true;
}

bool appMove(float value, bool relative, String &error) {
  if (!takeManualControl(millis(), error)) return false;
  if (!isfinite(value) || fabsf(value) > 36000.0f) {
    error = "Target must be between -36000 and +36000 degrees";
    return false;
  }
  refreshModeCache();
  const s32::State &s = g_s32.state;
  if (s.loopMode == s32::LOOP_DIRECT_TORQUE) {
    error = "Moves are not available in Direct torque. Select Closed loop or Compliant first.";
    return false;
  }
  if (relative) {
    if (s.opMode == s32::OP_REL_ANGLE && appMotionMoving()) {
      error = "Wait for the current relative move to finish";
      return false;
    }
    if (s.opMode == s32::OP_SPEED) {
      g_s32.writeFloat(s32::REG_TARGET_RPM, 0.0f);
      delayKeepRs485(30);
    }
    if (!g_s32.moveRelative(value)) { error = "Could not start relative move"; return false; }
    delayKeepRs485(40);
    g_s32.state.opMode = s32::OP_REL_ANGLE;
    return true;
  }
  if (s.opMode == s32::OP_SPEED) {
    g_s32.writeFloat(s32::REG_TARGET_RPM, 0.0f);
    delayKeepRs485(30);
  }
  if (s.opMode != s32::OP_ABSOLUTE) {
    // Preload the current position before selecting Absolute Angle so the
    // S32 cannot jump to a stale target.
    if (!g_s32.writeFloat(s32::REG_TARGET_ANGLE, s.position())) {
      error = "Could not prepare Absolute Angle mode";
      return false;
    }
    delayKeepRs485(20);
    if (!g_s32.setOpMode(s32::OP_ABSOLUTE)) {
      error = "Could not select Absolute Angle";
      return false;
    }
    delayKeepRs485(30);
  }
  if (!g_s32.moveAbsolute(value)) { error = "Could not start move"; return false; }
  delayKeepRs485(30);
  g_s32.state.opMode = s32::OP_ABSOLUTE;
  return true;
}

bool appStopHold(String &error) {
  if (!g_s32.state.linkOk) {
    error = "No response from the S32";
    return false;
  }
  if (!g_s32.stopHold()) {
    error = "The S32 did not acknowledge stop/hold";
    return false;
  }
  if (g_s32.state.v2) {
    // Redundant abort/clear in case a trajectory was active when the stop
    // register was written; both paths end in hold.
    g_s32.write(s32::REG_TRAJ_CONTROL, 5);
  }
  const bool hadStream = g_stream.active;
  stopStreamInternal(false);
  if (g_playback.active) stopPlaybackInternal(false);
  g_owner = OWNER_NONE;
  if (hadStream) {
    webBroadcastRelease("Live control stopped by Stop. Release the control before starting again.");
  }
  return true;
}

bool appFreewheel(String &error) {
  if (!g_s32.state.linkOk) {
    error = "No response from the S32";
    return false;
  }
  // End extended stream/trajectory first so a pending watchdog cannot
  // re-enable torque outputs after freewheel.
  if (g_s32.state.v2) {
    g_s32.write(s32::REG_STREAM_CONTROL, 0);
    g_s32.write(s32::REG_TRAJ_CONTROL, 5);
  }
  if (!g_s32.freewheel()) {
    error = "The S32 did not acknowledge freewheel";
    return false;
  }
  const bool hadStream = g_stream.active;
  stopStreamInternal(false);
  if (g_playback.active) stopPlaybackInternal(false);
  g_owner = OWNER_NONE;
  if (hadStream) {
    webBroadcastRelease("Live control stopped by Freewheel. Release the control before starting again.");
  }
  return true;
}

bool appZero(String &error) {
  if (!configuredAndLinked(error)) return false;
  if (g_s32.state.homingActive() || g_owner == OWNER_HOMING) {
    error = "Wait for homing to finish before setting zero";
    return false;
  }
  if (g_playback.active || g_stream.active) { error = "Stop motion before setting zero"; return false; }
  if (motionBlockedByRs485(millis())) { error = "The RS485 master is currently controlling motion"; return false; }
  if (!g_s32.zeroPosition()) { error = "Could not set zero"; return false; }
  return true;
}

bool appClearFault(String &error) {
  if (!configuredAndLinked(error)) return false;
  if (!g_s32.clearFault()) { error = "Could not clear the fault"; return false; }
  return true;
}

bool appApplyConfig(const String &body, String &error) {
  if (!configuredAndLinked(error)) return false;
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body);
  if (err) { error = "Invalid settings"; return false; }

  auto inRange = [](float v, float lo, float hi) { return isfinite(v) && v >= lo && v <= hi; };

  if (doc["maxVelocity"].is<float>()) {
    float v = doc["maxVelocity"] | g_settings.maxVelocity;
    if (!inRange(v, 1.0f, 1000.0f)) { error = "Max speed must be 1 to 1000 RPM"; return false; }
    if (!g_s32.writeFloat(s32::REG_MAX_VELOCITY, v)) { error = "Could not save maximum speed"; return false; }
    g_settings.maxVelocity = v;
  }
  if (doc["maxAcceleration"].is<float>()) {
    float v = doc["maxAcceleration"] | g_settings.maxAcceleration;
    if (!inRange(v, 1.0f, 330.0f)) { error = "Max acceleration must be 1 to 330 rev/s²"; return false; }
    if (!g_s32.writeFloat(s32::REG_MAX_ACCEL, v)) { error = "Could not save maximum acceleration"; return false; }
    g_settings.maxAcceleration = v;
  }
  if (doc["runCurrent"].is<int>()) {
    int v = doc["runCurrent"] | 0;
    if (v < 1 || v > 100) { error = "Run current must be 1 to 100%"; return false; }
    if (!g_s32.write(s32::REG_RUN_CURRENT, (uint16_t)v)) { error = "Could not save running current"; return false; }
    g_settings.runCurrent = (uint16_t)v;
  }
  if (doc["homingVelocity"].is<float>() || doc["homingDirection"].is<int>() ||
      doc["homingThreshold"].is<int>() || doc["homingTimeout"].is<int>()) {
    if (!g_s32.state.homingCapable()) {
      error = "Homing settings need extended S32 firmware with homing support";
      return false;
    }
    float vel = doc["homingVelocity"] | g_settings.homingVelocity;
    int dir = doc["homingDirection"] | (int)g_settings.homingDirection;
    int thr = doc["homingThreshold"] | (int)g_settings.homingThreshold;
    int tmo = doc["homingTimeout"] | (int)g_settings.homingTimeout;
    if (!inRange(vel, 10.0f, 1000.0f)) { error = "Homing velocity must be 10 to 1000 RPM"; return false; }
    if (dir != 0 && dir != 1) { error = "Homing direction must be CCW or CW"; return false; }
    if (thr < -64 || thr > 63) { error = "Homing threshold must be -64 to 63"; return false; }
    if (tmo < 1 || tmo > 600) { error = "Homing timeout must be 1 to 600 seconds"; return false; }
    if (!g_s32.writeFloat(s32::REG_HOMING_VELOCITY, vel) ||
        !g_s32.write(s32::REG_HOMING_DIRECTION, (uint16_t)dir) ||
        !g_s32.write(s32::REG_HOMING_THRESHOLD, (uint16_t)(int16_t)thr) ||
        !g_s32.write(s32::REG_HOMING_TIMEOUT, (uint16_t)tmo)) {
      error = "Could not save homing settings";
      return false;
    }
    g_settings.homingVelocity = vel;
    g_settings.homingDirection = (uint16_t)dir;
    g_settings.homingThreshold = (int16_t)thr;
    g_settings.homingTimeout = (uint16_t)tmo;
  }
  if (doc["stiffness"].is<int>()) {
    int v = doc["stiffness"] | 3;
    if (v < 1 || v > 5) { error = "Stiffness must be between 1 and 5"; return false; }
    if (!g_s32.state.torqueCapable()) { error = "Compliant control is not available"; return false; }
    if (!g_s32.write(s32::REG_RESPONSE, (uint16_t)v)) { error = "Could not save stiffness"; return false; }
    g_settings.stiffness = (uint16_t)v;
    g_settings.manualGains = false;
  }
  if (doc["complianceTorque"].is<float>()) {
    float v = doc["complianceTorque"] | g_settings.complianceTorque;
    if (!inRange(v, 0.0f, 100.0f)) { error = "Maximum spring force must be 0 to 100%"; return false; }
    if (!g_s32.state.torqueCapable()) { error = "Compliant control is not available"; return false; }
    if (!g_s32.writeFloat(s32::REG_COMPLIANCE, v)) { error = "Could not save spring force limit"; return false; }
    g_settings.complianceTorque = v;
  }
  if (doc["torqueLimit"].is<float>()) {
    float v = doc["torqueLimit"] | g_settings.torqueLimit;
    if (!inRange(v, 0.0f, 100.0f)) { error = "Torque limit must be 0 to 100%"; return false; }
    if (!g_s32.state.torqueCapable()) { error = "Compliant control is not available"; return false; }
    if (!g_s32.writeFloat(s32::REG_TORQUE_LIMIT, v)) { error = "Could not save torque limit"; return false; }
    g_settings.torqueLimit = v;
  }
  if (doc["yieldBand"].is<float>()) {
    float v = doc["yieldBand"] | g_settings.yieldBand;
    if (!inRange(v, 0.05f, 30.0f)) { error = "Yield band must be 0.05 to 30 degrees"; return false; }
    if (!g_s32.state.torqueCapable()) { error = "Compliant control is not available"; return false; }
    if (!g_s32.writeFloat(s32::REG_YIELD_BAND, v)) { error = "Could not save yield band"; return false; }
    g_settings.yieldBand = v;
  }
  if (doc["kp"].is<float>() || doc["kd"].is<float>() || doc["ki"].is<float>()) {
    if (!g_s32.state.torqueCapable()) { error = "Manual gains require compliant firmware"; return false; }
    float kp = doc["kp"] | g_s32.state.kp;
    float kd = doc["kd"] | g_s32.state.kd;
    float ki = doc["ki"] | g_s32.state.ki;
    if (!inRange(kp, 0.01f, 20.0f) || !inRange(kd, 0.0f, 5.0f) || !inRange(ki, 0.0f, 50.0f)) {
      error = "Manual gains are outside the allowed range";
      return false;
    }
    if (!g_s32.writeFloat(s32::REG_KP, kp) || !g_s32.writeFloat(s32::REG_KD, kd) ||
        !g_s32.writeFloat(s32::REG_KI, ki)) {
      error = "Could not write manual gains";
      return false;
    }
    g_settings.stiffness = 0;
    g_settings.manualGains = true;
    g_settings.kp = kp;
    g_settings.kd = kd;
    g_settings.ki = ki;
  }
  persistSettings();
  delay(30);
  g_s32.poll(millis() + 1000);
  if (doc["kp"].is<float>() || doc["kd"].is<float>() || doc["ki"].is<float>()) {
    g_s32.write(s32::REG_RESPONSE, 0);
  }
  return true;
}

bool appSetInputConfig(int index, uint16_t cfg, String &error) {
  if (index < 0 || index >= 4) { error = "Unknown input"; return false; }
  const uint8_t action = (uint8_t)((cfg >> 2) & 0x07);
  if (((cfg >> 5) & 0x03) != 0) { error = "Reserved input bits must be zero"; return false; }
  if (action > 4) { error = "Unknown input action"; return false; }
  if (!configuredAndLinked(error)) return false;
  if (!g_s32.state.ioCapable()) {
    error = "The connected S32 firmware does not provide inputs";
    return false;
  }
  if (!g_s32.write(s32::REG_INPUT_BASE + index * 2, cfg)) {
    error = "Could not configure the input";
    return false;
  }
  g_settings.inputCfg[index] = cfg;
  persistSettings();
  delay(60);
  g_s32.poll(millis() + 1000);
  g_inputSeen[index] = (uint8_t)g_s32.state.inputCounter[index];
  return true;
}

bool appSaveRs485(bool enabled, uint32_t baud, uint8_t unit, String &error) {
  if (unit < 1 || unit > 247) { error = "Modbus address must be 1 to 247"; return false; }
  if (!(baud == 9600 || baud == 19200 || baud == 38400 || baud == 57600 || baud == 115200)) {
    error = "Unsupported RS485 baud rate";
    return false;
  }
  g_settings.rs485Enabled = enabled;
  g_settings.rs485Baud = baud;
  g_settings.rs485Unit = unit;
  persistSettings();
  rs485Reinit();
  return true;
}

bool appPrepareForUpdate(String &error) {
  if (!g_s32.state.linkOk) {
    error = "No response from the S32; cannot confirm the motor is stopped";
    return false;
  }
  if (!appStopHold(error)) return false;
  stopStreamInternal(false);
  if (g_playback.active) stopPlaybackInternal(false);
  g_owner = OWNER_NONE;
  return true;
}

// ---------------------------------------------------------------------------
// RS485 gateway (external Modbus RTU slave -> S32 master)
// ---------------------------------------------------------------------------
static uint8_t rsBuf[260];
static size_t rsLen = 0;
static uint32_t rsLastByteUs = 0;
static uint16_t rsGapUs = 4000;
static bool rsSerialStarted = false;

static bool isMotionRegister(uint16_t addr) {
  // Commands that can move, stop, release, zero or re-arm the motor.
  return (addr >= 8 && addr <= 17) || (addr >= 22 && addr <= 23) ||
         (addr >= 47 && addr <= 51) || (addr >= 80 && addr <= 87) ||
         (addr >= 100 && addr <= 104) || (addr >= 110 && addr <= 123);
}

static bool requestWritesMotion(uint8_t func, uint16_t addr, uint16_t count, uint16_t singleValue) {
  (void)singleValue;
  if (func == 0x06) return isMotionRegister(addr);
  if (func == 0x10) {
    for (uint16_t i = 0; i < count; i++) {
      if (isMotionRegister((uint16_t)(addr + i))) return true;
    }
  }
  return false;
}

static bool rs485MotionAllowed() {
  if (g_playback.active || g_stream.active) return false;
  if (g_owner == OWNER_GUI || g_owner == OWNER_HOMING) return false;
  return true;
}

static void clearMotionAfterExternalStop() {
  const bool hadGuiOwner = g_stream.active || g_playback.active;
  g_stream.active = false;
  g_stream.control = 0;
  g_stream.value = 0.0f;
  g_playback.active = false;
  g_playback.paused = false;
  g_owner = OWNER_NONE;
  g_rs485LeaseUntil = 0;
  if (hadGuiOwner) {
    webBroadcastError("Stopped by RS485 master. Release the control before starting again.");
  }
}

static bool rsTxActive = false;
static uint32_t rsTxEndUs = 0;

static void rs485SendRaw(const uint8_t *data, size_t len) {
  if (!g_settings.rs485Enabled || len == 0) return;
  digitalWrite(PIN_RS485_DE, HIGH);
  delayMicroseconds(20);
  // The TX ring buffer is sized for a maximum Modbus response (255 bytes),
  // so this queues the frame without waiting for the wire. DE is released by
  // the time-based pump below; blocking here for ~266 ms at 9600 baud would
  // otherwise stall the 20 Hz live stream and playback feeder.
  size_t queued = SerialRs485.write(data, len);
  uint64_t durUs = ((uint64_t)queued * 10ULL * 1000000ULL + g_settings.rs485Baud / 2) /
                   g_settings.rs485Baud + 1500ULL;
  rsTxEndUs = micros() + (uint32_t)durUs;
  rsTxActive = queued > 0;
  if (!rsTxActive) digitalWrite(PIN_RS485_DE, LOW);
  g_rs485.framesTx++;
  g_rs485.lastActivityMs = millis();
}

static void rs485TxPump() {
  if (!rsTxActive) return;
  if ((int32_t)(micros() - rsTxEndUs) >= 0) {
    digitalWrite(PIN_RS485_DE, LOW);
    // Discard any locally echoed bytes from the receiver.
    while (SerialRs485.available()) SerialRs485.read();
    rsTxActive = false;
  }
}

void appServiceRs485() { rs485TxPump(); }
bool appRs485TxBusy() { return rsTxActive; }

static void delayKeepRs485(uint32_t ms) {
  uint32_t start = millis();
  while ((uint32_t)(millis() - start) < ms) {
    appServiceRs485();
    delay(2);
  }
}

static void rs485SendException(uint8_t unit, uint8_t func, uint8_t code) {
  uint8_t resp[5] = {unit, (uint8_t)(func | 0x80), code, 0, 0};
  modbus::appendCrc(resp, 3);
  g_rs485.exceptions++;
  rs485SendRaw(resp, sizeof(resp));
}

static uint8_t s32ExceptionFor(uint8_t fallback) {
  uint8_t ex = g_s32.lastProxyException();
  return ex ? ex : fallback;
}

static void rs485HandleFrame(const uint8_t *frame, size_t len) {
  if (len < 4) {
    g_rs485.crcErrors++;
    return;
  }
  if (!modbus::checkCrc(frame, len)) {
    g_rs485.crcErrors++;
    return;
  }
  const uint8_t unit = frame[0];
  if (unit == 0 || unit != g_settings.rs485Unit) return;

  const uint8_t func = frame[1];
  g_rs485.framesRx++;
  g_rs485.lastActivityMs = millis();

  if (func == 0x03) {
    if (len != 8) { rs485SendException(unit, func, modbus::EX_ILLEGAL_VALUE); return; }
    uint16_t addr = ((uint16_t)frame[2] << 8) | frame[3];
    uint16_t count = ((uint16_t)frame[4] << 8) | frame[5];
    if (count == 0 || count > 125) { rs485SendException(unit, func, modbus::EX_ILLEGAL_VALUE); return; }
    if ((uint32_t)addr + count > 128) { rs485SendException(unit, func, modbus::EX_ILLEGAL_ADDRESS); return; }
    uint16_t regs[125];
    if (!g_s32.read(addr, count, regs)) {
      rs485SendException(unit, func, s32ExceptionFor(modbus::EX_GATEWAY_FAILURE));
      if (g_s32.lastProxyException() == 0) g_rs485.timeouts++;
      return;
    }
    uint8_t resp[5 + 250];
    resp[0] = unit;
    resp[1] = 0x03;
    resp[2] = (uint8_t)(count * 2);
    for (uint16_t i = 0; i < count; i++) {
      resp[3 + i * 2] = (uint8_t)(regs[i] >> 8);
      resp[4 + i * 2] = (uint8_t)(regs[i] & 0xFF);
    }
    modbus::appendCrc(resp, 3 + count * 2);
    rs485SendRaw(resp, 5 + count * 2);
    return;
  }

  if (func == 0x06) {
    if (len != 8) { rs485SendException(unit, func, modbus::EX_ILLEGAL_VALUE); return; }
    uint16_t addr = ((uint16_t)frame[2] << 8) | frame[3];
    uint16_t value = ((uint16_t)frame[4] << 8) | frame[5];
    if (addr >= 128) { rs485SendException(unit, func, modbus::EX_ILLEGAL_ADDRESS); return; }
    const bool motion = requestWritesMotion(func, addr, 1, value);
    const bool isStop = (addr == s32::REG_STOP_HOLD && value != 0) ||
                        (addr == s32::REG_BRAKE_MODE && value == 3) ||
                        (addr == s32::REG_HOMING_CONTROL && value == 2);
    // Stop/hold is always accepted and clears ownership, even while this
    // browser or a replay is streaming motion.
    if (motion && !isStop && !rs485MotionAllowed()) {
      rs485SendException(unit, func, modbus::EX_SLAVE_BUSY);
      return;
    }
    if (!g_s32.write(addr, value)) {
      rs485SendException(unit, func, s32ExceptionFor(modbus::EX_GATEWAY_FAILURE));
      if (g_s32.lastProxyException() == 0) g_rs485.timeouts++;
      return;
    }
    if (isStop) {
      clearMotionAfterExternalStop();
    } else if (motion) {
      g_owner = OWNER_RS485;
      g_ownerSetMs = millis();
      g_rs485LeaseUntil = millis() + 1500;
    }
    uint8_t resp[8];
    memcpy(resp, frame, 6);
    resp[0] = unit;
    modbus::appendCrc(resp, 6);
    rs485SendRaw(resp, 8);
    return;
  }

  if (func == 0x10) {
    if (len < 9) { rs485SendException(unit, func, modbus::EX_ILLEGAL_VALUE); return; }
    uint16_t addr = ((uint16_t)frame[2] << 8) | frame[3];
    uint16_t count = ((uint16_t)frame[4] << 8) | frame[5];
    uint8_t byteCount = frame[6];
    if (count == 0 || count > 123 || byteCount != count * 2 || len != (size_t)(9 + count * 2)) {
      rs485SendException(unit, func, modbus::EX_ILLEGAL_VALUE);
      return;
    }
    if (addr >= 128 || (uint32_t)addr + count > 128) {
      rs485SendException(unit, func, modbus::EX_ILLEGAL_ADDRESS);
      return;
    }
    const bool motion = requestWritesMotion(func, addr, count, 0);
    uint16_t regs[123];
    for (uint16_t i = 0; i < count; i++) {
      regs[i] = ((uint16_t)frame[7 + i * 2] << 8) | frame[8 + i * 2];
    }
    bool isStop = false;
    for (uint16_t i = 0; i < count; i++) {
      const uint16_t regAddr = (uint16_t)(addr + i);
      if ((regAddr == s32::REG_STOP_HOLD && regs[i] != 0) ||
          (regAddr == s32::REG_BRAKE_MODE && regs[i] == 3) ||
          (regAddr == s32::REG_HOMING_CONTROL && regs[i] == 2)) {
        isStop = true;
      }
    }
    if (motion && !isStop && !rs485MotionAllowed()) {
      rs485SendException(unit, func, modbus::EX_SLAVE_BUSY);
      return;
    }
    if (!g_s32.writeMany(addr, regs, count)) {
      rs485SendException(unit, func, s32ExceptionFor(modbus::EX_GATEWAY_FAILURE));
      if (g_s32.lastProxyException() == 0) g_rs485.timeouts++;
      return;
    }
    if (isStop) {
      clearMotionAfterExternalStop();
    } else if (motion) {
      g_owner = OWNER_RS485;
      g_ownerSetMs = millis();
      g_rs485LeaseUntil = millis() + 1500;
    }
    uint8_t resp[8];
    memcpy(resp, frame, 6);
    resp[0] = unit;
    modbus::appendCrc(resp, 6);
    rs485SendRaw(resp, 8);
    return;
  }

  rs485SendException(unit, func, modbus::EX_ILLEGAL_FUNCTION);
}

void rs485Reinit() {
  if (rsSerialStarted) {
    SerialRs485.end();
    rsSerialStarted = false;
  }
  pinMode(PIN_RS485_DE, OUTPUT);
  digitalWrite(PIN_RS485_DE, LOW);
  rsLen = 0;
  rsTxActive = false;
  if (!g_settings.rs485Enabled) return;
  SerialRs485.setTxBufferSize(400);
  SerialRs485.begin(g_settings.rs485Baud, SERIAL_8N1, PIN_RS485_RX, PIN_RS485_TX);
  rsSerialStarted = true;
  uint32_t gap = 38500000UL / g_settings.rs485Baud;
  if (gap < 2000) gap = 2000;
  rsGapUs = (uint16_t)gap;
  g_rs485 = Rs485Stats{};
}

static void rs485Poll(uint32_t now) {
  (void)now;
  // In open setup mode the bridge is completely silent: an external master
  // on RS485 must not be able to move or re-arm the motor before a password
  // has been configured. Setup completion enables it immediately.
  if (!g_settings.rs485Enabled) return;
  rs485TxPump();
  if (!g_settings.configured) {
    // Silent in open setup mode. Discard any bytes so a later setup cannot
    // inherit a stale partial request.
    while (SerialRs485.available()) SerialRs485.read();
    rsLen = 0;
    return;
  }
  if (rsTxActive) return; // own transmitter owns the bus until DE drops
  const uint32_t nowUs = micros();
  while (SerialRs485.available()) {
    int c = SerialRs485.read();
    if (c < 0) break;
    if (rsLen < sizeof(rsBuf)) {
      rsBuf[rsLen++] = (uint8_t)c;
    } else {
      rsLen = 0;
      g_rs485.crcErrors++;
    }
    rsLastByteUs = nowUs;
  }
  if (rsLen > 0 && (uint32_t)(nowUs - rsLastByteUs) > rsGapUs) {
    uint8_t copy[260];
    size_t len = rsLen;
    memcpy(copy, rsBuf, len);
    rsLen = 0;
    rs485HandleFrame(copy, len);
  }
}

// ---------------------------------------------------------------------------
// Status JSON
// ---------------------------------------------------------------------------
static const char *loopModeName(uint16_t mode) {
  switch (mode) {
    case 0: return "open";
    case 1: return "closed";
    case 2: return "compliant";
    case 3: return "direct_torque";
    default: return "unknown";
  }
}

static const char *ownerName(MotionOwner owner) {
  switch (owner) {
    case OWNER_GUI: return "gui";
    case OWNER_PLAYBACK: return "playback";
    case OWNER_RS485: return "rs485";
    case OWNER_HOMING: return "homing";
    default: return "none";
  }
}

static void addNetwork(JsonObject net) {
  net["configured"] = g_settings.configured;
  net["name"] = g_settings.name;
  net["apSsid"] = g_apSsid;
  net["hostname"] = g_hostname + ".local";
  net["apIp"] = WiFi.softAPIP().toString();
  net["apPasswordSet"] = g_settings.password.length() >= 8;
  net["apClients"] = WiFi.softAPgetStationNum();
  bool sta = WiFi.status() == WL_CONNECTED;
  net["stationConnected"] = sta;
  net["stationIp"] = sta ? WiFi.localIP().toString() : String("");
  net["stationSsid"] = g_settings.staSsid;
  net["mac"] = appMacString();
}

static void addLink(JsonObject link) {
  link["ok"] = g_s32.state.linkOk;
  link["v2"] = g_s32.state.v2;
  link["profile"] = g_s32.state.profile;
  link["caps"] = g_s32.state.caps;
  link["ageMs"] = g_s32.ageMs(millis());
  link["okCount"] = g_s32.state.okCount;
  link["errors"] = g_s32.state.errorCount;
  link["timeouts"] = g_s32.state.timeouts;
  link["lastException"] = g_s32.state.lastException;
}

static void addMotion(JsonObject m) {
  const s32::State &s = g_s32.state;
  m["position"] = s.position();
  m["angle"] = s.angle;
  m["torquePosition"] = s.torquePosition;
  m["velocityRpm"] = s.velocity();
  m["driverRpm"] = s.driverRpm;
  m["encoderRpm"] = s.encoderRpm;
  m["motorState"] = s.motorState;
  m["moving"] = appMotionMoving();
  m["stalled"] = s.stall != 0;
  m["loopMode"] = s.loopMode;
  m["loopName"] = loopModeName(s.loopMode);
  m["opMode"] = s.opMode;
  m["brakeMode"] = s.brakeMode;
  m["maxVelocity"] = s.maxVelocity;
  m["maxAcceleration"] = s.maxAccel;
  m["runCurrent"] = s.runCurrent;
  m["targetAngle"] = s.targetAngle;
  m["targetRpm"] = s.targetRpm;
  m["relativeAngle"] = s.relativeAngle;
  m["torque"] = s.torque;
  m["targetError"] = s.targetError;
  m["current"] = s.current;
  m["fullScaleCurrent"] = s.fullScaleCurrent;
  m["effectiveYieldBand"] = s.effectiveYieldBand;
  m["complianceTorque"] = s.compliance;
  m["torqueLimit"] = s.torqueLimit;
  m["yieldBand"] = s.yieldBand;
  m["stiffness"] = s.response;
  m["kp"] = s.kp;
  m["kd"] = s.kd;
  m["ki"] = s.ki;
  m["torqueCapable"] = s.torqueCapable();
  m["torqueReady"] = s.torqueReady();
  m["outputsEnabled"] = s.outputsEnabled();
  m["saturated"] = s.currentSaturated();
  m["overtemp"] = s.overtemp();
  m["torqueFault"] = s.torqueFault;
  m["calFault"] = s.calFault;
  m["overruns"] = s.overruns;
  m["directTorque"] = s.directTorque;
  m["streamCapable"] = s.streamCapable();
  m["trajectoryCapable"] = s.trajectoryCapable();
  m["ioCapable"] = s.ioCapable();
  m["homingCapable"] = s.homingCapable();

  JsonObject hm = m["homing"].to<JsonObject>();
  hm["capable"] = s.homingCapable();
  hm["active"] = s.homingActive();
  hm["state"] = s.homingState;
  hm["result"] = s.homingResult;
  hm["velocity"] = s.homingVelocity;
  hm["direction"] = s.homingDirection;
  hm["threshold"] = s.homingThreshold;
  hm["timeout"] = s.homingTimeout;
  hm["configuredVelocity"] = g_settings.homingVelocity;
  hm["configuredDirection"] = g_settings.homingDirection;
  hm["configuredThreshold"] = g_settings.homingThreshold;
  hm["configuredTimeout"] = g_settings.homingTimeout;

  JsonObject st = m["stream"].to<JsonObject>();
  st["active"] = g_stream.active;
  st["control"] = g_stream.control;
  st["status"] = s.streamStatus;
  st["epoch"] = s.streamEpoch;
  st["value"] = g_stream.value;

  JsonObject tr = m["traj"].to<JsonObject>();
  tr["active"] = g_playback.active;
  tr["state"] = s.trajState;
  tr["fill"] = s.trajFill;
  tr["capacity"] = s.trajCapacity;
  tr["total"] = s.trajTotal;
  tr["consumed"] = s.trajConsumed;
  tr["underruns"] = s.trajUnderruns;
  tr["lastError"] = s.trajLastError;
  tr["sampleMs"] = s.trajSampleMs;

  m["owner"] = ownerName(g_owner);
  m["rs485Lease"] = motionBlockedByRs485(millis());
  m["gatesSatisfied"] = gatesSatisfied();

  static const char *pins[4] = {"D0", "D1", "D7", "D8"};
  JsonArray inputs = m["inputs"].to<JsonArray>();
  for (uint8_t i = 0; i < 4; i++) {
    JsonObject in = inputs.add<JsonObject>();
    uint16_t cfg = s.inputCfg[i];
    in["index"] = i;
    in["pin"] = pins[i];
    in["cfg"] = cfg;
    in["enabled"] = (cfg & 1) != 0;
    in["activeLow"] = (cfg & 2) != 0;
    in["action"] = (cfg >> 2) & 7;
    in["debounceMs"] = cfg >> 7;
    in["active"] = s.ioCapable() && (cfg & 1) && ((s.inputMask & (1u << i)) != 0);
    in["stateRaw"] = (s.inputMask & (1u << i)) != 0;
    in["counter"] = s.inputCounter[i];
  }
}

static void addRs485(JsonObject rs) {
  rs["enabled"] = g_settings.rs485Enabled;
  rs["baud"] = g_settings.rs485Baud;
  rs["unit"] = g_settings.rs485Unit;
  rs["framesRx"] = g_rs485.framesRx;
  rs["framesTx"] = g_rs485.framesTx;
  rs["exceptions"] = g_rs485.exceptions;
  rs["crcErrors"] = g_rs485.crcErrors;
  rs["timeouts"] = g_rs485.timeouts;
  rs["lastActivityMs"] = g_rs485.lastActivityMs;
}

String appStatusJson() {
  JsonDocument doc;
  doc["ts"] = millis();
  doc["version"] = FW_VERSION;
  doc["product"] = FW_PRODUCT;

  JsonObject info = doc["info"].to<JsonObject>();
  info["configured"] = g_settings.configured;
  info["name"] = g_settings.name;
  info["apSsid"] = g_apSsid;
  info["hostname"] = g_hostname + ".local";
  info["apIp"] = WiFi.softAPIP().toString();

  JsonObject net = doc["network"].to<JsonObject>();
  addNetwork(net);

  JsonObject link = doc["link"].to<JsonObject>();
  addLink(link);

  JsonObject motion = doc["motion"].to<JsonObject>();
  addMotion(motion);

  JsonObject rec = doc["recording"].to<JsonObject>();
  rec["active"] = g_rec.active;
  rec["count"] = g_recSamples.size();
  rec["startedMs"] = g_rec.startedMs;
  rec["overflow"] = g_rec.overflow;
  rec["error"] = g_rec.error;

  JsonObject pb = doc["playback"].to<JsonObject>();
  pb["active"] = g_playback.active;
  pb["paused"] = g_playback.paused;
  pb["jobId"] = g_playback.jobId;
  pb["total"] = g_playback.total;
  pb["consumed"] = g_playback.consumed;
  pb["speed"] = g_playback.speed;
  pb["repeat"] = g_playback.repeat;
  pb["error"] = g_playback.error;
  pb["lastJobId"] = g_lastJobId;

  JsonObject rs = doc["rs485"].to<JsonObject>();
  addRs485(rs);

  String out;
  serializeJson(doc, out);
  return out;
}

// ---------------------------------------------------------------------------
// Setup / main loop
// ---------------------------------------------------------------------------
void appBegin() {
  Serial.begin(115200);
  delay(150);
  Serial.printf("\n=== %s %s ===\n", FW_PRODUCT, FW_VERSION);

  loadSettings();
  WiFi.mode(WIFI_AP);
  delay(100);
  makeIdentity();
  makeToken();

  if (!jobs::begin()) {
    Serial.println("[fs] LittleFS mount failed");
  }
  prefs.begin(SETTINGS_NAMESPACE, false);
  g_lastJobId = prefs.getString("lastJob", "");
  prefs.end();

  SerialS32.begin(S32_BAUD, SERIAL_8N1, PIN_S32_RX, PIN_S32_TX);
  g_s32.begin(&SerialS32);

  startWifi();
  rs485Reinit();

  webBegin();
  Serial.printf("[ready] AP %s  setup=%s\n", g_apSsid.c_str(),
                g_settings.configured ? "configured" : "OPEN");
}

void appLoop() {
  uint32_t now = millis();
  dnsServer.processNextRequest();
  webLoop();

  now = millis();
  g_s32.poll(now);

  // A completed setup without a reboot must apply the saved defaults again
  // (setup mode itself only releases the driver and never applies motion config).
  static bool prevConfigured = false;
  if (g_settings.configured && !prevConfigured) {
    g_cfgApplied = false;
  }
  prevConfigured = g_settings.configured;

  // Apply persisted motor/input settings once each time the S32 link comes up.
  if (g_s32.state.linkOk) {
    if (!g_lastLinkOk) g_linkUpSince = now;
    if (!g_cfgApplied && (uint32_t)(now - g_linkUpSince) > 150) {
      applyMotorSettings();
      g_cfgApplied = true;
    }
  } else {
    g_cfgApplied = false;
    g_inputSeenValid = false;
  }
  g_lastLinkOk = g_s32.state.linkOk;

  // A locally latched Hold input owns the motor until its contact is released.
  // Clear browser/replay ownership here even if the S32 event counter was
  // missed (for example a contact already closed when the input was enabled).
  if (g_s32.state.linkOk && g_s32.state.v2 && holdInputActive()) {
    const bool hadOwner = g_stream.active || g_playback.active ||
                          g_owner == OWNER_GUI || g_owner == OWNER_PLAYBACK;
    if (g_stream.active) {
      g_stream.active = false;
      g_stream.control = 0;
    }
    if (g_playback.active) stopPlaybackInternal(false, "Stopped by hold input");
    if (g_owner == OWNER_GUI || g_owner == OWNER_PLAYBACK) g_owner = OWNER_NONE;
    if (hadOwner) {
      webBroadcastError("Stopped by hold input. Release the control before starting again.");
    }
  }

  if (g_s32.state.linkOk && g_s32.state.v2 && g_inputSeenValid) {
    for (uint8_t i = 0; i < 4; i++) {
      uint8_t counter = (uint8_t)g_s32.state.inputCounter[i];
      if (counter != g_inputSeen[i]) {
        g_inputSeen[i] = counter;
        uint16_t cfg = g_s32.state.inputCfg[i];
        uint8_t action = (cfg >> 2) & 7;
        if (action == 1) {
          // The S32 has already stopped locally; bring the gateway state in line.
          g_stream.active = false;
          if (g_playback.active) stopPlaybackInternal(false, "Stopped by input");
          g_owner = OWNER_NONE;
        } else if (action == 2 && g_playback.active) {
          String dummy;
          appPausePlayback(!g_playback.paused, dummy);
        } else if (action == 3) {
          if (g_playback.active) {
            String dummy;
            appStopPlayback(dummy);
          } else if (g_lastJobId.length() && !g_rec.active) {
            String err;
            appStartPlayback(g_lastJobId, 1.0f, false, err);
            if (err.length()) g_playback.error = err;
          }
        }
      }
    }
  }

  updateStream(now);
  updatePlayback(now);
  updateRecording(now);
  updateMotionFilter(now);
  clearOwnerIfIdle(now);
  rs485Poll(now);

  if (g_apRestartPending && (int32_t)(now - g_apRestartAt) >= 0) {
    g_apRestartPending = false;
    startWifi();
  }
  if (g_resetPending && (int32_t)(now - g_resetAt) >= 0) {
    g_resetPending = false;
    Serial.println("[reset] restarting into setup mode");
    delay(50);
    ESP.restart();
  }

  static uint32_t lastStatusMs = 0;
  if (webHasClients() && (uint32_t)(now - lastStatusMs) >= STATUS_BROADCAST_MS) {
    lastStatusMs = now;
    webBroadcastStatus(appStatusJson());
  }
}
