// Radiateurs : Home Assistant (découverte MQTT, commandes, états).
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
// Home Assistant (MQTT du socle) : un appareil « le module » avec, par pièce, un thermostat pilotable et ses
// capteurs. États dans lvi/piece/<i> (mêmes identifiants que la version ESPHome : lvi_p<i>_temp…).

static const char* const PRESETS[] = {"Confort", "Éco", "Hors gel"};
static const uint8_t PRESET_MODES[] = {0x00, 0x03, 0x02};
static const size_t NPRESETS = 3;
static const char* const PROGRAMMES[] = {"Manuel", "Je suis là", "Je suis absent", "Arrêt"};

static std::string q(const std::string& s) { return json_str(s); }

// Découverte par étapes (2.0.1) : une pièce par appel (au plus 11 messages), puis la maison et le module. Avant,
// les 136 messages des 12 emplacements partaient d'un coup à chaque connexion : la file MQTT (64) débordait
// (messages perdus sans le dire) et prenait 30 à 40 Ko de mémoire en petits morceaux.
void Radiateurs::ha_decouverte_(size_t etape) {
    socle::Mqtt& m = socle::mqtt();
    std::string dev = m.jsonAppareil("Radiateurs LVI (ESP32 + CC1101)");
    std::string dispo = ",\"avty_t\":" + q(m.sujetDisponibilite());
    struct Ent {
        const char *comp, *key, *label, *extra;
    };
    static const Ent ENTS[] = {
        {"sensor", "temp", "température",
         ",\"unit_of_meas\":\"°C\",\"dev_cla\":\"temperature\",\"stat_cla\":\"measurement\""},
        {"sensor", "set", "consigne", ",\"unit_of_meas\":\"°C\",\"dev_cla\":\"temperature\""},
        {"sensor", "power", "taux de chauffe",
         ",\"unit_of_meas\":\"%\",\"stat_cla\":\"measurement\",\"ic\":\"mdi:radiator\""},
        {"sensor", "w", "puissance moyenne",
         ",\"unit_of_meas\":\"W\",\"dev_cla\":\"power\",\"stat_cla\":\"measurement\""},
        {"sensor", "kwh", "énergie",
         ",\"unit_of_meas\":\"kWh\",\"dev_cla\":\"energy\",\"stat_cla\":\"total_increasing\",\"sug_dsp_prc\":2"},
        {"binary_sensor", "heating", "en chauffe", ",\"dev_cla\":\"heat\",\"pl_on\":\"ON\",\"pl_off\":\"OFF\""},
        {"binary_sensor", "silent", "radiateur muet", ",\"dev_cla\":\"problem\",\"pl_on\":\"ON\",\"pl_off\":\"OFF\""},
        {"binary_sensor", "cold", "température basse", ",\"dev_cla\":\"cold\",\"pl_on\":\"ON\",\"pl_off\":\"OFF\""},
        {"binary_sensor", "lost", "liaison perdue", ",\"dev_cla\":\"problem\",\"pl_on\":\"ON\",\"pl_off\":\"OFF\""},
    };
    const char* nom = socle::noyau().identite().nom;
    if (etape < MAX_ROOMS) {
        size_t i = etape;
        std::string pi = "p" + std::to_string(i) + "_", base = m.sujet(("piece/" + std::to_string(i)).c_str());
        bool existe = i < this->rooms_.n;
        std::string room = existe
                               ? std::string(this->rooms_.rooms[i].name, strnlen(this->rooms_.rooms[i].name, NAME_LEN))
                               : std::string();
        for (const Ent& e : ENTS) {
            if (!existe) {
                m.decouverte(e.comp, pi + e.key, "");  // une pièce supprimée disparaît de Home Assistant
                continue;
            }
            std::string cfg = "{\"name\":" + q(room + " " + e.label) +
                              ",\"uniq_id\":" + q(std::string(nom) + "_" + pi + e.key) + ",\"stat_t\":" + q(base) +
                              ",\"val_tpl\":\"{{ value_json." + e.key + " }}\"" + dispo + e.extra +
                              (strcmp(e.key, "temp") == 0 ? ",\"json_attr_t\":" + q(base) : std::string("")) +
                              ",\"dev\":" + dev + "}";
            m.decouverte(e.comp, pi + e.key, cfg);
        }
        if (!existe) {
            m.decouverte("climate", pi + "thermostat", "");
            m.decouverte("button", pi + "boost", "");
            return;
        }
        // Thermostat : chauffe / arrêt, préréglages Confort, Éco, Hors gel, Boost ; la consigne est celle du mode.
        std::string pr = "[";
        for (size_t k = 0; k < NPRESETS; k++) pr += (k ? "," : "") + q(PRESETS[k]);
        pr += "]";
        m.decouverte("climate", pi + "thermostat",
                     "{\"name\":" + q(room) + ",\"uniq_id\":" + q(std::string(nom) + "_" + pi + "thermostat") +
                         ",\"modes\":[\"heat\",\"off\"],\"mode_state_topic\":" + q(base) +
                         ",\"mode_state_template\":\"{{ value_json.hvac }}\",\"mode_command_topic\":" +
                         q(base + "/mode/set") + ",\"preset_modes\":" + pr + ",\"preset_mode_state_topic\":" + q(base) +
                         ",\"preset_mode_value_template\":\"{{ value_json.preset }}\",\"preset_mode_command_topic\":" +
                         q(base + "/preset/set") + ",\"temperature_state_topic\":" + q(base) +
                         ",\"temperature_state_template\":\"{{ value_json.set }}\",\"temperature_command_topic\":" +
                         q(base + "/consigne/set") + ",\"current_temperature_topic\":" + q(base) +
                         ",\"current_temperature_template\":\"{{ value_json.temp }}\",\"action_topic\":" + q(base) +
                         ",\"action_template\":\"{{ value_json.action }}\",\"min_temp\":5,\"max_temp\":30,"
                         "\"temp_step\":0.5,\"precision\":0.1,\"temperature_unit\":\"C\"" +
                         dispo + ",\"dev\":" + dev + "}");
        m.decouverte("button", pi + "boost", "");  // boost retiré (inutile sur un bain d'huile)
        return;
    }
    // Toute la maison : Je suis là / Je suis absent (hors gel) / Arrêt (Manuel : aucun programme).
    m.decouverte(
        "select", "maison",
        "{\"name\":\"Maison\",\"uniq_id\":" + q(std::string(nom) + "_maison") + ",\"stat_t\":" + q(m.sujet("maison")) +
            ",\"cmd_t\":" + q(m.sujet("maison/set")) +
            ",\"options\":[\"Manuel\",\"Je suis là\",\"Je suis absent\",\"Arrêt\"],\"ic\":\"mdi:home-account\"" +
            dispo + ",\"dev\":" + dev + "}");
    // Module : signal Wi-Fi et mise à jour (comme la version ESPHome).
    m.decouverte("sensor", "wifi",
                 "{\"name\":\"Signal Wi-Fi\",\"uniq_id\":" + q(std::string(nom) + "_wifi") +
                     ",\"stat_t\":" + q(m.sujet("wifi")) +
                     ",\"unit_of_meas\":\"dBm\",\"dev_cla\":\"signal_strength\",\"stat_cla\":\"measurement\","
                     "\"ent_cat\":\"diagnostic\"" +
                     dispo + ",\"dev\":" + dev + "}");
    m.decouverte("update", "firmware",
                 "{\"name\":\"Firmware\",\"uniq_id\":" + q(std::string(nom) + "_firmware") +
                     ",\"stat_t\":" + q(m.sujet("maj")) + ",\"cmd_t\":" + q(m.sujet("maj/installer")) +
                     ",\"pl_inst\":\"install\",\"dev_cla\":\"firmware\",\"ent_cat\":\"config\"" + dispo +
                     ",\"dev\":" + dev + "}");
    // Entités de la version ESPHome remplacées par celles-ci (configuration vide : retirées).
    m.publier(std::string("homeassistant/sensor/") + nom + "/signal_wi-fi/config", "", true);
}

void Radiateurs::ha_commande_(size_t i, const std::string& quoi, const std::string& v) {
    std::string err;
    uint8_t ordre = i < 12 ? this->last_order_[i] : 0xff;
    if (ordre == 0xff && i < this->rooms_.n) {
        auto rx = this->registry_.devices().find(this->rooms_.rooms[i].rx_id);
        if (rx != this->registry_.devices().end() && rx->second.has_setpoint) ordre = rx->second.mode;
    }
    if (quoi == "mode") {
        if (v == "off")
            err = this->room_command_main(i, 0x01);
        else if (v == "heat")
            err = this->room_command_main(i, ordre == 0x01 || ordre == 0xff || mode_slot(ordre) < 0 ? 0x00 : ordre);
    } else if (quoi == "preset") {
        for (size_t k = 0; k < NPRESETS; k++)
            if (v == PRESETS[k]) err = this->room_command_main(i, PRESET_MODES[k]);
    } else if (quoi == "consigne") {
        float c = strtof(v.c_str(), nullptr);
        // La consigne de Home Assistant devient celle du mode en cours (confort s'il est à l'arrêt).
        if (ordre == 0x02)
            err = "hors gel réglé pour toute la maison (Plus › Maison)";
        else
            err = this->room_command_main(i, ordre == 0x03 ? 0x03 : 0x00, c);
    }
    if (!err.empty()) JOURNAL_R(TAG, "Home Assistant, pièce %u : %s", (unsigned)i + 1, err.c_str());
    this->counts_dirty_ = true;
}

void Radiateurs::ha_tick_() {
    socle::Mqtt& m = socle::mqtt();
    if (!m.connecte()) return;
    uint32_t now = millis();
    if (this->ha_relire_) {
        this->ha_relire_ = false;
        this->ha_etape_ = 0;
        static bool abonne = false;
        if (!abonne) {
            abonne = true;
            for (size_t i = 0; i < MAX_ROOMS; i++)
                for (const char* quoi : {"mode", "preset", "consigne"}) {
                    std::string s = m.sujet(("piece/" + std::to_string(i) + "/" + quoi + "/set").c_str());
                    m.abonner(s, [this, i, quoi](const std::string&, const std::string& msg) {
                        std::lock_guard<std::recursive_mutex> lock(this->mu_);
                        if (i < this->rooms_.n) this->ha_commande_(i, quoi, msg);
                    });
                }
            m.abonner(m.sujet("maison/set"), [this](const std::string&, const std::string& msg) {
                for (uint8_t k = 0; k <= PROG_ARRET; k++)
                    if (msg == PROGRAMMES[k]) {
                        std::string e = this->set_programme(k);
                        if (!e.empty()) JOURNAL_R(TAG, "Home Assistant, maison : %s", e.c_str());
                    }
                this->counts_dirty_ = true;
            });
            // Le module ne vérifie plus seul les versions (socle 0.20) : redémarrage, puis lecture de la dernière
            // version publiée et installation si elle est plus récente.
            m.abonner(m.sujet("maj/installer"),
                      [](const std::string&, const std::string&) { socle::maj().installerDerniere("Home Assistant"); });
        }
    }
    // Découverte : une étape à la fois, quand la précédente est partie : elle ne s'empile pas en mémoire.
    if (this->ha_etape_ <= MAX_ROOMS) {
        if (!m.fileVide()) return;
        {
            std::lock_guard<std::recursive_mutex> lock(this->mu_);
            this->ha_decouverte_(this->ha_etape_);
        }
        if (++this->ha_etape_ > MAX_ROOMS) {
            this->ha_etape_ = HA_ETAPE_FINIE;
            this->ha_etats_ms_ = 0;  // états envoyés juste après la découverte
        }
        return;
    }
    // États : toutes les minutes, et 2 s après une nouvelle (rapport reçu, ordre envoyé).
    bool vite = this->counts_dirty_ && now - this->ha_etats_ms_ >= 2000;
    if (!vite && this->ha_etats_ms_ != 0 && now - this->ha_etats_ms_ < MQTT_STATE_MS) return;
    this->ha_etats_ms_ = now;
    this->counts_dirty_ = false;
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    const auto& devs = this->registry_.devices();
    for (size_t i = 0; i < this->rooms_.n; i++) {
        const RoomCfg& r = this->rooms_.rooms[i];
        auto rx = devs.find(r.rx_id);
        bool fresh = rx != devs.end() && now - rx->second.last_ms < SILENT_MS;
        const Registry::Dev* d = fresh ? &rx->second : nullptr;
        RoomAlert al = this->alert_of_(i, now);
        // Mode : l'ordre du module s'il en a donné un, sinon ce que dit le radiateur.
        int mode = i < 12 && this->last_order_[i] != 0xff ? this->last_order_[i] : d && d->has_setpoint ? d->mode : -1;
        const char* hvac = mode < 0 ? "None" : mode == 0x01 ? "off" : "heat";
        const char* preset = "none";
        for (size_t k = 0; k < NPRESETS; k++)
            if (mode == PRESET_MODES[k]) preset = PRESETS[k];
        // En chauffe : le bit du rapport (immédiat), sinon la montée du compteur entre deux rapports.
        bool chauffe = d && (d->has_heating ? d->heating : d->has_rise && d->rose);
        const char* action = mode == 0x01 ? "off" : !d ? "idle" : chauffe ? "heating" : "idle";
        float w = d && d->has_power ? d->power * r.watts / 100.0f : 0;
        std::string st = "{\"temp\":" + num_or_null(d && d->has_room, d ? this->shown_c_(i, d->room_c) : 0) +
                         ",\"set\":" + num_or_null(d && d->has_setpoint, d ? d->setpoint_c : 0) +
                         ",\"power\":" + (d && d->has_power ? std::to_string(d->power) : std::string("null")) +
                         ",\"w\":" + (d && d->has_power ? std::to_string((int)lroundf(w)) : std::string("null")) +
                         ",\"kwh\":" + json_num3(this->energie_kwh(i)) + ",\"heating\":\"" + (chauffe ? "ON" : "OFF") +
                         "\",\"silent\":\"" + (al.silent ? "ON" : "OFF") + "\",\"cold\":\"" + (al.cold ? "ON" : "OFF") +
                         "\",\"lost\":\"" + (al.lost ? "ON" : "OFF") + "\",\"hvac\":\"" + hvac + "\",\"preset\":\"" +
                         preset + "\",\"action\":\"" + action +
                         "\",\"mode\":" + (d && d->has_setpoint ? std::to_string(d->mode) : std::string("null")) +
                         ",\"watts\":" + std::to_string(r.watts) + ",\"heard_s\":" +
                         (rx != devs.end() ? std::to_string((now - rx->second.last_ms) / 1000) : std::string("null")) +
                         "}";
        m.publier(m.sujet(("piece/" + std::to_string(i)).c_str()), st, true);
    }
    m.publier(m.sujet("maison"), PROGRAMMES[this->maison_.prog <= PROG_ARRET ? this->maison_.prog : 0], true);
    m.publier(m.sujet("wifi"), std::to_string(socle::reseau().rssi()), false);
    std::string maj = socle::maj().jsonEtat();
    std::string der = socle::jsonLireTexte(maj, nullptr, "derniere");
    const char* ver = socle::noyau().identite().version;
    m.publier(m.sujet("maj"),
              "{\"installed_version\":" + q(ver) + ",\"latest_version\":" + q(der.empty() ? ver : der) +
                  ",\"title\":\"Radiateurs LVI\",\"release_url\":" +
                  q(std::string("https://github.com/") + socle::noyau().identite().depot + "/releases") + "}",
              true);
}

}  // namespace lvi
