#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/sys/printk.h>

#define PIR_NODE DT_ALIAS(presence_sensor)
static const struct gpio_dt_spec pir_gpio = GPIO_DT_SPEC_GET(PIR_NODE, gpios);

int read_pzem_data(const struct device *uart_dev, float *v, float *i, float *p, float *e, float *f, float *pf)
{
    uint8_t request_cmd[] = {0x01, 0x04, 0x00, 0x00, 0x00, 0x0A, 0x70, 0x0D};
    uint8_t reply_buf[25] = {0};

    unsigned char flush;
    while (uart_poll_in(uart_dev, &flush) == 0);

    for (int idx = 0; idx < sizeof(request_cmd); idx++) {
        uart_poll_out(uart_dev, request_cmd[idx]);
    }

    int bytes_read = 0;
    int timeout = 200;
    while (bytes_read < 25 && timeout > 0) {
        unsigned char c;
        if (uart_poll_in(uart_dev, &c) == 0) {
            reply_buf[bytes_read++] = c;
        } else {
            k_msleep(2);
            timeout -= 2;
        }
    }

    if (bytes_read < 25) {
        return -1;
    }

    *v  = ((reply_buf[3] << 8) | reply_buf[4]) / 10.0f;
    *i  = (((uint32_t)reply_buf[7] << 24) | ((uint32_t)reply_buf[8] << 16) | ((uint32_t)reply_buf[5] << 8) | reply_buf[6]) / 1000.0f;
    *p  = (((uint32_t)reply_buf[11] << 24) | ((uint32_t)reply_buf[12] << 16) | ((uint32_t)reply_buf[9] << 8) | reply_buf[10]) / 10.0f;
    *e  = (((uint32_t)reply_buf[15] << 24) | ((uint32_t)reply_buf[16] << 16) | ((uint32_t)reply_buf[13] << 8) | reply_buf[14]) / 1000.0f;
    *f  = ((reply_buf[17] << 8) | reply_buf[18]) / 10.0f;
    *pf = ((reply_buf[19] << 8) | reply_buf[20]) / 100.0f;

    return 0;
}

int main(void)
{
    printk("\n========================================\n");
    printk("   DIAGNOSTICO DE SENSORES (sem Wi-Fi)  \n");
    printk("========================================\n");

    const struct device *light_dev = DEVICE_DT_GET(DT_ALIAS(bh1750_sensor));
    const struct device *temp_dev  = DEVICE_DT_GET(DT_ALIAS(ds18b20_sensor));
    const struct device *uart_dev  = DEVICE_DT_GET(DT_ALIAS(pzem_uart));

    /* --- Verifica se cada dispositivo está pronto --- */
    printk("\n[STATUS DOS DISPOSITIVOS]\n");
    printk("BH1750  : %s\n", device_is_ready(light_dev) ? "PRONTO" : "FALHOU");
    printk("DS18B20 : %s\n", device_is_ready(temp_dev)  ? "PRONTO" : "FALHOU");
    printk("UART1   : %s\n", device_is_ready(uart_dev)  ? "PRONTO" : "FALHOU");
    printk("PIR GPIO: %s\n", gpio_is_ready_dt(&pir_gpio) ? "PRONTO" : "FALHOU");

    if (!gpio_is_ready_dt(&pir_gpio)) {
        printk("ERRO FATAL: GPIO do PIR com falha. Abortando.\n");
        return 0;
    }
    gpio_pin_configure_dt(&pir_gpio, GPIO_INPUT);

    printk("\n[LEITURAS A CADA 2 SEGUNDOS]\n");

    while (1) {
        printk("\n--- Leitura ---\n");

        /* PIR */
        int presenca = gpio_pin_get_dt(&pir_gpio);
        printk("PIR      : %s\n", presenca ? "MOVIMENTO!" : "Sem movimento");

        /* BH1750 */
        if (device_is_ready(light_dev)) {
            int rc = sensor_sample_fetch(light_dev);
            if (rc == 0) {
                struct sensor_value lux;
                sensor_channel_get(light_dev, SENSOR_CHAN_LIGHT, &lux);
                printk("BH1750   : %d lux\n", lux.val1);
            } else {
                printk("BH1750   : ERRO no fetch (rc=%d)\n", rc);
            }
        } else {
            printk("BH1750   : dispositivo nao pronto\n");
        }

        /* DS18B20 */
        if (device_is_ready(temp_dev)) {
            int rc = sensor_sample_fetch(temp_dev);
            if (rc == 0) {
                struct sensor_value temp;
                sensor_channel_get(temp_dev, SENSOR_CHAN_AMBIENT_TEMP, &temp);
                printk("DS18B20  : %d.%02d C\n", temp.val1, temp.val2 / 10000);
            } else {
                printk("DS18B20  : ERRO no fetch (rc=%d)\n", rc);
            }
        } else {
            printk("DS18B20  : dispositivo nao pronto\n");
        }

        /* PZEM-004T */
        if (device_is_ready(uart_dev)) {
            float v, i, p, e, f, pf;
            int rc = read_pzem_data(uart_dev, &v, &i, &p, &e, &f, &pf);
            if (rc == 0) {
                printk("PZEM     : V=%.1fV | I=%.3fA | P=%.1fW | E=%.3fkWh | F=%.1fHz | FP=%.2f\n",
                       v, i, p, e, f, pf);
            } else {
                printk("PZEM     : ERRO DE LEITURA (timeout ou sem resposta)\n");
            }
        } else {
            printk("PZEM     : dispositivo nao pronto\n");
        }

        k_msleep(2000);
    }

    return 0;
}
