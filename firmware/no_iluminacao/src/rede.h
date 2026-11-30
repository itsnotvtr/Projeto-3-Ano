/* Wi-Fi, MQTT (ThingsBoard) e pedidos de teste recebidos por RPC. */
#ifndef REDE_H
#define REDE_H

#include <stdbool.h>

/* Pede a conexão à rede CONFIG_APP_WIFI_SSID (só no boot). */
void rede_wifi_conecta(void);

/* Conecta ao broker, espera o CONNACK e assina os tópicos de RPC. */
bool rede_mqtt_conecta(void);

/* true se a sessão MQTT está ativa. */
bool rede_mqtt_conectado(void);

/* Publica um payload em um tópico (QoS 0). Retorna 0 se enviou. */
int rede_publica(const char *topico, const char *payload);

/* Publica a telemetria do ciclo. Campos sem leitura válida são omitidos. */
void rede_publica_telemetria(bool temp_ok, float temperatura, bool lux_ok, int luminosidade,
                             int presenca, int rele_status);

/* Espera ms milissegundos tratando o MQTT (keepalive e RPC). Volta antes se
 * chegar um pedido de teste. */
void rede_espera_ms(int ms);

/* Pedido de teste de lâmpada recebido por RPC ("testar"). */
bool rede_rpc_pendente(void);
const char *rede_rpc_id(void);
double rede_rpc_ref(void);
void rede_rpc_concluido(void);

#define TELEMETRY_TOPIC  "v1/devices/me/telemetry"
#define RPC_RESPONSE_FMT "v1/devices/me/rpc/response/%s"

#endif /* REDE_H */
