// Radiateurs LVI : le module ESP32 + CC1101 remplace la télécommande des récepteurs Deco/Delta.
// Socle commun (réseau, application, mise à jour, Home Assistant, météo, journal) : fquillerier/esp32-socle.
#include <Socle.h>

#include "cle_publique.h"
#include "radiateurs.h"
#include "version.h"

#ifdef LVI_LEGERE
#include "webui_leger.h"  // généré par la CI (outils/assembler.py du socle, web/leger.html)
static const bool LEGERE = true;
#else
#include "webui.h"  // généré par la CI (outils/assembler.py du socle, web/appareil.html)
static const bool LEGERE = false;
#endif

static const socle::Identite ID = {"lvi",  "Chauffage maison", LVI_VERSION, "fquillerier/lvi-radiateurs", "LVI-Setup",
                                   LEGERE, LVI_CLE_PUBLIQUE};

void setup() {
    socle::demarrer(ID, "1.0.0", WEBUI_GZ, sizeof(WEBUI_GZ));
    lvi::radiateurs().demarrer(LEGERE);
}

void loop() {
    socle::boucle();
    lvi::radiateurs().boucle();
}
