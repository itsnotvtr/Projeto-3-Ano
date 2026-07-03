# Projeto 3º Ano — Estação IoT com ESP32-S3 (Zephyr RTOS)

Projeto de Internet das Coisas (IoT) desenvolvido com **Zephyr RTOS** para uma placa **ESP32-S3**, integrando múltiplos sensores e enviando os dados via **Wi-Fi/MQTT** para o **ThingsBoard**. O repositório tem duas partes:

1. **Firmware** (`teste_*`) — leitura dos sensores e publicação de telemetria, detalhado abaixo.
2. **Manutenção preditiva** (`ia_manutencao_preditiva/`) — um modelo de rede neural (PyTorch) que classifica, a partir das leituras elétricas, se uma lâmpada está operando normalmente ou apresenta falha.

## Diagrama de blocos

![Diagrama de blocos do firmware](docs/diagrama-blocos.png)

Fluxo completo (sensores → ESP32-S3 → Wi-Fi/MQTT → ThingsBoard) do projeto `teste_completo`. Fonte editável em [`docs/diagrama-blocos.svg`](docs/diagrama-blocos.svg).

## Firmware (Zephyr RTOS)

O firmware é dividido em vários subprojetos, cada um representando uma etapa da evolução do projeto — do teste isolado de um sensor até a estação completa com todos os sensores integrados.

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

Demais pastas do repositório:
- **`docs/`** — diagrama de blocos e material de apoio (imagens exportadas).
- **`ia_manutencao_preditiva/`** — modelo de manutenção preditiva, descrito na última seção deste README.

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

## Manutenção preditiva (`ia_manutencao_preditiva/`)

Um classificador binário (PyTorch, MLP 64→32→16 com BatchNorm/Dropout) que recebe leituras elétricas e ambientais de lâmpadas e prevê se o estado é **normal** ou **falha**. A ideia é usar as mesmas grandezas que o `teste_completo` já publica via MQTT (potência, tensão, corrente, temperatura) como entrada para detectar anomalias antes que a falha aconteça.

### Pré-requisitos

- Python 3.10+
- Dependências em [`ia_manutencao_preditiva/requirements.txt`](ia_manutencao_preditiva/requirements.txt):
  ```bash
  pip install -r ia_manutencao_preditiva/requirements.txt
  ```
- GPU CUDA é opcional — o script cai para CPU automaticamente se não houver GPU disponível.

### Dados de entrada

O repositório inclui em [`street_light_fault_prediction_dataset.csv`](street_light_fault_prediction_dataset.csv), na raiz, a base de dados usada para treinar e validar o modelo (34.310 leituras de lâmpadas, incluindo casos normais e com falha). Para treinar o modelo, copie (ou aponte) esse arquivo como `ia_manutencao_preditiva/dataset.csv` — esse caminho específico não é versionado (fica no `.gitignore`), pois cada execução pode usar uma base local diferente.

O script espera um arquivo `dataset.csv` na pasta `ia_manutencao_preditiva/` com, no mínimo, as colunas:

| Coluna | Descrição |
|---|---|
| `bulb_number` | identificador da lâmpada (descartado no treino) |
| `timestamp` | data/hora da leitura (descartado no treino) |
| `power_consumption (Watts)` | potência consumida |
| `voltage_levels (Volts)` | tensão |
| `current_fluctuations (Amperes)` | corrente |
| `temperature (Celsius)` | temperatura |
| `current_fluctuations_env (Amperes)` | corrente do ambiente |
| `environmental_conditions` | condição ambiental (categórica) |
| `fault_type` | rótulo de falha (qualquer valor > 0 é tratado como falha) |

A partir dessas colunas o script deriva três features físicas adicionais (`calculated_power`, `apparent_resistance`, `thermal_stress`) antes do treino.

### Como rodar

```bash
cd ia_manutencao_preditiva
python treino_proj_integrativo.py
```

O script faz o split 80/10/10 (treino/validação/teste), treina por 100 épocas com early-stopping implícito (guarda os melhores pesos pela acurácia de validação), calcula o limiar ótimo de classificação via curva precisão-recall e imprime o relatório de classificação final no console. Também gera três matrizes de confusão (`matriz_etapa_treino.png`, `matriz_etapa_validacao.png`, `matriz_etapa_teste.png`) na mesma pasta — esses PNGs são artefatos de cada execução e não ficam versionados no repositório.

