#pragma once

#include <Arduino.h>
#include <vector>

#include "config.h"

struct JobSample {
  uint32_t tMs = 0;
  float pos = 0.0f;
};

struct Job {
  String id;
  String name;
  String created;
  uint16_t sampleRateHz = JOB_SAMPLE_RATE_HZ;
  std::vector<JobSample> samples;

  uint32_t durationMs() const {
    return samples.empty() ? 0 : samples.back().tMs - samples.front().tMs;
  }
};

struct JobMeta {
  String id;
  String name;
  String created;
  uint32_t durationMs = 0;
  uint16_t sampleCount = 0;
  uint16_t sampleRateHz = JOB_SAMPLE_RATE_HZ;
};

namespace jobs {

bool begin();
String makeId();
String sanitizeName(const String &raw);
bool save(const Job &job, String *error = nullptr);
bool load(const String &id, Job &job, String *error = nullptr);
bool remove(const String &id);
std::vector<JobMeta> list();
bool fromJson(const String &text, const String &fallbackName, Job &job, String *error = nullptr);
String toJson(const Job &job);
bool validId(const String &id);

}  // namespace jobs
