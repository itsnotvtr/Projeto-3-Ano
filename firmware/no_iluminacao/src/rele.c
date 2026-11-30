#include "rele.h"

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

#define RELE_PIN 14

static const struct device *gpio0_dev;

/* Segundos de relé ainda ligados pela lógica automática (presença + escuro). */
static int tempo_rele_ativo;

void rele_init(void)
{
    gpio0_dev = DEVICE_DT_GET(DT_NODELABEL(gpio0));
    printk("RELE    : %s\n", device_is_ready(gpio0_dev) ? "pronto" : "FALHOU");

    if (device_is_ready(gpio0_dev)) {
        gpio_pin_configure(gpio0_dev, RELE_PIN, GPIO_OUTPUT | GPIO_ACTIVE_HIGH);
        rele_set(false); /* Inicia desligado */
    }
}

void rele_set(bool ligado)
{
    gpio_pin_set(gpio0_dev, RELE_PIN, ligado ? 1 : 0);
}

void rele_logica(int presenca, int luminosidade, int periodo_s)
{
    if (presenca && (tempo_rele_ativo > 0 || luminosidade <= CONFIG_APP_LUX_LIMIAR)) {
        rele_set(true);
        tempo_rele_ativo = CONFIG_APP_TEMPO_RELE_S;
        printk("LOGICA  : Relé LIGADO (Motivo: Presenca + Escuro)\n");
    } else if (tempo_rele_ativo > 0) {
        tempo_rele_ativo -= periodo_s;
        if (tempo_rele_ativo <= 0) {
            rele_set(false);
            tempo_rele_ativo = 0;
            printk("LOGICA  : Relé DESLIGADO (Motivo: Tempo esgotado)\n");
        } else {
            printk("LOGICA  : Relé LIGADO (Tempo restante: %ds)\n", tempo_rele_ativo);
        }
    } else {
        rele_set(false);
        printk("LOGICA  : Relé aguardando...\n");
    }
}

bool rele_automatico_ativo(void)
{
    /* Estado vem da lógica, não de gpio_pin_get(): o pino está só como SAÍDA
     * (buffer de entrada desligado), então a leitura volta sempre 0. */
    return tempo_rele_ativo > 0;
}
