#include "radio.h"

#include <Arduino.h>
#include <RadioLib.h>
#include <SPI.h>
#include <Socle.h>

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
// Réception dans une tâche à part, réveillée par l'interruption GDO0 : la puce ne garde qu'une trame, il
// faut la lire tout de suite, même quand la boucle est occupée (serveur web, Home Assistant). Les trames
// lues passent par une file ; la boucle les traite. Un verrou protège la puce (émission depuis la boucle).
struct Paquet {
    uint8_t n;
    uint8_t octets[61];
    int8_t est;
    float rssi;
    uint8_t lqi;
};
static SemaphoreHandle_t g_verrou = nullptr;
static QueueHandle_t g_file = nullptr;
static TaskHandle_t g_tache = nullptr;
static IRAM_ATTR void surPaquet() {
    BaseType_t reveil = pdFALSE;
    if (g_tache) vTaskNotifyGiveFromISR(g_tache, &reveil);
    portYIELD_FROM_ISR(reveil);
}
struct Verrou {
    Verrou() { xSemaphoreTake(g_verrou, portMAX_DELAY); }
    ~Verrou() { xSemaphoreGive(g_verrou); }
};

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
    g_verrou = xSemaphoreCreateMutex();
    g_file = xQueueCreate(16, sizeof(Paquet));
    ok_ = true;
    erreur_[0] = 0;
    // Priorité au-dessus de la boucle, sur le même cœur : elle passe devant le serveur web.
    xTaskCreatePinnedToCore(tache, "radio", socle::noyau().production() ? 3072 : 4096, this, 3, &g_tache, 1);
    g_puce.setPacketReceivedAction(surPaquet);
    {
        Verrou v;
        ecouter();
    }
    return true;
}

void Radio::ecouter() { g_puce.startReceive(); }

void Radio::tache(void*) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        Verrou v;
        // Rien dans la FIFO (interruption parasite) : on reste en écoute.
        if ((g_puce.lire(0x3B) & 0x7F) == 0) continue;
        Paquet pk{};
        size_t n = g_puce.getPacketLength();
        bool bon = false;
        if (n > 0 && n <= sizeof(pk.octets)) {
            bon = g_puce.readData(pk.octets, n) == RADIOLIB_ERR_NONE;  // faux : CRC faux (filtre actif)
        } else {
            g_puce.finishReceive();
        }
        // Après la lecture, comme ESPHome : écart de fréquence (FREQEST, signé, 26 MHz / 2^14 par unité).
        pk.est = (int8_t)g_puce.lire(0x32);
        pk.rssi = g_puce.getRSSI();
        pk.lqi = g_puce.getLQI();
        pk.n = (uint8_t)n;
        g_puce.startReceive();
        if (bon) xQueueSend(g_file, &pk, 0);  // file pleine : trame perdue (la boucle est bloquée)
    }
}

void Radio::boucle() {
    if (!ok_) return;
    Paquet pk;
    while (xQueueReceive(g_file, &pk, 0) == pdTRUE) {
        std::vector<uint8_t> p(pk.octets, pk.octets + pk.n);
        if (recu_) recu_(p, pk.est * (26e6f / 16384.0f), pk.rssi, pk.lqi);
    }
}

bool Radio::emettre(const std::vector<uint8_t>& trame) {
    if (!ok_ || trame.empty() || trame.size() > 61) return false;
    Verrou v;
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
    Verrou v;
    g_puce.setFrequency(hz / 1e6f);
    ecouter();
}

bool Radio::reglerPuissance(int8_t dbm) {
    if (!ok_) return false;
    Verrou v;
    g_puce.standby();
    int16_t e = g_puce.setOutputPower(dbm);
    ecouter();
    return e == RADIOLIB_ERR_NONE;
}

void Radio::filtreCrc(bool actif) {
    if (!ok_) return;
    Verrou v;
    g_puce.standby();
    g_puce.setCrcFiltering(actif);
    ecouter();
}

}  // namespace lvi
