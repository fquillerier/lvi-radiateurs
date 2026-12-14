#include "radio.h"

#include <Arduino.h>
#include <RadioLib.h>
#include <SPI.h>

namespace lvi {

static const int PIN_CS = 5, PIN_GDO0 = 4;

// Accès aux registres de la puce (protégés dans RadioLib) : écart de fréquence, état, réglages fins.
class PuceCC1101 : public CC1101 {
  public:
    using CC1101::CC1101;
    uint8_t lire(uint8_t reg) { return SPIreadRegister(reg); }
    void ecrire(uint8_t reg, uint8_t val) { SPIwriteRegister(reg, val); }
};

static Module g_module(PIN_CS, PIN_GDO0, RADIOLIB_NC, RADIOLIB_NC);
static PuceCC1101 g_puce(&g_module);
static volatile bool g_paquet = false;
static IRAM_ATTR void surPaquet() { g_paquet = true; }

Radio& radio() {
    static Radio r;
    return r;
}

bool Radio::demarrer(float freqHz, float debitBd, float ecartHz, float filtreHz) {
    SPI.begin(18, 19, 23, PIN_CS);
    int16_t e = g_puce.begin(freqHz / 1e6f, debitBd / 1000.0f, ecartHz / 1000.0f, filtreHz / 1000.0f, 10, 32);
    if (e == RADIOLIB_ERR_NONE) e = g_puce.setDataShaping(RADIOLIB_SHAPING_0_5);
    if (e == RADIOLIB_ERR_NONE) e = g_puce.setSyncWord(0xD3, 0x91, 0, false, true);  // 30/32 bits
    if (e == RADIOLIB_ERR_NONE) e = g_puce.setPreambleLength(32, 0);
    if (e == RADIOLIB_ERR_NONE) e = g_puce.setCrcFiltering(true);
    if (e == RADIOLIB_ERR_NONE) e = g_puce.variablePacketLengthMode(61);
    if (e != RADIOLIB_ERR_NONE) {
        snprintf(erreur_, sizeof(erreur_), "CC1101 absent ou mal câblé (erreur %d)", e);
        ok_ = false;
        return false;
    }
    // Réglages fins repris de la version ESPHome (gain, correction de fréquence, synchro bits).
    g_puce.ecrire(0x19, 0x16);  // FOCCFG : pré 3K, post K/2, limite BW/4
    g_puce.ecrire(0x1A, 0x6C);  // BSCFG : 2KI, 3KP, KI/2, KP, sans limite
    g_puce.ecrire(0x1B, 0x47);  // AGCCTRL2 : gain DVGA max -1, cible 33 dB
    g_puce.ecrire(0x1C, 0x40);  // AGCCTRL1 : priorité LNA, seuils par défaut
    g_puce.ecrire(0x1D, 0x90);  // AGCCTRL0 : hystérésis moyenne, attente 16, filtre 16
    g_puce.setPacketReceivedAction(surPaquet);
    ok_ = true;
    erreur_[0] = 0;
    ecouter();
    return true;
}

void Radio::ecouter() {
    g_paquet = false;
    g_puce.startReceive();
}

void Radio::boucle() {
    if (!ok_ || !g_paquet) return;
    g_paquet = false;
    // Écart de fréquence du paquet (FREQEST, signé, 26 MHz / 2^14 par unité), avant de vider la FIFO.
    int8_t est = (int8_t)g_puce.lire(0x32);
    size_t n = g_puce.getPacketLength();
    std::vector<uint8_t> p;
    if (n > 0 && n <= 61) {
        p.resize(n);
        int16_t e = g_puce.readData(p.data(), n);
        if (e != RADIOLIB_ERR_NONE) p.clear();  // CRC faux (si le filtre est actif) ou lecture ratée
    } else {
        g_puce.finishReceive();
    }
    float rssi = g_puce.getRSSI();
    uint8_t lqi = g_puce.getLQI();
    ecouter();
    if (!p.empty() && recu_) recu_(p, est * (26e6f / 16384.0f), rssi, lqi);
}

bool Radio::emettre(const std::vector<uint8_t>& trame) {
    if (!ok_ || trame.empty() || trame.size() > 61) return false;
    int16_t e = g_puce.startTransmit(trame.data(), trame.size());
    if (e == RADIOLIB_ERR_NONE) {
        // Fin d'émission : la puce revient au repos (MARCSTATE 01). GDO2 n'est pas câblé, on lit l'état.
        uint32_t t0 = millis();
        while ((g_puce.lire(0x35) & 0x1F) != 0x01 && millis() - t0 < 60) delayMicroseconds(200);
        e = g_puce.finishTransmit();
    }
    ecouter();
    if (e != RADIOLIB_ERR_NONE) snprintf(erreur_, sizeof(erreur_), "émission impossible (erreur %d)", e);
    return e == RADIOLIB_ERR_NONE;
}

void Radio::reglerFrequence(float hz) {
    if (!ok_) return;
    g_puce.setFrequency(hz / 1e6f);
    ecouter();
}

void Radio::reglerModulation(float debitBd, float ecartHz) {
    if (!ok_) return;
    g_puce.setBitRate(debitBd / 1000.0f);
    g_puce.setFrequencyDeviation(ecartHz / 1000.0f);
    g_puce.setRxBandwidth(203.0f);
    ecouter();
}

void Radio::filtreCrc(bool actif) {
    if (!ok_) return;
    g_puce.standby();
    g_puce.setCrcFiltering(actif);
    ecouter();
}

}  // namespace lvi
