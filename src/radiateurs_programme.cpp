// Radiateurs : programme de la maison, « J'arrive le… », fenêtre vue par le module, températures par défaut.
#include <Arduino.h>
#include <LittleFS.h>
#include <Socle.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "radiateurs.h"
#include "radiateurs_interne.h"
#include "radio.h"

namespace lvi {
// ---------------------------------------------------------------------------
// Toute la maison : « Je suis là » suit l'horaire du jour (confort de debut à fin, éco sinon), « Je suis
// absent » met tout en hors gel. Un appui sur l'un des deux aligne toutes les pièces sur les températures de la
// maison (Plus › Maison). Une pièce réglée à la main garde ensuite son réglage, même au changement d'horaire,
// jusqu'à l'appui suivant.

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
    // La relance aligne la pièce : sa cible est le confort de la maison.
    float cible = std::min(this->maison_.def_c10[SLOT_CONFORT], this->max_of_(i)) / 10.0f;
    return preheat_start(this->maison2_.arrivee, this->temp_piece_(i), cible, this->pieces2_.vitesse[i],
                         this->maison2_.avance_h);
}

void Radiateurs::aligner_piece_(size_t i) {
    align_room_temps(this->temps_, i, this->maison_.def_c10, this->max_of_(i));
    this->temps_pref_.save(&this->temps_);
}

// Toutes les pièces reprennent les réglages de la maison, sauf celles hors programme.
void Radiateurs::aligner_maison_() {
    for (size_t i = 0; i < this->rooms_.n && i < 12; i++) {
        if (this->pieces2_.regle[i] == 3) continue;
        align_room_temps(this->temps_, i, this->maison_.def_c10, this->max_of_(i));
        this->aligner_[i] = true;
    }
    this->temps_pref_.save(&this->temps_);
    this->autonomes_ = 0;
    this->autonomes_pref_.save(&this->autonomes_);
    this->prog_a_renvoyer_();
}

void Radiateurs::programme_tick_() {
    static uint32_t dernier = 0;
    if (millis() - dernier < 5000) return;
    dernier = millis();
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    uint32_t maintenant = socle::noyau().epoch();
    // Arrivée : la maison passe en « Je suis là ».
    if (this->maison2_.arrivee && maintenant && maintenant >= this->maison2_.arrivee) {
        this->maison2_.arrivee = 0;
        this->maison2_pref_.save(&this->maison2_);
        this->maison_.prog = PROG_PRESENT;
        this->maison_pref_.save(&this->maison_);
        memset(this->rel_, 0, sizeof(this->rel_));
        this->aligner_maison_();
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
                this->aligner_[i] = true;
                this->prog_applique_[i] = 0xff;
                if (this->autonome_(i)) {
                    this->autonomes_ ^= (uint16_t)(1u << i);  // le bit est à 1 ici
                    this->autonomes_pref_.save(&this->autonomes_);
                }
                this->aligner_piece_(i);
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
        if (voulu == 0xff || voulu == this->prog_applique_[i] || this->autonome_(i)) continue;
        if (this->aligner_[i]) this->aligner_piece_(i);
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
        if (!this->pieces2_.fen_module[i]) continue;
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
    this->maison_.prog = prog;
    this->maison_pref_.save(&this->maison_);
    if (prog != PROG_AUCUN) {
        this->aligner_maison_();  // appliqué tout de suite, aussi quand le programme était déjà actif
    } else {
        this->autonomes_ = 0;
        this->autonomes_pref_.save(&this->autonomes_);
        memset(this->aligner_, 0, sizeof(this->aligner_));
        this->prog_a_renvoyer_();
    }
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
    if (this->pieces2_.regle[room] != regle && this->autonome_(room)) {
        this->autonomes_ ^= (uint16_t)(1u << room);  // le bit est à 1 ici
        this->autonomes_pref_.save(&this->autonomes_);
    }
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
        align_room_temps(this->temps_, i, this->maison_.def_c10, this->max_of_(i));
    }
    this->temps_pref_.save(&this->temps_);
    // Les radiateurs reçoivent la température de leur mode actuel.
    for (size_t i = 0; i < this->rooms_.n && i < 12; i++) {
        uint8_t o = this->last_order_[i];
        if (this->rooms_.rooms[i].rx_id && (o == 0x00 || o == 0x03 || o == 0x02)) this->room_command(i, o);
    }
    return "";
}

}  // namespace lvi
