// Radiateurs : Home Assistant (découverte MQTT, commandes, états).
#include <Arduino.h>
#include <LittleFS.h>
#include <Socle.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>

#include "radiateurs.h"
#include "radiateurs_etat.h"
#include "radiateurs_interne.h"
#include "radio.h"

namespace lvi {
// ---------------------------------------------------------------------------
// Home Assistant (MQTT du socle) : un appareil par pièce (thermostat pilotable et capteurs), et l'appareil du
// module pour toute la maison. États dans lvi/piece/<i> (mêmes identifiants que la version ESPHome :
// lvi_p<i>_temp…, l'historique de Home Assistant suit donc quand une entité change d'appareil).

static const char* const PRESETS[] = {"Confort", "Éco", "Hors gel"};
static const uint8_t PRESET_MODES[] = {0x00, 0x03, 0x02};
static const size_t NPRESETS = 3;
static const char* const PROGRAMMES[] = {"Manuel", "Je suis là", "Absent, hors gel", "Absent, arrêt"};

// Liaison radio d'une pièce, dans l'ordre des cas testés par ha_tick_.
static const char* const LIAISON[] = {"OK", "Radiateur muet", "N'entend plus le module", "Aucun radiateur associé"};

static std::string q(const std::string& s) { return json_str(s); }

// Date pour Home Assistant, entre guillemets ; null si elle est inconnue.
static std::string date_ha(uint32_t epoch) {
    if (!epoch) return "null";
    time_t t = epoch;
    struct tm utc;
    gmtime_r(&t, &utc);
    char b[32];
    strftime(b, sizeof(b), "\"%Y-%m-%dT%H:%M:%S+00:00\"", &utc);
    return b;
}

template <size_t N>
static std::string json_liste(const char* const (&noms)[N]) {
    std::string j = "[";
    for (size_t k = 0; k < N; k++) j += (k ? "," : "") + q(noms[k]);
    return j + "]";
}

// Découverte par étapes (2.0.1) : une pièce par appel (au plus 16 messages), puis la maison et le module. Avant,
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
        {"sensor", "temp", "Température",
         ",\"unit_of_meas\":\"°C\",\"dev_cla\":\"temperature\",\"stat_cla\":\"measurement\""},
        {"sensor", "kwh", "Énergie",
         ",\"unit_of_meas\":\"kWh\",\"dev_cla\":\"energy\",\"stat_cla\":\"total_increasing\",\"sug_dsp_prc\":2"},
        {"binary_sensor", "cold", "Température basse", ",\"dev_cla\":\"cold\""},
        {"binary_sensor", "fenetre", "Fenêtre", ",\"dev_cla\":\"window\""},
        {"sensor", "signal", "Signal du radiateur",
         ",\"unit_of_meas\":\"dBm\",\"dev_cla\":\"signal_strength\",\"stat_cla\":\"measurement\","
         "\"ent_cat\":\"diagnostic\""},
        {"sensor", "liaison", "Liaison radio", ",\"ic\":\"mdi:radio-tower\",\"dev_cla\":\"enum\",\"ops\":"},
    };
    // Entités des versions précédentes : configuration vide, Home Assistant les retire.
    static const char* const RETIREES[][2] = {
        {"sensor", "set"},           {"sensor", "power"},       {"sensor", "w"},     {"binary_sensor", "heating"},
        {"binary_sensor", "silent"}, {"binary_sensor", "lost"}, {"button", "boost"},
    };
    const char* nom = socle::noyau().identite().nom;
    if (etape < MAX_ROOMS) {
        size_t i = etape;
        std::string pi = "p" + std::to_string(i) + "_", base = m.sujet(("piece/" + std::to_string(i)).c_str());
        bool existe = i < this->rooms_.n;
        std::string room = existe
                               ? std::string(this->rooms_.rooms[i].name, strnlen(this->rooms_.rooms[i].name, NAME_LEN))
                               : std::string();
        for (const auto& e : RETIREES) m.decouverte(e[0], pi + e[1], "");
        if (!existe) {  // une pièce supprimée disparaît de Home Assistant
            for (const Ent& e : ENTS) m.decouverte(e.comp, pi + e.key, "");
            m.decouverte("climate", pi + "thermostat", "");
            m.decouverte("sensor", pi + "nouvelles", "");
            m.decouverte("button", pi + "interroger", "");
            return;
        }
        dev = "{\"ids\":[" + q(std::string(nom) + "_p" + std::to_string(i)) + "],\"name\":" + q(room) +
              ",\"mf\":\"LVI\",\"mdl\":\"Radiateur\",\"sa\":" + q(room) + ",\"via_device\":" + q(nom) + "}";
        for (const Ent& e : ENTS) {
            std::string cfg = "{\"name\":" + q(e.label) + ",\"uniq_id\":" + q(std::string(nom) + "_" + pi + e.key) +
                              ",\"stat_t\":" + q(base) + ",\"val_tpl\":\"{{ value_json." + e.key + " }}\"" + dispo +
                              e.extra;
            if (strcmp(e.key, "liaison") == 0) cfg += json_liste(LIAISON);
            m.decouverte(e.comp, pi + e.key, cfg + ",\"dev\":" + dev + "}");
        }
        // Dernier rapport du radiateur, avec tout ce que montre l'Accueil (« app ») : le tableau de bord s'en sert.
        // Sans sujet de disponibilité : les dernières valeurs restent lisibles quand le module est déconnecté.
        m.decouverte("sensor", pi + "nouvelles",
                     "{\"name\":\"Dernières nouvelles\",\"uniq_id\":" + q(std::string(nom) + "_" + pi + "nouvelles") +
                         ",\"stat_t\":" + q(base) +
                         ",\"val_tpl\":\"{{ value_json.vu }}\",\"dev_cla\":\"timestamp\",\"ent_cat\":\"diagnostic\","
                         "\"json_attr_t\":" +
                         q(base) + ",\"dev\":" + dev + "}");
        m.decouverte("button", pi + "interroger",
                     "{\"name\":\"Interroger\",\"uniq_id\":" + q(std::string(nom) + "_" + pi + "interroger") +
                         ",\"cmd_t\":" + q(base + "/interroger/set") +
                         ",\"ent_cat\":\"diagnostic\",\"ic\":\"mdi:radio-tower\"" + dispo + ",\"dev\":" + dev + "}");
        // Thermostat : chauffe / arrêt, préréglages Confort, Éco, Hors gel ; la consigne est celle du mode.
        m.decouverte(
            "climate", pi + "thermostat",
            "{\"name\":null,\"uniq_id\":" + q(std::string(nom) + "_" + pi + "thermostat") +
                ",\"modes\":[\"heat\",\"off\"],\"mode_state_topic\":" + q(base) +
                ",\"mode_state_template\":\"{{ value_json.hvac }}\",\"mode_command_topic\":" + q(base + "/mode/set") +
                ",\"preset_modes\":" + json_liste(PRESETS) + ",\"preset_mode_state_topic\":" + q(base) +
                ",\"preset_mode_value_template\":\"{{ value_json.preset }}\",\"preset_mode_command_topic\":" +
                q(base + "/preset/set") + ",\"temperature_state_topic\":" + q(base) +
                ",\"temperature_state_template\":\"{{ value_json.set }}\",\"temperature_command_topic\":" +
                q(base + "/consigne/set") + ",\"current_temperature_topic\":" + q(base) +
                ",\"current_temperature_template\":\"{{ value_json.temp }}\",\"action_topic\":" + q(base) +
                ",\"action_template\":\"{{ value_json.action }}\",\"min_temp\":5,\"max_temp\":30,"
                "\"temp_step\":0.5,\"precision\":0.1,\"temperature_unit\":\"C\"" +
                dispo + ",\"dev\":" + dev + "}");
        return;
    }
    // Toute la maison : programme, arrivée prévue et résumé.
    m.decouverte("select", "maison",
                 "{\"name\":\"Maison\",\"uniq_id\":" + q(std::string(nom) + "_maison") +
                     ",\"stat_t\":" + q(m.sujet("maison")) + ",\"cmd_t\":" + q(m.sujet("maison/set")) + ",\"ops\":" +
                     json_liste(PROGRAMMES) + ",\"ic\":\"mdi:home-account\"" + dispo + ",\"dev\":" + dev + "}");
    std::string resume = q(m.sujet("maison/etat")), arrivee = q(m.sujet("maison/arrivee/set"));
    m.decouverte("sensor", "moyenne",
                 "{\"name\":\"Température moyenne\",\"uniq_id\":" + q(std::string(nom) + "_moyenne") +
                     ",\"stat_t\":" + resume +
                     ",\"val_tpl\":\"{{ value_json.moyenne }}\",\"unit_of_meas\":\"°C\",\"dev_cla\":\"temperature\","
                     "\"stat_cla\":\"measurement\"" +
                     dispo + ",\"dev\":" + dev + "}");
    m.decouverte("sensor", "chauffent",
                 "{\"name\":\"Radiateurs en chauffe\",\"uniq_id\":" + q(std::string(nom) + "_chauffent") +
                     ",\"stat_t\":" + resume +
                     ",\"val_tpl\":\"{{ value_json.chauffent }}\",\"stat_cla\":\"measurement\","
                     "\"ic\":\"mdi:radiator\"" +
                     dispo + ",\"dev\":" + dev + "}");
    // Ce que fait le programme en ce moment, avec le reste de l'Accueil (« app »), comme « Dernières nouvelles ».
    m.decouverte("sensor", "programme",
                 "{\"name\":\"En ce moment\",\"uniq_id\":" + q(std::string(nom) + "_programme") +
                     ",\"stat_t\":" + resume +
                     ",\"val_tpl\":\"{{ value_json.moment }}\",\"ic\":\"mdi:home-clock\",\"json_attr_t\":" + resume +
                     ",\"dev\":" + dev + "}");
    // Home Assistant envoie l'heure en epoch (0 : annuler) ; une date refusée est remplacée par l'état du module.
    m.decouverte("datetime", "arrivee",
                 "{\"name\":\"J'arrive le\",\"uniq_id\":" + q(std::string(nom) + "_arrivee") + ",\"stat_t\":" + resume +
                     ",\"val_tpl\":\"{{ value_json.arrivee }}\",\"cmd_t\":" + arrivee +
                     ",\"cmd_tpl\":\"{{ value.timestamp() | int }}\",\"ic\":\"mdi:calendar-clock\"" + dispo +
                     ",\"dev\":" + dev + "}");
    m.decouverte("button", "arrivee_annuler",
                 "{\"name\":\"Annuler l'arrivée\",\"uniq_id\":" + q(std::string(nom) + "_arrivee_annuler") +
                     ",\"cmd_t\":" + arrivee + ",\"pl_prs\":\"0\",\"ic\":\"mdi:calendar-remove\"" + dispo +
                     ",\"dev\":" + dev + "}");
    // Dernière alerte, d'une pièce ou du module. Sans sujet de disponibilité : lisible module déconnecté.
    std::string alerte = q(m.sujet("alerte")), prod = m.sujet("production");
    m.decouverte("sensor", "alerte",
                 "{\"name\":\"Dernière alerte\",\"uniq_id\":" + q(std::string(nom) + "_alerte") +
                     ",\"stat_t\":" + alerte + ",\"val_tpl\":\"{{ value_json.texte }}\",\"json_attr_t\":" + alerte +
                     ",\"ic\":\"mdi:alert-circle-outline\",\"dev\":" + dev + "}");
    m.decouverte("switch", "production",
                 "{\"name\":\"Mode production\",\"uniq_id\":" + q(std::string(nom) + "_production") +
                     ",\"stat_t\":" + q(prod) + ",\"cmd_t\":" + q(prod + "/set") +
                     ",\"ent_cat\":\"config\",\"ic\":\"mdi:memory\"" + dispo + ",\"dev\":" + dev + "}");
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
    } else if (quoi == "interroger") {
        err = this->room_poll(i);
    }
    if (!err.empty()) socle::noyau().journal('W', "Home Assistant, pièce %u : %s", (unsigned)i + 1, err.c_str());
    this->counts_dirty_ = true;
}

// Reconnexion : Home Assistant a gardé la description des pièces, seuls les états repartent. Elle est renvoyée si son
// envoi avait été interrompu ou si les réglages ont changé (ce n'est peut-être plus le même serveur).
void Radiateurs::ha_connecte_() {
    if (this->ha_decrit_ != socle::mqtt().reglages()) this->ha_relire_ = true;
    this->ha_etats_ms_ = 0;
}

// « Dernière alerte » : les erreurs et avertissements du journal depuis le démarrage, une ligne par appel, dans
// l'ordre. Ceux d'une coupure partent donc à la reconnexion.
void Radiateurs::ha_alertes_() {
    socle::Noyau& n = socle::noyau();
    std::string message;
    n.verrouJournal(true);
    const socle::Journal& j = n.journalBrut();
    if (j.dernier() > socle::JOURNAL_LIGNES)  // la numérotation continue d'un démarrage à l'autre
        this->ha_alerte_ = std::max<uint32_t>(this->ha_alerte_, j.dernier() - socle::JOURNAL_LIGNES);
    while (this->ha_alerte_ < j.dernier() && message.empty()) {
        const socle::LigneJournal* l = j.ligne(++this->ha_alerte_);
        if (!l || l->demarrage != n.numeroDemarrage() || (l->type != 'E' && l->type != 'W')) continue;
        message = "{\"texte\":" + q(l->texte) + ",\"quand\":" + date_ha(l->epoch) + ",\"niveau\":\"" +
                  (l->type == 'E' ? "erreur" : "avertissement") + "\"}";
    }
    n.verrouJournal(false);
    if (!message.empty() && !socle::mqtt().publier(socle::mqtt().sujet("alerte"), message, true)) this->ha_alerte_--;
}

void Radiateurs::ha_tick_() {
    socle::Mqtt& m = socle::mqtt();
    if (!m.connecte()) return;
    uint32_t now = millis();
    if (this->ha_relire_) {
        this->ha_relire_ = false;
        this->ha_decrit_ = HA_A_DECRIRE;
        this->ha_min_ko_ = esp_get_minimum_free_heap_size() / 1024;
        this->ha_etape_ = 0;
        static bool abonne = false;
        if (!abonne) {
            abonne = true;
            for (size_t i = 0; i < MAX_ROOMS; i++)
                for (const char* quoi : {"mode", "preset", "consigne", "interroger"}) {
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
                        if (!e.empty()) socle::noyau().journal('W', "Home Assistant, maison : %s", e.c_str());
                    }
                this->counts_dirty_ = true;
            });
            m.abonner(m.sujet("maison/arrivee/set"), [this](const std::string&, const std::string& msg) {
                char* fin = nullptr;
                uint32_t epoch = (uint32_t)strtoul(msg.c_str(), &fin, 10);
                std::string e = msg.empty() || *fin ? "date illisible" : this->set_arrivee(epoch);
                if (!e.empty()) socle::noyau().journal('W', "Home Assistant, arrivée : %s", e.c_str());
                this->counts_dirty_ = true;
            });
            m.abonner(m.sujet("production/set"), [](const std::string&, const std::string& msg) {
                socle::activerProduction(msg == "ON", "Home Assistant");
                // Avant le redémarrage, pour que l'interrupteur ne revienne pas en arrière dans Home Assistant.
                socle::Mqtt& m = socle::mqtt();
                m.publier(m.sujet("production"), socle::noyau().productionReglee() ? "ON" : "OFF", true);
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
            socle::noyau().journal(
                'S', "Home Assistant : pièces décrites, mémoire %u Ko (minimum %u, %u avant l'envoi), bloc %u Ko",
                (unsigned)(ESP.getFreeHeap() / 1024), (unsigned)(esp_get_minimum_free_heap_size() / 1024),
                (unsigned)this->ha_min_ko_, (unsigned)(ESP.getMaxAllocHeap() / 1024));
        }
        return;
    }
    if (this->ha_decrit_ == HA_A_DECRIRE && m.fileVide()) this->ha_decrit_ = m.reglages();
    this->ha_alertes_();
    // États : toutes les minutes, et 2 s après une nouvelle (rapport reçu, ordre envoyé).
    bool vite = this->counts_dirty_ && now - this->ha_etats_ms_ >= 2000;
    if (!vite && this->ha_etats_ms_ != 0 && now - this->ha_etats_ms_ < MQTT_STATE_MS) return;
    this->ha_etats_ms_ = now;
    this->counts_dirty_ = false;
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    const auto& devs = this->registry_.devices();
    float somme = 0;
    unsigned mesures = 0, connus = 0, chauffent = 0;
    for (size_t i = 0; i < this->rooms_.n; i++) {
        const RoomCfg& r = this->rooms_.rooms[i];
        auto rx = r.rx_id ? devs.find(r.rx_id) : devs.end();
        bool fresh = rx != devs.end() && now - rx->second.last_ms < SILENT_MS;
        const Registry::Dev* d = fresh ? &rx->second : nullptr;
        RoomAlert al = this->alert_of_(i, now);
        // Mode : l'ordre du module s'il en a donné un, sinon ce que dit le radiateur.
        uint8_t ordre = this->last_order_[i];
        int mode = !r.rx_id ? -1 : ordre != 0xff ? ordre : d && d->has_setpoint ? d->mode : -1;
        const char* hvac = mode < 0 ? "None" : mode == 0x01 ? "off" : "heat";
        const char* preset = "none";
        for (size_t k = 0; k < NPRESETS; k++)
            if (mode == PRESET_MODES[k]) preset = PRESETS[k];
        // En chauffe : le bit du rapport (immédiat), sinon la montée du compteur entre deux rapports.
        bool chauffe = d && (d->has_heating ? d->heating : d->has_rise && d->rose);
        const char* action = mode == 0x01 ? "off" : !d ? "None" : chauffe ? "heating" : "idle";
        if (d && (d->has_heating || d->has_power)) connus++;
        if (chauffe) chauffent++;
        if (d && d->has_room) {
            somme += this->shown_c_(i, d->room_c);
            mesures++;
        }
        // Fenêtre : vue par le module (chute de température), ou radiateur passé seul en hors gel. Inconnue sans
        // détection active ni nouvelles récentes.
        bool ouverte =
            this->fw_jusqua_[i] || (d && d->has_setpoint && d->mode == 0x02 && (ordre == 0x00 || ordre == 0x03));
        bool surveillee = d && (this->pieces2_.fen_module[i] || this->opts_.r[i].window);
        const char* fenetre = ouverte ? "ON" : surveillee ? "OFF" : "None";
        const char* froid = al.cold ? "ON" : d && d->has_room ? "OFF" : "None";
        const char* liaison = !r.rx_id    ? LIAISON[3]
                              : al.silent ? LIAISON[1]
                              : al.lost   ? LIAISON[2]
                              : d         ? LIAISON[0]
                                          : "None";
        // Heure du dernier rapport : calculée une fois par rapport, pour ne pas varier d'une seconde à chaque envoi.
        uint32_t recu = rx != devs.end() ? rx->second.last_ms : 0, epoch = socle::noyau().epoch();
        if (recu != this->ha_vu_ms_[i] || !this->ha_vu_[i]) {
            this->ha_vu_ms_[i] = recu;
            this->ha_vu_[i] = rx != devs.end() && epoch ? epoch - (now - recu) / 1000 : 0;
        }
        Texte app;
        this->json_piece_(app, i, now);
        std::string st = "{\"temp\":" + num_or_null(d && d->has_room, d ? this->shown_c_(i, d->room_c) : 0) +
                         ",\"set\":" + num_or_null(d && d->has_setpoint, d ? d->setpoint_c : 0) +
                         ",\"kwh\":" + (r.rx_id ? json_num3(this->energie_kwh(i)) : std::string("null")) +
                         ",\"cold\":\"" + froid + "\",\"fenetre\":\"" + fenetre +
                         "\",\"signal\":" + (d ? std::to_string((int)lroundf(d->rssi)) : std::string("null")) +
                         ",\"liaison\":" + q(liaison) + ",\"hvac\":\"" + hvac + "\",\"preset\":\"" + preset +
                         "\",\"action\":\"" + action + "\",\"i\":" + std::to_string(i) +
                         ",\"vu\":" + date_ha(this->ha_vu_[i]) + ",\"app\":" + app + "}";
        m.publier(m.sujet(("piece/" + std::to_string(i)).c_str()), st, true);
    }
    m.publier(m.sujet("maison"), PROGRAMMES[this->maison_.prog <= PROG_ARRET ? this->maison_.prog : 0], true);
    Texte app;
    this->json_maison_(app);
    // Heure de démarrage : calculée une fois, dès que l'heure est connue. 0 avant.
    static uint32_t demarre = 0;
    uint32_t maintenant = socle::noyau().epoch();
    if (!demarre && maintenant) demarre = maintenant - socle::noyau().secondesDepuisDemarrage();
    app += ",\"demarre\":" + std::to_string(demarre);
    uint8_t voulu = this->programme_voulu_();
    const char* moment = this->maison_.prog == PROG_AUCUN ? "Aucun programme"
                         : voulu == 0x01                  ? "Arrêt"
                                                          : "Heure inconnue";
    for (size_t k = 0; k < NPRESETS; k++)
        if (voulu == PRESET_MODES[k]) moment = PRESETS[k];
    m.publier(m.sujet("maison/etat"),
              "{\"moyenne\":" + num_or_null(mesures > 0, mesures ? somme / mesures : 0) +
                  ",\"chauffent\":" + (connus ? std::to_string(chauffent) : std::string("null")) +
                  ",\"arrivee\":" + date_ha(this->maison2_.arrivee) + ",\"moment\":\"" + moment + "\",\"app\":{" + app +
                  ",\"meteo\":" + socle::meteo().jsonEtat() + "}}",
              true);
    m.publier(m.sujet("production"), socle::noyau().productionReglee() ? "ON" : "OFF", true);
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
