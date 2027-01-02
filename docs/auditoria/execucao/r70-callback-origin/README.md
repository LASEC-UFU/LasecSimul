# R70 â€” categoria de origem das fronteiras callback

## MudanÃ§a

O evento guarda a rota usada para enfileirÃ¡-lo. A janela aceita publica essa
origem apenas para profiling; nÃ£o hÃ¡ nova busca na fila nem mudanÃ§a de ordem.
O perfil distingue `scheduleAt`, `scheduleAtInWindow`, `scheduleEvent`,
`scheduleEventUnlocked` e callbacks atribuÃ­dos a componentes. Timers e eventos
que marcam componentes dirty continuam categorias separadas.

## VerificaÃ§Ã£o

`scheduler_input_domain` verifica que a rota de callback atribuÃ­da ao
componente 42 continua identificÃ¡vel como `ComponentCallback` e nÃ£o passa a
marcar esse componente dirty. Os sete testes CTest do Scheduler passaram em
MSVC Release.

Na campanha IRQ100k F411, o trecho medido registrou:

| Medida | Valor |
| --- | ---: |
| Fronteiras callback | 50.001 |
| Via `scheduleAt` genÃ©rico | 50.001 |
| Via demais rotas de callback | 0 |
| Timers como fronteira | 49.999 |
| Staged writes comprometidas | 50.000 |
| Fator com profiling | 0,463x |

O resultado descarta a hipÃ³tese de que as fronteiras observadas sejam os
callbacks atribuÃ­dos do caminho MCU instrumentado: elas chegaram Ã  fila pela
rota genÃ©rica `scheduleAt`. Ainda falta identificar o chamador concreto e
correlacionar timestamp e sequÃªncia com cada staged write. NÃ£o remover ou
coalescer esses callbacks atÃ© demonstrar que isso preserva observaÃ§Ãµes e ordem.

O fator Ã© inferior a 1x com profiling habilitado e nÃ£o Ã© resultado de
throughput de produÃ§Ã£o. A campanha manteve o fluxo de precisÃ£o e serve apenas
para diagnÃ³stico. Log: `diagnostic.stdout.log`.

## ReproduÃ§Ã£o

Use os mesmos inputs e parÃ¢metros descritos em R69. O harness Ã© o executÃ¡vel
local usado em R67; ele foi relinkado contra o Core instrumentado de R70.
ExecutÃ¡veis e DLLs sÃ£o artefatos locais, fora do registro versionado.
