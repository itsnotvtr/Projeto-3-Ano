#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>

static const struct gpio_dt_spec pir = GPIO_DT_SPEC_GET(DT_ALIAS(sensor_pir), gpios);

int main(void) {
    int ret;

    if (!gpio_is_ready_dt(&pir)) {
        printk("Erro: O pino do PIR não está pronto!\n");
        return 0;
    }

    ret = gpio_pin_configure_dt(&pir, GPIO_INPUT);
    if (ret < 0) {
        printk("Erro ao configurar o pino.\n");
        return 0;
    }

    printk("======================================\n");
    printk("   TESTE DO PIR COM ZEPHYR (ESP32-S3) \n");
    printk("======================================\n");
    printk("Aguardando 15 segundos para o sensor estabilizar...\n");
    
    k_msleep(15000); 
    printk("Sensor pronto! Pode se mexer.\n");

    while (1) {
        int estado_pir = gpio_pin_get_dt(&pir);

        if (estado_pir == 1) {
            printk("ALERTA: Movimento Detectado!\n");
        } else {
            printk("... Tudo calmo\n");
        }
        k_msleep(2000); 
    }
    return 0;
}