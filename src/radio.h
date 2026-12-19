#pragma once
// Radio CC1101 (868,35 MHz) par RadioLib, avec les réglages des radiateurs (docs du protocole) :
// GFSK 38,383 kBd, écart 19 kHz, filtre 203 kHz, synchro D391 (30/32), longueur variable, CRC matériel,
// préambule 4 octets, puissance 10 dBm par défaut (réglable). Câblage : SPI 18/19/23, CS 5, GDO0 4 (GDO2 non utilisé).
//
// Réception par interruption sur GDO0 et une tâche dédiée ; les trames sont remises dans la boucle.

#include <stddef.h>
#include <stdint.h>

#include <functional>
#include <vector>

namespace lvi {

class Radio {
  public:
    // Trame reçue sans l'octet de longueur, écart de fréquence (Hz, signal - réglage), signal (dBm), LQI.
    using Reception = std::function<void(const std::vector<uint8_t>&, float, float, uint8_t)>;

    bool demarrer(float freqHz, float debitBd, float ecartHz, float filtreHz);
    bool presente() const { return ok_; }
    // À appeler dans la boucle : remet la trame reçue, s'il y en a une.
    void boucle();
    void quandRecu(Reception r) { recu_ = r; }
    // Émet une trame (sans l'octet de longueur, ajouté par la puce), puis revient en écoute. ~10 ms.
    bool emettre(const std::vector<uint8_t>& trame);
    void reglerFrequence(float hz);
    void filtreCrc(bool actif);
    // Puissance d'émission (dBm) : -30, -20, -15, -10, -6, 0, 5, 7 ou 10 (maximum du CC1101 à 868 MHz).
    bool reglerPuissance(int8_t dbm);
    const char* erreur() const { return erreur_; }

  private:
    void ecouter();
    static void tache(void*);
    bool ok_ = false;
    Reception recu_;
    char erreur_[48] = "";
};

Radio& radio();

}  // namespace lvi
