// Radiateurs LVI : le module ESP32 + CC1101 remplace la télécommande des récepteurs Deco/Delta.
// Socle commun (réseau, application, mise à jour, Home Assistant, météo, journal) : fquillerier/esp32-socle.
#include <Socle.h>

#include "radiateurs.h"
#include "version.h"
#include "webui.h"  // généré par la CI (outils/assembler.py du socle, web/appareil.html)

// Une seule version (depuis la 1.4.4).

static const socle::Identite ID = {
    "lvi", "Chauffage maison", LVI_VERSION, "fquillerier/lvi-radiateurs", "LVI-Setup", nullptr,
    true};  // peut tourner sans ses pages

void setup() {
    // 2.12.4 : première version signée avec la clé du socle, les précédentes seraient refusées en ligne.
    socle::demarrer(ID, "2.12.4", WEBUI_GZ, sizeof(WEBUI_GZ));
    // Mise à jour en cours : ni radio, ni chauffage, ni historique, toute la mémoire pour elle.
    if (!socle::maj().enInstallation()) lvi::radiateurs().demarrer();
}

void loop() {
    socle::boucle();  // l'automate : étapes du socle, puis celles ajoutées par Radiateurs::demarrer()
}
