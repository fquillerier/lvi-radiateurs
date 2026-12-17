// Radiateurs : état, trames et historique pour l'application (JSON, sous le verrou).
#include <Arduino.h>
#include <LittleFS.h>
#include <Socle.h>

#include <cmath>
#include <cstring>

#include "radiateurs.h"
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
    j += ",\"title\":" + json_str(socle::titre());
    j += ",\"interval\":" + std::to_string(this->settings_.interval_min);
    j += ",\"crc\":" + std::string(this->crc_ ? "true" : "false");
    j += ",\"result\":" + json_str(this->result_);
    j += ",\"testing\":" + std::string(this->test_ != TEST_NONE ? "true" : "false");
    j += ",\"ctrl\":" + json_str(id_text(this->ctrl_id_));
    j += ",\"module_id\":" + json_str(id_text(this->remote_id()));
    j += ",\"pending\":" + std::to_string(this->cmd_n_);
    j += ",\"keepalive\":" + std::to_string(this->keepalive_min_);
    j += ",\"layout\":{\"order\":[";
    for (size_t k = 0; k < this->layout_.n; k++) j += (k ? "," : "") + std::to_string(this->layout_.order[k]);
    j += "],\"hidden\":" + std::to_string(this->layout_.hidden) + ",\"elems\":" + std::to_string(this->layout_.elems) +
         "}";
    j += ",\"time_ok\":" + std::string(this->epoch_min_() ? "true" : "false");
    j += ",\"cold\":" + json_num1(this->settings_.cold_c10 / 10.0f);
    j += ",\"mqtt\":{\"enabled\":" + std::string(socle::mqtt().actif() ? "true" : "false") +
         ",\"connected\":" + (socle::mqtt().connecte() ? "true" : "false") + "}";
    j += ",\"pairing\":" + std::to_string((int)this->pair_);
    j += ",\"pair_left\":" +
         std::to_string(this->pair_ == PAIR_BEACON ? (int32_t)(this->pair_until_ms_ - now) / 1000 : 0);
    j += ",\"paired\":" + json_str(this->paired_rx_ ? id_text(this->paired_rx_) : std::string(""));
    j += ",\"corr\":" + json_num1(this->settings_.corr_ready ? this->settings_.corr_hz / 1000 : NAN);
    j += ",\"valid\":" + std::to_string(this->registry_.valid_frames());
    j += ",\"other\":" + std::to_string(this->registry_.other_frames());
    j += ",\"ecoute\":" + std::string(this->ecoute_ ? "true" : "false");
    j += ",\"maison\":{\"prog\":" + std::to_string(this->maison_.prog) +
         ",\"debut\":" + std::to_string(this->maison_.debut) + ",\"fin\":" + std::to_string(this->maison_.fin) +
         ",\"voulu\":" + std::to_string(this->programme_voulu_()) +
         ",\"dc\":" + json_num1(this->maison_.def_c10[0] / 10.0f) +
         ",\"de\":" + json_num1(this->maison_.def_c10[1] / 10.0f) +
         ",\"dh\":" + json_num1(this->maison_.def_c10[2] / 10.0f) +
         ",\"wdebut\":" + std::to_string(this->maison2_.wdebut) + ",\"wfin\":" + std::to_string(this->maison2_.wfin) +
         ",\"avance\":" + std::to_string(this->maison2_.avance_h) +
         ",\"prix\":" + json_num3(this->maison2_.prix_mill / 1000.0) +
         ",\"arrivee\":" + std::to_string(this->maison2_.arrivee) + ",\"departs\":[";
    for (size_t i = 0; i < this->rooms_.n; i++) j += (i ? "," : "") + std::to_string(this->depart_relance_(i));
    j += "]}";
    j += ",\"buffered\":" + std::to_string(this->ring_.size()) +
         ",\"capacity\":" + std::to_string(this->ring_.capacity());
    j += ",\"last\":" + std::to_string(this->ring_.last_seq());
    j += ",\"hist_used\":" + std::to_string(this->history_.size()) +
         ",\"hist_capacity\":" + std::to_string(this->history_.capacity());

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
    // Pièces : écrites directement dans le tampon de la réponse (printf), sans texte intermédiaire en mémoire.
    // %s ne reçoit que des textes courts (identifiants, nombres) ; les noms passent par json_str.
    auto n1 = [](char* b, bool ok, float v) -> const char* {  // nombre à une décimale ou null
        if (!ok || std::isnan(v)) return "null";
        snprintf(b, 16, "%.1f", v);
        return b;
    };
    char a[16], b2[16], c[16], d[16];
    j += "],\"rooms\":[";
    for (size_t i = 0; i < this->rooms_.n; i++) {
        const RoomCfg& r = this->rooms_.rooms[i];
        auto rx = devs.find(r.rx_id);
        auto tx = devs.find(r.tx_id);
        bool has_rx = rx != devs.end();
        const Registry::Dev* set_src = nullptr;
        if (has_rx && rx->second.has_setpoint)
            set_src = &rx->second;
        else if (tx != devs.end() && tx->second.has_setpoint)
            set_src = &tx->second;
        j += i ? ",{\"name\":" : "{\"name\":";
        j += json_str(std::string(r.name, strnlen(r.name, NAME_LEN)));
        j.f(",\"watts\":%u,\"rx\":\"%s\",\"tx\":\"%s\"", (unsigned)r.watts, r.rx_id ? id_text(r.rx_id).c_str() : "",
            r.tx_id ? id_text(r.tx_id).c_str() : "");
        j.f(",\"temp\":%s,\"set\":%s",
            n1(a, has_rx && rx->second.has_room, has_rx ? this->shown_c_(i, rx->second.room_c) : 0),
            n1(b2, set_src != nullptr, set_src ? set_src->setpoint_c : 0));
        if (set_src)
            j.f(",\"mode\":%u", (unsigned)set_src->mode);
        else
            j += ",\"mode\":null";
        if (has_rx && rx->second.has_power)
            j.f(",\"power\":%d", (int)rx->second.power);
        else
            j += ",\"power\":null";
        j += !(has_rx && rx->second.has_heating) ? ",\"on\":null"
             : rx->second.heating                ? ",\"on\":true"
                                                 : ",\"on\":false";
        if (i < 12) {
            const auto& o = this->opts_.r[i];
            j.f(",\"tc\":%s,\"te\":%s,\"th\":%s", n1(a, true, this->temps_.t[i][SLOT_CONFORT] / 10.0f),
                n1(b2, true, this->temps_.t[i][SLOT_ECO] / 10.0f),
                n1(c, true, this->temps_.t[i][SLOT_HORS_GEL] / 10.0f));
            if (this->last_order_[i] == 0xff)
                j += ",\"ordre\":null";
            else
                j.f(",\"ordre\":%u", (unsigned)this->last_order_[i]);
            j.f(",\"cw\":%s,\"cp\":%s,\"ce\":%s,\"kwh\":%s,\"regle\":%u,\"fm\":%s",
                (o.caps & CAP_WINDOW) ? "true" : "false", (o.caps & CAP_POWER) ? "true" : "false",
                (o.caps & CAP_ENERGY_LIMIT) ? "true" : "false", n1(a, true, (float)this->energie_kwh(i)),
                (unsigned)this->pieces2_.regle[i], this->pieces2_.fen_module[i] ? "true" : "false");
            if (this->fw_jusqua_[i])
                j.f(",\"fma\":%d", (int)((int32_t)(this->fw_jusqua_[i] - millis()) / 1000));
            else
                j += ",\"fma\":null";
            j.f(",\"vit\":%s,\"ej\":", n1(a, true, this->pieces2_.vitesse[i]));
            this->energie_jours_(i, j);
            j.f(",\"off\":%s,\"max\":%s,\"pw\":%d,\"win\":%s", n1(a, true, o.offset_c10 / 10.0f),
                n1(b2, true, o.max_c10 / 10.0f), (int)power_step(o.power), o.window ? "true" : "false");
        }
        if (has_rx)
            j.f(",\"ms\":%u,\"rssi\":%s", (unsigned)rx->second.last_ms, n1(d, true, rx->second.rssi));
        else
            j += ",\"ms\":null,\"rssi\":null";
        RoomAlert al = this->alert_of_(i, now);
        j.f(",\"silent\":%s,\"cold\":%s,\"lost\":%s}", al.silent ? "true" : "false", al.cold ? "true" : "false",
            al.lost ? "true" : "false");
    }
    j += "],\"names\":{";
    for (size_t i = 0; complet && i < this->names_.n; i++)
        j += (i ? "," : "") + json_str(id_text(this->names_.e[i].id)) + ":" +
             json_str(std::string(this->names_.e[i].name, strnlen(this->names_.e[i].name, NAME_LEN)));
    j += "}}";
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
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    uint32_t now_min = this->epoch_min_();
    uint32_t from = now_min > hours * 60 ? now_min - hours * 60 : 0;
    j += "{\"time_ok\":" + std::string(now_min ? "true" : "false") + ",\"now_min\":" + std::to_string(now_min) +
         ",\"interval\":" + std::to_string(this->settings_.interval_min) + ",\"rooms\":[";
    bool first = true;
    for (size_t i = 0; i < this->rooms_.n; i++) {
        if (room >= 0 && (size_t)room != i) continue;
        auto samples = this->history_.query((int)i, from);
        Stats st = room_stats(samples, this->settings_.interval_min, this->rooms_.rooms[i].watts);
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
    j += "],\"ext\":[";
    auto ext = this->history_.query(ROOM_OUTDOOR, from);
    size_t pas = ext.size() / 300 + 1;
    for (size_t k = 0; k < ext.size(); k += pas)
        j += (k ? ",[" : "[") + std::to_string(ext[k].minute) + "," + json_num1(ext[k].temp / 10.0f) + "]";
    j += "]}";
}

}  // namespace lvi
