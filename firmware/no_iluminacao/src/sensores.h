/* Sensores do nó: presença (PIR HC-SR501), luz (BH1750) e temperatura (DS18B20). */
#ifndef SENSORES_H
#define SENSORES_H

#include <stdbool.h>

/* Obtém os dispositivos do devicetree, configura o PIR e imprime o estado. */
void sensores_init(void);

/* 1 se o PIR indica movimento, 0 caso contrário. */
int sensores_presenca(void);

/* Lê o BH1750. Retorna true e preenche *lux (parte inteira) se a leitura
 * funcionou; em caso de falha imprime o erro e, de tempos em tempos,
 * varre o barramento I2C. */
bool sensores_le_lux(int *lux);

/* Lê o DS18B20. Retorna true e preenche *temperatura (°C) se funcionou. */
bool sensores_le_temperatura(float *temperatura);

/* Média de n leituras do BH1750 (lux), com TESTE_INTERVALO_MS entre elas.
 * Retorna false se nenhuma leitura foi válida. */
bool sensores_media_lux(int n, int intervalo_ms, double *saida);

#endif /* SENSORES_H */
