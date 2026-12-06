# Iluminação Inteligente — Grupo 2 (Projeto Integrativo, Poli-USP)

Nó de controle de iluminação para salas de aula: liga a luminária quando há pessoas e pouca luz, desliga quando a sala fica vazia, envia os dados para um painel (ThingsBoard) e detecta lâmpada com falha sob comando. Cada nó é uma placa de circuito impresso própria com **ESP32-S3** (Zephyr RTOS), sensor de presença, sensor de luz, sensor de temperatura e relé.

Piloto: sala GD-03 da Escola Politécnica. Ensaios de 30/11/2026 (logs, fotos e resumo): [pasta no Drive](https://drive.google.com/drive/folders/1xbicqB3MwP6Rygs1xro6SkrajN4mnpbV).

Para montar e rodar do zero, siga o [guia de reprodução](docs/guia_reproducao.md).

## Estrutura do repositório

```
firmware/
  no_iluminacao/            firmware atual do nó (versão usada nos ensaios de 30/11)
    Kconfig                 parâmetros configuráveis (rede, token, limiar de luz, tempo)
    credenciais.conf.exemplo modelo do arquivo de credenciais de cada placa
    app.overlay             pinagem da PCB (devicetree)
    i2c_protoboard.overlay  opcional: SDA/SCL invertidos da protoboard antiga
    usb_console.overlay     opcional: console pela USB nativa
    src/
      main.c                laço principal
      sensores.c/.h         PIR, BH1750 e DS18B20
      rele.c/.h             relé e lógica automática de acionamento
      rede.c/.h             Wi-Fi, MQTT (ThingsBoard) e comandos RPC
      teste_lampada.c/.h    teste de lâmpada com falha (OK/PARCIAL/FALHA_TOTAL)
      diagnostico.c/.h      varredura do barramento I2C
  historico/
    bancada_0911/           firmware do teste de bancada de 09/11 (lógica do relé)
    primeiro_semestre/      testes de sensores e telemetria do 1º semestre
hardware/
  pcb_altium/               projeto da PCB no Altium Designer (esquemáticos e layout)
coordenador/
  teste_lamparinas.py       calibração e teste de lâmpada pelo ThingsBoard
docs/
  guia_reproducao.md        passo a passo para reproduzir o sistema
  estilo_codigo.md          guia de estilo do firmware
historico/
  ia_manutencao_preditiva/  modelo de IA do 1º semestre (descontinuado, ver abaixo)
```

## Como funciona

| Função | Como |
|---|---|
| Acender | Movimento no PIR **e** iluminância medida até 100 lux (`CONFIG_APP_LUX_LIMIAR`) |
| Manter aceso | Com a luz já acesa, qualquer movimento renova o tempo, mesmo com a luz da própria lâmpada no sensor (correção de 30/11) |
| Apagar | 30 s (`CONFIG_APP_TEMPO_RELE_S`) depois do último movimento |
| Telemetria | A cada 5 s: `luminosidade`, `temperature`, `movimento`, `rele_ligado` em `v1/devices/me/telemetry` |
| Lâmpada com falha | Comando RPC `testar`: mede a luz com a lâmpada apagada e acesa e compara o acréscimo com a referência da calibração. Responde `OK` (≥ 80%), `PARCIAL` (15–80%), `FALHA_TOTAL` (< 15%), ou `OCUPADO`, `INSTAVEL`, `SEM_REFERENCIA`, `ERRO_SENSOR` |
| Sem rede | A lógica de acionamento continua local; o MQTT reconecta sozinho quando o servidor volta |

## Hardware e pinagem (PCB)

| Sinal | GPIO | Observação |
|---|---|---|
| BH1750 SDA | GPIO5 | I2C, endereço 0x23 (ADDR no GND) |
| BH1750 SCL | GPIO4 | — |
| DS18B20 | GPIO18 | 1-Wire, pull-up de 4,7 kΩ |
| PIR HC-SR501 | GPIO13 | alimentado em 5 V |
| Relé (SRD-05VDC) | GPIO14 | bobina em 5 V; lâmpada no contato NA, cortando a fase |

A linha de +5 V da placa vem do estágio de bateria (18650 → TP4056 → TPS63020). Nos ensaios, esse estágio não estava montado e o +5 V veio de um cabo USB externo.

## Compilar e gravar (resumo)

```bash
cp firmware/no_iluminacao/credenciais.conf.exemplo firmware/no_iluminacao/credenciais_placa01.conf
# edite credenciais_placa01.conf (SSID, senha, IP do ThingsBoard, token e client ID da placa)

west build -p always -b esp32s3_devkitc/esp32s3/procpu -d build_placa01 firmware/no_iluminacao \
    -- -DEXTRA_CONF_FILE=credenciais_placa01.conf
west flash -d build_placa01 --esp-device /dev/ttyACM0
```

Cada placa usa o **seu** arquivo de credenciais (token e client ID diferentes) e a sua pasta de build. Os arquivos `credenciais*.conf` estão no `.gitignore`. Detalhes em [docs/guia_reproducao.md](docs/guia_reproducao.md).

Testado com Zephyr 4.3/4.4 e Zephyr SDK 0.17.

## Ensaios de 30/11/2026 (sala GD-03)

| Ensaio | Resultado |
|---|---|
| Sensores e relé | Luz, temperatura e presença respondendo; relé liga com movimento e desliga ~35 s depois |
| Calibração | Contribuição de 607 lux (placa 01) e 571 lux (placa 02) |
| Lâmpada com falha | Lâmpadas boas: OK (razão 0,99 e 1,00). Lâmpada sem energia: FALHA_TOTAL (razão 0,00) |
| Luz da sala | Defeito encontrado (a luz da própria lâmpada fazia o movimento ser ignorado) e corrigido; no reteste a luz ficou acesa enquanto houve movimento |
| Alcance do PIR | 5,6 m de frente, 7 m cruzando o campo de visão |
| Queda do servidor | Lógica local continuou; reconexão em ~9 s, sem reinicialização |

## Limitações conhecidas

- Não reconecta ao Wi-Fi se o ponto de acesso cair (`wifi_connect` só no boot); só a sessão MQTT é refeita.
- As leituras feitas sem conexão não são guardadas.
- O tempo de desligamento conta ciclos de leitura, não tempo real (fica maior durante reconexões).
- O PIR é lido a cada ciclo (~5–6 s), o que pode atrasar o acendimento.
- Credenciais entram no build (Kconfig); trocar de rede exige regravar.

## Histórico

- **1º semestre:** testes isolados dos sensores, integração com o ThingsBoard (`firmware/historico/primeiro_semestre/`) e um modelo de IA para prever falhas a partir de tensão e corrente (`historico/ia_manutencao_preditiva/`). O modelo foi **descontinuado**: deixava passar parte das falhas e dependia do medidor PZEM-004T, removido do projeto. Ele foi substituído pela detecção de falha por iluminância.
- **2º semestre:** PCB própria, lógica do relé (bancada 09/11), teste de lâmpada por RPC e calibração (23/11), ensaios na sala e correção da lógica (30/11).
