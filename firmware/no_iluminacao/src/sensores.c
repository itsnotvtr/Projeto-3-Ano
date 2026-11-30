#include "sensores.h"
#include "diagnostico.h"

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>
#include <errno.h>
#include <string.h>

#define PIR_NODE DT_ALIAS(presence_sensor)
static const struct gpio_dt_spec pir_gpio = GPIO_DT_SPEC_GET(PIR_NODE, gpios);

static const struct device *light_dev;
static const struct device *temp_dev;

void sensores_init(void)
{
    light_dev = DEVICE_DT_GET(DT_ALIAS(bh1750_sensor));
    temp_dev  = DEVICE_DT_GET(DT_ALIAS(ds18b20_sensor));

    printk("BH1750  : %s\n", device_is_ready(light_dev) ? "pronto" : "FALHOU");
    printk("DS18B20 : %s\n", device_is_ready(temp_dev)  ? "pronto" : "FALHOU");
    printk("PIR GPIO: %s\n", gpio_is_ready_dt(&pir_gpio) ? "pronto" : "FALHOU");

    gpio_pin_configure_dt(&pir_gpio, GPIO_INPUT);
}

int sensores_presenca(void)
{
    return gpio_pin_get_dt(&pir_gpio);
}

bool sensores_le_lux(int *lux)
{
    struct sensor_value v;

    memset(&v, 0, sizeof(v));
    if (!device_is_ready(light_dev)) {
        printk("BH1750  : SEM LEITURA (driver nao pronto)\n");
        return false;
    }

    int rc = sensor_sample_fetch(light_dev);
    if (rc == 0 && sensor_channel_get(light_dev, SENSOR_CHAN_LIGHT, &v) == 0) {
        *lux = v.val1;
        printk("BH1750  : %d lux\n", *lux);
        return true;
    }

    /* Sem isto a falha aparecia como "0 lux" e parecia escuridão. */
    printk("BH1750  : SEM LEITURA (fetch=%d)\n", rc);
    /* Reescaneia o I2C de tempos em tempos: o scan do boot passa antes de a
     * serial USB reconectar e não aparece. */
    static int falhas_lux;
    if (falhas_lux++ % 6 == 0) {
        diagnostico_i2c();
    }
    return false;
}

bool sensores_le_temperatura(float *temperatura)
{
    struct sensor_value v;

    memset(&v, 0, sizeof(v));
    int rc = device_is_ready(temp_dev) ? sensor_sample_fetch(temp_dev) : -ENODEV;
    if (rc != 0) {
        printk("DS18B20 : SEM LEITURA (fetch=%d)\n", rc);
        return false;
    }
    sensor_channel_get(temp_dev, SENSOR_CHAN_AMBIENT_TEMP, &v);
    *temperatura = (float)sensor_value_to_double(&v);
    printk("DS18B20 : %.2f C\n", (double)*temperatura);
    return true;
}

bool sensores_media_lux(int n, int intervalo_ms, double *saida)
{
    double soma = 0.0;
    int ok = 0;

    for (int i = 0; i < n; i++) {
        struct sensor_value v;
        if (device_is_ready(light_dev) && sensor_sample_fetch(light_dev) == 0 &&
            sensor_channel_get(light_dev, SENSOR_CHAN_LIGHT, &v) == 0) {
            soma += sensor_value_to_double(&v);
            ok++;
        }
        k_msleep(intervalo_ms);
    }
    if (ok == 0) {
        return false;
    }
    *saida = soma / ok;
    return true;
}
