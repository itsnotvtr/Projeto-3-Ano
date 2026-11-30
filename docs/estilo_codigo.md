# Guia de estilo do firmware

Baseado no estilo de código do Zephyr (próximo ao do kernel Linux), com nomes em português.

- **Indentação:** 4 espaços, sem tabulação; chaves de função na linha seguinte, de blocos na mesma linha.
- **Linhas:** até 100 caracteres.
- **Nomes:** `snake_case` em português; funções públicas com o prefixo do módulo (`sensores_le_lux`, `rele_logica`, `rede_publica`); constantes e macros em MAIÚSCULAS.
- **Módulos:** um par `.c/.h` por responsabilidade (sensores, relé, rede, teste de lâmpada, diagnóstico). Variáveis internas são `static`; o `.h` só expõe o que outros módulos usam, com um comentário curto por função.
- **Configuração:** nada de credenciais ou parâmetros de instalação no código. Tudo que muda entre placas ou salas vai para o `Kconfig` do app e é preenchido no `credenciais_<placa>.conf`.
- **Erros:** toda leitura de sensor verifica o retorno; sem leitura válida, o campo é omitido da telemetria (nunca publicar 0 como se fosse medida).
- **Log:** `printk` com um rótulo fixo de 8 caracteres (`BH1750  :`, `LOGICA  :`, `MQTT:`) para facilitar filtrar o log serial.
- **Comentários:** explicam o porquê (decisões e armadilhas), não o que a linha faz.
- **Commits:** mensagens em português com prefixo (`feat:`, `fix:`, `refactor:`, `docs:`, `chore:`).
