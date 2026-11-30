/* Relé da luminária (GPIO14) e lógica automática de acionamento. */
#ifndef RELE_H
#define RELE_H

#include <stdbool.h>

/* Configura o GPIO do relé e deixa a luminária desligada. */
void rele_init(void);

/* Liga (true) ou desliga (false) o relé. */
void rele_set(bool ligado);

/* Aplica a lógica automática uma vez por ciclo de PERIODO_S segundos:
 * - com movimento e pouca luz (lux <= CONFIG_APP_LUX_LIMIAR), liga e
 *   reinicia o tempo de CONFIG_APP_TEMPO_RELE_S;
 * - com o relé já ligado, qualquer movimento renova o tempo, mesmo com a
 *   luz da própria lâmpada elevando o lux (correção de 30/11);
 * - sem movimento, desconta o tempo e desliga quando chega a zero. */
void rele_logica(int presenca, int luminosidade, int periodo_s);

/* true enquanto a lógica automática mantém o relé ligado. */
bool rele_automatico_ativo(void);

#endif /* RELE_H */
