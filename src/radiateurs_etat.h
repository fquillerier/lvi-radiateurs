#pragma once
// Ce que la page Accueil affiche, écrit de la même façon pour les deux qui la montrent : la page du module (/api/etat)
// et le tableau de bord de Home Assistant (attributs MQTT). J : Web::Flux ou Texte.

#include <Socle.h>

#include <cmath>
#include <cstdarg>
#include <cstring>

#include "protocole/tempco_frames.h"
#include "radiateurs.h"
#include "radiateurs_interne.h"

namespace lvi {

struct Texte : std::string {
    Texte& f(const char* fmt, ...) __attribute__((format(printf, 2, 3))) {
        char b[256];
        va_list a;
        va_start(a, fmt);
        vsnprintf(b, sizeof(b), fmt, a);
        va_end(a);
        *this += b;
        return *this;
    }
};

// Toute la maison, sans accolades : l'appelant peut ajouter d'autres champs.
template <class J>
void Radiateurs::json_maison_(J& j) {
    j += "\"title\":" + json_str(socle::titre());
    j += ",\"result\":" + json_str(this->result_);
    j += ",\"testing\":" + std::string(this->test_ != TEST_NONE ? "true" : "false");
    j += ",\"pending\":" + std::to_string(this->cmd_n_);
    j += ",\"layout\":{\"order\":[";
    for (size_t k = 0; k < this->layout_.n; k++) j += (k ? "," : "") + std::to_string(this->layout_.order[k]);
    j += "],\"hidden\":" + std::to_string(this->layout_.hidden) + ",\"elems\":" + std::to_string(this->layout_.elems) +
         "}";
    j += ",\"time_ok\":" + std::string(this->epoch_min_() ? "true" : "false");
    j += ",\"cold\":" + json_num1(this->settings_.cold_c10 / 10.0f);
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
}

// Une pièce : écrite directement (printf), sans texte intermédiaire en mémoire.
// %s ne reçoit que des textes courts (identifiants, nombres) ; les noms passent par json_str.
template <class J>
void Radiateurs::json_piece_(J& j, size_t i, uint32_t now) {
    const auto& devs = this->registry_.devices();
    auto n1 = [](char* b, bool ok, float v) -> const char* {  // nombre à une décimale ou null
        if (!ok || std::isnan(v)) return "null";
        snprintf(b, 16, "%.1f", v);
        return b;
    };
    char a[16], b2[16], c[16], d[16];
    const RoomCfg& r = this->rooms_.rooms[i];
    auto rx = devs.find(r.rx_id);
    auto tx = devs.find(r.tx_id);
    bool has_rx = rx != devs.end();
    const Registry::Dev* set_src = nullptr;
    if (has_rx && rx->second.has_setpoint)
        set_src = &rx->second;
    else if (tx != devs.end() && tx->second.has_setpoint)
        set_src = &tx->second;
    j += "{\"name\":";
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
    j += !(has_rx && rx->second.has_heating) ? ",\"on\":null" : rx->second.heating ? ",\"on\":true" : ",\"on\":false";
    if (i < 12) {
        const auto& o = this->opts_.r[i];
        j.f(",\"tc\":%s,\"te\":%s,\"th\":%s", n1(a, true, this->temps_.t[i][SLOT_CONFORT] / 10.0f),
            n1(b2, true, this->temps_.t[i][SLOT_ECO] / 10.0f), n1(c, true, this->temps_.t[i][SLOT_HORS_GEL] / 10.0f));
        if (this->last_order_[i] == 0xff)
            j += ",\"ordre\":null";
        else
            j.f(",\"ordre\":%u", (unsigned)this->last_order_[i]);
        j.f(",\"cw\":%s,\"cp\":%s,\"ce\":%s,\"kwh\":%s,\"aut\":%s,\"fm\":%s", (o.caps & CAP_WINDOW) ? "true" : "false",
            (o.caps & CAP_POWER) ? "true" : "false", (o.caps & CAP_ENERGY_LIMIT) ? "true" : "false",
            n1(a, true, (float)this->energie_kwh(i)), this->autonome_(i) ? "true" : "false",
            this->pieces2_.fen_module[i] ? "true" : "false");
        if (this->fw_jusqua_[i])
            j.f(",\"fma\":%d", (int)((int32_t)(this->fw_jusqua_[i] - millis()) / 1000));
        else
            j += ",\"fma\":null";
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

}  // namespace lvi
