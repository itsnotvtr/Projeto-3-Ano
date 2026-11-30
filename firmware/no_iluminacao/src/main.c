#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/sys/printk.h>
#include <zephyr/net/socket.h>
#include <zephyr/net/mqtt.h>
#include <zephyr/random/random.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/net/net_mgmt.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ====================================================== */
/* CONFIGURAÇÕES DE REDE E THINGSBOARD                    */
/* ====================================================== */
/* IP do PC que roda o ThingsBoard. Vem do DHCP e pode mudar: confira com
 * `ip -4 addr` no PC (ou reserve um IP fixo no roteador). */
#ifndef BROKER_IP
#define BROKER_IP          "<IP_DO_BROKER>"
#endif
#ifndef BROKER_PORT
#define BROKER_PORT        1883
#endif
/* Cada placa precisa de token e client_id proprios (dois clientes MQTT com o
 * mesmo client_id derrubam um ao outro). Troque no build com
 * -DTHINGSBOARD_TOKEN='"..."' -DMQTT_CLIENT_ID='"..."'. */
#ifndef THINGSBOARD_TOKEN
#define THINGSBOARD_TOKEN  "<TOKEN_DO_DISPOSITIVO>"
#endif
#ifndef MQTT_CLIENT_ID
#define MQTT_CLIENT_ID     "ESP32_Lampada_01"
#endif
#define TELEMETRY_TOPIC    "v1/devices/me/telemetry"
#define RPC_REQUEST_FILTER "v1/devices/me/rpc/request/+"
#define RPC_RESPONSE_FMT   "v1/devices/me/rpc/response/%s"
#define WIFI_SSID          "<SSID_WIFI>"
#define WIFI_PASSWORD      "<SENHA_WIFI>"

static uint8_t rx_buffer[256];
static uint8_t tx_buffer[512];
static struct mqtt_client client_ctx;
static struct sockaddr_in broker_addr;
static struct mqtt_utf8 mqtt_user;
static bool mqtt_conectado;

/* ====================================================== */
/* SENSORES E ATUADORES                                   */
/* ====================================================== */
#define PIR_NODE DT_ALIAS(presence_sensor)
static const struct gpio_dt_spec pir_gpio = GPIO_DT_SPEC_GET(PIR_NODE, gpios);

static const struct device *light_dev;
static const struct device *temp_dev;
static const struct device *gpio0_dev;

/* Configuração do Relé via porta GPIO direta no ESP32 */
#define RELE_PIN 14
#define LUMINOSIDADE_LIMITE 100 /* Em lux: se estiver abaixo disso, acende a luz */
#define TEMPO_RELE_SEGUNDOS 30  /* Tempo que o relé ficará ligado após detectar movimento */
#define PERIODO_S 5             /* Período do laço principal */

/* Segundos de relé ainda ligados pela lógica automática (presença + escuro) */
static int tempo_rele_ativo;

/* ====================================================== */
/* TESTE SEQUENCIAL DA LAMPARINA (2 lâmpadas no mesmo relé) */
/* ====================================================== */
/* Ciclo: relé OFF -> mede fundo; relé ON -> mede; relé OFF -> mede fundo.
 * delta = lux_ligado - média dos fundos. Comparado com a referência
 * (delta com as DUAS lâmpadas boas, medido na instalação):
 *   razão >= LIM_OK            -> OK (as duas acendem)
 *   LIM_FALHA_TOTAL <= r < OK  -> PARCIAL (cerca de metade da luz: UMA das
 *                                 lâmpadas não acende; não dá para saber qual,
 *                                 pois as duas dividem o mesmo relé)
 *   razão < LIM_FALHA_TOTAL    -> FALHA_TOTAL (as duas, relé ou fiação) */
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

#ifndef TESTE_NO_BOOT
#define TESTE_NO_BOOT 0  /* 1 = roda um teste ao conectar (só para bancada) */
#endif

struct resultado_teste {
    const char *status;
    double lux_off, lux_on, delta, ratio, ref;
};

static bool rpc_pendente;
static char rpc_id[24];
static double rpc_ref;

/* ====================================================== */
/* MQTT                                                   */
/* ====================================================== */
void wifi_connect(void)
{
    struct net_if *iface = net_if_get_default();
    struct wifi_connect_req_params cnx_params = {
        .ssid        = WIFI_SSID,
        .ssid_length = strlen(WIFI_SSID),
        .psk         = WIFI_PASSWORD,
        .psk_length  = strlen(WIFI_PASSWORD),
        .security    = WIFI_SECURITY_TYPE_PSK,
    };
    printk("Conectando ao Wi-Fi: %s...\n", WIFI_SSID);
    net_mgmt(NET_REQUEST_WIFI_CONNECT, iface, &cnx_params, sizeof(cnx_params));
}

/* Trata um PUBLISH recebido em v1/devices/me/rpc/request/<id>. Só registra
 * o pedido: o teste (~13 s) roda no laço principal, não dentro do callback. */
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
        return;  /* outro método: ignora */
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

void mqtt_setup(void)
{
    mqtt_client_init(&client_ctx);
    broker_addr.sin_family = AF_INET;
    broker_addr.sin_port   = htons(BROKER_PORT);
    zsock_inet_pton(AF_INET, BROKER_IP, &broker_addr.sin_addr);

    client_ctx.broker         = &broker_addr;
    client_ctx.evt_cb         = mqtt_evt_handler;
    client_ctx.client_id.utf8 = (uint8_t *)MQTT_CLIENT_ID;
    client_ctx.client_id.size = strlen(MQTT_CLIENT_ID);

    mqtt_user.utf8       = (uint8_t *)THINGSBOARD_TOKEN;
    mqtt_user.size       = strlen(THINGSBOARD_TOKEN);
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

/* mqtt_connect() abre o proprio socket TCP (usando client_ctx.broker) e
 * envia o CONNECT; depois espera o CONNACK (ate 8 s). Nao crie socket por
 * fora: o CONNACK chega no socket da biblioteca. */
static bool mqtt_conecta(void)
{
    mqtt_conectado = false;
    mqtt_setup();

    int ret = mqtt_connect(&client_ctx);
    if (ret != 0) {
        printk("MQTT: mqtt_connect falhou (codigo %d) - broker %s:%d acessivel?\n",
               ret, BROKER_IP, BROKER_PORT);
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

static int publica_raw(const char *topico, const char *payload)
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

void publish(bool temp_ok, float temperatura, bool lux_ok, int luminosidade, int presenca,
             int rele_status)
{
    static char json[200];
    int n = snprintf(json, sizeof(json), "{");
    /* Sem leitura valida o campo e OMITIDO: publicar 0.00 contaminaria o
     * dataset com uma temperatura falsa. */
    if (temp_ok) {
        n += snprintf(json + n, sizeof(json) - n, "\"temperature\":%.2f,", (double)temperatura);
    }
    /* Idem para o lux: leitura falha => campo omitido, nao "0". */
    if (lux_ok) {
        n += snprintf(json + n, sizeof(json) - n, "\"luminosidade\":%d,", luminosidade);
    }
    snprintf(json + n, sizeof(json) - n, "\"movimento\":%d,\"rele_ligado\":%d}",
             presenca, rele_status);
    publica_raw(TELEMETRY_TOPIC, json);
}

/* ====================================================== */
/* AGUARDA TRATANDO MQTT (keepalive + RPC)                */
/* ====================================================== */
static void espera_ms(int ms)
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
            mqtt_live(&client_ctx);  /* envia o keepalive (PINGREQ) quando preciso */
        } else {
            k_msleep(MIN(resto, 500));
        }
    }
}

/* ====================================================== */
/* TESTE                                                  */
/* ====================================================== */
static void rele_set(bool ligado)
{
    gpio_pin_set(gpio0_dev, RELE_PIN, ligado ? 1 : 0);
}

/* Média de n leituras do BH1750 (lux). false se nenhuma leitura válida. */
static bool media_lux(int n, double *saida)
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
        k_msleep(TESTE_INTERVALO_MS);
    }
    if (ok == 0) {
        return false;
    }
    *saida = soma / ok;
    return true;
}

static struct resultado_teste executa_teste(double ref)
{
    struct resultado_teste r = { .status = "ERRO_SENSOR", .ref = ref };
    double off1, on, off2;

    /* Não acende a luz com alguém na sala nem no meio da lógica automática. */
    if (gpio_pin_get_dt(&pir_gpio) > 0 || tempo_rele_ativo > 0) {
        r.status = "OCUPADO";
        return r;
    }

    printk("TESTE   : medindo fundo (rele OFF)...\n");
    rele_set(false);
    k_msleep(TESTE_SETTLE_OFF_MS);
    if (!media_lux(TESTE_AMOSTRAS, &off1)) {
        return r;
    }

    printk("TESTE   : rele ON...\n");
    rele_set(true);
    k_msleep(TESTE_SETTLE_ON_MS);
    bool ok_on = media_lux(TESTE_AMOSTRAS, &on);

    rele_set(false);
    if (!ok_on) {
        return r;
    }
    k_msleep(TESTE_SETTLE_OFF_MS);
    if (!media_lux(TESTE_AMOSTRAS, &off2)) {
        return r;
    }

    r.lux_off = (off1 + off2) / 2.0;
    r.lux_on = on;
    r.delta = on - r.lux_off;

    double deriva = off1 > off2 ? off1 - off2 : off2 - off1;
    double abs_delta = r.delta < 0 ? -r.delta : r.delta;
    if (deriva > MAX(FUNDO_DERIVA_MIN_LUX, FUNDO_DERIVA_FRACAO * abs_delta)) {
        r.status = "INSTAVEL";  /* luz ambiente mudou durante o teste */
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

/* Roda o teste, responde o RPC (se houver id) e publica o resultado como
 * telemetria (fica no histórico do ThingsBoard mesmo sem coordenador). */
static void roda_teste_e_publica(double ref, const char *id)
{
    struct resultado_teste r = executa_teste(ref);
    char json[200], topico[64];

    printk("TESTE   : %s  fundo=%.1f ligado=%.1f delta=%.1f ref=%.1f razao=%.2f\n",
           r.status, r.lux_off, r.lux_on, r.delta, r.ref, r.ratio);

    if (mqtt_conectado) {
        if (id) {
            snprintf(json, sizeof(json),
                     "{\"status\":\"%s\",\"lux_off\":%.1f,\"lux_on\":%.1f,"
                     "\"delta\":%.1f,\"ref\":%.1f,\"ratio\":%.3f}",
                     r.status, r.lux_off, r.lux_on, r.delta, r.ref, r.ratio);
            snprintf(topico, sizeof(topico), RPC_RESPONSE_FMT, id);
            publica_raw(topico, json);
        }
        snprintf(json, sizeof(json),
                 "{\"teste_status\":\"%s\",\"teste_delta\":%.1f,\"teste_ratio\":%.3f,"
                 "\"teste_lux_off\":%.1f,\"teste_lux_on\":%.1f}",
                 r.status, r.delta, r.ratio, r.lux_off, r.lux_on);
        publica_raw(TELEMETRY_TOPIC, json);
    }
}

/* ====================================================== */
/* DIAGNOSTICO DO I2C                                     */
/* ====================================================== */
/* Lista quem responde no barramento. O BH1750 aparece em 0x23 (ADDR em
 * GND ou solto) ou 0x5C (ADDR em VCC). Nenhum endereco = problema fisico
 * (SDA/SCL, pull-up, alimentacao, solda). */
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

static void diagnostico_i2c(void)
{
    const struct device *i2c = DEVICE_DT_GET(DT_NODELABEL(i2c0));

    if (!device_is_ready(i2c)) {
        printk("I2C     : controlador i2c0 NAO esta pronto\n");
        return;
    }
    printk("I2C     : varrendo 0x08..0x77 (PCB: SCL=GPIO4, SDA=GPIO5)...\n");
    if (varre_i2c(i2c) > 0) {
        return;
    }

    /* Nada respondeu: pode ser um escravo segurando o SDA em nivel baixo
     * (reset no meio de uma transacao). Tenta limpar o barramento e varre
     * de novo antes de culpar a fiacao. */
    int rc = i2c_recover_bus(i2c);
    printk("I2C     : nada respondeu; recuperacao do barramento rc=%d, varrendo de novo...\n", rc);
    if (varre_i2c(i2c) == 0) {
        printk("I2C     : NENHUM dispositivo respondeu - confira fiacao/pull-ups/3V3\n");
    }
}

/* ====================================================== */
/* MAIN                                                   */
/* ====================================================== */
int main(void)
{
    printk("\n==== Estacao IoT (PIR + Temp + Luz + Rele) ====\n");

    light_dev = DEVICE_DT_GET(DT_ALIAS(bh1750_sensor));
    temp_dev  = DEVICE_DT_GET(DT_ALIAS(ds18b20_sensor));
    gpio0_dev = DEVICE_DT_GET(DT_NODELABEL(gpio0));

    printk("[STATUS]\n");
    printk("BH1750  : %s\n", device_is_ready(light_dev) ? "pronto" : "FALHOU");
    printk("DS18B20 : %s\n", device_is_ready(temp_dev)  ? "pronto" : "FALHOU");
    printk("PIR GPIO: %s\n", gpio_is_ready_dt(&pir_gpio) ? "pronto" : "FALHOU");
    printk("RELE    : %s\n", device_is_ready(gpio0_dev) ? "pronto" : "FALHOU");

    /* Configura os GPIOs */
    gpio_pin_configure_dt(&pir_gpio, GPIO_INPUT);
    if (device_is_ready(gpio0_dev)) {
        gpio_pin_configure(gpio0_dev, RELE_PIN, GPIO_OUTPUT | GPIO_ACTIVE_HIGH);
        rele_set(false); /* Inicia desligado */
    }

    diagnostico_i2c();

    wifi_connect();
    k_sleep(K_SECONDS(25));

    if (!mqtt_conecta()) {
        printk("Falha ao conectar ao ThingsBoard! (vai tentar de novo)\n");
    }

#if TESTE_NO_BOOT
    roda_teste_e_publica(0.0, NULL);
#endif

    while (1) {
        printk("\n--- Nova Leitura ---\n");

        if (!mqtt_conectado && !mqtt_conecta()) {
            printk("MQTT: reconexao falhou\n");
        }

        int presenca = gpio_pin_get_dt(&pir_gpio);
        printk("PIR     : %s\n", presenca ? "MOVIMENTO!" : "Sem movimento");

        struct sensor_value lux;
        int luminosidade = 0;
        bool lux_ok = false;
        memset(&lux, 0, sizeof(lux));
        if (!device_is_ready(light_dev)) {
            printk("BH1750  : SEM LEITURA (driver nao pronto)\n");
        } else {
            int rc = sensor_sample_fetch(light_dev);
            if (rc == 0 && sensor_channel_get(light_dev, SENSOR_CHAN_LIGHT, &lux) == 0) {
                luminosidade = lux.val1;
                lux_ok = true;
                printk("BH1750  : %d lux\n", luminosidade);
            } else {
                /* Sem isto a falha aparecia como "0 lux" e parecia escuridao. */
                printk("BH1750  : SEM LEITURA (fetch=%d)\n", rc);
                /* Reescaneia o I2C de tempos em tempos: o scan do boot passa antes
                 * de a serial USB reconectar e nao aparece. */
                static int falhas_lux;
                if (falhas_lux++ % 6 == 0) {
                    diagnostico_i2c();
                }
            }
        }

        struct sensor_value temp;
        float temperatura = 0.0f;
        bool temp_ok = false;
        memset(&temp, 0, sizeof(temp));
        int rc_temp = device_is_ready(temp_dev) ? sensor_sample_fetch(temp_dev) : -ENODEV;
        if (rc_temp == 0) {
            sensor_channel_get(temp_dev, SENSOR_CHAN_AMBIENT_TEMP, &temp);
            temperatura = (float)sensor_value_to_double(&temp);
            temp_ok = true;
        }
        if (temp_ok) {
            printk("DS18B20 : %.2f C\n", (double)temperatura);
        } else {
            printk("DS18B20 : SEM LEITURA (fetch=%d)\n", rc_temp);
        }

        if (presenca && (tempo_rele_ativo > 0 || luminosidade <= LUMINOSIDADE_LIMITE)) {
            rele_set(true);
            tempo_rele_ativo = TEMPO_RELE_SEGUNDOS;
            printk("LOGICA  : Relé LIGADO (Motivo: Presenca + Escuro)\n");
        }
        else if (tempo_rele_ativo > 0) {
            tempo_rele_ativo -= PERIODO_S;
            if (tempo_rele_ativo <= 0) {
                rele_set(false);
                tempo_rele_ativo = 0;
                printk("LOGICA  : Relé DESLIGADO (Motivo: Tempo esgotado)\n");
            } else {
                printk("LOGICA  : Relé LIGADO (Tempo restante: %ds)\n", tempo_rele_ativo);
            }
        }
        else {
            rele_set(false);
            printk("LOGICA  : Relé aguardando...\n");
        }

        /* Estado vem da logica, nao de gpio_pin_get(): o pino esta so como
         * SAIDA (buffer de entrada desligado), entao a leitura volta sempre 0. */
        int rele_status = (tempo_rele_ativo > 0) ? 1 : 0;

        if (mqtt_conectado) {
            publish(temp_ok, temperatura, lux_ok, luminosidade, presenca, rele_status);
        }

        /* Espera o proximo ciclo tratando MQTT; um pedido de teste interrompe. */
        espera_ms(PERIODO_S * 1000);
        if (rpc_pendente) {
            roda_teste_e_publica(rpc_ref, rpc_id);
            rpc_pendente = false;
        }
    }

    return 0;
}
