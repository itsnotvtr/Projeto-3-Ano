# Projeto da PCB (Altium Designer)

Arquivos-fonte da placa do nó de iluminação, versão final usada no 2º semestre (cópia da pasta `Altium/Projeto_Iluminacao - final` do Drive do grupo).

| Arquivo | Conteúdo |
|---|---|
| `PCB_ProjetoIluminacao.PrjPcb` | projeto (abra este no Altium) |
| `Alimentacao.SchDoc` | esquemático: estágio de alimentação |
| `Sensores.SchDoc` | esquemático: sensores (PIR, BH1750, DS18B20) |
| `Processamento.SchDoc` | esquemático: ESP32-S3 |
| `Atuacao.SchDoc` | esquemático: relé |
| `PCB1.PcbDoc` | layout da placa |
| `Minha_Biblioteca.SchLib` | biblioteca de símbolos própria |
| `CAMtastic1.Cam` | arquivo CAM (Gerber) |

O projeto também aponta para bibliotecas instaladas em `..\AD26\Library` no computador de quem desenhou a placa. Elas não estão aqui, mas os esquemáticos e o layout guardam os componentes já posicionados, então os arquivos abrem sem elas.

As pastas `History`, `__Previews`, `Project Logs` e `Project Outputs` (saídas geradas e cópias automáticas do Altium) e o backup de 14/09 ficaram só no Drive.

Erro conhecido: o espaçamento entre as duas fileiras de pinos da ESP32 e os pads do footprint do TP4056 estão errados nesta versão (ver relatório, Seção 14.1.5).
