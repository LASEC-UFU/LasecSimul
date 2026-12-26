# Checkpoint ARM agregado em composição privada

Implementado um checkpoint experimental que agrega relógio, plano CPU/NVIC/
SysTick/DWT e memória gravável mapeada. A DLL foi recomposta e executada em
**20 processos**. Não foi promovida ao produto; o Scheduler continua com seus
grants anteriores. A [auditoria integral](AUDITORIA_ARQUITETURAL_LQEMU.md)
permanece ativa.

## Transação e propriedade

`arm_checkpoint.inc`, composto dentro da unidade dona de `LqTcgArmInstance`,
salva e decodifica o snapshot em armazenamento próprio antes de reservar o
relógio. Aceita Cortex-M4F exclusivo/racional, slice fechado e fila de trabalho
nativa vazia, sem binding Core, timer ativo ou contador DWT habilitado.
Uma fila de configuração ainda pendente retorna `-EBUSY`; a fixture a conclui
com o prepare/process normal de orçamento **zero**, sem executar guest.

`arm_checkpoint_memory.inc`, composto dentro da unidade dona dos mapas,
enumera todas as regiões e copia as graváveis com backing. Guarda também
identidade, endereço, tamanho, permissões e ponteiro dos demais mapas para
conferir que a topologia continuou a mesma. O limite de memória é explícito;
insuficiência retorna `-ENOSPC` antes de ativar a reserva ou publicar o token.
Falhas de alocação mantêm o estado vivo intacto. Há limite de 1.024 regiões.
Flash somente de leitura e periféricos não são copiados como RAM.

A resolução confere token, contexto, mapas, linhas externas, plano CPU e
ptimer antes da operação de relógio. Se essa última operação falhar, CPU,
memória e checkpoint permanecem intactos. Se ela tiver sucesso, o aborto só
executa commits prevalidados: copia o backing, aplica CPU, restaura os campos
de controladores e reconstrói IRQ. Nenhuma decodificação, alocação ou operação
com retorno de erro é inserida depois dessa fronteira. Os escritores e
observadores continuam excluídos pelo contrato do chamador.

O restorer CPU composto ganhou uma entrada adicional que conserva
`runner.exit_requested`. A entrada antiga mantém sua política anterior, que
limpa esse pedido. Não se tenta corrigir a perda lendo o pedido antes e
repondo-o depois: a nova entrada simplesmente deixa de limpá-lo, evitando
essa janela de corrida. O restorer também conserva os campos nativos de
saída e invalida TB/TLB depois da cópia da memória.

O despacho checked da DLL experimental recusa reset, remapeamento, IRQ,
escrita de registradores/debug, alterações de clock/debug points, save/load,
invalidação e liberação enquanto houver checkpoint. `close` devolve `-EBUSY`
com o handle e o hold anteriores preservados. Execução, cancelamento e as
leituras necessárias à fixture continuam possíveis. Isso não torna seguro
publicar essas leituras futuras para observadores do Core: tal reserva de
produtores/observadores ainda precisa ser integrada.

## Barreira antes de MMIO

Uma cópia privada da unidade nativa de memória chama
`lq_tcg_arm_checkpoint_before_mmio` na entrada dos helpers de leitura/escrita
MMIO. O header dessa entrada contém somente os tipos necessários; não inclui
o layout ARM no helper genérico. A composição verifica os dois pontos de
inserção no fonte aceito antes de compilar.

Com checkpoint ativo, a barreira marca o acesso como diferido e usa a saída
nativa com restauração da instrução antes de despachar o dispositivo. Atingir
MMIO faz a confirmação devolver `-EAGAIN`, conservando a reserva: é necessário
abortar. Isso também evita confirmar uma instrução que tenha efetuado parte
de uma escrita antes de cruzar uma fronteira de região. Fora de checkpoint,
a barreira retorna e o caminho anterior continua.

Os cenários positivos exercitam **escritas** tanto no MMIO do host quanto no
SysTick interno, que não passa pelos callbacks host. Após duas instruções,
o guest para no store em `PC=0x104`; a instrução seguinte não executa e não
há callback host. A tentativa de confirmação é recusada; o aborto recupera
registradores, backing, contador e instante iniciais. O caminho de leitura
foi inserido/compilado, mas não tem cenário de execução nesta campanha.
Atomics, acessos divididos e todas as formas possíveis de MMIO ainda precisam
de cobertura própria antes de promover a barreira.

## Matriz executada

Cada cenário abaixo executou em 12, 16 e 168 MHz: **12 processos normais**.
Todos conferem os 16 registradores gerais, inclusive SP/PC, e os 128 KiB
completos do backing após aborto. São duas vistas desse mesmo backing,
em `0x20000000` e `0x21000000`; o journal conserva duas cópias de 128 KiB.
Isso não representa dois bancos físicos independentes ensaiados.

| Cenário | Evidência |
|---|---|
| replay | 337 instruções aceitas, mais 337 especulativas, aborto agregado e repetição; registradores e SRAM coincidem com a tentativa; nova reserva executa e confirma |
| code | função SRAM aquecida retorna 5; o guest a modifica e executa retornando 7; depois do aborto, probes nas duas vistas executam novamente o código restaurado que retorna 5 |
| native-mmio | store em `0xe000e010` é detido antes de aplicar SysTick; commit recusado; aborto integral |
| host-mmio | store em `0x40000000` é detido antes do callback; commit recusado; aborto integral |

São conferidas 11 operações públicas bloqueadas por checkpoint. Os campos
de saída de clock/save e o handle são preservados nas recusas. Antes de cada
resolução positiva, o cliente faz um pedido real de saída; o hook verifica
que o pedido continua presente depois. Os instantes/frações antes da reserva
e depois do aborto vêm da consulta nativa normal. Durante a reserva, os
valores próprios impressos pelo hook são diagnósticos calculados a partir
do clock salvo e dos ciclos; não são uma nova consulta pública ao relógio
especulativo. A [primitiva anterior](RESERVA_RELOGIO_NATIVO_R10.md) prova o
congelamento global na unidade de relógio reutilizada.

**Três regressões adicionais** executam o cliente anterior de snapshots na
DLL nova e conservam `load` no tempo presente, sem rollback implícito.

**Cinco controles por mutação** são rejeitados: omitir cópia do backing,
omitir commit CPU, usar a entrada que limpa cancelamento, omitir flush TB e
omitir a barreira MMIO. Os positivos encerram e drenam a thread/RCU; os
mutantes terminam intencionalmente com código 1 ou 72 e não demonstram
retirada normal. O total é 12 + 3 + 5 = **20 processos**.

Um detalhe relevante do oráculo: o probe inicial de uma instrução não
detectava a omissão de flush TB. Ele foi substituído por um orçamento de 16,
que permite reutilizar a tradução comum da função em SRAM. A DLL normal
continua retornando 5 e o mutante expõe o código obsoleto. A campanha final
foi repetida integralmente depois dessa correção; o controle fraco anterior
não foi contado como detecção.

## Build e reprodução

`test_arm_checkpoint_native.py` recebe `--native`, `--clock` e `--output`
novo. A base é o provedor aceito de 722 unidades, SHA256
`8fa9ec1d86fb5f38cc3e6a65ec53f65b9485f8c235603153af34eeebe300b612`.
Recompila cinco unidades para a DLL normal, reutiliza 716 objetos da base
e um objeto de relógio da experiência anterior, todos identificados por
hash. Cada mutante recompila uma unidade adicional e reutiliza as demais.
Não houve rebuild completo, MSVC ou execução do corpus integral nesta etapa.
O cliente GCC usa `-Wall -Wextra -Werror`; compilações/campanhas são sequenciais.

O driver confere a base antes/depois, o objeto anterior, fontes, artefatos e
fechamentos de dependências. Os enxertos de instância, dispatcher, restorer
CPU e helpers nativos ficam em cópias privadas; os objetos/SDK/provedor
aceitos continuam intactos. As entradas experimentais não são expostas na
tabela checked v2 e os hooks de teste não devem ser distribuídos.

Evidência: [manifesto](execucao/r10-arm-checkpoint/manifesto.json) e
[ZIP com 42 entradas textuais](execucao/r10-arm-checkpoint/evidencia-texto.zip).
SHA256 do ZIP:
`5ff55a85ae98ee1d2b5cb38860448ae45383db95f6a84caa943310ed739d91ff`.
Inclui fontes próprios, comandos, fechamentos e logs funcionais. Não inclui
binários, corpos SDK/QEMU, stdout de compilação ou telemetria do PC.

## Gates ainda abertos

Não cobre timer ativo, binding Core, CPU M3/Xtensa/AVR, coortes, DMA, IRQ
externa descoberta dentro do intervalo, observadores concorrentes, solver
ou gráficos. NVIC/SysTick/DWT são aplicados pelo plano existente, mas não
foram exercitados em atividade aqui; FPU/MPU também não têm novo cenário.
Falhas de alocação são tratadas no código, sem injeção de falha nesta campanha.
O teste cobre backing compartilhado e invalidação de tradução, não certifica
todas as escritas guest entre aliases distintos durante a especulação.

A próxima integração deve ampliar os domínios de timers/entradas e reservar
os produtores reais antes de ligar lotes contínuos no Scheduler. Lifecycle
terminal, sete plataformas/fidelidade, IRQ100k, soak/RSS, velocidades globais
e SDK/fontes/notices/CI/distribuição continuam abertos. Não há medição nova
de throughput, ganho sustentado ou alegação de tempo real nesta etapa.

## Avanço posterior: SysTick ativo

A [janela de SysTick ativo](ACTIVE_SYSTICK_CHECKPOINT_R10.md) amplia a
composição para terminar no próximo evento nativo, preservando o ptimer
e sua ordem na fila. Nove processos com referência/aborto/confirmação,
15 regressões e dois mutantes passaram nas três frequências. O ensaio
verifica a IRQ somente após confirmar e compara RAM completa/registradores
com grants de uma unidade. Continua uma DLL privada, sem Core, timers
arbitrários, coortes ou promoção do caminho contínuo.
