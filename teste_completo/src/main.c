#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/sys/printk.h>
#include <zephyr/net/socket.h>
#include <zephyr/net/mqtt.h>
#include <zephyr/random/random.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/net/net_mgmt.h>
#include <stdio.h>
#include <string.h>

/* ====================================================== */
/* CONFIGURAÇÕES DE REDE E THINGSBOARD                    */
/* ====================================================== */
#define BROKER_IP          "10.10.115.126"
#define BROKER_PORT        1883
#define THINGSBOARD_TOKEN  "<TOKEN_DO_DISPOSITIVO>"
#define TELEMETRY_TOPIC    "v1/devices/me/telemetry"
#define WIFI_SSID          "GD03"
#define WIFI_PASSWORD      "<SENHA_WIFI>"

static uint8_t rx_buffer[256];
static uint8_t tx_buffer[256];
static struct mqtt_client client_ctx;
static struct sockaddr_in broker_addr;
static struct mqtt_utf8 mqtt_user;

/* ====================================================== */
/* SENSORES                                               */
/* ====================================================== */
#define PIR_NODE DT_ALIAS(presence_sensor)
static const struct gpio_dt_spec pir_gpio = GPIO_DT_SPEC_GET(PIR_NODE, gpios);

int read_pzem_data(const struct device *uart_dev, float *v, float *i, float *p, float *e, float *f, float *pf)
{
    static uint8_t request_cmd[] = {0x01, 0x04, 0x00, 0x00, 0x00, 0x0A, 0x70, 0x0D};
    static uint8_t reply_buf[25];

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

void mqtt_setup(void)
{
    mqtt_client_init(&client_ctx);
    broker_addr.sin_family = AF_INET;
    broker_addr.sin_port   = htons(BROKER_PORT);
    zsock_inet_pton(AF_INET, BROKER_IP, &broker_addr.sin_addr);

    client_ctx.broker         = &broker_addr;
    client_ctx.client_id.utf8 = (uint8_t *)"ESP32_Zephyr";
    client_ctx.client_id.size = strlen("ESP32_Zephyr");

    mqtt_user.utf8       = (uint8_t *)THINGSBOARD_TOKEN;
    mqtt_user.size       = strlen(THINGSBOARD_TOKEN);
    client_ctx.user_name = &mqtt_user;
    client_ctx.password  = NULL;

    client_ctx.protocol_version = MQTT_VERSION_3_1_1;
    client_ctx.rx_buf           = rx_buffer;
    client_ctx.rx_buf_size      = sizeof(rx_buffer);
    client_ctx.tx_buf           = tx_buffer;
    client_ctx.tx_buf_size      = sizeof(tx_buffer);
}

void publish(struct mqtt_client *client, float temperatura, int luminosidade,
             float tensao, float corrente, float potencia, float energia,
             float frequencia, float fp, int presenca)
{
    static char json[300];
    snprintf(json, sizeof(json),
             "{\"temperature\":%.2f,\"luminosidade\":%d,"
             "\"tensao\":%.1f,\"corrente\":%.3f,\"potencia\":%.1f,"
             "\"energia\":%.3f,\"frequencia\":%.1f,\"fator_potencia\":%.2f,"
             "\"movimento\":%d}",
             (double)temperatura, luminosidade,
             (double)tensao, (double)corrente, (double)potencia,
             (double)energia, (double)frequencia, (double)fp,
             presenca);

    struct mqtt_publish_param param = {0};
    param.message.topic.qos        = MQTT_QOS_0_AT_MOST_ONCE;
    param.message.topic.topic.utf8 = (uint8_t *)TELEMETRY_TOPIC;
    param.message.topic.topic.size = strlen(TELEMETRY_TOPIC);
    param.message.payload.data     = (uint8_t *)json;
    param.message.payload.len      = strlen(json);
    param.message_id               = sys_rand32_get();

    int ret = mqtt_publish(client, &param);
    if (ret == 0) {
        printk("-> ENVIADO: %s\n", json);
    } else {
        printk("-> ERRO MQTT (codigo %d)\n", ret);
    }
}

/* ====================================================== */
/* MAIN                                                   */
/* ====================================================== */
int main(void)
{
    printk("\n==== Estacao IoT Completa ====\n");

    const struct device *light_dev = DEVICE_DT_GET(DT_ALIAS(bh1750_sensor));
    const struct device *temp_dev  = DEVICE_DT_GET(DT_ALIAS(ds18b20_sensor));
    const struct device *uart_dev  = DEVICE_DT_GET(DT_ALIAS(pzem_uart));

    printk("[STATUS]\n");
    printk("BH1750  : %s\n", device_is_ready(light_dev) ? "pronto" : "FALHOU");
    printk("DS18B20 : %s\n", device_is_ready(temp_dev)  ? "pronto" : "FALHOU");
    printk("UART1   : %s\n", device_is_ready(uart_dev)  ? "pronto" : "FALHOU");
    printk("PIR GPIO: %s\n", gpio_is_ready_dt(&pir_gpio) ? "pronto" : "FALHOU");

    gpio_pin_configure_dt(&pir_gpio, GPIO_INPUT);

    wifi_connect();
    k_sleep(K_SECONDS(25));

    mqtt_setup();
    int sock = zsock_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    zsock_connect(sock, (struct sockaddr *)&broker_addr, sizeof(broker_addr));
    client_ctx.transport.type        = MQTT_TRANSPORT_NON_SECURE;
    client_ctx.transport.tcp.sock    = sock;

    if (mqtt_connect(&client_ctx) != 0) {
        printk("Falha ao conectar ao ThingsBoard!\n");
    } else {
        printk("Conectado ao ThingsBoard!\n");
    }

    while (1) {
        printk("\n--- Nova Leitura ---\n");
        mqtt_input(&client_ctx);

        int presenca = gpio_pin_get_dt(&pir_gpio);
        printk("PIR     : %s\n", presenca ? "MOVIMENTO!" : "Sem movimento");

        struct sensor_value lux;
        int luminosidade = 0;
        memset(&lux, 0, sizeof(lux));
        if (device_is_ready(light_dev) && sensor_sample_fetch(light_dev) == 0) {
            sensor_channel_get(light_dev, SENSOR_CHAN_LIGHT, &lux);
            luminosidade = lux.val1;
        }
        printk("BH1750  : %d lux\n", luminosidade);

        struct sensor_value temp;
        static float temperatura;
        memset(&temp, 0, sizeof(temp));
        memset(&temperatura, 0, sizeof(temperatura));
        if (device_is_ready(temp_dev) && sensor_sample_fetch(temp_dev) == 0) {
            sensor_channel_get(temp_dev, SENSOR_CHAN_AMBIENT_TEMP, &temp);
            temperatura = (float)sensor_value_to_double(&temp);
        }
        printk("DS18B20 : %.2f C\n", (double)temperatura);

        static float v, i, p, e, f, pf;
        memset(&v, 0, sizeof(v));
        memset(&i, 0, sizeof(i));
        memset(&p, 0, sizeof(p));
        memset(&e, 0, sizeof(e));
        memset(&f, 0, sizeof(f));
        memset(&pf, 0, sizeof(pf));
        if (device_is_ready(uart_dev) && read_pzem_data(uart_dev, &v, &i, &p, &e, &f, &pf) == 0) {
            printk("PZEM    : %.1fV | %.3fA | %.1fW | %.3fkWh | %.1fHz | FP=%.2f\n",
                   (double)v, (double)i, (double)p, (double)e, (double)f, (double)pf);
        } else {
            printk("PZEM    : erro de leitura\n");
        }

        publish(&client_ctx, temperatura, luminosidade, v, i, p, e, f, pf, presenca);

        k_sleep(K_SECONDS(5));
    }

    return 0;
}
