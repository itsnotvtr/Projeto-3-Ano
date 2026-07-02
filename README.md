# Projeto 3º Ano — Estação IoT com ESP32-S3 (Zephyr RTOS)

Projeto de Internet das Coisas (IoT) desenvolvido com **Zephyr RTOS** para uma placa **ESP32-S3**, integrando múltiplos sensores e enviando os dados via **Wi-Fi/MQTT** para o **ThingsBoard**.

O repositório é dividido em vários subprojetos, cada um representando uma etapa da evolução do projeto — do teste isolado de um sensor até a estação completa com todos os sensores integrados.

## Sensores utilizados

| Sensor | Função | Interface |
|---|---|---|
| HC-SR501 (PIR) | Detecção de presença/movimento | GPIO digital |
| BH1750 | Luminosidade (lux) | I2C |
| DS18B20 | Temperatura ambiente | 1-Wire |
| PZEM-004T | Tensão, corrente, potência, energia, frequência e fator de potência | UART (Modbus) |

## Estrutura do repositório

- **`teste_completo/`** — ⭐ **Projeto principal e funcional.** Integra todos os sensores (PIR, BH1750, DS18B20, PZEM-004T), conecta ao Wi-Fi e publica a telemetria completa via MQTT para o ThingsBoard. É o ponto de partida recomendado para rodar ou entender o projeto.
- **`teste_diagnostico/`** — Lê todos os sensores e imprime os valores no console serial, **sem** rede/Wi-Fi/MQTT. Útil para validar rapidamente se o hardware e a fiação estão corretos antes de testar a versão completa.
- **`teste_bh1750/`** — Etapa intermediária: integração do sensor de luminosidade BH1750 com Wi-Fi e envio via MQTT (template com a função de leitura do PZEM ainda não preenchida).
- **`teste_pir/`** — Teste isolado inicial do sensor de presença PIR (HC-SR501), sem os demais sensores ou rede.

Cada subprojeto é um app Zephyr independente, contendo:
```
<projeto>/
├── CMakeLists.txt   # build do app
├── prj.conf         # configurações do kernel/subsistemas Zephyr
├── app.overlay      # device tree overlay (pinos, sensores, barramentos)
└── src/main.c       # código-fonte da aplicação
```

## Pré-requisitos

- [Zephyr RTOS](https://docs.zephyrproject.org/latest/develop/getting_started/index.html) e o gerenciador de workspace **west** instalados e configurados (`ZEPHYR_BASE` definido).
- SDK de toolchain do Zephyr com suporte a **ESP32-S3** (Espressif HAL).
- Placa ESP32-S3 conectada por USB.
- Uma instância do [ThingsBoard](https://thingsboard.io/) (local ou cloud) acessível na rede, com um dispositivo cadastrado e o **token de acesso** correspondente (necessário apenas para os projetos que usam MQTT).

## Como compilar e gravar

A partir da raiz do seu workspace Zephyr (onde este repositório deve estar como um app), para cada subprojeto:

```bash
# Compilar (exemplo com o projeto completo)
west build -p always -b esp32s3_devkitm/esp32s3/procpu teste_completo

# Gravar na placa
west flash

# Acompanhar a saída serial
west espressif monitor
```

> Ajuste o nome da board (`-b`) conforme a placa ESP32-S3 específica que você está usando (ex.: `esp32s3_devkitm`, `esp32s3_devkitc`, etc.).

Repita o comando `west build` trocando `teste_completo` pelo diretório do projeto desejado (`teste_diagnostico`, `teste_bh1750` ou `teste_pir`).

## Configuração de rede e ThingsBoard

Os projetos que usam Wi-Fi/MQTT (`teste_completo` e `teste_bh1750`) têm as credenciais definidas diretamente no topo do `src/main.c`:

```c
#define BROKER_IP          "10.10.115.126"
#define BROKER_PORT        1883
#define THINGSBOARD_TOKEN  "<TOKEN_DO_DISPOSITIVO>"
#define WIFI_SSID          "GD03"
#define WIFI_PASSWORD      "<SENHA_WIFI>"
```

Antes de compilar, edite esses valores para o seu ambiente (IP do broker MQTT, token do dispositivo no ThingsBoard, SSID/senha do Wi-Fi).

> ⚠️ Por serem credenciais reais hardcoded no código, evite publicar/expor este repositório publicamente sem antes trocá-las ou movê-las para um arquivo não versionado.

## Mapeamento de pinos (ESP32-S3)

Definido nos arquivos `app.overlay` de cada projeto:

| Sensor | Pino(s) |
|---|---|
| PIR (HC-SR501) | GPIO 13 |
| DS18B20 (1-Wire) | GPIO 18 |
| BH1750 (I2C0) | SDA = GPIO 4, SCL = GPIO 5 |
| PZEM-004T (UART1) | TX = GPIO 17, RX = GPIO 16 (9600 bps) |

## Fluxo de funcionamento (`teste_completo`)

1. Inicializa e verifica se todos os sensores/periféricos estão prontos.
2. Conecta ao Wi-Fi configurado e aguarda IP via DHCP.
3. Conecta ao broker MQTT do ThingsBoard usando o token do dispositivo.
4. A cada 5 segundos, lê todos os sensores e publica um JSON no tópico `v1/devices/me/telemetry`, por exemplo:

```json
{
  "temperature": 24.50,
  "luminosidade": 320,
  "tensao": 220.1,
  "corrente": 0.452,
  "potencia": 99.6,
  "energia": 1.234,
  "frequencia": 60.0,
  "fator_potencia": 0.98,
  "movimento": 0
}
```

