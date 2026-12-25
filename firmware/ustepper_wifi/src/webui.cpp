#include "webui.h"

#include <ArduinoJson.h>
#include <Update.h>
#include <WebServer.h>
#include <WebSocketsServer.h>
#include <WiFi.h>

#include "app.h"
#include "config.h"
#include "generated_web.h"

static WebServer server(80);
static WebSocketsServer websocket(81);
static uint32_t otaRestartAt = 0;
static bool otaAuth = false;
static bool otaOk = false;
static String otaError;

static bool authorized() {
  if (!g_settings.configured) return false;
  String token = server.header(AUTH_HEADER);
  if (token.length() == 0) return false;
  const String &expected = appToken();
  if (token.length() != expected.length()) return false;
  uint8_t diff = 0;
  for (size_t i = 0; i < token.length(); i++) diff |= (uint8_t)(token[i] ^ expected[i]);
  return diff == 0;
}

static void sendJson(int code, const String &body) {
  server.send(code, "application/json", body);
}

static void sendError(int code, const String &message) {
  JsonDocument doc;
  doc["ok"] = false;
  doc["error"] = message;
  String out;
  serializeJson(doc, out);
  sendJson(code, out);
}

static void sendOk() {
  sendJson(200, "{\"ok\":true}");
}

static bool readJson(JsonDocument &doc, String &error) {
  if (server.arg("plain").length() == 0) {
    // Empty body is valid for several action endpoints.
    DeserializationError err = deserializeJson(doc, "{}");
    if (err) { error = "Invalid request"; return false; }
    return true;
  }
  DeserializationError err = deserializeJson(doc, server.arg("plain"));
  if (err) {
    error = String("Invalid JSON: ") + err.c_str();
    return false;
  }
  return true;
}

static String jsonString(JsonVariant value, const String &fallback = "") {
  if (value.is<const char *>()) return String(value.as<const char *>());
  return fallback;
}

static void sendJobList() {
  JsonDocument doc;
  doc["ok"] = true;
  JsonArray arr = doc["jobs"].to<JsonArray>();
  for (const JobMeta &m : jobs::list()) {
    JsonObject j = arr.add<JsonObject>();
    j["id"] = m.id;
    j["name"] = m.name;
    j["created"] = m.created;
    j["durationMs"] = m.durationMs;
    j["sampleCount"] = m.sampleCount;
    j["sampleRateHz"] = m.sampleRateHz;
  }
  String out;
  serializeJson(doc, out);
  sendJson(200, out);
}

// ---------------------------------------------------------------------------
// HTTP handlers
// ---------------------------------------------------------------------------
static void handleInfo() {
  JsonDocument doc;
  doc["configured"] = g_settings.configured;
  doc["needsSetup"] = !g_settings.configured;
  doc["name"] = g_settings.name;
  doc["apSsid"] = g_apSsid;
  doc["hostname"] = g_hostname + ".local";
  doc["apIp"] = WiFi.softAPIP().toString();
  doc["version"] = FW_VERSION;
  doc["product"] = FW_PRODUCT;
  doc["mac"] = appMacString();
  doc["apPasswordSet"] = g_settings.password.length() >= 8;
  String out;
  serializeJson(doc, out);
  sendJson(200, out);
}

static void handleSetup() {
  if (g_settings.configured) {
    sendError(409, "Device is already configured");
    return;
  }
  JsonDocument doc;
  String error;
  if (!readJson(doc, error)) { sendError(400, error); return; }
  String name = jsonString(doc["name"], "uStepper motor");
  String password = jsonString(doc["password"]);
  String wifiSsid = jsonString(doc["wifiSsid"]);
  String wifiPass = jsonString(doc["wifiPass"]);
  if (!appSetup(name, password, wifiSsid, wifiPass, error)) {
    sendError(400, error);
    return;
  }
  JsonDocument out;
  out["ok"] = true;
  out["token"] = appToken();
  out["apSsid"] = g_apSsid;
  out["restartingAp"] = true;
  String text;
  serializeJson(out, text);
  sendJson(200, text);
}

static void handleLogin() {
  if (!g_settings.configured) {
    sendError(409, "Complete setup first");
    return;
  }
  JsonDocument doc;
  String error;
  if (!readJson(doc, error)) { sendError(400, error); return; }
  String password = jsonString(doc["password"]);
  if (!appCheckPassword(password)) {
    // Throttle wrong passwords without starving the RS485 driver-enable pump.
    for (int i = 0; i < 40; i++) {
      appServiceRs485();
      delay(10);
    }
    sendError(401, "Incorrect password");
    return;
  }
  JsonDocument out;
  out["ok"] = true;
  out["token"] = appToken();
  String text;
  serializeJson(out, text);
  sendJson(200, text);
}

static void handleStatus() {
  server.send(200, "application/json", appStatusJson());
}

static void handleStreamRest() {
  JsonDocument doc;
  String error;
  if (!readJson(doc, error)) { sendError(400, error); return; }
  uint16_t control = doc["control"] | 0;
  float value = doc["value"] | 0.0f;
  if (!appSetStream(control, value, error)) { sendError(409, error); return; }
  sendOk();
}

static bool readIntField(const char *name, int &out) {
  JsonDocument doc;
  String error;
  if (!readJson(doc, error)) return false;
  if (!doc[name].is<int>()) return false;
  out = doc[name] | 0;
  return true;
}

static void handleLoopMode() {
  int mode = -1;
  if (!readIntField("mode", mode)) { sendError(400, "Missing loop mode"); return; }
  String error;
  if (!appSetLoopMode(mode, error)) { sendError(409, error); return; }
  sendOk();
}

static void handleMotionMode() {
  int mode = -1;
  if (!readIntField("mode", mode)) { sendError(400, "Missing motion mode"); return; }
  String error;
  if (!appSetMotionMode(mode, error)) { sendError(409, error); return; }
  sendOk();
}

static void handleBrakeMode() {
  int mode = -1;
  if (!readIntField("mode", mode)) { sendError(400, "Missing brake mode"); return; }
  String error;
  if (!appSetBrakeMode(mode, error)) { sendError(409, error); return; }
  sendOk();
}

static void handleHome() {
  String error;
  if (!appStartHoming(error)) { sendError(409, error); return; }
  sendOk();
}

static void handleHomeAbort() {
  String error;
  if (!appAbortHoming(error)) { sendError(409, error); return; }
  sendOk();
}

static void handleMove() {
  JsonDocument doc;
  String error;
  if (!readJson(doc, error)) { sendError(400, error); return; }
  float value = doc["value"] | 0.0f;
  bool relative = doc["relative"] | false;
  if (!appMove(value, relative, error)) { sendError(409, error); return; }
  sendOk();
}

static void handleStop() {
  String error;
  if (!appStopHold(error)) { sendError(503, error); return; }
  sendOk();
}

static void handleFree() {
  String error;
  if (!appFreewheel(error)) { sendError(503, error); return; }
  sendOk();
}

static void handleZero() {
  String error;
  if (!appZero(error)) { sendError(409, error); return; }
  sendOk();
}

static void handleClearFault() {
  String error;
  if (!appClearFault(error)) { sendError(409, error); return; }
  sendOk();
}

static void handleConfig() {
  String error;
  if (!appApplyConfig(server.arg("plain"), error)) { sendError(409, error); return; }
  sendOk();
}

static void handleInput() {
  JsonDocument doc;
  String error;
  if (!readJson(doc, error)) { sendError(400, error); return; }
  int index = doc["index"] | -1;
  uint16_t cfg = doc["cfg"] | 0;
  if (index < 0 || index >= 4) { sendError(400, "Unknown input"); return; }
  if (!appSetInputConfig(index, cfg, error)) { sendError(409, error); return; }
  sendOk();
}

static void handleRs485Settings() {
  JsonDocument doc;
  String error;
  if (!readJson(doc, error)) { sendError(400, error); return; }
  bool enabled = true;
  if (doc["enabled"].is<bool>()) enabled = doc["enabled"].as<bool>();
  uint32_t baud = doc["baud"] | 9600;
  int unitInt = doc["unit"] | 1;
  if (unitInt < 1 || unitInt > 247) { sendError(400, "Modbus address must be 1 to 247"); return; }
  if (!appSaveRs485(enabled, baud, (uint8_t)unitInt, error)) { sendError(400, error); return; }
  sendOk();
}

static void handleNetwork() {
  JsonDocument doc;
  String error;
  if (!readJson(doc, error)) { sendError(400, error); return; }
  String name = jsonString(doc["name"], g_settings.name);
  String password = jsonString(doc["password"]);
  String wifiSsid = jsonString(doc["wifiSsid"], g_settings.staSsid);
  String wifiPass = jsonString(doc["wifiPass"], g_settings.staPass);
  if (!appChangeNetwork(name, password, wifiSsid, wifiPass, error)) {
    sendError(400, error);
    return;
  }
  JsonDocument out;
  out["ok"] = true;
  out["restartingAp"] = true;
  out["apSsid"] = g_apSsid;
  String text;
  serializeJson(out, text);
  sendJson(200, text);
}

static void handleScan() {
  if (g_playback.active || g_record.active ||
      g_s32.state.streamStatus == 1 || g_s32.state.homingActive() ||
      appMotionMoving() || appRs485TxBusy()) {
    sendError(409, "Stop motion and recording, and let the RS485 reply finish, before scanning for WiFi networks");
    return;
  }
  int n = WiFi.scanNetworks(false, true);
  JsonDocument doc;
  doc["ok"] = true;
  JsonArray arr = doc["networks"].to<JsonArray>();
  for (int i = 0; i < n && i < 20; i++) {
    if (WiFi.SSID(i).length() == 0) continue;
    JsonObject o = arr.add<JsonObject>();
    o["ssid"] = WiFi.SSID(i);
    o["rssi"] = WiFi.RSSI(i);
    o["secure"] = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
  }
  WiFi.scanDelete();
  String out;
  serializeJson(doc, out);
  sendJson(200, out);
}

static void handleFactoryReset() {
  JsonDocument doc;
  String error;
  readJson(doc, error);
  bool eraseJobs = doc["eraseJobs"] | false;
  if (!appFactoryReset(eraseJobs)) {
    sendError(503, "Could not stop the motor; factory reset was not started");
    return;
  }
  JsonDocument out;
  out["ok"] = true;
  out["restarting"] = true;
  String text;
  serializeJson(out, text);
  sendJson(200, text);
}

static void handleRecordingStart() {
  String error;
  if (!appStartRecording(error)) { sendError(409, error); return; }
  sendOk();
}

static void handleRecordingStop() {
  JsonDocument doc;
  String error;
  readJson(doc, error);
  String name = jsonString(doc["name"]);
  String id;
  if (!appStopRecording(name, id, error)) { sendError(409, error); return; }
  JsonDocument out;
  out["ok"] = true;
  out["id"] = id;
  String text;
  serializeJson(out, text);
  sendJson(200, text);
}

static void handleJobGet(bool download) {
  String id = server.arg("id");
  Job job;
  String error;
  if (!jobs::load(id, job, &error)) { sendError(404, error); return; }
  String text = jobs::toJson(job);
  if (download) {
    String filename = jobs::sanitizeName(job.name);
    filename.replace(" ", "_");
    filename.replace("/", "_");
    server.sendHeader("Content-Disposition", "attachment; filename=\"" + filename + ".json\"");
  }
  server.send(200, "application/json", text);
}

static void handleJobImport() {
  String body = server.arg("plain");
  if (body.length() > 90000) {
    sendError(413, "Recording file is too large (maximum 90 kB)");
    return;
  }
  Job job;
  String error;
  if (!jobs::fromJson(body, "Imported motion", job, &error)) {
    sendError(400, error);
    return;
  }
  job.id = jobs::makeId();
  if (!jobs::save(job, &error)) { sendError(500, error); return; }
  JsonDocument out;
  out["ok"] = true;
  out["id"] = job.id;
  out["name"] = job.name;
  String text;
  serializeJson(out, text);
  sendJson(200, text);
}

static void handleJobDelete() {
  JsonDocument doc;
  String error;
  readJson(doc, error);
  String id = jsonString(doc["id"]);
  if (!jobs::remove(id)) { sendError(404, "Recording not found"); return; }
  sendOk();
}

static void handlePlaybackStart() {
  JsonDocument doc;
  String error;
  if (!readJson(doc, error)) { sendError(400, error); return; }
  String id = jsonString(doc["id"]);
  float speed = doc["speed"] | 1.0f;
  bool repeat = doc["repeat"] | false;
  if (!appStartPlayback(id, speed, repeat, error)) { sendError(409, error); return; }
  sendOk();
}

static void handlePlaybackPause(bool pause) {
  String error;
  if (!appPausePlayback(pause, error)) { sendError(409, error); return; }
  sendOk();
}

static void handlePlaybackStop() {
  String error;
  if (!appStopPlayback(error)) { sendError(503, error); return; }
  sendOk();
}

static bool requireAuthOr401() {
  if (!authorized()) {
    sendError(401, "Authentication required");
    return false;
  }
  return true;
}

// ---------------------------------------------------------------------------
// OTA
// ---------------------------------------------------------------------------
static void handleOtaUpload() {
  HTTPUpload &up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    otaAuth = authorized();
    otaOk = false;
    otaError = "";
    if (!otaAuth) return;
    if (!appPrepareForUpdate(otaError)) {
      otaOk = false;
      return;
    }
    if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) {
      otaError = Update.errorString();
      return;
    }
  } else if (up.status == UPLOAD_FILE_WRITE) {
    // If preparation or Update.begin failed, do not call Update.write().
    if (!otaAuth || otaError.length() > 0) return;
    if (Update.write(up.buf, up.currentSize) != up.currentSize) {
      otaError = Update.errorString();
      otaOk = false;
    }
  } else if (up.status == UPLOAD_FILE_END) {
    if (!otaAuth) return;
    if (otaError.length() == 0 && Update.end(true)) {
      otaOk = true;
    } else if (otaError.length() == 0) {
      otaError = Update.errorString();
    }
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    Update.abort();
    otaError = "Upload aborted";
  }
}

static void handleOtaDone() {
  if (!otaAuth) {
    sendError(401, "Authentication required");
    return;
  }
  if (!otaOk) {
    sendError(400, otaError.length() ? otaError : "Update failed");
    return;
  }
  otaRestartAt = millis() + 900;
  sendJson(200, "{\"ok\":true,\"restarting\":true}");
}

// ---------------------------------------------------------------------------
// WebSocket
// ---------------------------------------------------------------------------
static bool tokenFromQuery(const char *url) {
  if (!url) return false;
  String s(url);
  int pos = s.indexOf("token=");
  if (pos < 0) return false;
  pos += 6;
  int end = s.indexOf('&', pos);
  String token = end < 0 ? s.substring(pos) : s.substring(pos, end);
  const String &expected = appToken();
  if (token.length() != expected.length()) return false;
  uint8_t diff = 0;
  for (size_t i = 0; i < token.length(); i++) diff |= (uint8_t)(token[i] ^ expected[i]);
  return diff == 0;
}

static void sendWsError(const String &message) {
  JsonDocument doc;
  doc["type"] = "error";
  doc["message"] = message;
  String out;
  serializeJson(doc, out);
  websocket.broadcastTXT(out);
}

void webBroadcastRelease(const String &message) {
  JsonDocument doc;
  doc["type"] = "release";
  doc["message"] = message;
  String out;
  serializeJson(doc, out);
  websocket.broadcastTXT(out);
}

static void wsEvent(uint8_t num, WStype_t type, uint8_t *payload, size_t len) {
  if (type == WStype_CONNECTED) {
    if (!g_settings.configured || !tokenFromQuery((const char *)payload)) {
      websocket.disconnect(num);
    }
    return;
  }
  if (type == WStype_TEXT) {
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, payload, len);
    if (err) return;
    String msgType = jsonString(doc["type"]);
    if (msgType == "stream") {
      String error;
      uint16_t control = doc["control"] | 0;
      float value = doc["value"] | 0.0f;
      if (!appSetStream(control, value, error)) {
        sendWsError(error);
      }
    } else if (msgType == "ping") {
      // The browser uses this only to keep the socket warm.
    }
  }
}

static void handleCaptiveProbe() {
  String location = "http://" + WiFi.softAPIP().toString() + "/";
  server.sendHeader("Location", location, true);
  server.send(302, "text/plain", "Redirecting to uStepper");
}

static bool serveAsset(String path) {
  if (path.endsWith("/")) path += "index.html";
  for (size_t i = 0; i < kWebAssetCount; i++) {
    const EmbeddedAsset &a = kWebAssets[i];
    if (path == a.path) {
      if (a.gzip) server.sendHeader("Content-Encoding", "gzip");
      // Assets are embedded in the firmware; always revalidate so an OTA is
      // visible immediately instead of reusing a cached older app.js/styles.
      server.sendHeader("Cache-Control", "no-cache");
      server.sendHeader("X-Content-Type-Options", "nosniff");
      server.send_P(200, a.mime, (const char *)a.data, a.len);
      return true;
    }
  }
  return false;
}

static void handleNotFound() {
  String path = server.uri();
  if (path.startsWith("/api/")) {
    sendError(404, "Unknown API endpoint");
    return;
  }
  if (serveAsset(path)) return;
  // Single-page app: serve index for unknown non-file paths.
  if (path.indexOf('.') < 0 && serveAsset("/index.html")) return;
  server.send(404, "text/plain", "Not found");
}

static void registerRoutes() {
  server.on("/api/info", HTTP_GET, handleInfo);
  server.on("/api/setup", HTTP_POST, handleSetup);
  server.on("/api/login", HTTP_POST, handleLogin);

  server.on("/api/status", HTTP_GET, []() {
    if (!requireAuthOr401()) return;
    handleStatus();
  });
  server.on("/api/stream", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handleStreamRest();
  });
  server.on("/api/control/loop-mode", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handleLoopMode();
  });
  server.on("/api/control/motion-mode", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handleMotionMode();
  });
  server.on("/api/control/brake-mode", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handleBrakeMode();
  });
  server.on("/api/control/home", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handleHome();
  });
  server.on("/api/control/home-abort", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handleHomeAbort();
  });
  server.on("/api/control/move", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handleMove();
  });
  server.on("/api/control/stop", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handleStop();
  });
  server.on("/api/control/free", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handleFree();
  });
  server.on("/api/control/zero", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handleZero();
  });
  server.on("/api/control/clear-fault", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handleClearFault();
  });
  server.on("/api/config", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handleConfig();
  });
  server.on("/api/input", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handleInput();
  });
  server.on("/api/rs485", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handleRs485Settings();
  });
  server.on("/api/network", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handleNetwork();
  });
  server.on("/api/network/scan", HTTP_GET, []() {
    if (!requireAuthOr401()) return;
    handleScan();
  });
  server.on("/api/factory-reset", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handleFactoryReset();
  });
  server.on("/api/recording/start", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handleRecordingStart();
  });
  server.on("/api/recording/stop", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handleRecordingStop();
  });
  server.on("/api/jobs", HTTP_GET, []() {
    if (!requireAuthOr401()) return;
    sendJobList();
  });
  server.on("/api/jobs/get", HTTP_GET, []() {
    if (!requireAuthOr401()) return;
    handleJobGet(false);
  });
  server.on("/api/jobs/download", HTTP_GET, []() {
    if (!requireAuthOr401()) return;
    handleJobGet(true);
  });
  server.on("/api/jobs/import", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handleJobImport();
  });
  server.on("/api/jobs/delete", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handleJobDelete();
  });
  server.on("/api/playback/start", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handlePlaybackStart();
  });
  server.on("/api/playback/pause", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handlePlaybackPause(true);
  });
  server.on("/api/playback/resume", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handlePlaybackPause(false);
  });
  server.on("/api/playback/stop", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handlePlaybackStop();
  });
  server.on("/api/ota", HTTP_POST, []() {
    if (!requireAuthOr401()) return;
    handleOtaDone();
  }, handleOtaUpload);

  static const char *probes[] = {"/generate_204", "/fwlink", "/hotspot-detect.html",
                                 "/connectivity-check.html", "/check_network_status.txt",
                                 "/ncsi.txt", "/redirect", "/mini_pop.html"};
  for (const char *p : probes) {
    server.on(p, HTTP_GET, handleCaptiveProbe);
  }
  server.onNotFound(handleNotFound);
}

void webBegin() {
  static const char *authHeaderKeys[] = {AUTH_HEADER};
  server.collectHeaders(authHeaderKeys, 1);
  registerRoutes();
  server.begin();
  websocket.begin();
  websocket.onEvent(wsEvent);
  Serial.println("[web] HTTP 80, WebSocket 81 ready");
}

void webLoop() {
  server.handleClient();
  websocket.loop();
  if (otaRestartAt && (int32_t)(millis() - otaRestartAt) >= 0) {
    otaRestartAt = 0;
    Serial.println("[ota] restarting");
    delay(50);
    ESP.restart();
  }
}

bool webHasClients() { return websocket.connectedClients() > 0; }

void webBroadcastStatus(const String &json) {
  if (!webHasClients()) return;
  String copy = json;
  websocket.broadcastTXT(copy);
}

void webBroadcastError(const String &message) { sendWsError(message); }
