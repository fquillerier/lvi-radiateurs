#include "radiateurs.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <Socle.h>
#include <esp_mac.h>

#include <cctype>
#include <cmath>
#include <cstring>

#include "radio.h"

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

Radiateurs& radiateurs() {
    static Radiateurs r;
    return r;
}

bool Pref::lire_(void* v, size_t n) const {
    Preferences& p = socle::noyau().reglages();
    size_t l = p.getBytesLength(this->cle_);
    if (l == 0) return false;                              // jamais enregistré : défaut, sans message
    if (l == n) return p.getBytes(this->cle_, v, n) == n;  // ancien format sans numéro
    std::vector<uint8_t> b(l);
    if (l == n + 1 && p.getBytes(this->cle_, b.data(), l) == l && b[n] == this->format_) {
        memcpy(v, b.data(), n);
        return true;
    }
    socle::noyau().journal('W', "Réglage « %s » remis par défaut : son format a changé avec la mise à jour",
                           this->cle_);
    return false;
}

void Pref::ecrire_(const void* v, size_t n) const {
    std::vector<uint8_t> b((const uint8_t*)v, (const uint8_t*)v + n);
    b.push_back(this->format_);
    socle::noyau().reglages().putBytes(this->cle_, b.data(), b.size());
}

void Radiateurs::plus_tard_(const char* nom, uint32_t ms, std::function<void()> f) {
    this->annuler_(nom);
    std::string n = nom;
    this->minuteries_[n] = socle::noyau().apres(ms, [this, n, f]() {
        this->minuteries_.erase(n);
        f();
    });
}

void Radiateurs::annuler_(const char* nom) {
    auto it = this->minuteries_.find(nom);
    if (it == this->minuteries_.end()) return;
    socle::noyau().annuler(it->second);
    this->minuteries_.erase(it);
}

static const char* const FICHIER_HISTORIQUE = "/historique.bin";
static std::string json_num3(double v);

void Radiateurs::demarrer() {
    if (!this->temps_pref_.load(&this->temps_)) temps_default(this->temps_);
    memset(this->last_order_, 0xff, sizeof(this->last_order_));
    if (!this->layout_pref_.load(&this->layout_)) this->layout_ = HomeLayout{};
    if (!this->opts_pref_.load(&this->opts_)) this->opts_ = RoomOptsStore{};
    if (!this->keepalive_pref_.load(&this->keepalive_min_) || this->keepalive_min_ > 60) this->keepalive_min_ = 20;
    if (!this->rooms_pref_.load(&this->rooms_) || this->rooms_.n > MAX_ROOMS) this->rooms_ = RoomsStore{};
    if (!this->names_pref_.load(&this->names_) || this->names_.n > MAX_NAMES) this->names_ = NamesStore{};
    if (!this->settings_pref_.load(&this->settings_) || this->settings_.interval_min < 1 ||
        this->settings_.interval_min > 30)
        this->settings_ = Settings{};
    if (!(this->settings_.corr_hz > -200e3f && this->settings_.corr_hz < 200e3f)) {
        this->settings_.corr_hz = 0;
        this->settings_.corr_ready = false;
    }
    if (!this->energy_pref_.load(&this->energy_)) this->energy_ = EnergyStore{};
    if (!this->maison_pref_.load(&this->maison_) || this->maison_.prog > PROG_ABSENT) this->maison_ = Maison{};
    if (!this->maison2_pref_.load(&this->maison2_)) this->maison2_ = Maison2{};
    if (!this->pieces2_pref_.load(&this->pieces2_)) this->pieces2_ = Pieces2{};
    this->prog_a_renvoyer_();
    if (LittleFS.begin(true)) {
        File e = LittleFS.open("/energie.bin", "r");
        if (e && e.size() == sizeof(EnergyLog)) e.read((uint8_t*)&this->energie_log_, sizeof(EnergyLog));
        if (e) e.close();
    }
    // Émission toujours autorisée (1.4.4) : l'ancien interrupteur des tests coupait tout pilotage sans que rien ne
    // le signale. Un réglage « coupé » laissé par une version précédente est effacé.
    this->tx_ = true;
    {
        uint8_t v = 1;
        this->tx_pref_.save(&v);
    }
    uint8_t ec = 0;  // fenêtre d'écoute désactivée par défaut (mémoire)
    this->ecoute_pref_.load(&ec);
    this->ecoute_ = ec != 0;
    if (socle::noyau().econome()) this->ecoute_ = false;
    this->ring_.set_capacity(this->ecoute_ ? 150 : 0);
    // Mode économe (Plus › Module) : ni écoute radio ni nouveaux relevés d'historique (Home Assistant les garde).
    socle::noyau().quandEconome([this](bool on) {
        if (on) this->set_listening(false);
    });
    // Sauvegarde des paramètres : l'énergie cumulée est une donnée, pas un paramètre.
    socle::sauvegarde().exclure("energie");
    // Identifiant de télécommande tiré de l'adresse de la puce, comme dans la version ESPHome (D04FB7D8 pour
    // le module actuel) : les radiateurs déjà appairés le restent.
    uint8_t mac[6];
    esp_efuse_mac_get_default(mac);
    this->ctrl_id_ = controller_id_from_mac(mac[4], mac[5]);
    // L'historique déjà enregistré reste consultable, même en mode économe (il est en mémoire flash).
    this->load_history_();

    const Preset& p = presets()[0];
    if (radio().demarrer(p.freq_hz + this->settings_.corr_hz, p.symbol_rate, p.deviation_hz, 203e3f))
        socle::noyau().journal('S', "Radio CC1101 prête, module %s, correction %.1f kHz",
                               id_text(this->remote_id()).c_str(), this->settings_.corr_hz / 1000);
    else
        socle::noyau().journal('E', "Radio : %s", radio().erreur());
    radio().quandRecu([this](const std::vector<uint8_t>& pk, float foff, float rssi, uint8_t lqi) {
        this->on_packet(pk, foff, rssi, lqi);
    });
    this->set_ids("", "");
    this->set_result_("en écoute, aucun test lancé");
    this->routes_();
    socle::mqtt().quandConnecte([this]() { this->ha_relire_ = true; });
    socle::noyau().avantRedemarrage([this]() {
        this->save_history_now();
        if (this->energy_dirty_) this->energy_pref_.save(&this->energy_);
    });
    socle::noyau().chaque(250, [this]() {
        this->test_tick_();
        this->cmd_tick_();
        this->keepalive_tick_();
        this->sample_tick_();
        this->pairing_tick_();
        this->energy_tick_();
        this->programme_tick_();
        this->fenetres_tick_();
        this->ha_tick_();
        if (this->hist_dirty_ && millis() - this->last_hist_save_ms_ >= HIST_SAVE_MS) this->save_history_now();
    });
}

void Radiateurs::boucle() { radio().boucle(); }

uint32_t Radiateurs::epoch_min_() { return socle::noyau().epoch() / 60; }

// Historique dans un fichier de la flash (36 Ko qui ne sont plus en mémoire vive) : le fichier reste ouvert,
// les relevés y sont lus par morceaux et écrits toutes les 30 min (et avant un redémarrage).
static const char* const FICHIER_HISTORIQUE_FLASH = "/historique2.bin";
class FichierHistorique : public HistoryDevice {
  public:
    File f;
    bool read(size_t o, void* p, size_t n) override { return f && f.seek(o) && f.read((uint8_t*)p, n) == n; }
    bool write(size_t o, const void* p, size_t n) override {
        if (!f || !f.seek(o) || f.write((const uint8_t*)p, n) != n) return false;
        if (o == 0) f.flush();  // l'en-tête est écrit en dernier : le fichier est alors cohérent
        return true;
    }
};
static FichierHistorique g_fichier_hist;

void Radiateurs::load_history_() {
    if (!LittleFS.begin(true)) {
        socle::noyau().journal('E', "Historique : mémoire flash indisponible");
        return;
    }
    size_t taille = FlashHistory::file_size(this->history_.capacity());
    File t = LittleFS.open(FICHIER_HISTORIQUE_FLASH, "r");
    bool bon = t && t.size() == taille;
    if (t) t.close();
    if (!bon) {
        // Fichier créé à sa taille finale (zéros), une fois.
        File c = LittleFS.open(FICHIER_HISTORIQUE_FLASH, "w");
        uint8_t z[256] = {};
        for (size_t k = 0; c && k < taille; k += sizeof(z)) c.write(z, taille - k < sizeof(z) ? taille - k : sizeof(z));
        if (c) c.close();
    }
    g_fichier_hist.f = LittleFS.open(FICHIER_HISTORIQUE_FLASH, "r+");
    bool neuf = false;
    if (!g_fichier_hist.f || !this->history_.open(&g_fichier_hist, neuf)) {
        socle::noyau().journal('E', "Historique : fichier impossible à ouvrir");
        return;
    }
    // Ancien format (versions 1.0.x, tout en mémoire) : repris une fois, par morceaux.
    File old = LittleFS.open(FICHIER_HISTORIQUE, "r");
    if (old) {
        uint8_t h[6];
        if (old.read(h, 6) == 6 && h[0] == 'T' && h[1] == 'H' && h[2] == 1) {
            uint8_t q[12];
            while (old.read(q, 12) == 12) this->history_.add(unpack_sample(q));
            this->history_.flush();
        }
        old.close();
        LittleFS.remove(FICHIER_HISTORIQUE);
    }
    JOURNAL_R(TAG, "Historique : %u relevés en flash", (unsigned)this->history_.size());
}

void Radiateurs::save_history_now() {
    this->last_hist_save_ms_ = millis();
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    this->hist_dirty_ = false;
    if (!this->history_.flush()) socle::noyau().journal('E', "Historique non enregistré");
}

// Énergie : chaque montée du compteur de chauffe du récepteur, multipliée par la puissance de la pièce (et par
// la limite de puissance si l'option est cochée).
void Radiateurs::energy_tick_() {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    const auto& devs = this->registry_.devices();
    for (size_t i = 0; i < this->rooms_.n && i < 12; i++) {
        const RoomCfg& r = this->rooms_.rooms[i];
        auto rx = devs.find(r.rx_id);
        if (r.rx_id == 0 || rx == devs.end()) continue;
        uint32_t total = rx->second.heat_total_s;
        if (total < this->energy_seen_s_[i]) this->energy_seen_s_[i] = 0;  // appareil oublié puis réentendu
        uint32_t ds = total - this->energy_seen_s_[i];
        if (ds == 0) continue;
        this->energy_seen_s_[i] = total;
        const RoomOpts& o = this->opts_.r[i];
        double wh = energy_wh(ds, r.watts, o.caps, o.power);
        this->energy_.wh[i] += wh;
        this->energy_dirty_ = true;
        uint16_t jour, mois;
        if (this->jour_mois_(jour, mois)) {
            this->energie_log_.add(i, (float)wh, jour, mois);
            this->energie_log_sale_ = true;
        }
    }
    if (this->energy_dirty_ && millis() - this->energy_saved_ms_ >= HIST_SAVE_MS) {
        this->energy_saved_ms_ = millis();
        this->energy_dirty_ = false;
        this->energy_pref_.save(&this->energy_);
        if (this->energie_log_sale_) {
            File e = LittleFS.open("/energie.bin", "w");
            if (e) {
                e.write((const uint8_t*)&this->energie_log_, sizeof(EnergyLog));
                e.close();
                this->energie_log_sale_ = false;
            }
        }
    }
}

// Jour et mois (identifiants de EnergyLog) à l'heure française, `decalage_jours` avant aujourd'hui.
bool Radiateurs::jour_mois_(uint16_t& jour, uint16_t& mois, int decalage_jours) const {
    uint32_t e = socle::noyau().epoch();
    struct tm t;
    if (!e || !socle::noyau().heureLocale(e - (uint32_t)decalage_jours * 86400UL, t)) return false;
    jour = day_id(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
    mois = month_id(t.tm_year + 1900, t.tm_mon + 1);
    return true;
}

// Énergie des 30 derniers jours (kWh, du plus ancien à aujourd'hui) et du mois en cours : {"j":[..],"m":x}.
std::string Radiateurs::energie_jours_(size_t i) const {
    uint16_t jour, mois;
    if (!this->jour_mois_(jour, mois)) return "null";
    std::string out = "{\"j\":[";
    for (int k = 29; k >= 0; k--) {
        uint16_t d, m;
        this->jour_mois_(d, m, k);
        char b[16];
        snprintf(b, sizeof(b), "%s%.2f", k == 29 ? "" : ",", this->energie_log_.day(i, d) / 1000.0f);
        out += b;
    }
    char b[24];
    snprintf(b, sizeof(b), "],\"m\":%.2f}", this->energie_log_.month(i, mois) / 1000.0f);
    return out + b;
}

float Radiateurs::temp_piece_(size_t i) const {
    if (i >= this->rooms_.n) return NAN;
    auto d = this->registry_.devices().find(this->rooms_.rooms[i].rx_id);
    if (d == this->registry_.devices().end() || !d->second.has_room || millis() - d->second.last_ms > SILENT_MS)
        return NAN;
    return d->second.room_c;
}

double Radiateurs::energie_kwh(size_t room) const { return room < 12 ? this->energy_.wh[room] / 1000.0 : 0; }

static std::string clean_id(const std::string& value) {
    std::string v;
    for (char ch : value)
        if (ch != ' ') v += (char)toupper((unsigned char)ch);
    return v;
}

// ---------------------------------------------------------------------------
// Radio settings

const std::vector<Preset>& Radiateurs::presets() {
    // The first one is the radiators' (docs/PROTOCOL.md) and the one in the YAML.
    static const std::vector<Preset> P = {
        {"868,35 MHz, 38,4 kBd", 868.35e6f, 38383.0f, 19.04e3f},
        {"868,30 MHz, 38,4 kBd", 868.30e6f, 38383.0f, 19.04e3f},
        {"868,35 MHz, 19,2 kBd", 868.35e6f, 19200.0f, 19.04e3f},
        {"868,30 MHz, 9,6 kBd", 868.30e6f, 9600.0f, 19.04e3f},
        {"868,30 MHz, 4,8 kBd", 868.30e6f, 4800.0f, 19.04e3f},
    };
    return P;
}

void Radiateurs::apply_preset(size_t index) {
    if (index >= presets().size()) return;
    const Preset& p = presets()[index];
    this->preset_ = index;
    radio().reglerModulation(p.symbol_rate, p.deviation_hz);
    radio().reglerFrequence(p.freq_hz + this->settings_.corr_hz);
    ESP_LOGI(TAG, "réglage radio : %s (correction %.1f kHz)", p.name, this->settings_.corr_hz / 1000);
    this->set_result_(std::string("réglage radio : ") + p.name + ". Appuyez sur la télécommande.");
}

void Radiateurs::set_crc_filter(bool on) {
    this->crc_ = on;
    radio().filtreCrc(on);
    ESP_LOGI(TAG, "filtre CRC radio %s", on ? "activé" : "désactivé (trames abîmées visibles)");
}

// ---------------------------------------------------------------------------

void Radiateurs::on_packet(const std::vector<uint8_t>& packet, float freq_offset, float rssi, uint8_t lqi) {
    std::vector<uint8_t> p;
    p.reserve(packet.size() + 1);
    p.push_back((uint8_t)packet.size());
    p.insert(p.end(), packet.begin(), packet.end());
    uint32_t now = millis();
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    this->registry_.add(p, rssi, freq_offset / 1000.0f, now);
    this->ring_.push(p, now, rssi, freq_offset / 1000.0f);
    this->sync_temps_(p);
    this->counts_dirty_ = true;
    if (is_e3_layout(p) && app_crc_ok(p) && p[10] == 0xdf) {
        uint32_t from = get_u32(p, 1);
        for (size_t i = 0; i < this->rooms_.n && i < 12; i++) {
            if (this->rooms_.rooms[i].rx_id != from) continue;
            bool was = this->link_[i].lost();
            this->link_[i].report(now, this->asked_ms_[i] != 0 && now - this->asked_ms_[i] < 5000);
            if (this->link_[i].lost() && !was) {
                JOURNAL_R(
                    TAG, "%s : le radiateur signale une liaison perdue, rappel immédiat",
                    std::string(this->rooms_.rooms[i].name, strnlen(this->rooms_.rooms[i].name, NAME_LEN)).c_str());
                this->last_tx_ms_[i] = 0;  // the keep-alive sends at its next pass
            }
        }
    }

    std::string text = describe(p);
    ESP_LOGI(TAG, "%s", text.c_str());
    ESP_LOGD(TAG, "  brut %s | %.0f dBm, lqi %u, écart %.1f kHz", hex_bytes(p).c_str(), rssi, lqi,
             freq_offset / 1000.0f);
    if (is_e3_layout(p)) ESP_LOGD(TAG, "  champs %s", tags_text(p).c_str());

    if (!is_e3_layout(p) || !app_crc_ok(p)) return;
    uint32_t from = get_u32(p, 1), to = get_u32(p, 6);
    // Frequency correction from every good E3 frame (offset = signal - tuned).
    this->calibrate_(freq_offset, this->pair_ != PAIR_NONE);
    uint8_t cmd = p[10];
    if (cmd == 0x8d) this->last_report_ = p;
    const uint32_t d0_id = 0xd0000000 | (this->ctrl_id_ & 0x00ffffff);
    bool to_us = to == d0_id;
    if (this->pair_ == PAIR_JOINED && this->pair_as_ == d0_id && from == this->pair_rx_ && to == d0_id) {
        // Deco/Delta receivers (one-way): they repeat their request until accepted,
        // then confirm with 01.
        if (cmd == 0x01) {
            // Like the remote: accept once more, then the room's report.
            this->send_(build_accept(d0_id, from));
            uint32_t rx = from;
            this->finish_pairing_(true);
            this->plus_tard_("pair_report", 150, [this, rx]() { this->after_pairing_(rx); });
        } else if (cmd == 0x00 && now - this->pair_acc_ms_ > 1000) {
            this->pair_acc_ms_ = now;
            std::vector<uint8_t> acc = build_accept(d0_id, from);
            this->plus_tard_("accept", D0_ACCEPT_MS, [this, acc]() { this->send_(acc); });
        }
    } else if (this->pair_ == PAIR_BEACON && cmd == 0x00 && to == d0_id && from != d0_id) {
        // Join request: accept it like the remote, ~80 ms later.
        this->pair_ = PAIR_JOINED;
        this->pair_rx_ = from;
        this->pair_as_ = to;
        this->pair_join_ms_ = now;
        this->pair_acc_ms_ = now;
        this->pair_polled_ = false;
        std::vector<uint8_t> acc = build_accept(to, from);
        uint32_t delay = D0_ACCEPT_MS;
        this->plus_tard_("accept", delay, [this, acc]() { this->send_(acc); });
        this->set_result_("Appairage : " + id_text(from) + " demande à rejoindre, acceptation envoyée…");
        JOURNAL_R(TAG, "appairage : demande de %s, acceptation dans %u ms", id_text(from).c_str(), (unsigned)delay);
    } else if (this->pair_ == PAIR_BEACON && cmd == 0x01 && !to_us && !is_broadcast(from)) {
        JOURNAL_R(TAG, "appairage : %s est passé en mode appairage (ancien contrôleur %s)", id_text(from).c_str(),
                  id_text(to).c_str());
        this->set_result_("Appairage : " + id_text(from) + " est en mode appairage (il était lié à " + id_text(to) +
                          "), en attente de sa demande…");
    }
    if (this->test_ != TEST_NONE && from == this->test_to_) {
        char buf[32];
        snprintf(buf, sizeof(buf), " (%u ms, %.0f dBm)", (unsigned)(now - this->test_last_send_ms_), rssi);
        std::string what = this->test_ == TEST_POLL      ? "Interrogation réussie"
                           : this->test_ == TEST_COMMAND ? "Consigne : le récepteur a répondu"
                                                         : "Rejeu : le récepteur a répondu";
        this->finish_test_(what + buf + " : " + text, true);
    }
}

// ---------------------------------------------------------------------------
// Tests

void Radiateurs::on_tx_switch(bool on) {
    if (on) {
        JOURNAL_R(TAG, "émission autorisée : les tests peuvent émettre");
    } else {
        if (this->test_ != TEST_NONE) this->finish_test_("test arrêté : émission désactivée", false);
        if (this->pair_ != PAIR_NONE) this->cancel_pairing("émission désactivée");
        ESP_LOGI(TAG, "émission interdite");
    }
}

bool Radiateurs::prepare_test_(const char* what, uint32_t& from, uint32_t& to) {
    std::string err;
    if (!this->tx_)
        err = "activez d'abord « Autoriser l'émission »";
    else if (this->test_ != TEST_NONE || this->pair_ != PAIR_NONE)
        err = "un test ou un appairage est déjà en cours";
    else if (!parse_id(this->emitter_, from))
        err = "ID émetteur invalide (8 caractères hexadécimaux, ex. F14F8B6C)";
    else if (!parse_id(this->target_, to))
        err = "ID récepteur invalide (8 caractères hexadécimaux)";
    if (!err.empty()) {
        JOURNAL_R(TAG, "%s non lancé : %s", what, err.c_str());
        this->set_result_(std::string(what) + " non lancé : " + err);
        return false;
    }
    return true;
}

void Radiateurs::start_poll() {
    uint32_t from, to;
    if (!this->prepare_test_("Interrogation", from, to)) return;
    this->test_ = TEST_POLL;
    this->test_from_ = from;
    this->test_to_ = to;
    this->test_frame_ = build_poll(from, to);
    this->test_start_ms_ = millis();
    this->test_sends_ = 0;
    this->test_last_send_ms_ = 0;
    this->set_result_("Interrogation de " + id_text(to) + " en tant que " + id_text(from) + "...");
    ESP_LOGI(TAG, "interrogation de %s en tant que %s", id_text(to).c_str(), id_text(from).c_str());
}

std::string Radiateurs::room_command(size_t room, uint8_t mode, float setpoint_c) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    if (!this->tx_) return "émission désactivée (Plus › Dépannage › Tests et appairage)";
    if (room >= this->rooms_.n) return "pièce inconnue";
    const RoomCfg& r = this->rooms_.rooms[room];
    if (r.rx_id == 0) return "pas de radiateur associé à cette pièce";
    if (mode_slot(mode) < 0 || room >= 12) return "mode non pris en charge";
    if (setpoint_c >= 0.0f && mode != 1) {
        int16_t before = mode_temp(this->temps_, room, mode);
        set_mode_temp(this->temps_, room, mode, (int16_t)lroundf(setpoint_c * 10.0f), this->max_of_(room));
        if (before != mode_temp(this->temps_, room, mode) || mode == 0) this->temps_pref_.save(&this->temps_);
    }
    setpoint_c = mode_temp(this->temps_, room, mode) / 10.0f;
    this->queue_order_(room, mode, setpoint_c);
    return "";
}

void Radiateurs::queue_order_(size_t room, uint8_t mode, float setpoint_c) {
    const RoomCfg& r = this->rooms_.rooms[room];
    float room_c = 20.0f;
    const auto& devs = this->registry_.devices();
    auto rx = devs.find(r.rx_id);
    if (rx != devs.end() && rx->second.has_room) room_c = rx->second.room_c;
    this->last_order_[room] = mode;
    this->last_tx_ms_[room] = millis();
    // A newer order for the same receiver replaces one not sent yet.
    for (auto it = this->cmd_q_.begin(); it != this->cmd_q_.end();) {
        if (it->sent == 0 && get_u32(it->frame, 5) == r.rx_id && it->frame.size() > 9)
            it = this->cmd_q_.erase(it);
        else
            ++it;
    }
    QueuedCmd q;
    q.frame = this->report_(room, r.rx_id, room_c, setpoint_c, mode, true);
    this->cmd_q_.push_back(q);
    // Then its state, to confirm at once (it otherwise reports every 3 min).
    this->queue_poll_(r.rx_id, 2000);
    JOURNAL_R(TAG, "pilotage %s : %.1f °C, mode %u", std::string(r.name, strnlen(r.name, NAME_LEN)).c_str(), setpoint_c,
              mode);
}

std::string Radiateurs::room_poll(size_t room) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    if (room >= this->rooms_.n || this->rooms_.rooms[room].rx_id == 0) return "pas de radiateur associé à cette pièce";
    if (!this->tx_) return "émission désactivée";
    this->queue_poll_(this->rooms_.rooms[room].rx_id, 0);
    return "";
}

std::string Radiateurs::house_command(uint8_t mode) {
    std::string err;
    size_t n = 0;
    for (size_t i = 0; i < this->rooms_.n; i++) {
        if (this->rooms_.rooms[i].rx_id == 0) continue;
        err = this->room_command(i, mode);
        if (!err.empty()) return err;
        n++;
    }
    return n == 0 ? "aucune pièce avec un radiateur" : "";
}

void Radiateurs::sync_temps_(const std::vector<uint8_t>& p) {
    if (!is_e3_layout(p) || !app_crc_ok(p) || p[10] != 0xdf) return;
    Decoded d = decode(p);
    if (!d.has_setpoint || (d.mode != 0 && d.mode != 3 && d.mode != 2)) return;
    bool changed = false;
    for (size_t i = 0; i < this->rooms_.n && i < 12; i++) {
        if (this->rooms_.rooms[i].rx_id != d.from) continue;
        if (d.mode == 2 && this->last_order_[i] != 2) continue;
        int16_t v = (int16_t)lroundf(d.setpoint_c * 10.0f);
        if (mode_temp(this->temps_, i, d.mode) != v) {
            set_mode_temp(this->temps_, i, d.mode, v, this->max_of_(i));
            changed = true;
        }
    }
    if (changed) this->temps_pref_.save(&this->temps_);
}

std::vector<uint8_t> Radiateurs::report_(size_t i, uint32_t rx, float room_c, float set_c, uint8_t mode, bool ask) {
    const RoomOpts* o = i < 12 ? &this->opts_.r[i] : nullptr;
    bool boost = mode == 0x04;
    if (o == nullptr || ((o->caps & (CAP_WINDOW | CAP_POWER)) == 0 && !boost))
        return build_report(this->remote_id(), rx, c_to_f10(room_c), c_to_f10(set_c), mode, ask);
    int left = -1;
    return build_report_opts(this->remote_id(), rx, c_to_f10(room_c), c_to_f10(set_c), mode, ask,
                             (o->caps & CAP_POWER) ? power_step(o->power) : -1,
                             (o->caps & CAP_WINDOW) ? (o->window ? 1 : 0) : -1, left);
}

std::string Radiateurs::set_room_opts(size_t room, float max_c, int power, bool window) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    if (room >= this->rooms_.n || room >= 12) return "pièce inconnue";
    if (!(max_c >= 5.5f && max_c <= 30.0f)) return "température max entre 5,5 et 30 °C";
    RoomOpts& o = this->opts_.r[room];
    int16_t conf = this->temps_.t[room][SLOT_CONFORT];
    set_max_temp(this->temps_, o, room, (int16_t)lroundf(max_c * 10.0f));
    bool radio = o.power != power_step(power) || (o.window != 0) != window;
    o.power = power_step(power);
    o.window = window ? 1 : 0;
    this->opts_pref_.save(&this->opts_);
    bool capped = conf != this->temps_.t[room][SLOT_CONFORT];
    if (capped) this->temps_pref_.save(&this->temps_);
    // Tell the radiator now: its last order again (capped if needed), else its own
    // state through the keep-alive.
    if (radio || (capped && this->last_order_[room] == 0x00)) {
        if (this->last_order_[room] == 0x04) {
            this->queue_order_(room, 0x04, this->max_of_(room) / 10.0f);
            return "";
        }
        if (this->last_order_[room] != 0xff) return this->room_command(room, this->last_order_[room]);
        this->last_tx_ms_[room] = 0;
    }
    return "";
}

void Radiateurs::set_room_caps(size_t room, bool window, bool power, float offset_c, bool energy_limit) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    if (room >= 12) return;
    RoomOpts& o = this->opts_.r[room];
    uint8_t caps =
        (uint8_t)((window ? CAP_WINDOW : 0) | (power ? CAP_POWER : 0) | (energy_limit ? CAP_ENERGY_LIMIT : 0));
    int off = (int)lroundf(offset_c * 10.0f);
    off = off < -30 ? -30 : off > 30 ? 30 : off;
    if (caps == o.caps && off == o.offset_c10) return;
    bool radio = (caps & (CAP_WINDOW | CAP_POWER)) != (o.caps & (CAP_WINDOW | CAP_POWER));
    o.caps = caps;
    o.offset_c10 = (int8_t)off;
    this->opts_pref_.save(&this->opts_);
    // The reports change form: tell the radiator now.
    if (radio && room < this->rooms_.n) {
        if (this->last_order_[room] == 0x04)
            this->queue_order_(room, 0x04, this->max_of_(room) / 10.0f);
        else if (this->last_order_[room] != 0xff)
            this->room_command(room, this->last_order_[room]);
    }
}

float Radiateurs::shown_c_(size_t i, float raw_c) const {
    return i < 12 ? raw_c + this->opts_.r[i].offset_c10 / 10.0f : raw_c;
}

void Radiateurs::set_layout(const std::string& order, uint16_t hidden, uint8_t elems) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    HomeLayout l;
    l.n = 0;
    size_t k = 0;
    while (k < order.size() && l.n < 12) {
        int v = atoi(order.c_str() + k);
        bool dup = false;
        for (size_t m = 0; m < l.n; m++) dup |= l.order[m] == v;
        if (v >= 0 && v < 12 && !dup) l.order[l.n++] = (uint8_t)v;
        size_t c = order.find(',', k);
        if (c == std::string::npos) break;
        k = c + 1;
    }
    l.hidden = hidden & 0x0fff;
    l.elems = elems & 0x07;
    this->layout_ = l;
    this->layout_pref_.save(&this->layout_);
}

void Radiateurs::set_keepalive_min(uint8_t m) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    this->keepalive_min_ = m > 60 ? 60 : m;
    this->keepalive_pref_.save(&this->keepalive_min_);
}

void Radiateurs::keepalive_tick_() {
    const uint32_t PERIOD_MS = (uint32_t)this->keepalive_min_ * 60000UL;
    uint32_t now = millis();
    if (this->keepalive_min_ == 0 || now < 60000 || now - this->keepalive_ms_ < 10000) return;
    this->keepalive_ms_ = now;
    if (!this->tx_ || !this->cmd_q_.empty()) return;
    const auto& devs = this->registry_.devices();
    for (size_t i = 0; i < this->rooms_.n && i < 12; i++) {
        const RoomCfg& r = this->rooms_.rooms[i];
        if (r.rx_id == 0 || (this->last_tx_ms_[i] != 0 && now - this->last_tx_ms_[i] < PERIOD_MS)) continue;
        auto rx = devs.find(r.rx_id);
        bool known = rx != devs.end();
        // The state the module wants (its last order), else the one the radiator
        // reports; nothing to say before either is known.
        uint8_t mode;
        float set_c;
        if (this->last_order_[i] != 0xff) {
            mode = this->last_order_[i];
            set_c = mode == 0x04 ? this->max_of_(i) / 10.0f : mode_temp(this->temps_, i, mode) / 10.0f;
        } else if (known && rx->second.has_setpoint && mode_slot(rx->second.mode) >= 0) {
            mode = rx->second.mode;
            set_c = rx->second.setpoint_c;
        } else {
            continue;
        }
        float room_c = known && rx->second.has_room ? rx->second.room_c : 20.0f;
        QueuedCmd q;
        q.frame = this->report_(i, r.rx_id, room_c, set_c, mode, false);
        q.times = 2;  // twice, 0.5 s apart, like the remote
        this->cmd_q_.push_back(q);
        this->last_tx_ms_[i] = now;
        ESP_LOGD(TAG, "nouvelles à %s", std::string(r.name, strnlen(r.name, NAME_LEN)).c_str());
        return;  // one room per pass: the others follow 10 s apart
    }
}

void Radiateurs::queue_poll_(uint32_t rx, uint32_t delay_ms) {
    QueuedCmd q;
    q.frame = build_poll(this->remote_id(), rx);
    q.times = 1;
    q.not_before = millis() + delay_ms;
    this->cmd_q_.push_back(q);
}

void Radiateurs::cmd_tick_() {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    uint32_t now = millis();
    // After a restart, the state of every radiator is unknown: ask each one
    // (20 s after boot, then one every 1.5 s through the queue).
    if (!this->boot_polled_ && now > 20000) {
        this->boot_polled_ = true;
        if (this->tx_) {
            for (size_t i = 0; i < this->rooms_.n; i++)
                if (this->rooms_.rooms[i].rx_id != 0) this->queue_poll_(this->rooms_.rooms[i].rx_id, 0);
        }
    }
    if (this->cmd_q_.empty() || this->test_ != TEST_NONE || this->pair_ != PAIR_NONE) return;
    QueuedCmd& q = this->cmd_q_.front();
    uint32_t gap = q.sent == 0 ? 1500 : 500;
    if ((this->cmd_last_ms_ != 0 && now - this->cmd_last_ms_ < gap) || (int32_t)(now - q.not_before) < 0) return;
    this->send_(q.frame);
    this->cmd_last_ms_ = now;
    if (++q.sent >= q.times) this->cmd_q_.erase(this->cmd_q_.begin());
}

void Radiateurs::test_tick_() {
    if (this->test_ == TEST_NONE) return;
    uint32_t now = millis();
    uint8_t max_sends = this->test_ == TEST_POLL ? POLL_SENDS : this->test_ == TEST_COMMAND ? 2 : 1;
    uint32_t gap = this->test_ == TEST_COMMAND ? 500 : 1000;
    if (this->test_sends_ < max_sends && (this->test_sends_ == 0 || now - this->test_last_send_ms_ >= gap)) {
        this->send_(this->test_frame_);
        this->test_sends_++;
        this->test_last_send_ms_ = now;
        return;
    }
    if (now - this->test_start_ms_ >= TEST_MS) {
        if (this->test_ == TEST_POLL) {
            this->finish_test_("Interrogation : aucune réponse de " + id_text(this->test_to_) +
                                   " : radiateur hors de portée, débranché ou pas appairé à ce module.",
                               false);
        } else if (this->test_ == TEST_COMMAND) {
            this->finish_test_("Consigne envoyée à " + id_text(this->test_to_) +
                                   " (2 fois). Le récepteur ne répond pas par radio : regardez son voyant "
                                   "(couleur du mode) ou la chauffe du radiateur.",
                               true);
        } else {
            this->finish_test_("Rejeu envoyé, aucune réponse radio de " + id_text(this->test_to_) +
                                   ". Normal si la liaison est à sens unique : regardez si le radiateur a réagi "
                                   "(voyant, consigne).",
                               false);
        }
    }
}

void Radiateurs::send_(const std::vector<uint8_t>& frame) {
    if (!this->tx_) return;
    if (!radio().emettre(frame)) {
        JOURNAL_R(TAG, "%s", radio().erreur());
    } else {
        ESP_LOGI(TAG, "émis %s", hex_bytes(frame).c_str());
        // In the listening window too (signal 0 dBm = sent by the module), so the
        // export shows what the module sent.
        std::vector<uint8_t> with_len = frame;
        with_len.insert(with_len.begin(), (uint8_t)frame.size());
        this->ring_.push(with_len, millis(), 0.0f, 0.0f);
        if (frame.size() >= 9) {
            uint32_t to = get_u32(with_len, 6);
            for (size_t i = 0; i < this->rooms_.n && i < 12; i++)
                if (this->rooms_.rooms[i].rx_id == to) this->asked_ms_[i] = millis();
        }
    }
}

void Radiateurs::finish_test_(const std::string& msg, bool ok) {
    this->test_ = TEST_NONE;
    if (ok)
        ESP_LOGI(TAG, "%s", msg.c_str());
    else
        JOURNAL_R(TAG, "%s", msg.c_str());
    this->set_result_(msg);
}

void Radiateurs::set_result_(const std::string& msg) {
    {
        std::lock_guard<std::recursive_mutex> lock(this->mu_);
        this->result_ = msg;
    }
}

void Radiateurs::log_summary() {
    uint32_t now = millis();
    auto lines = this->registry_.details(now);
    ESP_LOGI(TAG, "=== récapitulatif : %u trames valides, %u d'un autre format ===",
             (unsigned)this->registry_.valid_frames(), (unsigned)this->registry_.other_frames());
    if (lines.empty()) ESP_LOGI(TAG, "rien entendu pour l'instant (réglage : %s)", presets()[this->preset_].name);
    for (auto& l : lines) ESP_LOGI(TAG, "%s", l.c_str());
}

// ---------------------------------------------------------------------------
// Web app: settings saved on the module

void Radiateurs::set_ids(const std::string& emitter, const std::string& target) {
    std::string e = clean_id(emitter), r = clean_id(target);
    {
        std::lock_guard<std::recursive_mutex> lock(this->mu_);
        this->emitter_ = e;
        this->target_ = r;
    }
}

void Radiateurs::select_preset(size_t index) {
    if (index >= presets().size()) return;
    this->apply_preset(index);
}

void Radiateurs::set_crc(bool on) { this->set_crc_filter(on); }

void Radiateurs::set_tx(bool on) {
    this->tx_ = on;
    uint8_t v = on ? 1 : 0;
    this->tx_pref_.save(&v);
    this->on_tx_switch(on);
}

std::string Radiateurs::device_name_(uint32_t id) const {
    std::string n = get_name(this->names_, id);
    if (!n.empty()) return n;
    for (size_t i = 0; i < this->rooms_.n; i++) {
        const RoomCfg& r = this->rooms_.rooms[i];
        std::string rn(r.name, strnlen(r.name, NAME_LEN));
        if (r.rx_id == id) return "Radiateur " + rn;
    }
    return "";
}

bool Radiateurs::set_device_name(uint32_t id, const std::string& name) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    if (!set_name(this->names_, id, name)) return false;
    this->save_names_();
    return true;
}

bool Radiateurs::save_room(int index, const std::string& name, uint16_t watts, uint32_t rx, uint32_t tx) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    bool nouveau = index < 0;
    if (!set_room(this->rooms_, index, name, watts, rx, tx)) return false;
    // Un nouveau radiateur reçoit les températures par défaut (Plus › Application).
    size_t k = this->rooms_.n - 1;
    if (nouveau && k < 12) {
        for (int s = 0; s < 3; s++) this->temps_.t[k][s] = this->maison_.def_c10[s];
        this->temps_pref_.save(&this->temps_);
        this->prog_a_renvoyer_();  // le programme de la maison s'applique aussi à lui
    }
    this->save_rooms_();
    this->ha_relire_ = true;
    return true;
}

bool Radiateurs::delete_room(size_t index) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    if (!remove_room(this->rooms_, index)) return false;
    this->history_.drop_room((uint8_t)index);
    this->energie_log_.drop_room(index);
    this->energie_log_sale_ = true;
    this->hist_dirty_ = true;
    // The per-room settings follow their room.
    for (size_t i = index; i + 1 < 12; i++) {
        memcpy(this->temps_.t[i], this->temps_.t[i + 1], sizeof(this->temps_.t[i]));
        this->opts_.r[i] = this->opts_.r[i + 1];
        this->last_order_[i] = this->last_order_[i + 1];
        this->last_tx_ms_[i] = this->last_tx_ms_[i + 1];
        this->asked_ms_[i] = this->asked_ms_[i + 1];
        this->link_[i] = this->link_[i + 1];
        this->energy_.wh[i] = this->energy_.wh[i + 1];
        this->energy_seen_s_[i] = this->energy_seen_s_[i + 1];
        this->pieces2_.regle[i] = this->pieces2_.regle[i + 1];
        this->pieces2_.fen_module[i] = this->pieces2_.fen_module[i + 1];
        this->pieces2_.vitesse[i] = this->pieces2_.vitesse[i + 1];
    }
    if (index < 12) {
        RoomTemps def;
        temps_default(def);
        memcpy(this->temps_.t[11], def.t[11], sizeof(def.t[11]));
        this->opts_.r[11] = RoomOpts{};
        this->last_order_[11] = 0xff;
        this->last_tx_ms_[11] = 0;
        this->asked_ms_[11] = 0;
        this->link_[11] = LinkWatch{};
        this->energy_.wh[11] = 0;
        this->energy_seen_s_[11] = 0;
    }
    this->temps_pref_.save(&this->temps_);
    this->opts_pref_.save(&this->opts_);
    this->energy_pref_.save(&this->energy_);
    // The home layout follows too.
    HomeLayout l = this->layout_;
    this->layout_.n = 0;
    for (size_t k = 0; k < l.n; k++) {
        if (l.order[k] == index) continue;
        this->layout_.order[this->layout_.n++] = l.order[k] > index ? l.order[k] - 1 : l.order[k];
    }
    uint16_t low = l.hidden & ((1u << index) - 1), high = (l.hidden >> (index + 1)) << index;
    this->layout_.hidden = (low | high) & 0x0fff;
    this->layout_pref_.save(&this->layout_);
    this->save_rooms_();
    this->ha_relire_ = true;  // publish the discovery again
    return true;
}

// ---------------------------------------------------------------------------
// Toute la maison : « Je suis là » suit l'horaire du jour (confort de debut à fin, éco sinon), « Je suis
// absent » met tout en hors gel. Le programme n'envoie un ordre qu'au changement (activation, 8 h, 22 h) :
// une pièce réglée à la main garde son réglage jusqu'au changement suivant.

uint8_t Radiateurs::programme_voulu_() {
    struct tm t;
    bool connue = socle::noyau().heureLocale(socle::noyau().epoch(), t);
    int m = connue ? t.tm_hour * 60 + t.tm_min : -1;
    bool weekend = connue && (t.tm_wday == 0 || t.tm_wday == 6);
    return house_mode_at(this->maison_.prog, this->maison_.debut, this->maison_.fin, this->maison2_.wdebut,
                         this->maison2_.wfin, m, weekend);
}

// « J'arrive le… » : heure de départ de la relance de la pièce (epoch), 0 sans arrivée prévue.
uint32_t Radiateurs::depart_relance_(size_t i) const {
    if (!this->maison2_.arrivee || i >= 12 || this->pieces2_.regle[i] == 3) return 0;
    float cible = mode_temp(this->temps_, i, 0x00) / 10.0f;
    return preheat_start(this->maison2_.arrivee, this->temp_piece_(i), cible, this->pieces2_.vitesse[i],
                         this->maison2_.avance_h);
}

void Radiateurs::programme_tick_() {
    static uint32_t dernier = 0;
    if (millis() - dernier < 5000) return;
    dernier = millis();
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    if (!this->tx_) return;
    uint32_t maintenant = socle::noyau().epoch();
    // Arrivée : la maison passe en « Je suis là ».
    if (this->maison2_.arrivee && maintenant && maintenant >= this->maison2_.arrivee) {
        this->maison2_.arrivee = 0;
        this->maison2_pref_.save(&this->maison2_);
        this->maison_.prog = PROG_PRESENT;
        this->maison_pref_.save(&this->maison_);
        memset(this->rel_, 0, sizeof(this->rel_));
        this->prog_a_renvoyer_();
        JOURNAL_R(TAG, "Arrivée : la maison passe en « Je suis là »");
        this->ha_relire_ = true;
    }
    uint8_t maison = this->programme_voulu_();
    for (size_t i = 0; i < this->rooms_.n && i < 12; i++) {
        if (this->rooms_.rooms[i].rx_id == 0 || this->fw_jusqua_[i]) continue;  // fenêtre ouverte : on attend
        uint8_t voulu = room_rule_mode(maison, this->pieces2_.regle[i]);
        uint32_t depart = maintenant ? this->depart_relance_(i) : 0;
        if (depart && maintenant >= depart) {
            if (!this->rel_[i]) {
                this->rel_[i] = true;
                this->rel_t0_[i] = maintenant;
                this->rel_c0_[i] = this->temp_piece_(i);
                JOURNAL_R(TAG, "J'arrive : relance de %s (%.1f °C/h)", this->rooms_.rooms[i].name,
                          this->pieces2_.vitesse[i]);
            }
            voulu = 0x00;
        }
        // Vitesse de chauffe : mesurée sur la relance, une fois la pièce presque à sa consigne.
        float t = this->temp_piece_(i), cible = mode_temp(this->temps_, i, 0x00) / 10.0f;
        if (this->rel_[i] && this->rel_c0_[i] == this->rel_c0_[i] && t == t && t >= cible - 0.3f) {
            float h = (maintenant - this->rel_t0_[i]) / 3600.0f;
            if (h > 0.5f && t - this->rel_c0_[i] >= 1.0f) {
                this->pieces2_.vitesse[i] = learn_rate(this->pieces2_.vitesse[i], (t - this->rel_c0_[i]) / h);
                this->pieces2_pref_.save(&this->pieces2_);
                JOURNAL_R(TAG, "%s : chauffe mesurée, %.1f °C/h retenus", this->rooms_.rooms[i].name,
                          this->pieces2_.vitesse[i]);
            }
            this->rel_c0_[i] = NAN;  // une mesure par relance
        }
        if (voulu == 0xff || voulu == this->prog_applique_[i]) continue;
        std::string err = this->room_command(i, voulu);
        this->prog_applique_[i] = voulu;
        if (!err.empty()) JOURNAL_R(TAG, "Maison, %s : %s", this->rooms_.rooms[i].name, err.c_str());
        this->counts_dirty_ = true;
    }
}

// Fenêtre ouverte vue par le module : chute d'1 °C en 10 min pendant que la pièce est en confort ou en éco.
// Hors gel 30 min, puis retour au mode d'avant (si personne n'a changé le mode entre-temps).
void Radiateurs::fenetres_tick_() {
    static uint32_t dernier = 0;
    if (millis() - dernier < 5000) return;
    dernier = millis();
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    uint32_t now = millis();
    const auto& devs = this->registry_.devices();
    for (size_t i = 0; i < this->rooms_.n && i < 12; i++) {
        if (this->fw_jusqua_[i] && (int32_t)(now - this->fw_jusqua_[i]) >= 0) {
            this->fw_jusqua_[i] = 0;
            if (this->last_order_[i] == 0x02) {
                this->room_command(i, this->fw_avant_[i]);
                JOURNAL_R(TAG, "%s : fin de l'aération, retour au mode d'avant", this->rooms_.rooms[i].name);
            }
            this->fw_[i].clear();
            this->counts_dirty_ = true;
        }
        if (!this->pieces2_.fen_module[i] || !this->tx_) continue;
        auto d = devs.find(this->rooms_.rooms[i].rx_id);
        if (d == devs.end() || !d->second.has_room || d->second.last_ms == this->fw_vu_ms_[i]) continue;
        this->fw_vu_ms_[i] = d->second.last_ms;
        bool chute = this->fw_[i].feed(d->second.last_ms, (int16_t)lroundf(d->second.room_c * 10));
        uint8_t o = this->last_order_[i];
        if (chute && !this->fw_jusqua_[i] && (o == 0x00 || o == 0x03)) {
            this->fw_avant_[i] = o;
            this->room_command(i, 0x02);
            this->fw_jusqua_[i] = now + 30UL * 60 * 1000;
            this->fw_[i].clear();
            JOURNAL_R(TAG, "%s : fenêtre ouverte (chute de température), hors gel 30 min", this->rooms_.rooms[i].name);
            this->counts_dirty_ = true;
        }
    }
}

std::string Radiateurs::set_programme(uint8_t prog) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    if (prog > PROG_ABSENT) return "programme inconnu";
    if (!this->tx_) return "émission désactivée";
    this->maison_.prog = prog;
    this->maison_pref_.save(&this->maison_);
    this->prog_a_renvoyer_();  // appliqué tout de suite
    this->ha_relire_ = true;
    return "";
}

std::string Radiateurs::set_horaires(uint16_t debut, uint16_t fin, int wdebut, int wfin) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    if (debut >= 24 * 60 || fin >= 24 * 60 || debut == fin) return "horaires de la semaine invalides";
    if (wdebut >= 0 && (wdebut >= 24 * 60 || wfin < 0 || wfin >= 24 * 60 || wdebut == wfin))
        return "horaires du week-end invalides";
    this->maison_.debut = debut;
    this->maison_.fin = fin;
    this->maison_pref_.save(&this->maison_);
    if (wdebut >= 0) {
        this->maison2_.wdebut = (uint16_t)wdebut;
        this->maison2_.wfin = (uint16_t)wfin;
        this->maison2_pref_.save(&this->maison2_);
    }
    this->prog_a_renvoyer_();
    return "";
}

std::string Radiateurs::set_arrivee(uint32_t epoch) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    uint32_t now = socle::noyau().epoch();
    if (epoch && !now) return "heure du module pas encore connue";
    if (epoch && (epoch <= now || epoch > now + 60UL * 86400)) return "arrivée à choisir dans les 60 jours";
    this->maison2_.arrivee = epoch;
    this->maison2_pref_.save(&this->maison2_);
    memset(this->rel_, 0, sizeof(this->rel_));
    this->prog_a_renvoyer_();
    if (epoch)
        JOURNAL_R(TAG, "J'arrive : arrivée prévue dans %u h", (unsigned)((epoch - now) / 3600));
    else
        JOURNAL_R(TAG, "J'arrive : arrivée annulée");
    return "";
}

std::string Radiateurs::set_avance_prix(int avance_h, float prix) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    if (avance_h >= 0) {
        if (avance_h < 1 || avance_h > 96) return "avance entre 1 et 96 h";
        this->maison2_.avance_h = (uint8_t)avance_h;
    }
    if (prix >= 0) {
        if (prix > 2) return "prix du kWh entre 0 et 2 €";
        this->maison2_.prix_mill = (uint16_t)lroundf(prix * 1000);
    }
    this->maison2_pref_.save(&this->maison2_);
    return "";
}

void Radiateurs::set_room_regle(size_t room, uint8_t regle, bool fenetre_module) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    if (room >= 12 || regle > 3) return;
    this->pieces2_.regle[room] = regle;
    this->pieces2_.fen_module[room] = fenetre_module ? 1 : 0;
    this->pieces2_pref_.save(&this->pieces2_);
    this->prog_applique_[room] = 0xff;
}

std::string Radiateurs::set_temps_defaut(float c, float e, float h, bool tous) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    int16_t c10 = (int16_t)lroundf(c * 10), e10 = (int16_t)lroundf(e * 10), h10 = (int16_t)lroundf(h * 10);
    if (c10 < 55 || c10 > 300) return "confort entre 5,5 et 30 °C";
    if (e10 < 55 || e10 > 190 || e10 > c10 - 5) return "éco entre 5,5 et 19 °C, au plus confort − 0,5 °C";
    if (h10 < 50 || h10 > 100) return "hors gel entre 5 et 10 °C";
    this->maison_.def_c10[0] = c10;
    this->maison_.def_c10[1] = e10;
    this->maison_.def_c10[2] = h10;
    this->maison_pref_.save(&this->maison_);
    if (!tous) return "";
    for (size_t i = 0; i < this->rooms_.n && i < 12; i++) {
        set_mode_temp(this->temps_, i, 0x00, c10, this->max_of_(i));
        set_mode_temp(this->temps_, i, 0x03, e10, this->max_of_(i));
        set_mode_temp(this->temps_, i, 0x02, h10, this->max_of_(i));
    }
    this->temps_pref_.save(&this->temps_);
    // Les radiateurs reçoivent la température de leur mode actuel.
    for (size_t i = 0; i < this->rooms_.n && i < 12; i++) {
        uint8_t o = this->last_order_[i];
        if (this->rooms_.rooms[i].rx_id && (o == 0x00 || o == 0x03 || o == 0x02)) this->room_command(i, o);
    }
    return "";
}

void Radiateurs::set_listening(bool on) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    if (socle::noyau().econome()) on = false;
    if (on == this->ecoute_) return;
    this->ecoute_ = on;
    uint8_t v = on ? 1 : 0;
    this->ecoute_pref_.save(&v);
    this->ring_.set_capacity(on ? 150 : 0);
}

void Radiateurs::set_sample_interval(uint16_t minutes) {
    if (minutes < 1 || minutes > 30) return;
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    this->settings_.interval_min = minutes;
    this->save_settings_();
}

void Radiateurs::save_rooms_() { this->rooms_pref_.save(&this->rooms_); }
void Radiateurs::save_names_() { this->names_pref_.save(&this->names_); }
void Radiateurs::save_settings_() { this->settings_pref_.save(&this->settings_); }

// One sample per room every interval: what its radiator (or its remote) said last.
void Radiateurs::sample_tick_() {
    if (socle::noyau().econome()) return;
    uint32_t now = millis();
    uint32_t every = (uint32_t)this->settings_.interval_min * 60000;
    if (this->last_sample_ms_ != 0 && now - this->last_sample_ms_ < every) return;
    if (this->last_sample_ms_ == 0 && now < 60000) return;  // the first one a minute after boot
    uint32_t emin = this->epoch_min_();
    if (emin == 0) return;  // no clock yet (NTP): the samples are dated
    this->last_sample_ms_ = now;
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    const auto& devs = this->registry_.devices();
    // Older than this, a value is not "now" any more.
    uint32_t fresh = every * 2 + 300000;
    for (size_t i = 0; i < this->rooms_.n; i++) {
        const RoomCfg& r = this->rooms_.rooms[i];
        Sample s;
        s.minute = emin;
        s.room = (uint8_t)i;
        auto rx = devs.find(r.rx_id);
        if (rx != devs.end() && now - rx->second.last_ms < fresh) {
            const Registry::Dev& d = rx->second;
            if (d.has_room) s.temp = (int16_t)lroundf(this->shown_c_(i, d.room_c) * 10);
            if (d.has_setpoint) {
                s.set = (int16_t)lroundf(d.setpoint_c * 10);
                s.mode = d.mode;
            }
            if (d.has_power) s.power = d.power;
        }
        auto tx = devs.find(r.tx_id);
        if (s.set == NO_TEMP && tx != devs.end() && tx->second.has_setpoint && now - tx->second.state_ms < fresh * 6) {
            s.set = (int16_t)lroundf(tx->second.setpoint_c * 10);
            s.mode = tx->second.mode;
        }
        if (s.temp != NO_TEMP || s.set != NO_TEMP || s.power != 0xff) {
            this->history_.add(s);
            this->hist_dirty_ = true;
        }
    }
    // Température extérieure (météo du socle), au même rythme que les pièces.
    if (this->rooms_.n && socle::meteo().disponible()) {
        Sample s;
        s.minute = emin;
        s.room = ROOM_OUTDOOR;
        s.temp = (int16_t)lroundf(socle::meteo().temperature() * 10);
        this->history_.add(s);
        this->hist_dirty_ = true;
    }
}

// ---------------------------------------------------------------------------
// Web app: JSON (called from the web server's task, under the mutex)

static std::string num_or_null(bool has, float v) { return has ? json_num1(v) : std::string("null"); }

void Radiateurs::json_state(socle::Web::Flux& j) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    uint32_t now = millis();
    j += "{\"now\":" + std::to_string(now);
    j += ",\"version\":" + json_str(socle::noyau().identite().version);
    j += ",\"title\":" + json_str(socle::titre());
    j += ",\"interval\":" + std::to_string(this->settings_.interval_min);
    j += ",\"preset\":" + std::to_string(this->preset_) + ",\"presets\":[";
    for (size_t i = 0; i < presets().size(); i++) j += (i ? "," : "") + json_str(presets()[i].name);
    j += "],\"crc\":" + std::string(this->crc_ ? "true" : "false");
    j += ",\"tx\":" + std::string(this->tx_ ? "true" : "false");
    j += ",\"emitter\":" + json_str(this->emitter_) + ",\"target\":" + json_str(this->target_);
    j += ",\"result\":" + json_str(this->result_);
    j += ",\"testing\":" + std::string(this->test_ != TEST_NONE ? "true" : "false");
    j += ",\"ctrl\":" + json_str(id_text(this->ctrl_id_));
    j += ",\"module_id\":" + json_str(id_text(this->remote_id()));
    j += ",\"pending\":" + std::to_string(this->cmd_q_.size());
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
    j += ",\"devices\":[";
    bool first = true;
    for (const auto& kv : devs) {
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
        const RoomCfg& r = this->rooms_.rooms[i];
        j += i ? ",{" : "{";
        j += "\"name\":" + json_str(std::string(r.name, strnlen(r.name, NAME_LEN)));
        j += ",\"watts\":" + std::to_string(r.watts);
        j += ",\"rx\":" + json_str(r.rx_id ? id_text(r.rx_id) : std::string(""));
        j += ",\"tx\":" + json_str(r.tx_id ? id_text(r.tx_id) : std::string(""));
        auto rx = devs.find(r.rx_id);
        auto tx = devs.find(r.tx_id);
        bool has_rx = rx != devs.end();
        const Registry::Dev* set_src = nullptr;
        if (has_rx && rx->second.has_setpoint)
            set_src = &rx->second;
        else if (tx != devs.end() && tx->second.has_setpoint)
            set_src = &tx->second;
        j += ",\"temp\":" +
             num_or_null(has_rx && rx->second.has_room, has_rx ? this->shown_c_(i, rx->second.room_c) : 0);
        j += ",\"set\":" + num_or_null(set_src != nullptr, set_src ? set_src->setpoint_c : 0);
        j += ",\"mode\":" + (set_src ? std::to_string(set_src->mode) : std::string("null"));
        j += ",\"power\":" + (has_rx && rx->second.has_power ? std::to_string(rx->second.power) : std::string("null"));
        j += ",\"on\":" + (has_rx && rx->second.has_heating ? std::string(rx->second.heating ? "true" : "false")
                                                            : std::string("null"));
        if (i < 12) {
            j += ",\"tc\":" + json_num1(this->temps_.t[i][SLOT_CONFORT] / 10.0f) +
                 ",\"te\":" + json_num1(this->temps_.t[i][SLOT_ECO] / 10.0f) +
                 ",\"th\":" + json_num1(this->temps_.t[i][SLOT_HORS_GEL] / 10.0f) + ",\"ordre\":" +
                 (this->last_order_[i] == 0xff ? std::string("null") : std::to_string(this->last_order_[i])) +
                 ",\"cw\":" + ((this->opts_.r[i].caps & CAP_WINDOW) ? "true" : "false") +
                 ",\"cp\":" + ((this->opts_.r[i].caps & CAP_POWER) ? "true" : "false") +
                 ",\"ce\":" + ((this->opts_.r[i].caps & CAP_ENERGY_LIMIT) ? "true" : "false") +
                 ",\"kwh\":" + json_num1((float)this->energie_kwh(i)) +
                 ",\"regle\":" + std::to_string(i < 12 ? this->pieces2_.regle[i] : 0) +
                 ",\"fm\":" + ((i < 12 && this->pieces2_.fen_module[i]) ? "true" : "false") + ",\"fma\":" +
                 ((i < 12 && this->fw_jusqua_[i]) ? std::to_string((int32_t)(this->fw_jusqua_[i] - millis()) / 1000)
                                                  : std::string("null")) +
                 ",\"vit\":" + json_num1(i < 12 ? this->pieces2_.vitesse[i] : 0.5f) + ",\"ej\":" + energie_jours_(i) +
                 ",\"off\":" + json_num1(this->opts_.r[i].offset_c10 / 10.0f) +
                 ",\"max\":" + json_num1(this->opts_.r[i].max_c10 / 10.0f) +
                 ",\"pw\":" + std::to_string(power_step(this->opts_.r[i].power)) +
                 ",\"win\":" + (this->opts_.r[i].window ? "true" : "false");
        }
        j += ",\"ms\":" + (has_rx ? std::to_string(rx->second.last_ms) : std::string("null"));
        j += ",\"rssi\":" + (has_rx ? json_num1(rx->second.rssi) : std::string("null"));
        RoomAlert al = this->alert_of_(i, now);
        j += std::string(",\"silent\":") + (al.silent ? "true" : "false") +
             ",\"cold\":" + (al.cold ? "true" : "false") + ",\"lost\":" + (al.lost ? "true" : "false") + "}";
    }
    j += "],\"names\":{";
    for (size_t i = 0; i < this->names_.n; i++)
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

// ---------------------------------------------------------------------------
// Pairing, like the remotes

void Radiateurs::start_pairing() {
    if (!this->tx_) {
        this->set_result_("Appairage non lancé : activez d'abord « Autoriser l'émission »");
        return;
    }
    if (this->test_ != TEST_NONE || this->pair_ != PAIR_NONE) {
        this->set_result_("Appairage non lancé : un test ou un appairage est déjà en cours");
        return;
    }
    this->pair_ = PAIR_BEACON;
    this->pair_until_ms_ = millis() + PAIRING_MS;
    this->pair_last_beacon_ms_ = 0;
    this->pair_rx_ = 0;
    this->set_result_("Appairage en cours (2 min) en tant que " + id_text(this->ctrl_id_) +
                      " : mettez le radiateur en mode appairage (bouton du récepteur 5 s, voyant orange "
                      "clignotant).");
    JOURNAL_R(TAG, "appairage : balises en tant que %s pendant 2 min", id_text(this->ctrl_id_).c_str());
}

void Radiateurs::cancel_pairing(const char* why) {
    if (this->pair_ == PAIR_NONE) return;
    this->pair_ = PAIR_NONE;
    this->annuler_("accept");
    this->set_result_(std::string("Appairage arrêté : ") + why);
    JOURNAL_R(TAG, "appairage arrêté : %s", why);
}

void Radiateurs::finish_pairing_(bool confirmed) {
    this->pair_ = PAIR_NONE;
    this->paired_rx_ = this->pair_rx_;
    this->set_ids(id_text(this->pair_as_), id_text(this->pair_rx_));
    std::string who = id_text(this->pair_rx_);
    std::string name = get_name(this->names_, this->pair_rx_);
    if (!name.empty()) who = name + " (" + who + ")";
    if (confirmed)
        this->set_result_("Appairage réussi : " + who + " a confirmé. Le module est maintenant sa télécommande (" +
                          id_text(this->pair_as_) +
                          ") : « Envoyer la consigne » le pilote, et il répond par son état.");
    else
        this->set_result_("Appairage probable de " + who + " : acceptation envoyée, pas de confirmation entendue. " +
                          "Essayez « Envoyer la consigne » et regardez le voyant du récepteur.");
    JOURNAL_R(TAG, "appairage %s de %s en tant que %s", confirmed ? "confirmé" : "probable", who.c_str(),
              id_text(this->pair_as_).c_str());
}

void Radiateurs::after_pairing_(uint32_t rx) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    for (size_t i = 0; i < this->rooms_.n && i < 12; i++) {
        if (this->rooms_.rooms[i].rx_id != rx) continue;
        // The room's last order, else confort: the receiver has no mode yet (08).
        uint8_t m = this->last_order_[i];
        this->room_command(i, m != 0xff && m != 0x04 ? m : 0x00);
        return;
    }
    this->queue_poll_(rx, 0);  // not in a room yet: just its state
}

void Radiateurs::pairing_tick_() {
    if (this->pair_ == PAIR_NONE) return;
    uint32_t now = millis();
    if (this->pair_ == PAIR_BEACON) {
        if ((int32_t)(now - this->pair_until_ms_) > 0) {
            this->cancel_pairing(
                "aucun radiateur n'a demandé à rejoindre en 2 min. Vérifiez qu'il clignote orange, "
                "rapprochez le module, ou essayez un autre réglage radio.");
            return;
        }
        if (this->pair_last_beacon_ms_ == 0 || now - this->pair_last_beacon_ms_ >= 1000) {
            this->pair_last_beacon_ms_ = now;
            // The call of the Deco/Delta remotes.
            this->send_(build_call(0xd0000000 | (this->ctrl_id_ & 0x00ffffff)));
        }
        return;
    }
    // Joined: the receiver's 01 ends the pairing; if it stays silent, the accept
    // was probably heard.
    if (now - this->pair_join_ms_ > 15000) this->finish_pairing_(false);
}

// Average offset of the frames heard (signal - tuned): after 8 frames the first
// time (1 while pairing), then every 32 if more than 3 kHz off.
void Radiateurs::calibrate_(float foff_hz, bool quick) {
    this->cal_sum_ += foff_hz;
    this->cal_n_++;
    if (this->cal_n_ < (this->settings_.corr_ready ? 32 : quick ? 1 : 8)) return;
    float avg = this->cal_sum_ / this->cal_n_;
    int n = this->cal_n_;
    this->cal_sum_ = 0;
    this->cal_n_ = 0;
    if (this->settings_.corr_ready && fabsf(avg) <= 3000) return;
    float c = this->settings_.corr_hz + avg;
    this->settings_.corr_hz = c < -200e3f ? -200e3f : c > 200e3f ? 200e3f : c;
    this->settings_.corr_ready = true;
    this->save_settings_();
    JOURNAL_R(TAG, "correction de fréquence : %.1f kHz (écart moyen %.1f kHz sur %d trames)",
              this->settings_.corr_hz / 1000, avg / 1000, n);
    this->retune_();
}

void Radiateurs::retune_() {
    const Preset& p = presets()[this->preset_];
    radio().reglerFrequence(p.freq_hz + this->settings_.corr_hz);
}

// ---------------------------------------------------------------------------
// Clock, history in flash, alerts, security, Home Assistant (MQTT)

RoomAlert Radiateurs::alert_of_(size_t i, uint32_t now) {
    const RoomCfg& r = this->rooms_.rooms[i];
    const auto& devs = this->registry_.devices();
    auto rx = devs.find(r.rx_id);
    bool heard = r.rx_id != 0 && rx != devs.end();
    RoomAlert a =
        room_alert(r.rx_id != 0, heard, heard ? now - rx->second.last_ms : 0, heard && rx->second.has_room,
                   heard ? this->shown_c_(i, rx->second.room_c) : 0, this->settings_.cold_c10 / 10.0f, now, SILENT_MS);
    a.lost = i < 12 && heard && !a.silent && this->link_[i].lost();
    return a;
}

void Radiateurs::set_cold_threshold(float c) {
    if (!(c >= 0 && c <= 20)) return;
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    this->settings_.cold_c10 = (int16_t)lroundf(c * 10);
    this->save_settings_();
}

// Home Assistant discovery, one device "the module" with, per room, its
// temperature, setpoint, heating and two alerts. States in <prefix>/piece/<i>.

// ---------------------------------------------------------------------------
// Home Assistant (MQTT du socle) : un appareil « le module » avec, par pièce, un thermostat pilotable et ses
// capteurs. États dans lvi/piece/<i> (mêmes identifiants que la version ESPHome : lvi_p<i>_temp…).

static const char* const PRESETS[] = {"Confort", "Éco", "Hors gel"};
static const uint8_t PRESET_MODES[] = {0x00, 0x03, 0x02};
static const size_t NPRESETS = 3;
static const char* const PROGRAMMES[] = {"Manuel", "Je suis là", "Je suis absent"};

static std::string q(const std::string& s) { return json_str(s); }
static std::string json_num3(double v) {
    char b[24];
    snprintf(b, sizeof(b), "%.3f", v);
    return b;
}

void Radiateurs::ha_decouverte_() {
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
    for (size_t i = 0; i < MAX_ROOMS; i++) {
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
            continue;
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
    }
    // Toute la maison : Je suis là / Je suis absent (Manuel : aucun programme).
    m.decouverte("select", "maison",
                 "{\"name\":\"Maison\",\"uniq_id\":" + q(std::string(nom) + "_maison") +
                     ",\"stat_t\":" + q(m.sujet("maison")) + ",\"cmd_t\":" + q(m.sujet("maison/set")) +
                     ",\"options\":[\"Manuel\",\"Je suis là\",\"Je suis absent\"],\"ic\":\"mdi:home-account\"" + dispo +
                     ",\"dev\":" + dev + "}");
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
            err = this->room_command(i, 0x01);
        else if (v == "heat")
            err = this->room_command(i, ordre == 0x01 || ordre == 0xff || mode_slot(ordre) < 0 ? 0x00 : ordre);
    } else if (quoi == "preset") {
        for (size_t k = 0; k < NPRESETS; k++)
            if (v == PRESETS[k]) err = this->room_command(i, PRESET_MODES[k]);
    } else if (quoi == "consigne") {
        float c = strtof(v.c_str(), nullptr);
        // La consigne de Home Assistant devient celle du mode en cours (confort s'il est à l'arrêt).
        uint8_t mode = ordre == 0x03 || ordre == 0x02 ? ordre : 0x00;
        err = this->room_command(i, mode, c);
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
        std::lock_guard<std::recursive_mutex> lock(this->mu_);
        this->ha_decouverte_();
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
                for (uint8_t k = 0; k < 3; k++)
                    if (msg == PROGRAMMES[k]) {
                        std::string e = this->set_programme(k);
                        if (!e.empty()) JOURNAL_R(TAG, "Home Assistant, maison : %s", e.c_str());
                    }
                this->counts_dirty_ = true;
            });
            m.abonner(m.sujet("maj/installer"), [](const std::string&, const std::string&) {
                std::string d = socle::jsonLireTexte(socle::maj().jsonEtat(), nullptr, "derniere");
                if (!d.empty()) socle::maj().installer("", "", d.c_str(), false, "Home Assistant");
            });
        }
        this->ha_etats_ms_ = 0;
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
    m.publier(m.sujet("maison"), PROGRAMMES[this->maison_.prog <= 2 ? this->maison_.prog : 0], true);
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
