#include "diagnostico.h"

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/sys/printk.h>

static int varre_i2c(const struct device *i2c)
{
    int achados = 0;

    for (uint16_t addr = 0x08; addr <= 0x77; addr++) {
        uint8_t b;
        if (i2c_read(i2c, &b, 1, addr) == 0) {
            printk("I2C     : dispositivo em 0x%02x%s\n", addr,
                   (addr == 0x23 || addr == 0x5C) ? "  <- BH1750" : "");
            achados++;
        }
    }
    return achados;
}

void diagnostico_i2c(void)
{
    const struct device *i2c = DEVICE_DT_GET(DT_NODELABEL(i2c0));

    if (!device_is_ready(i2c)) {
        printk("I2C     : controlador i2c0 NAO esta pronto\n");
        return;
    }
    printk("I2C     : varrendo 0x08..0x77...\n");
    if (varre_i2c(i2c) > 0) {
        return;
    }

    /* Nada respondeu: pode ser um escravo segurando o SDA em nível baixo
     * (reset no meio de uma transação). Tenta limpar o barramento e varre de
     * novo antes de culpar a fiação. */
    int rc = i2c_recover_bus(i2c);
    printk("I2C     : nada respondeu; recuperacao do barramento rc=%d, varrendo de novo...\n", rc);
    if (varre_i2c(i2c) == 0) {
        printk("I2C     : NENHUM dispositivo respondeu - confira fiacao/pull-ups/3V3\n");
    }
}
