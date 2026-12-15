// API de l'application, mêmes adresses que la version ESPHome : GET /api/etat, /api/trames?depuis=,
// /api/historique?piece=&heures=, POST /api/action (un ou plusieurs paramètres). Le réseau, la mise à jour,
// Home Assistant, le mot de passe et le nom du module sont ceux du socle (/api/wifi, /api/maj, /api/mqtt...).
#include <Socle.h>

#include "radiateurs.h"

namespace lvi {

static uint32_t parse_hex_id(const std::string& s) {
    uint32_t id = 0;
    return parse_id(s, id) ? id : 0;
}

void Radiateurs::routes_() {
    socle::Web& w = socle::web();
    // Public : l'accueil en lecture seule (sans session) en a besoin ; tout le reste demande une session.
    w.route(
        "/api/etat", HTTP_GET, [this, &w]() { w.fluxJson([this](socle::Web::Flux& j) { this->json_state(j); }); },
        false);
    w.route("/api/trames", HTTP_GET, [this, &w]() {
        uint32_t depuis = (uint32_t)strtoul(w.arg("depuis").c_str(), nullptr, 10);
        w.fluxJson([this, depuis](socle::Web::Flux& j) { this->json_frames(j, depuis); });
    });
    w.route("/api/historique", HTTP_GET, [this, &w]() {
        String p = w.arg("piece");
        int hours = w.arg("heures").toInt();
        if (hours <= 0 || hours > 24 * 31) hours = 24;
        int piece = p.length() ? p.toInt() : -1;
        w.fluxJson([this, piece, hours](socle::Web::Flux& j) { this->json_history(j, piece, (uint32_t)hours); });
    });
    w.route("/api/action", HTTP_POST, [this, &w]() {
        auto arg = [&w](const char* n) { return std::string(w.arg(n).c_str()); };
        std::lock_guard<std::recursive_mutex> lock(this->mu_);
        std::string err;
        if (w.a("preset")) this->select_preset((size_t)atoi(arg("preset").c_str()));
        if (w.a("crc")) this->set_crc(arg("crc") == "1");
        if (w.a("tx")) this->set_tx(arg("tx") == "1");
        if (w.a("ecoute")) this->set_listening(arg("ecoute") == "1");
        if (w.a("programme")) err = this->set_programme((uint8_t)atoi(arg("programme").c_str()));
        if (w.a("debut"))
            err = this->set_horaires((uint16_t)atoi(arg("debut").c_str()), (uint16_t)atoi(arg("fin").c_str()),
                                     w.a("wdebut") ? atoi(arg("wdebut").c_str()) : -1,
                                     w.a("wfin") ? atoi(arg("wfin").c_str()) : -1);
        if (w.a("arrivee")) err = this->set_arrivee((uint32_t)strtoul(arg("arrivee").c_str(), nullptr, 10));
        if (w.a("avance") || w.a("prix"))
            err = this->set_avance_prix(w.a("avance") ? atoi(arg("avance").c_str()) : -1,
                                        w.a("prix") ? (float)atof(arg("prix").c_str()) : -1.0f);
        if (w.a("def_c"))
            err = this->set_temps_defaut((float)atof(arg("def_c").c_str()), (float)atof(arg("def_e").c_str()),
                                         (float)atof(arg("def_h").c_str()), arg("tous") == "1");
        if (w.a("emetteur") || w.a("recepteur")) this->set_ids(arg("emetteur"), arg("recepteur"));
        if (w.a("interroger")) this->start_poll();
        if (w.a("piece_cmd")) {
            std::string c = arg("c");
            err = this->room_command((size_t)atoi(arg("piece_cmd").c_str()), (uint8_t)atoi(arg("m").c_str()),
                                     c.empty() ? -1.0f : (float)atof(c.c_str()));
        }
        if (w.a("maison")) err = this->house_command((uint8_t)atoi(arg("maison").c_str()));
        if (w.a("appairer")) {
            if (arg("appairer") == "1")
                this->start_pairing();
            else
                this->cancel_pairing("annulé depuis l'application");
        }
        if (w.a("recap")) this->log_summary();
        if (w.a("nom_id")) {
            uint32_t id = parse_hex_id(arg("nom_id"));
            if (id == 0)
                err = "identifiant invalide";
            else
                this->set_device_name(id, arg("nom"));
        }
        if (w.a("piece")) {
            int index = atoi(arg("piece").c_str());
            std::string name = arg("p_nom");
            int watts = atoi(arg("p_w").c_str());
            std::string rx_s = arg("p_rx"), tx_s = arg("p_tx");
            uint32_t rx = parse_hex_id(rx_s), tx = parse_hex_id(tx_s);
            if (name.empty())
                err = "nom de pièce vide";
            else if (watts < 0 || watts > 5000)
                err = "puissance entre 0 et 5000 W";
            else if ((!rx_s.empty() && rx == 0) || (!tx_s.empty() && tx == 0))
                err = "identifiant invalide (8 caractères hexadécimaux)";
            else if (!this->save_room(index, name, (uint16_t)watts, rx, tx))
                err = "pièce non enregistrée (12 au plus)";
            else
                this->set_room_caps(index < 0 ? this->room_count() - 1 : (size_t)index, arg("p_cw") == "1",
                                    arg("p_cp") == "1", (float)atof(arg("p_off").c_str()), arg("p_ce") == "1");
            if (err.empty() && w.a("p_regle"))
                this->set_room_regle(index < 0 ? this->room_count() - 1 : (size_t)index,
                                     (uint8_t)atoi(arg("p_regle").c_str()), arg("p_fm") == "1");
        }
        if (w.a("suppr_piece")) this->delete_room((size_t)atoi(arg("suppr_piece").c_str()));
        if (w.a("releve")) this->set_sample_interval((uint16_t)atoi(arg("releve").c_str()));
        if (w.a("piece_opts"))
            err = this->set_room_opts((size_t)atoi(arg("piece_opts").c_str()), (float)atof(arg("max").c_str()),
                                      atoi(arg("pw").c_str()), arg("win") == "1");
        if (w.a("interroger_piece")) err = this->room_poll((size_t)atoi(arg("interroger_piece").c_str()));
        if (w.a("accueil"))
            this->set_layout(arg("ordre"), (uint16_t)atoi(arg("masque").c_str()), (uint8_t)atoi(arg("elems").c_str()));
        if (w.a("nouvelles")) {
            int m = atoi(arg("nouvelles").c_str());
            if (m < 0 || m > 60)
                err = "entre 0 et 60 minutes";
            else
                this->set_keepalive_min((uint8_t)m);
        }
        if (w.a("seuil")) this->set_cold_threshold(strtof(arg("seuil").c_str(), nullptr));
        this->counts_dirty_ = true;  // Home Assistant voit le changement tout de suite
        if (err.empty())
            w.ok();
        else
            w.erreur(err.c_str());
    });
}

}  // namespace lvi
