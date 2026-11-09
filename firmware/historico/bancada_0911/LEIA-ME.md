# Teste de bancada — lógica de controle pelo relé (09/11/2026)

Firmware Zephyr v4.3.0 para ESP32-S3 (esp32s3_devkitc/esp32s3/procpu), testado com o LED no lugar da lâmpada.
Rodando em MODO TESTE (sem Wi-Fi/ThingsBoard, saída só no console serial). Para ligar a rede: `#define USAR_REDE 1` no main.c e preencher token/SSID/senha.

## Lógica implementada (só relé, ON/OFF)
- **Liga** quando há presença (PIR) **e** luz abaixo de 100 lux (BH1750).
- **Desliga** após 30 s sem movimento, **ou** se a luz natural passar de 150 lux por ~10 s.
- Ao ligar, mede quanto a lâmpada acrescenta no sensor ("contribuição") e desconta isso para estimar a luz natural.
- **Detecção de falha:** se o relé ligou e a luz não subiu, marca `falha=1` (ideia do feedback dos professores).
- Proteção do relé: mínimo 10 s ligado / 5 s desligado.
- Temperatura (DS18B20) lida e impressa a cada ~5 s.

## Resultado
Todas as funções foram testadas e funcionaram (ver `log_teste_09-11.txt`):
- Liga com presença + escuro ✔
- Desliga sozinho após 30 s sem movimento ✔
- Desliga por luz natural (testado com a lanterna do celular, lux subiu para ~340) ✔
- Reconhece a lâmpada funcionando (`falha=0`) ✔

Observação: com o LED pequeno a contribuição é de só 2–5 lux, então às vezes aparece alarme de falha falso. Com lâmpada real isso não deve ocorrer (`MIN_CONTRIB_LUX` está em 2 só para o teste com LED).

## Pinagem usada (a que funcionou)
| Componente | Pino ESP32-S3 |
|---|---|
| BH1750 SDA / SCL | GPIO4 / GPIO5 (ADDR no GND → endereço 0x23) |
| DS18B20 | GPIO18 (pull-up 4,7k) |
| PIR | GPIO13 |
| Relé (IN) | GPIO14 |
| LED (teste) | 3V3 → resistor 220 Ω → LED → COM do relé; NO → GND |

## Problemas encontrados na montagem (importante)
1. **GND comum:** a ESP e o "rabicho" (placa de alimentação com fusível) precisam ter o GND ligado entre si. Sem isso o BH1750 e o LED não funcionam.
2. **BH1750 travava quando o relé ligava:** resolvido ligando o **GND do BH1750 e do relé direto em pinos GND da ESP**, e não na trilha da protoboard.
3. **Resistor do LED errado:** estava um de 220 kΩ (vermelho-vermelho-amarelo); trocado por 220 Ω (vermelho-vermelho-marrom).
4. **Config do I2C:** usar só `bias-pull-up` no pinctrl (igual ao app.overlay do teste_bh1750 de junho). `drive-open-drain`/`output-high` fazem o BH1750 não responder.
5. **Console pela porta USB nativa:** o overlay manda o console para `usb_serial` (porta "USB" da placa, COM6 no Windows). Sem isso as mensagens saem pela porta "COM"/UART.

## Como gravar sem instalar nada
1. Ligar a ESP pela porta **USB** (não a COM).
2. Abrir https://espressif.github.io/esptool-js/ no Chrome → **Connect** → escolher "USB JTAG/serial debug unit".
3. Endereço **0x0**, arquivo `iluminacao_v5.bin` → **Program**.
4. **Disconnect** → **Start** no Console para ver as mensagens.

Ou, com o ambiente Zephyr: `west build -b esp32s3_devkitc/esp32s3/procpu` nesta pasta e `west flash`.

## Arquivos
- `src/main.c` — firmware
- `boards/esp32s3_devkitc_procpu.overlay` — pinagem
- `prj.conf`, `CMakeLists.txt` — configuração do projeto Zephyr
- `iluminacao_v5.bin` — firmware compilado e testado (gravar no endereço 0x0)
- `log_teste_09-11.txt` — log do console durante o teste

## Próximos passos
- Ligar Wi-Fi + ThingsBoard (`USAR_REDE 1`).
- Versão com sono (deep sleep acordado pelo PIR) para funcionar na bateria.
- Antes de usar bateria na PCB: corrigir o net +3V3 (hoje recebe a tensão crua da bateria, até 4,2 V).
