#pragma once

#include <Arduino.h>

// ---------------------------------------------------------------------------
// uStepper S32 WiFi Shield (ESP32-C3) - unified GUI + RS485 bridge firmware
// ---------------------------------------------------------------------------
#define FW_VERSION "2.0.0"
#define FW_PRODUCT "uStepper S32 WiFi"
#define FW_PROFILE_VERSION 2

// ESP32-C3 UART0 <-> uStepper S32 Serial2 (D4/D5). Fixed 500 kbaud local link.
#define PIN_S32_RX 20
#define PIN_S32_TX 21
#define S32_BAUD 500000
#define S32_UNIT_ID 1

// ESP32-C3 UART1 <-> onboard RS485 transceiver.
#define PIN_RS485_RX 5
#define PIN_RS485_TX 6
#define PIN_RS485_DE 4

// Access point / network
#define AP_IP_ADDR 192, 168, 4, 1
#define AP_GATEWAY_ADDR 192, 168, 4, 1
#define AP_SUBNET_ADDR 255, 255, 255, 0
#define DNS_PORT 53

// Storage
#define SETTINGS_NAMESPACE "ustepper"
#define JOBS_DIR "/jobs"
#define JOB_FORMAT "ustepper.motion"
#define JOB_FORMAT_VERSION 1
#define JOB_SAMPLE_RATE_HZ 20
#define JOB_MAX_SAMPLES 2400  // 2 minutes at 20 Hz (keeps JSON uploads within RAM)
#define RECORD_MAX_SAMPLES JOB_MAX_SAMPLES

// Interactive link timing
#define POLL_FAST_MS 50
#define POLL_SLOW_MS 250
#define STATUS_BROADCAST_MS 50
#define STREAM_PERIOD_MS 50
#define STREAM_STALE_MS 220
#define PLAYBACK_PREBUFFER 40
#define PLAYBACK_BUFFER_LOW 96
#define S32_WRITE_TIMEOUT_MS 60
#define S32_READ_TIMEOUT_MS 60

// Auth
#define AUTH_HEADER "X-Auth"
#define SESSION_TOKEN_LEN 32
