#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/sys/printk.h>

/* Bibliotecas de Rede */
#include <zephyr/net/socket.h>
#include <zephyr/net/mqtt.h>
#include <zephyr/random/random.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/net/net_mgmt.h>
#include <stdio.h> 
#include <string.h>

/* ====================================================== */
/* CONFIGURAÇÕES DE REDE E THINGSBOARD           */
/* ====================================================== */
#define BROKER_IP "10.10.115.126"
#define BROKER_PORT 1883
#define THINGSBOARD_TOKEN "<TOKEN_DO_DISPOSITIVO>"
#define TELEMETRY_TOPIC "v1/devices/me/telemetry"

#define WIFI_SSID "GD03"
#define WIFI_PASSWORD "<SENHA_WIFI>"

static uint8_t rx_buffer[256];
static uint8_t tx_buffer[256];
static struct mqtt_client client_ctx;
static struct sockaddr_in broker_addr;
static struct mqtt_utf8 mqtt_user;

/* ====================================================== */
/* MAPEAMENTO DOS SENSORES                  */
/* ====================================================== */
#define PIR_NODE DT_ALIAS(presence_sensor)
static const struct gpio_dt_spec pir_gpio = GPIO_DT_SPEC_GET(PIR_NODE, gpios);

/* * ⬇️ COLE A SUA FUNÇÃO read_pzem_data AQUI ABAIXO ⬇️ 
 * Mantive o espaço exato para a função que você já tinha criada para o PZEM!
 */
int read_pzem_data(const struct device *uart_dev, float *v, float *i, float *p, float *e, float *f, float *pf) {
    // ... O SEU CÓDIGO DA UART (request_cmd, uart_poll_in, etc) VAI AQUI DENTRO ...
    return 0; // Remova este return 0 depois de colar o seu código
}
/* ⬆️ FIM DA SUA FUNÇÃO DO PZEM ⬆️ */


/* ====================================================== */
/* FUNÇÕES DE REDE E MQTT                   */
/* ====================================================== */
void wifi_connect(void) {
    struct net_if *iface = net_if_get_default();
    struct wifi_connect_req_params cnx_params = {
        .ssid = WIFI_SSID,
        .ssid_length = strlen(WIFI_SSID),
        .psk = WIFI_PASSWORD,
        .psk_length = strlen(WIFI_PASSWORD),
        .security = WIFI_SECURITY_TYPE_PSK,
    };
    printk("A conectar ao Wi-Fi: %s...\n", WIFI_SSID);
    net_mgmt(NET_REQUEST_WIFI_CONNECT, iface, &cnx_params, sizeof(cnx_params));
}

void mqtt_setup(void) {
    mqtt_client_init(&client_ctx);
    broker_addr.sin_family = AF_INET;
    broker_addr.sin_port = htons(BROKER_PORT);
    zsock_inet_pton(AF_INET, BROKER_IP, &broker_addr.sin_addr);

    client_ctx.broker = &broker_addr;
    client_ctx.client_id.utf8 = (uint8_t *)"ESP32_Zephyr";
    client_ctx.client_id.size = strlen("ESP32_Zephyr");
    
    mqtt_user.utf8 = (uint8_t *)THINGSBOARD_TOKEN;
    mqtt_user.size = strlen(THINGSBOARD_TOKEN);
    client_ctx.user_name = &mqtt_user;
    client_ctx.password = NULL;

    client_ctx.protocol_version = MQTT_VERSION_3_1_1;
    client_ctx.rx_buf = rx_buffer;
    client_ctx.rx_buf_size = sizeof(rx_buffer);
    client_ctx.tx_buf = tx_buffer;
    client_ctx.tx_buf_size = sizeof(tx_buffer);
}

void publish_real_sensor_data(struct mqtt_client *client, float temperatura, int luminosidade, float tensao, float corrente, float potencia, int presenca) {
    char json_string[256];
    
    /* Monta o pacote JSON final com todos os sensores reais! */
    snprintf(json_string, sizeof(json_string), 
             "{\"temperature\": %.2f, \"luminosidade\": %d, \"tensao\": %.2f, \"corrente\": %.3f, \"potencia\": %.2f, \"movimento\": %d}", 
             (double)temperatura, luminosidade, (double)tensao, (double)corrente, (double)potencia, presenca);

    struct mqtt_publish_param param;
    param.message.topic.qos = MQTT_QOS_0_AT_MOST_ONCE;
    param.message.topic.topic.utf8 = (uint8_t *)TELEMETRY_TOPIC;
    param.message.topic.topic.size = strlen(TELEMETRY_TOPIC);
    param.message.payload.data = (uint8_t *)json_string;
    param.message.payload.len = strlen(json_string);
    param.message_id = sys_rand32_get(); 
    param.dup_flag = 0;
    param.retain_flag = 0;

    int ret = mqtt_publish(client, &param);
    if (ret == 0) {
        printk("-> DADOS ENVIADOS: %s\n", json_string);
    } else {
        printk("-> ERRO MQTT (codigo %d)\n", ret);
    }
}

/* ====================================================== */
/* FUNÇÃO MAIN                        */
/* ====================================================== */
int main(void) {
    printk("\n==== Iniciando Hardware e Sensores ====\n");

    const struct device *light_dev = DEVICE_DT_GET(DT_ALIAS(bh1750_sensor));
    const struct device *temp_dev = DEVICE_DT_GET(DT_ALIAS(ds18b20_sensor));
    const struct device *uart_dev = DEVICE_DT_GET(DT_ALIAS(pzem_uart));
    
    gpio_pin_configure_dt(&pir_gpio, GPIO_INPUT);

    /* 2. Conectar Wi-Fi e aguardar IP do DHCP */
    wifi_connect();
    k_sleep(K_SECONDS(25)); 

    /* 3. Conectar MQTT */
    mqtt_setup();
    int sock = zsock_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    zsock_connect(sock, (struct sockaddr *)&broker_addr, sizeof(broker_addr));
    client_ctx.transport.type = MQTT_TRANSPORT_NON_SECURE;
    client_ctx.transport.tcp.sock = sock;

    if (mqtt_connect(&client_ctx) != 0) {
        printk("Falha ao abrir conexao MQTT!\n");
    } else {
        printk("Ponte com o ThingsBoard Ativa!\n");
    }

    /* 4. Loop Principal (Ler o mundo físico -> Publicar na Nuvem) */
    while (1) {
        printk("\n--- Nova Leitura ---\n");
        mqtt_input(&client_ctx);

        // A. Sensor de Presença (HC-SR501)
        int presenca = gpio_pin_get_dt(&pir_gpio);

        // B. Luminosidade (BH1750)
        struct sensor_value lux;
        int luminosidade_val = 0;
        if (sensor_sample_fetch(light_dev) == 0) {
            sensor_channel_get(light_dev, SENSOR_CHAN_LIGHT, &lux);
            luminosidade_val = lux.val1;
        }

        // C. Temperatura (DS18B20)
        struct sensor_value temp;
        float temp_val = 0.0;
        if (sensor_sample_fetch(temp_dev) == 0) {
            sensor_channel_get(temp_dev, SENSOR_CHAN_AMBIENT_TEMP, &temp);
            temp_val = sensor_value_to_double(&temp); // Converte direto para float!
        }

        // D. Elétrica (PZEM-004T)
        float v = 0, i = 0, p = 0, e = 0, f = 0, pf = 0;
        read_pzem_data(uart_dev, &v, &i, &p, &e, &f, &pf);

        // E. O Momento Mágico: Disparar tudo via MQTT!
        publish_real_sensor_data(&client_ctx, temp_val, luminosidade_val, v, i, p, presenca);

        // F. Espera 5 segundos até a próxima batida
        k_sleep(K_SECONDS(5));
    }

    return 0;
}
