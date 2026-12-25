// Mode production : réserve du Wi-Fi limitée. Par défaut, il peut prendre 32 tampons en réception et 32 en émission
// (1,6 Ko chacun), soit une centaine de Ko à l'ouverture d'une connexion. L'éditeur de liens fait passer l'appel
// d'Arduino par ici (-Wl,--wrap=esp_wifi_init, platformio.ini) : Arduino ne permet pas de régler l'émission.
#include <Socle.h>
#include <esp_wifi.h>

extern "C" esp_err_t __real_esp_wifi_init(const wifi_init_config_t* config);

extern "C" esp_err_t __wrap_esp_wifi_init(const wifi_init_config_t* config) {
    wifi_init_config_t c = *config;
    if (socle::noyau().production()) c.dynamic_rx_buf_num = c.dynamic_tx_buf_num = 10;
    return __real_esp_wifi_init(&c);
}
