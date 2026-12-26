# Radiateurs LVI

Pilotage des radiateurs LVI / Purmo / Finimetal à récepteur Deco/Delta (868 MHz) par un ESP32 et un module
CC1101 : le module remplace la télécommande. Application web (`lvi.local`), Home Assistant par MQTT (chiffré).

Bâti sur le socle commun [`esp32-socle`](https://github.com/fquillerier/esp32-socle) (réseau, application,
mise à jour, Home Assistant, lieu de la météo (lue par le navigateur), journal), épinglé par son commit dans `platformio.ini`.

| Dossier | Contenu |
|---|---|
| `src/protocole` | trames, pièces, historique : code pur, testé sur PC (`test/`) |
| `src/radio.*` | CC1101 par RadioLib (SPI 18/19/23, CS 5, GDO0 4) |
| `src/radiateurs*` | pièces, ordres, maintien de la liaison, appairage, programme, énergie, Home Assistant, API |
| `docs/PROTOCOL.md` | protocole radio (Touch E3, Deco/Delta), en anglais |
| `web/appareil.html` | page de l'appareil, assemblées avec celles du socle par la CI |

Une seule version (`complet`). La CI publie à chaque version sur `main` le
firmware signé, son image d'installation par USB et le manifeste lu par la mise à jour en ligne.

Origine du protocole : composant ESPHome [`jbacklun/esphome-clevertouch-radio`](https://github.com/jbacklun/esphome-clevertouch-radio)
(licence MIT), complété par les captures des télécommandes Deco/Delta. Description : [`docs/PROTOCOL.md`](docs/PROTOCOL.md).
