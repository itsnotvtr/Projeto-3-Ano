/*
 * Iluminação Inteligente — Grupo 2
 * Base: firmware "Debuga" (26/10) + lógica de controle ON/OFF pelo relé.
 *
 * Lógica (só relé — liga/desliga):
 *  - DESLIGADO : liga se houver presença E a luz ambiente < LUX_LIGA.
 *  - LIGADO    : desliga se ficar TEMPO_SEM_MOV_S sem movimento,
 *                OU se a luz NATURAL passar de LUX_DESLIGA por um tempo
 *                (ex.: o sol entrou e a lâmpada não é mais necessária).
 *
 *  Problema que isso resolve: com a lâmpada acesa, o BH1750 mede a luz da
 *  própria lâmpada. Por isso, ao ligar, o código mede quanto a lâmpada
 *  acrescenta ("contribuição") e desconta isso para estimar a luz natural.
 *
 *  Proteções do relé: tempo mínimo ligado e tempo mínimo desligado, para ele
 *  não ficar ligando/desligando sem parar (desgaste e pisca-pisca).
 *
 *  Extra (feedback dos professores): se a lâmpada for ligada e a luz não
 *  subir, sinaliza "falha_lampada" na telemetria.
 */

/* 0 = sem rede (teste só no serial), 1 = Wi-Fi + ThingsBoard */
#define USAR_REDE 0

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/sys/printk.h>
#if USAR_REDE
#include <zephyr/net/socket.h>
#include <zephyr/net/mqtt.h>
#include <zephyr/random/random.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/net/net_mgmt.h>
#endif
#include <stdio.h>
#include <string.h>
#include <stdbool.h>

/* ====================================================== */
/* REDE / THINGSBOARD (preencher — tirei as credenciais)  */
/* ====================================================== */
#define BROKER_IP          "<IP_DO_BROKER>"
#define BROKER_PORT        1883
#define THINGSBOARD_TOKEN  "COLOQUE_O_TOKEN_AQUI"
#define TELEMETRY_TOPIC    "v1/devices/me/telemetry"
#define WIFI_SSID          "COLOQUE_O_SSID"
#define WIFI_PASSWORD      "COLOQUE_A_SENHA"

/* ====================================================== */
/* PARÂMETROS (ajustar em teste)                          */
/* ====================================================== */
#define CONTROLE_MS             500   /* período do loop de controle            */
#define PUBLICA_A_CADA          10    /* publica a cada N ciclos (~5 s)          */

#define LUX_LIGA                100   /* abaixo disso + presença -> liga (valor do Debuga) */
#define LUX_DESLIGA             150   /* luz natural acima disso -> pode desligar */
#define CICLOS_CLARO_P_DESLIGAR 20    /* ... por N ciclos seguidos (~10 s)       */

#define TEMPO_SEM_MOV_S         30    /* sem movimento por isso -> desliga (valor do Debuga) */
#define MIN_LIGADO_S            10    /* relé fica no mínimo isso ligado         */
#define MIN_DESLIGADO_S         5     /* relé fica no mínimo isso desligado      */

#define ESPERA_MEDICAO_MS       2000  /* espera a lâmpada estabilizar p/ medir   */
#define MIN_CONTRIB_LUX         2     /* lâmpada ligada acrescentou menos que isso -> falha */

/* ====================================================== */
/* HARDWARE                                               */
/* ====================================================== */
#define PIR_PIN 13

#define RELE_PIN 14
static const struct device *gpio0_dev;

/* ====================================================== */
/* ESTADO                                                 */
/* ====================================================== */
static bool rele_ligado = false;     /* guardado em variável: ler de volta um pino
                                        só-saída pode retornar sempre 0 */
static int  contribuicao_lux = 0;    /* quanto a lâmpada acrescenta no sensor   */
static bool falha_lampada = false;
static int  luz_natural = 0;         /* estimativa: lux medido - contribuição  */

/* ====================================================== */
/* MQTT                                                   */
/* ====================================================== */
#if USAR_REDE
static uint8_t rx_buffer[256];
static uint8_t tx_buffer[256];
static struct mqtt_client client_ctx;
static struct sockaddr_in broker_addr;
static struct mqtt_utf8 mqtt_user;

static void wifi_connect(void)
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

static void mqtt_setup(void)
{
    mqtt_client_init(&client_ctx);
    broker_addr.sin_family = AF_INET;
    broker_addr.sin_port   = htons(BROKER_PORT);
    zsock_inet_pton(AF_INET, BROKER_IP, &broker_addr.sin_addr);

    client_ctx.broker         = &broker_addr;
    client_ctx.client_id.utf8 = (uint8_t *)"ESP32_Zephyr";
    client_ctx.client_id.size = strlen("ESP32_Zephyr");

    mqtt_user.utf8        = (uint8_t *)THINGSBOARD_TOKEN;
    mqtt_user.size        = strlen(THINGSBOARD_TOKEN);
    client_ctx.user_name  = &mqtt_user;
    client_ctx.password   = NULL;

    client_ctx.protocol_version = MQTT_VERSION_3_1_1;
    client_ctx.rx_buf           = rx_buffer;
    client_ctx.rx_buf_size      = sizeof(rx_buffer);
    client_ctx.tx_buf           = tx_buffer;
    client_ctx.tx_buf_size      = sizeof(tx_buffer);
}

static void publish(float temperatura, int luminosidade, int presenca)
{
    static char json[256];
    snprintf(json, sizeof(json),
             "{\"temperature\":%.2f,\"luminosidade\":%d,\"movimento\":%d,"
             "\"rele_ligado\":%d,\"luz_natural\":%d,\"contribuicao_lux\":%d,"
             "\"falha_lampada\":%d}",
             (double)temperatura, luminosidade, presenca,
             rele_ligado ? 1 : 0, luz_natural, contribuicao_lux,
             falha_lampada ? 1 : 0);

    struct mqtt_publish_param param = {0};
    param.message.topic.qos        = MQTT_QOS_0_AT_MOST_ONCE;
    param.message.topic.topic.utf8 = (uint8_t *)TELEMETRY_TOPIC;
    param.message.topic.topic.size = strlen(TELEMETRY_TOPIC);
    param.message.payload.data     = (uint8_t *)json;
    param.message.payload.len      = strlen(json);
    param.message_id               = sys_rand32_get();

    int ret = mqtt_publish(&client_ctx, &param);
    if (ret == 0) {
        printk("-> ENVIADO: %s\n", json);
    } else {
        printk("-> ERRO MQTT (codigo %d)\n", ret);
    }
}

#endif /* USAR_REDE */

/* ====================================================== */
/* RELÉ                                                   */
/* ====================================================== */
static void set_rele(bool ligar, const char *motivo)
{
    if (ligar != rele_ligado && device_is_ready(gpio0_dev)) {
        gpio_pin_set(gpio0_dev, RELE_PIN, ligar ? 1 : 0);
        rele_ligado = ligar;
        printk("RELE    : %s (%s)\n", ligar ? "LIGADO" : "DESLIGADO", motivo);
    }
}

/* ====================================================== */
/* LÓGICA DE CONTROLE (um passo por ciclo)                */
/* ====================================================== */
static void passo_controle(int presenca, int lux)
{
    static int64_t ultimo_mov_ms;
    static int64_t ultima_troca_ms;     /* última vez que o relé mudou */
    static int     lux_antes_de_ligar;
    static bool    medindo_contribuicao;
    static int     ciclos_claro;

    int64_t agora = k_uptime_get();
    int64_t desde_troca = agora - ultima_troca_ms;

    if (presenca) {
        ultimo_mov_ms = agora;
    }

    if (!rele_ligado) {
        luz_natural = lux;               /* lâmpada apagada: tudo é luz natural */

        if (presenca && lux < LUX_LIGA &&
            desde_troca >= (int64_t)MIN_DESLIGADO_S * 1000) {
            lux_antes_de_ligar = lux;
            medindo_contribuicao = true;
            ciclos_claro = 0;
            set_rele(true, "presenca + escuro");
            ultima_troca_ms = agora;
        }
        return;
    }

    /* --- Relé LIGADO --- */

    /* Mede quanto a lâmpada acrescenta, depois que ela estabiliza */
    if (medindo_contribuicao && desde_troca >= ESPERA_MEDICAO_MS) {
        contribuicao_lux = lux - lux_antes_de_ligar;
        if (contribuicao_lux < 0) {
            contribuicao_lux = 0;
        }
        falha_lampada = (contribuicao_lux < MIN_CONTRIB_LUX);
        if (falha_lampada) {
            printk("ALERTA  : relé ligado mas a luz não subiu (+%d lux)\n",
                   contribuicao_lux);
        }
        medindo_contribuicao = false;
    }

    luz_natural = lux - contribuicao_lux;
    if (luz_natural < 0) {
        luz_natural = 0;
    }

    /* Respeita o tempo mínimo ligado */
    if (desde_troca < (int64_t)MIN_LIGADO_S * 1000) {
        return;
    }

    /* 1) Ninguém por perto há TEMPO_SEM_MOV_S -> desliga */
    if (agora - ultimo_mov_ms > (int64_t)TEMPO_SEM_MOV_S * 1000) {
        set_rele(false, "sem movimento");
        ultima_troca_ms = agora;
        return;
    }

    /* 2) Luz natural suficiente por um tempo -> desliga */
    if (!medindo_contribuicao && luz_natural > LUX_DESLIGA) {
        if (++ciclos_claro >= CICLOS_CLARO_P_DESLIGAR) {
            set_rele(false, "luz natural suficiente");
            ultima_troca_ms = agora;
        }
    } else {
        ciclos_claro = 0;
    }
}

/* ====================================================== */
/* MAIN                                                   */
/* ====================================================== */
int main(void)
{
    printk("\n==== Estacao IoT (PIR + Temp + Luz + Rele) ====\n");

    const struct device *light_dev = DEVICE_DT_GET(DT_ALIAS(bh1750_sensor));
    const struct device *temp_dev  = DEVICE_DT_GET(DT_ALIAS(ds18b20_sensor));
    gpio0_dev = DEVICE_DT_GET(DT_NODELABEL(gpio0));

    printk("[STATUS]\n");
    printk("BH1750  : %s\n", device_is_ready(light_dev) ? "pronto" : "FALHOU");
    printk("DS18B20 : %s\n", device_is_ready(temp_dev)  ? "pronto" : "FALHOU");
        printk("RELE    : %s\n", device_is_ready(gpio0_dev) ? "pronto" : "FALHOU");

    /* DIAGNÓSTICO: procura dispositivos no I2C (GPIO4 = SDA, GPIO5 = SCL) */
    const struct device *i2c = DEVICE_DT_GET(DT_NODELABEL(i2c0));
    int achados = 0;
    printk("DIAG I2C: procurando dispositivos em SDA=GPIO4, SCL=GPIO5...\n");
    for (uint8_t a = 0x08; a < 0x78; a++) {
        uint8_t b;
        if (i2c_read(i2c, &b, 1, a) == 0) {
            printk("DIAG I2C: encontrado endereco 0x%02X%s\n", a,
                   (a == 0x23 || a == 0x5C) ? " (BH1750)" : "");
            achados++;
        }
    }
    if (achados == 0) {
        printk("DIAG I2C: NENHUM dispositivo respondeu -> problema de fiacao (SDA/SCL/VCC/GND)\n");
    }

    if (device_is_ready(gpio0_dev)) {
        gpio_pin_configure(gpio0_dev, PIR_PIN, GPIO_INPUT);
        gpio_pin_configure(gpio0_dev, RELE_PIN, GPIO_OUTPUT_INACTIVE);
    }

#if USAR_REDE
    wifi_connect();
    k_sleep(K_SECONDS(25));

    mqtt_setup();
    int sock = zsock_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    zsock_connect(sock, (struct sockaddr *)&broker_addr, sizeof(broker_addr));
    client_ctx.transport.type     = MQTT_TRANSPORT_NON_SECURE;
    client_ctx.transport.tcp.sock = sock;

    if (mqtt_connect(&client_ctx) != 0) {
        printk("Falha ao conectar ao ThingsBoard!\n");
    } else {
        printk("Conectado ao ThingsBoard!\n");
    }
#else
    printk("Modo TESTE: sem Wi-Fi/ThingsBoard, so serial.\n");
#endif

    int ciclo = 0;
    float temperatura = 0.0f;

    while (1) {
        int64_t t0 = k_uptime_get();

#if USAR_REDE
        mqtt_input(&client_ctx);
        mqtt_live(&client_ctx);
#endif

        int presenca = gpio_pin_get(gpio0_dev, PIR_PIN);

        int luminosidade = 0;
        struct sensor_value lux = {0};
        static int erro_lux_ant = 999;
        int erro_lux = device_is_ready(light_dev) ? sensor_sample_fetch(light_dev) : -19;
        if (erro_lux == 0) {
            sensor_channel_get(light_dev, SENSOR_CHAN_LIGHT, &lux);
            luminosidade = lux.val1;
        }
        if (erro_lux != erro_lux_ant) {
            printk("DIAG BH1750: leitura retornou %d (0 = ok)\n", erro_lux);
            erro_lux_ant = erro_lux;
        }

        passo_controle(presenca, luminosidade);

        if (++ciclo >= PUBLICA_A_CADA) {
            ciclo = 0;

            /* DS18B20 leva ~750 ms por conversão: lê só na hora de publicar */
            struct sensor_value temp = {0};
            if (device_is_ready(temp_dev) && sensor_sample_fetch(temp_dev) == 0) {
                sensor_channel_get(temp_dev, SENSOR_CHAN_AMBIENT_TEMP, &temp);
                temperatura = (float)sensor_value_to_double(&temp);
            }

            printk("\nPIR=%d lux=%d natural=%d rele=%d T=%.2fC falha=%d\n",
                   presenca, luminosidade, luz_natural, rele_ligado,
                   (double)temperatura, falha_lampada);
#if USAR_REDE
            publish(temperatura, luminosidade, presenca);
#endif
        }

        /* Mantém o período do loop mesmo com o tempo de leitura dos sensores */
        int64_t gasto = k_uptime_get() - t0;
        if (gasto < CONTROLE_MS) {
            k_sleep(K_MSEC(CONTROLE_MS - gasto));
        }
    }

    return 0;
}
