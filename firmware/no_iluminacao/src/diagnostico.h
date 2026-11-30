/* Diagnóstico do barramento I2C (BH1750). */
#ifndef DIAGNOSTICO_H
#define DIAGNOSTICO_H

/* Lista os endereços que respondem no i2c0. O BH1750 aparece em 0x23 (ADDR
 * em GND ou solto) ou 0x5C (ADDR em VCC). Se nada responder, tenta recuperar
 * o barramento e varre de novo. */
void diagnostico_i2c(void);

#endif /* DIAGNOSTICO_H */
