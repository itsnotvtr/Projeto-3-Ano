/* Teste de lâmpada com falha sob demanda (comando RPC "testar").
 *
 * Ciclo: relé OFF -> mede fundo; relé ON -> mede; relé OFF -> mede fundo.
 * delta = lux_ligado - média dos fundos, comparado com a referência
 * (delta com as lâmpadas boas, medido na calibração):
 *   razão >= 0,80          -> OK
 *   0,15 <= razão < 0,80   -> PARCIAL (com 2 lâmpadas no relé: uma não acende)
 *   razão < 0,15           -> FALHA_TOTAL
 * Outras respostas: OCUPADO (movimento ou luz automática ligada), INSTAVEL
 * (luz ambiente mudou durante o teste), SEM_REFERENCIA, ERRO_SENSOR. */
#ifndef TESTE_LAMPADA_H
#define TESTE_LAMPADA_H

/* Roda o teste, responde o RPC (se id != NULL) e publica o resultado como
 * telemetria, para ficar no histórico do ThingsBoard. */
void teste_lampada_roda_e_publica(double ref, const char *id);

#endif /* TESTE_LAMPADA_H */
