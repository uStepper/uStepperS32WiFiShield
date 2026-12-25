#include "job_store.h"

#include <ArduinoJson.h>
#include <LittleFS.h>

namespace jobs {

static bool ensureDir() {
  if (!LittleFS.exists(JOBS_DIR)) {
    return LittleFS.mkdir(JOBS_DIR);
  }
  return true;
}

static String pathFor(const String &id) {
  return String(JOBS_DIR) + "/" + id + ".json";
}

bool validId(const String &id) {
  if (id.length() != 8) return false;
  for (size_t i = 0; i < id.length(); i++) {
    char c = id[i];
    bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    if (!hex) return false;
  }
  return true;
}

bool begin() {
  if (!LittleFS.begin(true, "/littlefs", 10, "spiffs")) {
    return false;
  }
  return ensureDir();
}

String makeId() {
  for (int attempt = 0; attempt < 20; attempt++) {
    char buf[9];
    snprintf(buf, sizeof(buf), "%08lx", (unsigned long)(esp_random() & 0xFFFFFFFFUL));
    String id(buf);
    if (!LittleFS.exists(pathFor(id))) return id;
  }
  return String("00000000");
}

String sanitizeName(const String &raw) {
  String out;
  out.reserve(40);
  for (size_t i = 0; i < raw.length() && out.length() < 40; i++) {
    char c = raw[i];
    if (c >= 32 && c != '<' && c != '>') out += c;
  }
  out.trim();
  if (out.length() == 0) out = "Untitled motion";
  return out;
}

bool save(const Job &job, String *error) {
  if (!validId(job.id)) {
    if (error) *error = "Invalid job id";
    return false;
  }
  if (job.samples.empty()) {
    if (error) *error = "Recording is empty";
    return false;
  }
  if (!ensureDir()) {
    if (error) *error = "Storage unavailable";
    return false;
  }
  String text = toJson(job);
  File f = LittleFS.open(pathFor(job.id), "w");
  if (!f) {
    if (error) *error = "Could not create recording file";
    return false;
  }
  size_t written = f.write((const uint8_t *)text.c_str(), text.length());
  f.close();
  if (written != text.length()) {
    LittleFS.remove(pathFor(job.id));
    if (error) *error = "Storage write failed";
    return false;
  }
  return true;
}

bool load(const String &id, Job &job, String *error) {
  if (!validId(id)) {
    if (error) *error = "Invalid job id";
    return false;
  }
  File f = LittleFS.open(pathFor(id), "r");
  if (!f) {
    if (error) *error = "Recording not found";
    return false;
  }
  String text;
  text.reserve(f.size() + 1);
  text = f.readString();
  f.close();
  if (!fromJson(text, "Untitled motion", job, error)) return false;
  job.id = id;
  return true;
}

bool remove(const String &id) {
  if (!validId(id)) return false;
  return LittleFS.remove(pathFor(id));
}

static bool loadMeta(const String &id, JobMeta &m) {
  File f = LittleFS.open(pathFor(id), "r");
  if (!f) return false;
  String text = f.readString();
  f.close();
  // Read only the small metadata fields; the samples array is filtered out so
  // listing the library does not allocate or parse every recording in RAM.
  JsonDocument filter;
  filter["name"] = true;
  filter["created"] = true;
  filter["sampleRateHz"] = true;
  filter["durationMs"] = true;
  filter["sampleCount"] = true;
  JsonDocument doc;
  if (deserializeJson(doc, text, DeserializationOption::Filter(filter))) return false;
  if (!doc["sampleCount"].is<int>() || !doc["durationMs"].is<unsigned long>()) {
    // Older files without metadata: fall back to a full load.
    Job job;
    if (!load(id, job)) return false;
    m.id = job.id;
    m.name = job.name;
    m.created = job.created;
    m.durationMs = job.durationMs();
    m.sampleCount = (uint16_t)job.samples.size();
    m.sampleRateHz = job.sampleRateHz;
    return true;
  }
  m.id = id;
  m.name = sanitizeName(String((const char *)(doc["name"] | "Untitled motion")));
  m.created = String((const char *)(doc["created"] | ""));
  m.sampleRateHz = (uint16_t)(doc["sampleRateHz"] | JOB_SAMPLE_RATE_HZ);
  m.durationMs = doc["durationMs"] | 0UL;
  m.sampleCount = (uint16_t)(doc["sampleCount"] | 0);
  return true;
}

std::vector<JobMeta> list() {
  std::vector<JobMeta> out;
  File dir = LittleFS.open(JOBS_DIR);
  if (!dir || !dir.isDirectory()) return out;
  File entry = dir.openNextFile();
  while (entry) {
    if (!entry.isDirectory()) {
      String name = entry.name();
      if (name.endsWith(".json")) {
        String id = name.substring(0, name.length() - 5);
        int slash = id.lastIndexOf('/');
        if (slash >= 0) id = id.substring(slash + 1);
        if (validId(id)) {
          JobMeta m;
          if (loadMeta(id, m)) out.push_back(m);
        }
      }
    }
    entry = dir.openNextFile();
  }
  dir.close();
  // Stable descending order by created string then id.
  for (size_t i = 1; i < out.size(); i++) {
    for (size_t j = i; j > 0; j--) {
      bool swap = (out[j - 1].created < out[j].created) ||
                  (out[j - 1].created == out[j].created && out[j - 1].id < out[j].id);
      if (!swap) break;
      JobMeta tmp = out[j - 1];
      out[j - 1] = out[j];
      out[j] = tmp;
    }
  }
  return out;
}

bool fromJson(const String &text, const String &fallbackName, Job &job, String *error) {
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, text);
  if (err) {
    if (error) *error = String("Invalid recording file: ") + err.c_str();
    return false;
  }
  const char *format = doc["format"] | "";
  if (strcmp(format, JOB_FORMAT) != 0) {
    if (error) *error = "Not a uStepper motion recording";
    return false;
  }
  int version = doc["version"] | 0;
  if (version != JOB_FORMAT_VERSION) {
    if (error) *error = "Unsupported recording version";
    return false;
  }
  int rate = doc["sampleRateHz"] | JOB_SAMPLE_RATE_HZ;
  if (rate != JOB_SAMPLE_RATE_HZ) {
    if (error) *error = "Recording must be sampled at 20 Hz";
    return false;
  }
  JsonArray samples = doc["samples"];
  if (samples.isNull()) {
    if (error) *error = "Recording has no samples";
    return false;
  }
  if (samples.size() == 0 || samples.size() > JOB_MAX_SAMPLES) {
    if (error) *error = "Recording length is outside the supported range";
    return false;
  }

  job.name = sanitizeName(String((const char *)(doc["name"] | fallbackName.c_str())));
  job.created = String((const char *)(doc["created"] | ""));
  job.sampleRateHz = JOB_SAMPLE_RATE_HZ;
  job.samples.clear();
  job.samples.reserve(samples.size());

  uint32_t lastT = 0;
  bool first = true;
  for (JsonVariant v : samples) {
    if (!v.is<JsonArray>()) {
      if (error) *error = "Malformed sample";
      return false;
    }
    JsonArray pair = v.as<JsonArray>();
    if (pair.size() < 2) {
      if (error) *error = "Malformed sample";
      return false;
    }
    if (!pair[0].is<long long>() && !pair[0].is<unsigned long long>()) {
      if (error) *error = "Recording timestamps must be integers";
      return false;
    }
    long long tRaw = pair[0].as<long long>();
    if (tRaw < 0 || tRaw > 120000) {
      if (error) *error = "Recording timestamps must be between 0 and 120000 ms";
      return false;
    }
    uint32_t t = (uint32_t)tRaw;
    float pos = pair[1].as<float>();
    if (!isfinite(pos) || fabsf(pos) > 36000.0f) {
      if (error) *error = "Recording contains an invalid position";
      return false;
    }
    if (!first && t < lastT) {
      if (error) *error = "Recording timestamps must be ordered";
      return false;
    }
    first = false;
    lastT = t;
    job.samples.push_back({t, pos});
  }
  if (job.samples.size() > 1) {
    uint32_t base = job.samples.front().tMs;
    for (auto &s : job.samples) s.tMs -= base;
  }
  return true;
}

String toJson(const Job &job) {
  JsonDocument doc;
  doc["format"] = JOB_FORMAT;
  doc["version"] = JOB_FORMAT_VERSION;
  doc["name"] = job.name;
  if (job.created.length()) doc["created"] = job.created;
  doc["sampleRateHz"] = job.sampleRateHz;
  doc["units"] = "deg";
  doc["durationMs"] = job.durationMs();
  doc["sampleCount"] = job.samples.size();
  JsonArray arr = doc["samples"].to<JsonArray>();
  for (const auto &s : job.samples) {
    JsonArray pair = arr.add<JsonArray>();
    pair.add(s.tMs);
    // Three decimals keep files compact while preserving microstep resolution.
    pair.add(roundf(s.pos * 1000.0f) / 1000.0f);
  }
  String out;
  serializeJson(doc, out);
  return out;
}

}  // namespace jobs
