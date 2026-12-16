#pragma once
// Partagé par les fichiers de Radiateurs (radiateurs*.cpp) : journal, délais, petits outils JSON.

#include <Socle.h>

#include <cstdint>
#include <cstdio>
#include <string>

#include "protocole/tempco_home.h"

// Messages : sur le port série ; les plus utiles aussi dans le journal de l'application (type R : radiateurs).
#define TAG "radiateurs"
#define ESP_LOGI(tag, ...) log_i(__VA_ARGS__)
#define ESP_LOGD(tag, ...) log_d(__VA_ARGS__)
#define JOURNAL_R(tag, ...) socle::noyau().journal('R', __VA_ARGS__)

namespace lvi {

// A test gives up after this long without an answer from the receiver.
static const uint32_t TEST_MS = 8000;
// Poll: one "report now" a second, like the E3, at most this many.
static const uint8_t POLL_SENDS = 5;
// Summary in the log and on the text sensor at most this often.
// Pairing: the E3 beacons once a second and accepts a join request ~530 ms
// after it (docs/PROTOCOL.md, Pairing).
static const uint32_t PAIRING_MS = 120000;
// The Deco/Delta remote accepts ~90 ms after the join request, and once more
// after the receiver's 01.
static const uint32_t D0_ACCEPT_MS = 80;
// History saved in flash at most this often (and on shutdown).
static const uint32_t HIST_SAVE_MS = 1800000;
// A radiator not heard for this long is "silent" (they report every 2.5-4 min).
static const uint32_t SILENT_MS = 600000;  // 10 min: 3 reports missed
static const uint32_t MQTT_STATE_MS = 60000;

inline std::string num_or_null(bool has, float v) { return has ? json_num1(v) : std::string("null"); }
inline std::string json_num3(double v) {
    char b[24];
    snprintf(b, sizeof(b), "%.3f", v);
    return b;
}

}  // namespace lvi
