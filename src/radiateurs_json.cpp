// Radiateurs : état, trames et historique pour l'application (JSON, sous le verrou).
#include <Arduino.h>
#include <LittleFS.h>
#include <Socle.h>

#include <cmath>
#include <cstring>

#include "radiateurs.h"
#include "radiateurs_etat.h"
#include "radiateurs_interne.h"
#include "radio.h"

namespace lvi {
// ---------------------------------------------------------------------------
// Web app: JSON (called from the web server's task, under the mutex)

void Radiateurs::json_state(socle::Web::Flux& j, bool complet) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    uint32_t now = millis();
    j += "{\"now\":" + std::to_string(now);
    j += ",\"version\":" + json_str(socle::noyau().identite().version);
    j += ',';
    this->json_maison_(j);
    j += ",\"interval\":" + std::to_string(this->settings_.interval_min);
    j += ",\"crc\":" + std::string(this->crc_ ? "true" : "false");
    j += ",\"puissance\":" + std::to_string(this->puissance_dbm_);
    j += ",\"module_id\":" + json_str(id_text(this->remote_id()));
    j += ",\"keepalive\":" + std::to_string(this->keepalive_min_);
    j += ",\"pairing\":" + std::to_string((int)this->pair_);
    j += ",\"pair_left\":" +
         std::to_string(this->pair_ == PAIR_BEACON ? (int32_t)(this->pair_until_ms_ - now) / 1000 : 0);
    j += ",\"paired\":" + json_str(this->paired_rx_ ? id_text(this->paired_rx_) : std::string(""));
    j += ",\"corr\":" + json_num1(this->settings_.corr_ready ? this->settings_.corr_hz / 1000 : NAN);
    j += ",\"valid\":" + std::to_string(this->registry_.valid_frames());
    j += ",\"other\":" + std::to_string(this->registry_.other_frames());
    j += ",\"ecoute\":" + std::string(this->ecoute_ ? "true" : "false");
    j += ",\"buffered\":" + std::to_string(this->ring_.size()) +
         ",\"capacity\":" + std::to_string(this->ring_.capacity());
    j += ",\"last\":" + std::to_string(this->ring_.last_seq());
    j += ",\"hist_capacity\":" + std::to_string(this->history_.capacity());

    const auto& devs = this->registry_.devices();
    j += std::string(",\"complet\":") + (complet ? "true" : "false") + ",\"devices\":[";
    bool first = true;
    for (const auto& kv : devs) {
        if (!complet) break;
        const Registry::Dev& d = kv.second;
        j += first ? "{" : ",{";
        first = false;
        j += "\"id\":" + json_str(id_text(kv.first)) + ",\"to\":" + json_str(id_text(d.last_to));
        j += ",\"name\":" + json_str(this->device_name_(kv.first));
        j += ",\"count\":" + std::to_string(d.count) + ",\"rssi\":" + json_num1(d.rssi);
        j += ",\"foff\":" + json_num1(d.foff_n > 0 ? d.foff_sum / (float)d.foff_n : 0.0f);
        j += ",\"cmds\":[";
        for (uint8_t i = 0; i < d.n_cmds; i++) {
            char b[4];
            snprintf(b, sizeof(b), "%02x", d.cmds[i]);
            j += (i ? ",\"" : "\"") + std::string(b) + "\"";
        }
        j += "],\"room\":" + num_or_null(d.has_room, d.room_c);
        j += ",\"set\":" + num_or_null(d.has_setpoint, d.setpoint_c);
        j += ",\"mode\":" + (d.has_setpoint ? std::to_string(d.mode) : std::string("null"));
        j += ",\"power\":" + (d.has_power ? std::to_string(d.power) : std::string("null"));
        j += ",\"ms\":" + std::to_string(d.last_ms) + "}";
    }
    j += "],\"rooms\":[";
    for (size_t i = 0; i < this->rooms_.n; i++) {
        if (i) j += ',';
        this->json_piece_(j, i, now);
    }
    j += "]}";
}

void Radiateurs::json_frames(socle::Web::Flux& j, uint32_t after) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    bool lost = false;
    // At most 60 frames per answer: the page asks again at once while there are more.
    auto list = this->ring_.since(after, 60, lost);
    j += "{\"now\":" + std::to_string(millis()) + ",\"last\":" + std::to_string(this->ring_.last_seq()) +
         ",\"lost\":" + (lost ? "true" : "false") + ",\"frames\":[";
    bool first = true;
    for (const StoredFrame* f : list) {
        std::vector<uint8_t> p(f->data, f->data + f->len);
        j += first ? "{" : ",{";
        first = false;
        j += "\"n\":" + std::to_string(f->seq) + ",\"ms\":" + std::to_string(f->ms) +
             ",\"r\":" + std::to_string(f->rssi);
        j += ",\"f\":" + json_num1(f->foff_10hz / 100.0f) + ",\"h\":" + json_str(hex_bytes(p));
        j += ",\"d\":" + json_str(describe(p)) + ",\"e\":" + ((is_e3_layout(p) && app_crc_ok(p)) ? "1" : "0") + "}";
    }
    j += "]}";
}

void Radiateurs::json_history(socle::Web::Flux& j, int room, uint32_t hours) {
    // Copie prise en une seule lecture du fichier, sous le verrou ; l'envoi se fait ensuite sans lui, pour ne pas
    // retenir la réception radio pendant qu'un appareil lit la réponse.
    std::unique_lock<std::recursive_mutex> lock(this->mu_);
    uint32_t now_min = this->epoch_min_();
    uint32_t from = now_min > hours * 60 ? now_min - hours * 60 : 0;
    const uint16_t interval = this->settings_.interval_min;
    std::vector<uint16_t> watts;
    for (size_t i = 0; i < this->rooms_.n; i++) watts.push_back(this->rooms_.rooms[i].watts);
    std::vector<std::vector<Sample>> parPiece;
    if (room < 0)
        parPiece = this->history_.query_rooms(watts.size(), from);
    else if ((size_t)room < watts.size()) {
        parPiece.resize(watts.size());
        parPiece[room] = this->history_.query(room, from);
    }
    lock.unlock();

    j += "{\"time_ok\":" + std::string(now_min ? "true" : "false") + ",\"now_min\":" + std::to_string(now_min) +
         ",\"interval\":" + std::to_string(interval) + ",\"rooms\":[";
    bool first = true;
    for (size_t i = 0; i < parPiece.size(); i++) {
        if (room >= 0 && (size_t)room != i) continue;
        std::vector<Sample> samples = std::move(parPiece[i]);  // rendu à la mémoire pièce par pièce
        Stats st = room_stats(samples, interval, watts[i]);
        j += first ? "{" : ",{";
        first = false;
        j += "\"i\":" + std::to_string(i) + ",\"stats\":{\"min\":" + num_or_null(st.has_temp, st.min_c) +
             ",\"max\":" + num_or_null(st.has_temp, st.max_c) + ",\"hours\":" + json_num1(st.heat_hours) +
             ",\"share\":" + std::to_string((int)lroundf(st.heat_share * 100)) + ",\"kwh\":" + json_num1(st.kwh) + "}";
        // At most ~300 points per room: one sample in `stride`.
        size_t stride = samples.size() / 300 + 1;
        j += ",\"s\":[";
        for (size_t k = 0; k < samples.size(); k += stride) {
            const Sample& s = samples[k];
            j += k ? ",[" : "[";
            j += std::to_string(s.minute) + "," + (s.temp == NO_TEMP ? "null" : json_num1(s.temp / 10.0f)) + "," +
                 (s.set == NO_TEMP ? "null" : json_num1(s.set / 10.0f)) + "," +
                 (s.power == 0xff ? "null" : std::to_string(s.power)) + "," +
                 (s.mode == 0xff ? "null" : std::to_string(s.mode)) + "]";
        }
        j += "]}";
    }
    j += "]}";
}

}  // namespace lvi
