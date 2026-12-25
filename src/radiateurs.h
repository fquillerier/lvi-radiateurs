#pragma once
// Radiateurs LVI / Purmo / Finimetal (récepteurs Deco/Delta, 868 MHz) : le module remplace la télécommande.
//
// Reprise du composant ESPHome (tempco_probe 0.13) sur le socle : même protocole, mêmes pièces, même
// appairage (comme les télécommandes, identifiant D0 tiré de l'adresse de la puce), mêmes adresses de l'API
// de l'application (/api/etat, /api/trames, /api/historique, /api/action) et mêmes entités Home Assistant.
//
// Tout s'exécute dans la boucle (radio, serveur web, messages MQTT reçus) : pas de partage entre tâches,
// le verrou reste pour la sûreté.

#include <Preferences.h>
#include <Socle.h>

#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "protocole/tempco_frames.h"
#include "protocole/tempco_home.h"

namespace lvi {

// Réglage radio des radiateurs (docs/PROTOCOL.md).
static constexpr float RADIO_FREQ_HZ = 868.35e6f, RADIO_DEBIT_BD = 38383.0f, RADIO_ECART_HZ = 19.04e3f;

// Réglage enregistré (bloc d'octets) dans les réglages de l'appareil, comme les préférences d'ESPHome.
// Enregistré avec un numéro de format en dernier octet : si la structure change, l'ancien réglage n'est pas lu
// de travers, il revient au défaut et le journal le dit. Un réglage sans numéro (versions 1.1) est repris.
class Pref {
  public:
    Pref() = default;
    explicit Pref(const char* cle, uint8_t format = 1) : cle_(cle), format_(format) {}
    template <typename T>
    bool load(T* v) const {
        return this->lire_(v, sizeof(T));
    }
    template <typename T>
    void save(const T* v) const {
        this->ecrire_(v, sizeof(T));
    }

  private:
    bool lire_(void* v, size_t n) const;
    void ecrire_(const void* v, size_t n) const;
    const char* cle_{nullptr};
    uint8_t format_{1};
};

class Radiateurs {
  public:
    void demarrer();
    void boucle();

    void set_crc_filter(bool on);
    void on_packet(const std::vector<uint8_t>& packet, float freq_offset, float rssi, uint8_t lqi);
    void start_poll();
    std::string room_command(size_t room, uint8_t mode, float setpoint_c = -1.0f);
    // Réglage fait par quelqu'un (appli, Home Assistant) : la pièce ne suit plus la maison jusqu'au prochain
    // appui sur « Je suis là » ou « Je suis absent ».
    std::string room_command_main(size_t room, uint8_t mode, float setpoint_c = -1.0f);
    std::string house_command(uint8_t mode);
    std::string room_poll(size_t room);
    void set_room_caps(size_t room, bool window, bool power, float offset_c, bool energy_limit);
    void set_room_fenetre(size_t room, bool fenetre_module);
    size_t room_count() const { return this->rooms_.n; }
    uint32_t remote_id() const { return 0xd0000000 | (this->ctrl_id_ & 0x00ffffff); }

    std::recursive_mutex& mutex() { return this->mu_; }
    // `complet` : avec la liste des appareils entendus et leurs noms (rarement utiles : demandés toutes les 30 s
    // ou sur les pages qui en ont besoin) ; sinon l'état courant seul, plus léger.
    void json_state(socle::Web::Flux& j, bool complet = true);
    void json_frames(socle::Web::Flux& j, uint32_t after);
    void json_history(socle::Web::Flux& j, int room, uint32_t hours);
    bool save_room(int index, const std::string& name, uint16_t watts, uint32_t rx, uint32_t tx);
    bool delete_room(size_t index);
    void set_sample_interval(uint16_t minutes);
    // Fenêtre d'écoute du module (12 Ko) : désactivable pour laisser la mémoire au reste.
    void set_listening(bool on);
    // Puissance d'émission (dBm), enregistrée ; faux si la valeur n'est pas permise.
    bool set_tx_power(int dbm);
    // Toute la maison : « Je suis là » (confort de `debut` à `fin`, éco sinon) ou absent (arrêt, ou hors gel).
    enum Programme : uint8_t { PROG_AUCUN = 0, PROG_PRESENT = 1, PROG_HORS_GEL = 2, PROG_ARRET = 3 };
    std::string set_programme(uint8_t prog);
    std::string set_horaires(uint16_t debut_min, uint16_t fin_min, int wdebut_min = -1, int wfin_min = -1);
    std::string set_arrivee(uint32_t epoch);
    std::string set_avance_prix(int avance_h, float prix);
    // Températures données aux nouveaux radiateurs (et à tous si `tous`) : confort, éco, hors gel en °C.
    std::string set_temps_defaut(float c, float e, float h, bool tous);
    void set_crc(bool on);
    void start_pairing();
    void cancel_pairing(const char* why);
    void set_cold_threshold(float c);
    void set_keepalive_min(uint8_t m);
    std::string set_room_opts(size_t room, float max_c, int power, bool window);
    void set_layout(const std::string& order, uint16_t hidden, uint8_t elems);
    void save_history_now();
    // Énergie estimée d'une pièce (kWh depuis la mise en service du module).
    double energie_kwh(size_t room) const;

  protected:
    enum TestKind : uint8_t { TEST_NONE = 0, TEST_POLL = 1 };

    bool prepare_test_(const char* what, uint32_t& from, uint32_t& to);
    void send_(const std::vector<uint8_t>& frame);
    void test_tick_();
    void finish_test_(const std::string& msg, bool ok);
    void set_result_(const std::string& msg);
    template <class J>
    void json_maison_(J& j);  // radiateurs_etat.h
    template <class J>
    void json_piece_(J& j, size_t i, uint32_t now);
    void sample_tick_();
    void alertes_tick_();
    void pairing_tick_();
    void finish_pairing_(bool confirmed);
    void after_pairing_(uint32_t rx);
    void load_history_();
    uint32_t epoch_min_();
    RoomAlert alert_of_(size_t i, uint32_t now);
    void calibrate_(float foff_hz, bool quick);
    void retune_();
    void save_rooms_();
    void save_settings_();
    std::string device_name_(uint32_t id) const;
    // Minuteries nommées (une nouvelle remplace l'ancienne du même nom).
    void plus_tard_(const char* nom, uint32_t ms, std::function<void()> f);
    void annuler_(const char* nom);
    // Web, Home Assistant, énergie (fichiers à part).
    void routes_();
    void ha_tick_();
    void ha_connecte_();
    void ha_alertes_();
    void ha_decouverte_(size_t etape);  // 0..MAX_ROOMS-1 : une pièce ; MAX_ROOMS : maison et module
    void ha_commande_(size_t room, const std::string& quoi, const std::string& valeur);
    void energy_tick_();

    struct Settings {
        uint16_t interval_min{10};
        float corr_hz{0};  // frequency correction of this CC1101
        bool corr_ready{false};
        int16_t cold_c10{50};  // "too cold" alert below this (0.1 C)
    };
    enum PairState : uint8_t { PAIR_NONE = 0, PAIR_BEACON = 1, PAIR_JOINED = 2 };

    bool crc_{true};
    Registry registry_;
    bool counts_dirty_{false};
    uint32_t last_publish_ms_{0};

    TestKind test_{TEST_NONE};
    uint32_t test_from_{0};
    uint32_t test_to_{0};
    uint32_t test_start_ms_{0};
    uint32_t test_last_send_ms_{0};
    uint8_t test_sends_{0};
    std::vector<uint8_t> test_frame_;
    // File d'ordres radio de taille fixe (16 ordres de 64 octets au plus, réservés une fois) : pas de mémoire prise
    // et rendue à chaque ordre.
    struct QueuedCmd {
        uint8_t frame[64];
        uint8_t len{0};
        uint8_t sent{0};
        uint8_t times{2};
        uint32_t not_before{0};
        uint32_t to() const {
            return len >= 9 ? (uint32_t)frame[5] << 24 | (uint32_t)frame[6] << 16 | (uint32_t)frame[7] << 8 | frame[8]
                            : 0;
        }
    };
    static const size_t CMD_MAX = 16;
    void queue_poll_(uint32_t rx, uint32_t delay_ms);
    bool cmd_push_(const std::vector<uint8_t>& frame, uint8_t times, uint32_t not_before);
    void cmd_erase_(size_t k);
    bool boot_polled_{false};
    QueuedCmd cmd_q_[CMD_MAX];
    size_t cmd_n_{0};
    uint32_t cmd_last_ms_{0};
    RoomTemps temps_{};
    Pref temps_pref_{"temps"};
    struct HomeLayout {
        uint8_t n{0};
        uint8_t order[12]{};
        uint16_t hidden{0};
        uint8_t elems{7};
    };
    HomeLayout layout_{};
    Pref layout_pref_{"accueil"};
    RoomOptsStore opts_{};
    Pref opts_pref_{"options"};
    LinkWatch link_[12];
    void queue_order_(size_t room, uint8_t mode, float setpoint_c);
    float shown_c_(size_t i, float raw_c) const;
    uint32_t asked_ms_[12]{};
    std::vector<uint8_t> report_(size_t i, uint32_t rx, float room_c, float set_c, uint8_t mode, bool ask);
    int16_t max_of_(size_t i) const { return i < 12 ? this->opts_.r[i].max_c10 : 300; }
    uint8_t last_order_[12];
    uint32_t last_tx_ms_[12]{};
    uint32_t keepalive_ms_{0};
    uint8_t keepalive_min_{20};
    Pref keepalive_pref_{"maintien"};
    void keepalive_tick_();
    void cmd_tick_();
    void sync_temps_(const std::vector<uint8_t>& p);

    std::recursive_mutex mu_;
    FrameRing ring_{0};  // fenêtre d'écoute : 150 trames si activée (Dépannage › Écoute)
    // 500 relevés (6 Ko) : environ 14 h avec 5 radiateurs et l'extérieur toutes les 10 min, assez pour comprendre un
    // problème récent ; l'historique long est l'affaire de Home Assistant. Petit fichier : chaque enregistrement
    // recopie peu de flash (LittleFS recopie le fichier à chaque écriture ; 6000 relevés, 72 Ko, ne tenaient plus
    // dans la partition de 128 Ko : 1.9.2 à 2.0.0). Seuls les relevés pas encore écrits restent en mémoire.
    FlashHistory history_{750};
    RoomsStore rooms_;
    Settings settings_;
    Pref rooms_pref_{"pieces"};
    Pref settings_pref_{"reglages"};
    Pref ecoute_pref_{"ecoute"};
    Pref puissance_pref_{"puissance"};
    int8_t puissance_dbm_{10};
    bool ecoute_{true};
    struct Maison {
        uint8_t prog{PROG_AUCUN};
        uint16_t debut{8 * 60};
        uint16_t fin{22 * 60};
        int16_t def_c10[3]{190, 170, 50};  // confort, éco, hors gel par défaut
    };
    Maison maison_{};
    Pref maison_pref_{"maison"};
    // Mode déjà envoyé par le programme à chaque pièce (0 confort, 3 éco, 2 hors gel ; 0xff : à renvoyer).
    uint8_t prog_applique_[12];
    void prog_a_renvoyer_() { memset(this->prog_applique_, 0xff, sizeof(this->prog_applique_)); }
    // Pièces réglées à la main (un bit par pièce) : elles gardent leur réglage jusqu'au prochain appui.
    uint16_t autonomes_{0};
    Pref autonomes_pref_{"autonomes"};
    bool aligner_[12]{};  // reprend les températures de la maison, pas encore confirmé par le radiateur
    void aligner_maison_();
    void aligner_piece_(size_t i);
    bool autonome_(size_t i) const { return i < 12 && (this->autonomes_ >> i & 1); }
    // Semaine / week-end, « J'arrive le… », prix du kWh.
    struct Maison2 {
        uint16_t wdebut{8 * 60 + 30};
        uint16_t wfin{23 * 60};
        uint8_t avance_h{48};
        uint16_t prix_mill{200};  // millièmes d'euro par kWh (0,200 €)
        uint32_t arrivee{0};      // epoch, 0 : pas d'arrivée prévue
    };
    Maison2 maison2_{};
    Pref maison2_pref_{"maison2"};
    // Par pièce : fenêtre détectée par le module, vitesse de chauffe apprise.
    struct Pieces2 {
        uint8_t inutilise[12]{};  // exceptions au programme, retirées en 2.3.0 ; gardé pour relire les réglages
        uint8_t fen_module[12]{};
        float vitesse[12]{0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f};
    };
    Pieces2 pieces2_{};
    Pref pieces2_pref_{"pieces2"};
    bool rel_[12]{};         // relance « J'arrive le… » en cours
    uint32_t rel_t0_[12]{};  // début de la relance (epoch) et température d'alors, pour apprendre la vitesse
    float rel_c0_[12]{};
    WindowWatch fw_[12];
    uint32_t fw_vu_ms_[12]{};
    uint32_t fw_jusqua_[12]{};  // hors gel « fenêtre ouverte » jusqu'à (millis), 0 : non
    uint8_t fw_avant_[12]{};
    EnergyLog energie_log_;
    bool energie_log_sale_{false};
    void fenetres_tick_();
    float temp_piece_(size_t i) const;  // température fraîche de la pièce, NAN sinon
    bool jour_mois_(uint16_t& jour, uint16_t& mois) const;
    uint32_t depart_relance_(size_t i) const;
    void programme_tick_();
    uint8_t programme_voulu_();
    bool hist_dirty_{false};
    // Réglages modifiés : écrits en une fois à la fin de l'étape « chauffage » (0,25 s au plus tard) et avant un
    // redémarrage. Un changement de programme les écrivait pièce par pièce.
    bool temps_a_ecrire_{false}, autonomes_a_ecrire_{false};
    void ecrire_reglages_();
    uint32_t last_hist_save_ms_{0};
    uint32_t last_sample_ms_{0};
    std::string result_;
    std::string emitter_;
    std::string target_;

    uint32_t ctrl_id_{0};
    PairState pair_{PAIR_NONE};
    uint32_t pair_until_ms_{0};
    uint32_t pair_last_beacon_ms_{0};
    uint8_t beacon_n_{1};
    uint32_t pair_rx_{0};
    uint32_t pair_as_{0};
    uint32_t pair_acc_ms_{0};
    uint32_t pair_join_ms_{0};
    bool pair_polled_{false};
    uint32_t paired_rx_{0};
    float cal_sum_{0};
    uint16_t cal_n_{0};

    std::map<std::string, int> minuteries_;

    // Énergie : Wh cumulés par pièce (enregistrés toutes les 30 min et avant un redémarrage).
    struct EnergyStore {
        double wh[12]{};
    };
    EnergyStore energy_{};
    Pref energy_pref_{"energie"};
    uint32_t energy_seen_s_[12]{};  // compteur de chauffe du récepteur déjà compté (Registry::heat_total_s)
    bool energy_dirty_{false};
    uint32_t energy_saved_ms_{0};

    // Alertes déjà écrites au journal, par pièce.
    struct PieceAlertes {
        bool froid, muet, perdu;
    };
    PieceAlertes alertes_[MAX_ROOMS]{};
    uint32_t alertes_ms_{0};

    // Home Assistant
    bool ha_relire_{true};
    static const size_t HA_ETAPE_FINIE = 0xFFFF;
    size_t ha_etape_{HA_ETAPE_FINIE};
    uint32_t ha_min_ko_{0};  // plus bas de mémoire avant l'envoi de la découverte
    // Réglages MQTT (Mqtt::reglages) pour lesquels toute la découverte est partie : Home Assistant la garde, elle
    // n'est pas renvoyée à chaque reconnexion.
    static const uint32_t HA_A_DECRIRE = 0xFFFFFFFF;
    uint32_t ha_decrit_{HA_A_DECRIRE};
    uint32_t ha_alerte_{0};  // dernière ligne du journal vue pour « Dernière alerte »
    uint32_t ha_etats_ms_{0};
    uint32_t ha_vu_ms_[MAX_ROOMS]{}, ha_vu_[MAX_ROOMS]{};  // dernier rapport : millis, et heure (epoch, 0 : inconnue)
};

Radiateurs& radiateurs();

}  // namespace lvi
