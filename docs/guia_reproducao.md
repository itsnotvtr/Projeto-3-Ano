# Guia de reprodução

Passo a passo para montar um nó de iluminação, gravar o firmware, ligar ao ThingsBoard e repetir os ensaios de 30/11/2026.

## 1. Material (por nó)

- PCB do projeto (arquivos do Altium e PDF dos esquemáticos na pasta do grupo no Drive)
- Placa ESP32-S3-DevKitC (ou equivalente com CH343), encaixada nos conectores U6 e U7
- Sensor de luz BH1750 (módulo I2C)
- Sensor de temperatura DS18B20 com resistor de 4,7 kΩ
- Sensor de presença PIR HC-SR501
- Módulo relé 5 V (SRD-05VDC) — soldado em K1
- Alimentação 5 V: estágio de bateria (18650 + TP4056 + TPS63020) **ou** cabo USB ligado ao +5 V e GND da placa
- Lâmpada LED em soquete com plugue (para teste) ou a luminária da sala
- Caixa para o módulo

## 2. Montagem e pinagem

| Sensor | Pino do sensor | Ligação na placa |
|---|---|---|
| BH1750 | VCC / GND / ADDR | 3V3 / GND / GND |
| BH1750 | SDA / SCL | **GPIO5 / GPIO4** (borne J1) |
| DS18B20 | dados | GPIO18, com 4,7 kΩ para 3V3 |
| PIR | VCC / OUT / GND | 5 V / GPIO13 / GND |
| Relé | IN / VCC / GND | GPIO14 / 5 V / GND |

Lâmpada no relé: **fase** da tomada no COM, **NA (NO)** para o soquete, neutro direto ao soquete. Faça as ligações com o plugue fora da tomada.

Antes de ligar, confira com o multímetro:
- 3,3 V entre VCC e GND do BH1750;
- 5 V entre VCC e GND do relé (com o LED do módulo aceso);
- SDA e SCL do BH1750 nos pinos certos — **na placa 01 do protótipo eles estavam trocados**, o que faz o sensor não responder. Se acontecer, corrija a fiação ou use `i2c_protoboard.overlay`.

## 3. Ambiente de desenvolvimento

1. Instale o Zephyr e o `west` pelo [Getting Started](https://docs.zephyrproject.org/latest/develop/getting_started/index.html) (Linux recomendado).
2. Instale o toolchain do ESP32-S3 do Zephyr SDK e baixe os blobs: `west blobs fetch hal_espressif`.
3. Clone este repositório dentro do workspace do Zephyr.

## 4. Credenciais de cada placa

Cada placa precisa de um **dispositivo próprio** no ThingsBoard (token e client ID diferentes; dois clientes com o mesmo client ID derrubam a conexão um do outro).

```bash
cd firmware/no_iluminacao
cp credenciais.conf.exemplo credenciais_placa01.conf
cp credenciais.conf.exemplo credenciais_placa02.conf
```

Preencha em cada arquivo:
- `CONFIG_APP_WIFI_SSID` e `CONFIG_APP_WIFI_PSK` — rede **2,4 GHz**, sem portal de login;
- `CONFIG_APP_BROKER_IP` — IP do computador que roda o ThingsBoard (confira com `ip -4 addr`);
- `CONFIG_APP_TB_TOKEN` — token do dispositivo (ThingsBoard → Dispositivos → Copiar token de acesso);
- `CONFIG_APP_MQTT_CLIENT_ID` — `ESP32_Lampada_01`, `ESP32_Lampada_02`, …

Esses arquivos não vão para o Git.

Opcionais (no mesmo arquivo): `CONFIG_APP_LUX_LIMIAR` (padrão 100 lux) e `CONFIG_APP_TEMPO_RELE_S` (padrão 30 s).

## 5. Compilar e gravar

Com a placa no USB (veja a porta com `ls /dev/serial/by-id/`):

```bash
west build -p always -b esp32s3_devkitc/esp32s3/procpu -d build_placa01 firmware/no_iluminacao \
    -- -DEXTRA_CONF_FILE=credenciais_placa01.conf
west flash -d build_placa01 --esp-device /dev/serial/by-id/<porta_da_placa_01>
```

Repita com `credenciais_placa02.conf` e `build_placa02` para a segunda placa. Para ver o log: `west espressif monitor` ou qualquer terminal serial a 115200.

No boot, o log deve mostrar `dispositivo em 0x23 <- BH1750`, `MQTT: CONNACK ok` e `SUBACK`.

## 6. ThingsBoard

1. Suba o ThingsBoard (por exemplo, com Docker) no computador da sala, na mesma rede das placas.
2. Crie um dispositivo por placa (`ESP32_Lampada_01`, `ESP32_Lampada_02`) e copie os tokens para os arquivos de credenciais.
3. Os dois devem aparecer como **Active**, com `luminosidade`, `temperature`, `movimento` e `rele_ligado` em "Telemetria mais recente".

## 7. Calibração e teste de lâmpada

Com as lâmpadas posicionadas perto do sensor de luz da própria placa (30–50 cm) e ninguém na frente dos PIR:

```bash
cd coordenador
export TB_USER=<usuario_thingsboard> TB_PASS=<senha_thingsboard>
python3 teste_lamparinas.py calibrar --nos ESP32_Lampada_01,ESP32_Lampada_02
python3 teste_lamparinas.py testar   --nos ESP32_Lampada_01,ESP32_Lampada_02
```

A calibração grava `calibracao.json`. Esperado: `OK` com as lâmpadas boas e `FALHA_TOTAL` com a lâmpada desconectada. Se as lâmpadas ou os sensores mudarem de lugar, calibre de novo.

## 8. Ensaios de referência (30/11/2026)

1. Cobrir o BH1750 → a leitura cai; segurar o DS18B20 → a temperatura sobe.
2. Movimento com pouca luz → relé liga; sem movimento → desliga ~35 s depois.
3. Apagar a luz do teto e se mover continuamente → a lâmpada fica acesa enquanto houver movimento.
4. Medir o alcance do PIR (de frente e cruzando o campo).
5. Desligar o servidor por ~1 min → a lógica local continua; o MQTT reconecta sozinho.

Resultados e logs: [pasta no Drive](https://drive.google.com/drive/folders/1xbicqB3MwP6Rygs1xro6SkrajN4mnpbV).

## Problemas comuns

| Sintoma | Causa provável |
|---|---|
| `BH1750 : SEM LEITURA` e nenhum endereço no I2C | SDA/SCL trocados, sem 3,3 V ou pull-up |
| Relé não clica e LED do módulo apagado | Sem 5 V na linha +5V (estágio de bateria não montado) |
| PIR dispara sozinho nos primeiros minutos | Aquecimento do HC-SR501 (30–60 s); reduzir a sensibilidade |
| `CONNACK recusado` | Token errado |
| As duas placas se derrubam no MQTT | Mesmo client ID ou mesmo token |
| `mqtt_connect falhou` | IP do ThingsBoard mudou (DHCP) ou servidor desligado |
