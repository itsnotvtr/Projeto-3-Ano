#include "rede.h"

#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>
#include <zephyr/net/socket.h>
#include <zephyr/net/mqtt.h>
#include <zephyr/random/random.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/net/net_mgmt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RPC_REQUEST_FILTER "v1/devices/me/rpc/request/+"

static uint8_t rx_buffer[256];
static uint8_t tx_buffer[512];
static struct mqtt_client client_ctx;
static struct sockaddr_in broker_addr;
static struct mqtt_utf8 mqtt_user;
static bool mqtt_conectado;

static bool rpc_pendente;
static char rpc_id[24];
static double rpc_ref;

void rede_wifi_conecta(void)
{
    struct net_if *iface = net_if_get_default();
    struct wifi_connect_req_params cnx_params = {
        .ssid        = CONFIG_APP_WIFI_SSID,
        .ssid_length = strlen(CONFIG_APP_WIFI_SSID),
        .psk         = CONFIG_APP_WIFI_PSK,
        .psk_length  = strlen(CONFIG_APP_WIFI_PSK),
        .security    = WIFI_SECURITY_TYPE_PSK,
    };
    printk("Conectando ao Wi-Fi: %s...\n", CONFIG_APP_WIFI_SSID);
    net_mgmt(NET_REQUEST_WIFI_CONNECT, iface, &cnx_params, sizeof(cnx_params));
}

/* Trata um PUBLISH recebido em v1/devices/me/rpc/request/<id>. Só registra o
 * pedido: o teste (~13 s) roda no laço principal, não dentro do callback. */
static void trata_rpc(struct mqtt_client *client, const struct mqtt_evt *evt)
{
    const struct mqtt_publish_param *p = &evt->param.publish;
    char topico[64], corpo[160];

    size_t nt = MIN(p->message.topic.topic.size, sizeof(topico) - 1);
    memcpy(topico, p->message.topic.topic.utf8, nt);
    topico[nt] = '\0';

    size_t restante = p->message.payload.len;
    size_t lidos = 0;
    while (restante > 0) {
        char lixo[32];
        char *dst = (lidos < sizeof(corpo) - 1) ? corpo + lidos : lixo;
        size_t quer = (lidos < sizeof(corpo) - 1) ? MIN(restante, sizeof(corpo) - 1 - lidos)
                                                  : MIN(restante, sizeof(lixo));
        int r = mqtt_read_publish_payload_blocking(client, dst, quer);
        if (r <= 0) {
            break;
        }
        if (lidos < sizeof(corpo) - 1) {
            lidos += r;
        }
        restante -= r;
    }
    corpo[lidos] = '\0';
    printk("RPC: %s %s\n", topico, corpo);

    if (strncmp(topico, "v1/devices/me/rpc/request/", 26) != 0 || !strstr(corpo, "\"testar\"")) {
        return; /* outro método: ignora */
    }
    if (rpc_pendente) {
        printk("RPC: teste anterior ainda pendente, ignorando\n");
        return;
    }
    strncpy(rpc_id, topico + 26, sizeof(rpc_id) - 1);
    rpc_id[sizeof(rpc_id) - 1] = '\0';

    rpc_ref = 0.0;
    char *k = strstr(corpo, "\"ref\"");
    if (k) {
        char *dois_pontos = strchr(k, ':');
        if (dois_pontos) {
            rpc_ref = strtod(dois_pontos + 1, NULL);
        }
    }
    rpc_pendente = true;
}

static void mqtt_evt_handler(struct mqtt_client *client, const struct mqtt_evt *evt)
{
    switch (evt->type) {
    case MQTT_EVT_CONNACK:
        if (evt->result == 0) {
            mqtt_conectado = true;
            printk("MQTT: CONNACK ok - conectado ao ThingsBoard\n");
        } else {
            printk("MQTT: CONNACK recusado (codigo %d) - confira o token\n", evt->result);
        }
        break;
    case MQTT_EVT_DISCONNECT:
        mqtt_conectado = false;
        printk("MQTT: desconectado (codigo %d)\n", evt->result);
        break;
    case MQTT_EVT_PUBLISH:
        trata_rpc(client, evt);
        break;
    case MQTT_EVT_SUBACK:
        printk("MQTT: SUBACK (assinatura de RPC %s)\n", evt->result == 0 ? "ok" : "recusada");
        break;
    default:
        break;
    }
}

static void mqtt_setup(void)
{
    mqtt_client_init(&client_ctx);
    broker_addr.sin_family = AF_INET;
    broker_addr.sin_port   = htons(CONFIG_APP_BROKER_PORT);
    zsock_inet_pton(AF_INET, CONFIG_APP_BROKER_IP, &broker_addr.sin_addr);

    client_ctx.broker         = &broker_addr;
    client_ctx.evt_cb         = mqtt_evt_handler;
    client_ctx.client_id.utf8 = (uint8_t *)CONFIG_APP_MQTT_CLIENT_ID;
    client_ctx.client_id.size = strlen(CONFIG_APP_MQTT_CLIENT_ID);

    mqtt_user.utf8       = (uint8_t *)CONFIG_APP_TB_TOKEN;
    mqtt_user.size       = strlen(CONFIG_APP_TB_TOKEN);
    client_ctx.user_name = &mqtt_user;
    client_ctx.password  = NULL;

    client_ctx.protocol_version = MQTT_VERSION_3_1_1;
    client_ctx.keepalive        = 30;
    client_ctx.rx_buf           = rx_buffer;
    client_ctx.rx_buf_size      = sizeof(rx_buffer);
    client_ctx.tx_buf           = tx_buffer;
    client_ctx.tx_buf_size      = sizeof(tx_buffer);
    client_ctx.transport.type   = MQTT_TRANSPORT_NON_SECURE;
}

static int mqtt_assina_rpc(void)
{
    struct mqtt_topic topico = {
        .topic = { .utf8 = (uint8_t *)RPC_REQUEST_FILTER, .size = strlen(RPC_REQUEST_FILTER) },
        .qos   = MQTT_QOS_0_AT_MOST_ONCE,
    };
    struct mqtt_subscription_list lista = {
        .list = &topico, .list_count = 1, .message_id = 1,
    };
    return mqtt_subscribe(&client_ctx, &lista);
}

/* mqtt_connect() abre o próprio socket TCP (usando client_ctx.broker) e envia
 * o CONNECT; depois espera o CONNACK (até 8 s). Não crie socket por fora: o
 * CONNACK chega no socket da biblioteca. */
bool rede_mqtt_conecta(void)
{
    mqtt_conectado = false;
    mqtt_setup();

    int ret = mqtt_connect(&client_ctx);
    if (ret != 0) {
        printk("MQTT: mqtt_connect falhou (codigo %d) - broker %s:%d acessivel?\n",
               ret, CONFIG_APP_BROKER_IP, CONFIG_APP_BROKER_PORT);
        mqtt_abort(&client_ctx);
        return false;
    }

    struct zsock_pollfd fds = { .fd = client_ctx.transport.tcp.sock, .events = ZSOCK_POLLIN };
    if (zsock_poll(&fds, 1, 8000) > 0) {
        mqtt_input(&client_ctx);
    }
    if (!mqtt_conectado) {
        printk("MQTT: sem CONNACK\n");
        mqtt_abort(&client_ctx);
        return false;
    }

    ret = mqtt_assina_rpc();
    if (ret != 0) {
        printk("MQTT: falha ao assinar RPC (codigo %d)\n", ret);
    }
    return true;
}

bool rede_mqtt_conectado(void)
{
    return mqtt_conectado;
}

int rede_publica(const char *topico, const char *payload)
{
    struct mqtt_publish_param param = {0};
    param.message.topic.qos        = MQTT_QOS_0_AT_MOST_ONCE;
    param.message.topic.topic.utf8 = (const uint8_t *)topico;
    param.message.topic.topic.size = strlen(topico);
    param.message.payload.data     = (uint8_t *)payload;
    param.message.payload.len      = strlen(payload);
    param.message_id               = sys_rand32_get();

    int ret = mqtt_publish(&client_ctx, &param);
    if (ret == 0) {
        printk("-> ENVIADO [%s]: %s\n", topico, payload);
    } else {
        printk("-> ERRO MQTT (codigo %d)\n", ret);
    }
    return ret;
}

void rede_publica_telemetria(bool temp_ok, float temperatura, bool lux_ok, int luminosidade,
                             int presenca, int rele_status)
{
    static char json[200];
    int n = snprintf(json, sizeof(json), "{");

    /* Sem leitura válida o campo é OMITIDO: publicar 0.00 seria um valor falso. */
    if (temp_ok) {
        n += snprintf(json + n, sizeof(json) - n, "\"temperature\":%.2f,", (double)temperatura);
    }
    if (lux_ok) {
        n += snprintf(json + n, sizeof(json) - n, "\"luminosidade\":%d,", luminosidade);
    }
    snprintf(json + n, sizeof(json) - n, "\"movimento\":%d,\"rele_ligado\":%d}",
             presenca, rele_status);
    rede_publica(TELEMETRY_TOPIC, json);
}

void rede_espera_ms(int ms)
{
    int64_t fim = k_uptime_get() + ms;

    while (!rpc_pendente) {
        int resto = (int)(fim - k_uptime_get());
        if (resto <= 0) {
            break;
        }
        if (mqtt_conectado) {
            struct zsock_pollfd fds = { .fd = client_ctx.transport.tcp.sock,
                                        .events = ZSOCK_POLLIN };
            if (zsock_poll(&fds, 1, MIN(resto, 500)) > 0) {
                mqtt_input(&client_ctx);
            }
            mqtt_live(&client_ctx); /* envia o keepalive (PINGREQ) quando preciso */
        } else {
            k_msleep(MIN(resto, 500));
        }
    }
}

bool rede_rpc_pendente(void)
{
    return rpc_pendente;
}

const char *rede_rpc_id(void)
{
    return rpc_id;
}

double rede_rpc_ref(void)
{
    return rpc_ref;
}

void rede_rpc_concluido(void)
{
    rpc_pendente = false;
}
