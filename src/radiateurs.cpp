#include "radiateurs.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <Socle.h>
#include <esp_mac.h>

#include <cctype>
#include <cmath>
#include <cstring>

#include "radiateurs_interne.h"
#include "radio.h"

namespace lvi {

// Puissances acceptées par le CC1101 à 868 MHz (table de RadioLib).
static bool puissance_permise(int dbm) {
    static const int ok[] = {-30, -20, -15, -10, -6, 0, 5, 7, 10};
    for (int v : ok)
        if (v == dbm) return true;
    return false;
}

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

void Radiateurs::demarrer() {
    if (!this->temps_pref_.load(&this->temps_)) temps_default(this->temps_);
    memset(this->last_order_, 0xff, sizeof(this->last_order_));
    if (!this->layout_pref_.load(&this->layout_)) this->layout_ = HomeLayout{};
    if (!this->opts_pref_.load(&this->opts_)) this->opts_ = RoomOptsStore{};
    if (!this->keepalive_pref_.load(&this->keepalive_min_) || this->keepalive_min_ > 60) this->keepalive_min_ = 20;
    if (!this->rooms_pref_.load(&this->rooms_) || this->rooms_.n > MAX_ROOMS) this->rooms_ = RoomsStore{};
    if (!this->settings_pref_.load(&this->settings_) || this->settings_.interval_min < 1 ||
        this->settings_.interval_min > 30)
        this->settings_ = Settings{};
    if (!(this->settings_.corr_hz > -200e3f && this->settings_.corr_hz < 200e3f)) {
        this->settings_.corr_hz = 0;
        this->settings_.corr_ready = false;
    }
    if (!this->energy_pref_.load(&this->energy_)) this->energy_ = EnergyStore{};
    if (!this->maison_pref_.load(&this->maison_) || this->maison_.prog > PROG_ARRET) this->maison_ = Maison{};
    for (size_t i = 0; i < 12; i++)
        set_mode_temp(this->temps_, i, 0x02, this->maison_.def_c10[SLOT_HORS_GEL]);  // propre à la maison
    if (!this->maison2_pref_.load(&this->maison2_)) this->maison2_ = Maison2{};
    if (!this->pieces2_pref_.load(&this->pieces2_)) this->pieces2_ = Pieces2{};
    if (!this->autonomes_pref_.load(&this->autonomes_)) this->autonomes_ = 0;
    this->prog_a_renvoyer_();
    if (LittleFS.begin(true)) {
        File e = LittleFS.open("/energie.bin", "r");
        if (e && e.size() == sizeof(EnergyLog)) e.read((uint8_t*)&this->energie_log_, sizeof(EnergyLog));
        if (e) e.close();
    }
    uint8_t ec = 1;  // espion actif par défaut (50 messages, ~4 Ko) ; le choix fait dans l'application reste
    this->ecoute_pref_.load(&ec);
    // Mode production : ni espion, ni historique, ni pages. Le pilotage et le programme ne changent pas.
    const bool production = socle::noyau().production();
    this->ecoute_ = ec != 0 && !production;
    int8_t pw = 10;
    if (this->puissance_pref_.load(&pw) && puissance_permise(pw)) this->puissance_dbm_ = pw;
    this->ring_.set_capacity(this->ecoute_ ? 50 : 0);  // espion : 50 messages au plus (~4 Ko), tournant
    // Sauvegarde des paramètres : l'énergie cumulée est une donnée, pas un paramètre.
    socle::sauvegarde().exclure("energie");
    // Identifiant de télécommande tiré de l'adresse de la puce, comme dans la version ESPHome (D04FB7D8 pour
    // le module actuel) : les radiateurs déjà appairés le restent.
    uint8_t mac[6];
    esp_efuse_mac_get_default(mac);
    this->ctrl_id_ = controller_id_from_mac(mac[4], mac[5]);
    // L'historique déjà enregistré reste consultable (il est en mémoire flash).
    if (!production) this->load_history_();

    if (radio().demarrer(RADIO_FREQ_HZ + this->settings_.corr_hz, RADIO_DEBIT_BD, RADIO_ECART_HZ, 203e3f)) {
        if (this->puissance_dbm_ != 10) radio().reglerPuissance(this->puissance_dbm_);
        socle::noyau().journal('S', "Radio CC1101 prête, module %s, correction %.1f kHz, émission %d dBm",
                               id_text(this->remote_id()).c_str(), this->settings_.corr_hz / 1000,
                               this->puissance_dbm_);
    } else
        socle::noyau().journal('E', "Radio : %s", radio().erreur());
    radio().quandRecu([this](const std::vector<uint8_t>& pk, float foff, float rssi, uint8_t lqi) {
        this->on_packet(pk, foff, rssi, lqi);
    });
    this->set_result_("en écoute, aucun test lancé");
    if (!production) this->routes_();
    socle::mqtt().quandConnecte([this]() { this->ha_connecte_(); });
    socle::noyau().avantRedemarrage([this, production]() {
        this->ecrire_reglages_();
        if (!production) this->save_history_now();
        if (this->energy_dirty_) this->energy_pref_.save(&this->energy_);
    });
    // Étapes de la boucle : les trames reçues à chaque tour, le reste quatre fois par seconde.
    socle::etape("radio", [this]() { this->boucle(); });
    socle::etape(
        "chauffage",
        [this, production]() {
            this->test_tick_();
            this->cmd_tick_();
            this->keepalive_tick_();
            if (!production) this->sample_tick_();
            this->pairing_tick_();
            this->energy_tick_();
            this->programme_tick_();
            this->fenetres_tick_();
            this->alertes_tick_();
            this->ha_tick_();
            if (this->hist_dirty_ && millis() - this->last_hist_save_ms_ >= HIST_SAVE_MS) this->save_history_now();
            this->ecrire_reglages_();
        },
        250);
}

void Radiateurs::boucle() { radio().boucle(); }

void Radiateurs::ecrire_reglages_() {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    if (this->temps_a_ecrire_) this->temps_pref_.save(&this->temps_);
    if (this->autonomes_a_ecrire_) this->autonomes_pref_.save(&this->autonomes_);
    this->temps_a_ecrire_ = this->autonomes_a_ecrire_ = false;
}

uint32_t Radiateurs::epoch_min_() { return socle::noyau().epoch() / 60; }

// Historique dans un fichier de la flash (36 Ko qui ne sont plus en mémoire vive), ouvert le temps de chaque accès :
// les relevés y sont lus par morceaux et écrits toutes les 30 min (et avant un redémarrage).
static const char* const FICHIER_HISTORIQUE_FLASH = "/historique5.bin";  // 750 relevés, radiateurs seuls (2.1.0)
static const char* const FICHIER_HISTORIQUE_500 = "/historique4.bin";    // 500 relevés (2.0.1 et 2.0.2)
static const char* const FICHIER_HISTORIQUE_6000 = "/historique3.bin";   // 6000 relevés (1.9.2 à 2.0.0)
static const char* const FICHIER_HISTORIQUE_3000 = "/historique2.bin";   // 3000 relevés (1.1 à 1.9.1)
class FichierHistorique : public HistoryDevice {
  public:
    bool read(size_t o, void* p, size_t n) override { return f_.lire(o, p, n); }
    bool write(size_t o, const void* p, size_t n) override { return f_.ecrire(o, p, n); }

  private:
    socle::StockageFichier f_{FICHIER_HISTORIQUE_FLASH};
};
static FichierHistorique g_fichier_hist;

void Radiateurs::load_history_() {
    if (!LittleFS.begin(true)) {
        socle::noyau().journal('E', "Historique : mémoire flash indisponible");
        return;
    }
    // Anciens fichiers : leurs relevés les plus récents sont gardés en mémoire le temps de créer le nouveau (une
    // fois, au démarrage, quand la mémoire est libre), puis les anciens sont supprimés pour faire la place.
    //  - historique3.bin (6000 relevés, 72 Ko, 1.9.2 à 2.0.0) : trop gros pour la partition de 128 Ko. LittleFS
    //    recopie un fichier de l'endroit modifié jusqu'à la fin à chaque écriture : il faut autant de place libre
    //    que le fichier. D'où « Historique non enregistré » toutes les 30 min depuis la 1.9.3.
    //  - historique2.bin (3000 relevés, 1.1 à 1.9.1).
    //  - historique4.bin (500 relevés, 2.0.1 et 2.0.2), avec la température extérieure : elle n'est pas reprise.
    static const char* const ANCIENS[] = {FICHIER_HISTORIQUE_500, FICHIER_HISTORIQUE_6000, FICHIER_HISTORIQUE_3000};
    const uint32_t capNeuve = this->history_.capacity();
    uint8_t* anciens = nullptr;
    size_t nAnciens = 0;
    for (const char* chemin : ANCIENS) {
        if (!LittleFS.exists(chemin)) continue;
        File o = LittleFS.open(chemin, "r");
        uint8_t h[16];
        if (!anciens && o && o.read(h, 16) == 16 && h[0] == 'H' && h[1] == 'F' && h[2] == '1') {
            uint32_t v[3];
            for (int k = 0; k < 3; k++)
                v[k] = (uint32_t)h[4 + k * 4] | (uint32_t)h[5 + k * 4] << 8 | (uint32_t)h[6 + k * 4] << 16 |
                       (uint32_t)h[7 + k * 4] << 24;
            uint32_t cap = v[0], tete = v[1], n = v[2];
            if (n > capNeuve) n = capNeuve;  // les plus récents
            if (cap > 0 && cap <= 8000 && tete < cap && n <= cap && n > 0 && (anciens = (uint8_t*)malloc(n * 12))) {
                uint32_t debut = (tete + cap - n) % cap;  // le plus ancien gardé
                // Deux blocs au plus : jusqu'à la fin de l'anneau, puis depuis son début.
                uint32_t premier = std::min(n, cap - debut);
                if (o.seek(16 + debut * 12)) nAnciens = o.read(anciens, premier * 12) / 12;
                if (nAnciens == premier && n > premier && o.seek(16))
                    nAnciens += o.read(anciens + premier * 12, (n - premier) * 12) / 12;
            }
        }
        if (o) o.close();
        LittleFS.remove(chemin);
        socle::noyau().journal('S', "Historique : ancien fichier %s supprimé", chemin);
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
    bool neuf = false;
    if (!this->history_.open(&g_fichier_hist, neuf)) {
        socle::noyau().journal('E', "Historique : fichier impossible à ouvrir");
        return;
    }
    if (anciens) {
        // Par paquets de 500 : la liste des relevés en attente reste petite (pas 3000 d'un coup en mémoire).
        for (size_t i = 0; i < nAnciens; i++) {
            Sample s = unpack_sample(anciens + i * 12);
            if (s.room != ROOM_OUTDOOR) this->history_.add(s);  // l'extérieur n'est plus enregistré (2.1.0)
            if ((i + 1) % 500 == 0) this->history_.flush();
        }
        this->history_.flush();
        free(anciens);
        socle::noyau().journal('S', "Historique de %u relevés : %u relevés repris", (unsigned)this->history_.capacity(),
                               (unsigned)nAnciens);
    }
    JOURNAL_R(TAG, "Historique : %u relevés en flash", (unsigned)this->history_.size());
}

void Radiateurs::save_history_now() {
    socle::automate().detail("écriture de l'historique");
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

// Jour et mois d'aujourd'hui (identifiants de EnergyLog), à l'heure française.
bool Radiateurs::jour_mois_(uint16_t& jour, uint16_t& mois) const {
    uint32_t e = socle::noyau().epoch();
    struct tm t;
    if (!e || !socle::noyau().heureLocale(e, t)) return false;
    jour = day_id(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
    mois = month_id(t.tm_year + 1900, t.tm_mon + 1);
    return true;
}

float Radiateurs::temp_piece_(size_t i) const {
    if (i >= this->rooms_.n) return NAN;
    auto d = this->registry_.devices().find(this->rooms_.rooms[i].rx_id);
    if (d == this->registry_.devices().end() || !d->second.has_room || millis() - d->second.last_ms > SILENT_MS)
        return NAN;
    return d->second.room_c;
}

double Radiateurs::energie_kwh(size_t room) const { return room < 12 ? this->energy_.wh[room] / 1000.0 : 0; }

// ---------------------------------------------------------------------------
// Radio settings

void Radiateurs::set_crc_filter(bool on) {
    this->crc_ = on;
    radio().filtreCrc(on);
    LOG_I("filtre CRC radio %s", on ? "activé" : "désactivé (trames abîmées visibles)");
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

    LOG_I("%s", describe(p).c_str());
    LOG_D("  brut %s | %.0f dBm, lqi %u, écart %.1f kHz", hex_bytes(p).c_str(), rssi, lqi, freq_offset / 1000.0f);
    if (is_e3_layout(p)) LOG_D("  champs %s", tags_text(p).c_str());

    if (!is_e3_layout(p) || !app_crc_ok(p)) return;
    uint32_t from = get_u32(p, 1), to = get_u32(p, 6);
    // Frequency correction from every good E3 frame (offset = signal - tuned).
    this->calibrate_(freq_offset, this->pair_ != PAIR_NONE);
    uint8_t cmd = p[10];
    const uint32_t d0_id = this->remote_id();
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
        this->finish_test_(std::string("Interrogation réussie") + buf + " : " + describe(p), true);
    }
}

// ---------------------------------------------------------------------------
// Tests

bool Radiateurs::prepare_test_(const char* what, uint32_t& from, uint32_t& to) {
    std::string err;
    if (this->test_ != TEST_NONE || this->pair_ != PAIR_NONE)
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
    LOG_I("interrogation de %s en tant que %s", id_text(to).c_str(), id_text(from).c_str());
}

std::string Radiateurs::room_command(size_t room, uint8_t mode, float setpoint_c) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    if (room >= this->rooms_.n) return "pièce inconnue";
    const RoomCfg& r = this->rooms_.rooms[room];
    if (r.rx_id == 0) return "pas de radiateur associé à cette pièce";
    if (mode_slot(mode) < 0 || room >= 12) return "mode non pris en charge";
    if (mode == 0x01 || mode == 0x02) {
        // Hors gel : une seule température, celle de la maison.
        set_mode_temp(this->temps_, room, 0x02, this->maison_.def_c10[SLOT_HORS_GEL]);
    } else if (setpoint_c >= 0.0f) {
        int16_t before = mode_temp(this->temps_, room, mode);
        set_mode_temp(this->temps_, room, mode, (int16_t)lroundf(setpoint_c * 10.0f), this->max_of_(room));
        if (before != mode_temp(this->temps_, room, mode) || mode == 0) this->temps_a_ecrire_ = true;
    }
    setpoint_c = mode_temp(this->temps_, room, mode) / 10.0f;
    this->queue_order_(room, mode, setpoint_c);
    return "";
}

std::string Radiateurs::room_command_main(size_t room, uint8_t mode, float setpoint_c) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    std::string err = this->room_command(room, mode, setpoint_c);
    if (!err.empty()) return err;
    this->aligner_[room] = false;
    if (this->maison_.prog != PROG_AUCUN && !this->autonome_(room)) {
        this->autonomes_ |= (uint16_t)(1u << room);
        this->autonomes_a_ecrire_ = true;
        JOURNAL_R(TAG, "%s : réglée à la main, ne suit plus la maison", this->rooms_.rooms[room].name);
    }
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
    for (size_t k = 0; k < this->cmd_n_;) {
        if (this->cmd_q_[k].sent == 0 && this->cmd_q_[k].to() == r.rx_id && this->cmd_q_[k].len > 9)
            this->cmd_erase_(k);
        else
            k++;
    }
    this->cmd_push_(this->report_(room, r.rx_id, room_c, setpoint_c, mode, true), 2, 0);
    // Then its state, to confirm at once (it otherwise reports every 3 min).
    this->queue_poll_(r.rx_id, 2000);
    JOURNAL_R(TAG, "pilotage %s : %.1f °C, mode %u", std::string(r.name, strnlen(r.name, NAME_LEN)).c_str(), setpoint_c,
              mode);
}

// Interroger le radiateur d'une pièce : demande d'état mesurée (délai, signal), au nom du module.
std::string Radiateurs::room_poll(size_t room) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    if (room >= this->rooms_.n || this->rooms_.rooms[room].rx_id == 0) return "pas de radiateur associé à cette pièce";
    if (this->test_ != TEST_NONE || this->pair_ != PAIR_NONE) return "une interrogation ou un appairage est en cours";
    this->emitter_ = id_text(this->remote_id());
    this->target_ = id_text(this->rooms_.rooms[room].rx_id);
    this->start_poll();
    return "";
}

std::string Radiateurs::house_command(uint8_t mode) {
    std::string err;
    size_t n = 0;
    for (size_t i = 0; i < this->rooms_.n; i++) {
        if (this->rooms_.rooms[i].rx_id == 0) continue;
        err = this->room_command_main(i, mode);
        if (!err.empty()) return err;
        n++;
    }
    return n == 0 ? "aucune pièce avec un radiateur" : "";
}

void Radiateurs::sync_temps_(const std::vector<uint8_t>& p) {
    if (!is_e3_layout(p) || !app_crc_ok(p) || p[10] != 0xdf) return;
    Decoded d = decode(p);
    if (!d.has_setpoint || (d.mode != 0 && d.mode != 3)) return;  // hors gel : celui de la maison
    bool changed = false;
    for (size_t i = 0; i < this->rooms_.n && i < 12; i++) {
        if (this->rooms_.rooms[i].rx_id != d.from) continue;
        int16_t v = (int16_t)lroundf(d.setpoint_c * 10.0f);
        // Réalignement en cours : un rapport d'avant l'ordre ne doit pas ramener l'ancienne température.
        if (this->aligner_[i]) {
            bool confirme = d.mode == this->last_order_[i] && mode_temp(this->temps_, i, d.mode) == v;
            if (this->prog_applique_[i] == 0xff || (!confirme && millis() - this->last_tx_ms_[i] < 60000)) continue;
            this->aligner_[i] = false;
        }
        if (mode_temp(this->temps_, i, d.mode) != v) {
            set_mode_temp(this->temps_, i, d.mode, v, this->max_of_(i));
            changed = true;
        }
    }
    if (changed) this->temps_a_ecrire_ = true;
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
    if (capped) this->temps_a_ecrire_ = true;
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
    if (this->cmd_n_ != 0) return;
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
        this->cmd_push_(this->report_(i, r.rx_id, room_c, set_c, mode, false), 2, 0);  // twice, 0.5 s apart
        this->last_tx_ms_[i] = now;
        LOG_D("nouvelles à %s", std::string(r.name, strnlen(r.name, NAME_LEN)).c_str());
        return;  // one room per pass: the others follow 10 s apart
    }
}

void Radiateurs::queue_poll_(uint32_t rx, uint32_t delay_ms) {
    this->cmd_push_(build_poll(this->remote_id(), rx), 1, millis() + delay_ms);
}

bool Radiateurs::cmd_push_(const std::vector<uint8_t>& frame, uint8_t times, uint32_t not_before) {
    if (frame.empty() || frame.size() > sizeof(QueuedCmd::frame)) return false;
    if (this->cmd_n_ == CMD_MAX) {
        JOURNAL_R(TAG, "file d'ordres pleine (%u) : ordre ignoré", (unsigned)CMD_MAX);
        return false;
    }
    QueuedCmd& q = this->cmd_q_[this->cmd_n_++];
    memcpy(q.frame, frame.data(), frame.size());
    q.len = (uint8_t)frame.size();
    q.sent = 0;
    q.times = times;
    q.not_before = not_before;
    return true;
}

void Radiateurs::cmd_erase_(size_t k) {
    if (k >= this->cmd_n_) return;
    for (size_t i = k + 1; i < this->cmd_n_; i++) this->cmd_q_[i - 1] = this->cmd_q_[i];
    this->cmd_n_--;
}

void Radiateurs::cmd_tick_() {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    uint32_t now = millis();
    // After a restart, the state of every radiator is unknown: ask each one
    // (20 s after boot, then one every 1.5 s through the queue).
    if (!this->boot_polled_ && now > 20000) {
        this->boot_polled_ = true;
        for (size_t i = 0; i < this->rooms_.n; i++)
            if (this->rooms_.rooms[i].rx_id != 0) this->queue_poll_(this->rooms_.rooms[i].rx_id, 0);
    }
    if (this->cmd_n_ == 0 || this->test_ != TEST_NONE || this->pair_ != PAIR_NONE) return;
    QueuedCmd& q = this->cmd_q_[0];
    uint32_t gap = q.sent == 0 ? 1500 : 500;
    if ((this->cmd_last_ms_ != 0 && now - this->cmd_last_ms_ < gap) || (int32_t)(now - q.not_before) < 0) return;
    this->send_(std::vector<uint8_t>(q.frame, q.frame + q.len));  // copie le temps de l'envoi seulement
    this->cmd_last_ms_ = now;
    if (++q.sent >= q.times) this->cmd_erase_(0);
}

void Radiateurs::test_tick_() {
    if (this->test_ == TEST_NONE) return;
    uint32_t now = millis();
    uint8_t max_sends = POLL_SENDS;
    uint32_t gap = 1000;
    if (this->test_sends_ < max_sends && (this->test_sends_ == 0 || now - this->test_last_send_ms_ >= gap)) {
        this->send_(this->test_frame_);
        this->test_sends_++;
        this->test_last_send_ms_ = now;
        return;
    }
    if (now - this->test_start_ms_ >= TEST_MS) {
        this->finish_test_("Interrogation : aucune réponse de " + id_text(this->test_to_) +
                               " : radiateur hors de portée, débranché ou pas appairé à ce module.",
                           false);
    }
}

void Radiateurs::send_(const std::vector<uint8_t>& frame) {
    if (!radio().emettre(frame)) {
        JOURNAL_R(TAG, "%s", radio().erreur());
    } else {
        LOG_I("émis %s", hex_bytes(frame).c_str());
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
        LOG_I("%s", msg.c_str());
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

// ---------------------------------------------------------------------------
// Web app: settings saved on the module

void Radiateurs::set_crc(bool on) { this->set_crc_filter(on); }

std::string Radiateurs::device_name_(uint32_t id) const {
    for (size_t i = 0; i < this->rooms_.n; i++) {
        const RoomCfg& r = this->rooms_.rooms[i];
        std::string rn(r.name, strnlen(r.name, NAME_LEN));
        if (r.rx_id == id) return "Radiateur " + rn;
    }
    return "";
}

bool Radiateurs::save_room(int index, const std::string& name, uint16_t watts, uint32_t rx, uint32_t tx) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    bool nouveau = index < 0;
    if (!set_room(this->rooms_, index, name, watts, rx, tx)) return false;
    // Un nouveau radiateur reçoit les températures par défaut (Plus › Maison).
    size_t k = this->rooms_.n - 1;
    if (nouveau && k < 12) {
        for (int s = 0; s < 3; s++) this->temps_.t[k][s] = this->maison_.def_c10[s];
        this->temps_a_ecrire_ = true;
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
        this->pieces2_.fen_module[i] = this->pieces2_.fen_module[i + 1];
        this->pieces2_.vitesse[i] = this->pieces2_.vitesse[i + 1];
        this->aligner_[i] = this->aligner_[i + 1];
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
    if (index < 12) {
        uint16_t avant = this->autonomes_ & (uint16_t)((1u << index) - 1);
        this->autonomes_ = avant | (uint16_t)((this->autonomes_ >> (index + 1)) << index);
        this->autonomes_a_ecrire_ = true;
        this->aligner_[11] = false;
    }
    this->temps_a_ecrire_ = true;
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

bool Radiateurs::set_tx_power(int dbm) {
    if (!puissance_permise(dbm)) return false;
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    if (dbm == this->puissance_dbm_) return true;
    if (!radio().reglerPuissance((int8_t)dbm)) return false;
    this->puissance_dbm_ = (int8_t)dbm;
    int8_t v = this->puissance_dbm_;
    this->puissance_pref_.save(&v);
    JOURNAL_R(TAG, "puissance d'émission : %d dBm", dbm);
    return true;
}

void Radiateurs::set_listening(bool on) {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    if (on == this->ecoute_) return;
    this->ecoute_ = on;
    uint8_t v = on ? 1 : 0;
    this->ecoute_pref_.save(&v);
    this->ring_.set_capacity(on ? 50 : 0);
}

void Radiateurs::set_sample_interval(uint16_t minutes) {
    if (minutes < 1 || minutes > 30) return;
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    this->settings_.interval_min = minutes;
    this->save_settings_();
}

void Radiateurs::save_rooms_() { this->rooms_pref_.save(&this->rooms_); }
void Radiateurs::save_settings_() { this->settings_pref_.save(&this->settings_); }

// One sample per room every interval: what its radiator (or its remote) said last.
void Radiateurs::sample_tick_() {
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
}

// ---------------------------------------------------------------------------
// Pairing, like the remotes

void Radiateurs::start_pairing() {
    if (this->test_ != TEST_NONE || this->pair_ != PAIR_NONE) {
        this->set_result_("Appairage non lancé : un test ou un appairage est déjà en cours");
        return;
    }
    this->pair_ = PAIR_BEACON;
    this->pair_until_ms_ = millis() + PAIRING_MS;
    this->pair_last_beacon_ms_ = 0;
    this->pair_rx_ = 0;
    this->set_result_("Appairage en cours (2 min) en tant que " + id_text(this->remote_id()) +
                      " : mettez le radiateur en mode appairage (bouton du récepteur 5 s, voyant orange "
                      "clignotant).");
    JOURNAL_R(TAG, "appairage : balises en tant que %s pendant 2 min", id_text(this->remote_id()).c_str());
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
    std::string who = id_text(this->pair_rx_);
    std::string name = this->device_name_(this->pair_rx_);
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
            this->send_(build_call(this->remote_id()));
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

void Radiateurs::retune_() { radio().reglerFrequence(RADIO_FREQ_HZ + this->settings_.corr_hz); }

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

// Alertes d'une pièce au journal (et donc dans « Dernière alerte » de Home Assistant), une fois à leur apparition.
void Radiateurs::alertes_tick_() {
    uint32_t now = millis();
    if (now - this->alertes_ms_ < 5000) return;
    this->alertes_ms_ = now;
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    const auto& devs = this->registry_.devices();
    for (size_t i = 0; i < this->rooms_.n; i++) {
        const RoomCfg& r = this->rooms_.rooms[i];
        std::string nom(r.name, strnlen(r.name, NAME_LEN));
        RoomAlert al = this->alert_of_(i, now);
        auto rx = devs.find(r.rx_id);
        float c = rx != devs.end() && rx->second.has_room ? this->shown_c_(i, rx->second.room_c) : NAN;
        PieceAlertes& vu = this->alertes_[i];
        if (al.cold && !vu.froid) socle::noyau().journal('W', "%s : température basse (%.1f °C)", nom.c_str(), c);
        if (al.silent && !vu.muet) socle::noyau().journal('W', "%s : plus de nouvelles du radiateur", nom.c_str());
        if (al.lost && !vu.perdu) socle::noyau().journal('W', "%s : le radiateur n'entend plus le module", nom.c_str());
        // Froid : prêt à alerter de nouveau 0,5 °C au-dessus du seuil, pas à chaque dixième de degré.
        vu.froid = al.cold || (vu.froid && !(c >= this->settings_.cold_c10 / 10.0f + 0.5f));
        vu.muet = al.silent;
        vu.perdu = al.lost;
    }
}

void Radiateurs::set_cold_threshold(float c) {
    if (!(c >= 0 && c <= 20)) return;
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    this->settings_.cold_c10 = (int16_t)lroundf(c * 10);
    this->save_settings_();
}

// Home Assistant discovery, one device "the module" with, per room, its
// temperature, setpoint, heating and two alerts. States in <prefix>/piece/<i>.

}  // namespace lvi
