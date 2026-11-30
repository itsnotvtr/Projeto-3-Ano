/* Nó de iluminação inteligente — ESP32-S3 + Zephyr.
 *
 * A cada PERIODO_S segundos: lê presença, luz e temperatura, aplica a lógica
 * do relé e publica a telemetria no ThingsBoard. Entre os ciclos, atende o
 * MQTT e roda o teste de lâmpada quando chega o comando RPC "testar".
 *
 * Módulos: sensores, rele, rede (Wi-Fi/MQTT/RPC), teste_lampada, diagnostico.
 * Credenciais e parâmetros: Kconfig do app + credenciais_<placa>.conf. */
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include "sensores.h"
#include "rele.h"
#include "rede.h"
#include "teste_lampada.h"
#include "diagnostico.h"

#define PERIODO_S 5 /* Período do laço principal (s) */

int main(void)
{
    printk("\n==== Estacao IoT (PIR + Temp + Luz + Rele) ====\n");
    printk("[STATUS]\n");

    sensores_init();
    rele_init();
    diagnostico_i2c();

    rede_wifi_conecta();
    k_sleep(K_SECONDS(25));

    if (!rede_mqtt_conecta()) {
        printk("Falha ao conectar ao ThingsBoard! (vai tentar de novo)\n");
    }

#if defined(CONFIG_APP_TESTE_NO_BOOT)
    teste_lampada_roda_e_publica(0.0, NULL);
#endif

    while (1) {
        printk("\n--- Nova Leitura ---\n");

        if (!rede_mqtt_conectado() && !rede_mqtt_conecta()) {
            printk("MQTT: reconexao falhou\n");
        }

        int presenca = sensores_presenca();
        printk("PIR     : %s\n", presenca ? "MOVIMENTO!" : "Sem movimento");

        /* Sem leitura de luz, luminosidade fica 0 (tratado como escuro). */
        int luminosidade = 0;
        bool lux_ok = sensores_le_lux(&luminosidade);

        float temperatura = 0.0f;
        bool temp_ok = sensores_le_temperatura(&temperatura);

        rele_logica(presenca, luminosidade, PERIODO_S);

        if (rede_mqtt_conectado()) {
            rede_publica_telemetria(temp_ok, temperatura, lux_ok, luminosidade, presenca,
                                    rele_automatico_ativo() ? 1 : 0);
        }

        /* Espera o próximo ciclo tratando MQTT; um pedido de teste interrompe. */
        rede_espera_ms(PERIODO_S * 1000);
        if (rede_rpc_pendente()) {
            teste_lampada_roda_e_publica(rede_rpc_ref(), rede_rpc_id());
            rede_rpc_concluido();
        }
    }

    return 0;
}
