#include "teste_lampada.h"
#include "sensores.h"
#include "rele.h"
#include "rede.h"

#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>
#include <stdio.h>

#define TESTE_SETTLE_OFF_MS  2000
#define TESTE_SETTLE_ON_MS   3000
#define TESTE_AMOSTRAS       5
#define TESTE_INTERVALO_MS   250
#define LIM_OK               0.80
#define LIM_FALHA_TOTAL      0.15
/* Se o fundo antes e depois do ciclo diferir mais que isto, a luz ambiente
 * mudou durante a medição e o resultado não é confiável. */
#define FUNDO_DERIVA_MIN_LUX 5.0
#define FUNDO_DERIVA_FRACAO  0.30

struct resultado_teste {
    const char *status;
    double lux_off, lux_on, delta, ratio, ref;
};

static struct resultado_teste executa_teste(double ref)
{
    struct resultado_teste r = { .status = "ERRO_SENSOR", .ref = ref };
    double off1, on, off2;

    /* Não acende a luz com alguém na sala nem no meio da lógica automática. */
    if (sensores_presenca() > 0 || rele_automatico_ativo()) {
        r.status = "OCUPADO";
        return r;
    }

    printk("TESTE   : medindo fundo (rele OFF)...\n");
    rele_set(false);
    k_msleep(TESTE_SETTLE_OFF_MS);
    if (!sensores_media_lux(TESTE_AMOSTRAS, TESTE_INTERVALO_MS, &off1)) {
        return r;
    }

    printk("TESTE   : rele ON...\n");
    rele_set(true);
    k_msleep(TESTE_SETTLE_ON_MS);
    bool ok_on = sensores_media_lux(TESTE_AMOSTRAS, TESTE_INTERVALO_MS, &on);

    rele_set(false);
    if (!ok_on) {
        return r;
    }
    k_msleep(TESTE_SETTLE_OFF_MS);
    if (!sensores_media_lux(TESTE_AMOSTRAS, TESTE_INTERVALO_MS, &off2)) {
        return r;
    }

    r.lux_off = (off1 + off2) / 2.0;
    r.lux_on = on;
    r.delta = on - r.lux_off;

    double deriva = off1 > off2 ? off1 - off2 : off2 - off1;
    double abs_delta = r.delta < 0 ? -r.delta : r.delta;
    if (deriva > MAX(FUNDO_DERIVA_MIN_LUX, FUNDO_DERIVA_FRACAO * abs_delta)) {
        r.status = "INSTAVEL"; /* luz ambiente mudou durante o teste */
        return r;
    }

    if (ref <= 0.0) {
        r.status = "SEM_REFERENCIA";
        return r;
    }
    r.ratio = r.delta / ref;
    r.status = r.ratio >= LIM_OK ? "OK" : (r.ratio >= LIM_FALHA_TOTAL ? "PARCIAL" : "FALHA_TOTAL");
    return r;
}

void teste_lampada_roda_e_publica(double ref, const char *id)
{
    struct resultado_teste r = executa_teste(ref);
    char json[200], topico[64];

    printk("TESTE   : %s  fundo=%.1f ligado=%.1f delta=%.1f ref=%.1f razao=%.2f\n",
           r.status, r.lux_off, r.lux_on, r.delta, r.ref, r.ratio);

    if (!rede_mqtt_conectado()) {
        return;
    }
    if (id) {
        snprintf(json, sizeof(json),
                 "{\"status\":\"%s\",\"lux_off\":%.1f,\"lux_on\":%.1f,"
                 "\"delta\":%.1f,\"ref\":%.1f,\"ratio\":%.3f}",
                 r.status, r.lux_off, r.lux_on, r.delta, r.ref, r.ratio);
        snprintf(topico, sizeof(topico), RPC_RESPONSE_FMT, id);
        rede_publica(topico, json);
    }
    snprintf(json, sizeof(json),
             "{\"teste_status\":\"%s\",\"teste_delta\":%.1f,\"teste_ratio\":%.3f,"
             "\"teste_lux_off\":%.1f,\"teste_lux_on\":%.1f}",
             r.status, r.delta, r.ratio, r.lux_off, r.lux_on);
    rede_publica(TELEMETRY_TOPIC, json);
}
