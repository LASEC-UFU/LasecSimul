# CPU e timer no mesmo domínio temporal — R10

Continuidade: o [MMIO agora pode terminar dentro do domínio](MMIO_DOMINIO_R10.md),
com IRQ e retração de concessão verificadas. O novo piloto mediu 1,692973x e
razão 5,102399 sobre o Core, ainda sem integração/reserva/rollback gerais.
Os dados abaixo conservam a etapa anterior, com duas chamadas run por IRQ.

**A mudança de coordenação mostrou ganho grande no fixture fechado:** 1,423660x,
razão pareada **4,306719** sobre o Core atual. A frequência configurada permanece
16 MHz. Ainda não é 3x nem desempenho do produto com circuito, solver, interface
e entradas concorrentes. O domínio ainda não foi ligado ao Scheduler do produto.

Esta prova segue o [recibo agregado](ESTADO_ACEITO_IRQ_R10.md), que reduziu
consultas sem trazer ganho suficiente. Agora o trabalho reúne a CPU e os
**mesmos modelos reais** do adapter de timer/RCC do Core, até a fronteira de
observação conhecida. Não usa uma sequência artificial de IRQ nem substitui o
modelo de timer por um contador simplificado.

## Comparação em pares

F411, firmware próprio IRQ100k anterior, 100 ms virtuais de aquecimento e
100 ms medidos, mesma CPU do host e mesmo provedor. Sem tracing/snapshots nas
janelas medidas. Ordem alternada por grupo. Fator livre, sem pacing.

| Composição | Mediana atingida |
|---|---:|
| Core atual com blocos mínimo-quatro | 0,329828x |
| Domínio próprio, uma unidade por execução | 0,652260x |
| Domínio próprio, blocos de até 64 unidades | **1,423660x** |

Sete grupos, **21 janelas**. Blocos/Core: razão pareada **4,306719**;
blocos/unidade no mesmo domínio: **2,183958**. Esses resultados incluem mudanças
em conjunto: coordenação local, ausência da previsão/rollback por bloco do
fixture anterior e agrupamento de instruções. Não atribuir todo o ganho ao TCG
ou a uma única chamada removida; as garantias de ingresso concorrente ainda
precisam ser recuperadas antes da integração geral.

A primeira campanha, antes de reutilizar deadlines, mediu 1,311052x e razão
3,979059 sobre o Core, em outras 21 janelas. Uma comparação direta posterior
usa **o mesmo executável/provedor**, alterando apenas o reaproveitamento de
deadlines: 14 janelas, 1,421848x contra 1,316624x, razão **1,082686**. São 56
janelas medidas no total. Não somar os ganhos isolados nem comparar medianas
históricas como se fossem pares da mesma campanha.

## Trabalho efetivamente reduzido

Na janela medida de 100 ms virtuais, 10.000 IRQs:

| Trabalho do domínio | Unitário | Blocos |
|---|---:|---:|
| Chamadas `run` | 120.000 | **20.000** |
| Chamadas `idle` | 10.000 | 10.000 |

Nas duas composições, os 200 ms incluindo aquecimento executam **240.007
instruções**, 20.006 acessos MMIO e 39.998 mudanças de nível de IRQ. O ganho
não vem de descartar IRQs, instruções ou acessos.

O domínio em blocos ainda faz duas chamadas `run` por IRQ: uma até o acesso
MMIO e outra até WFI. Continua havendo uma chamada `idle` e as admissões de IRQ.
No perfil anterior do Core, cerca de 80 mil entradas TCG em 200 ms foram
registradas; não confundir esse número com as 120 mil chamadas unitárias por
100 ms do novo domínio, que deliberadamente não usa previsão por checkpoint.

O cache guarda **deadlines absolutos dos modelos**, não resultados de CPU.
Escrita/leitura, wakeup e transação de clock invalidam antes da reutilização.
Como CPU, modelos e seus mutadores estão fechados no mesmo dono, instruções
sem acesso a periféricos não exigem nova varredura de todos os módulos.
As consultas continuam, mas as varreduras caíram de **180.018 para 40.006** nos
200 ms, cerca de 77,8%. O cache tem fallback desativável para a comparação.

## Semântica conservada na prova

`core_checked_owner_domain.cpp` usa `makeCheckedStm32TimerAdapter`, os módulos
reais do Core, as interfaces de clock/IRQ e a sessão checked pública. O firmware
e o descritor são os mesmos da referência. Não foi reimplementado o timer
no benchmark. Modelos e memória pertencem exclusivamente ao processo/dono do
fixture, sem serem publicados a outro componente durante o bloco.

O menor deadline limita a concessão da CPU. Uma IRQ no mesmo instante de uma
borda é admitida antes da instrução dessa borda. O acesso MMIO usa a conclusão
virtual da instrução; o callback força a saída para aplicar as mudanças de IRQ
fora da execução nativa. A pausa de observação precede eventos empatados no
limite, conservando inclusive o atraso do relógio de uma CPU em WFI observado
na referência. O clock virtual não é forçado a alcançar o tempo do observador.

Execução unitária e em blocos foram comparadas com a referência do **Core**,
não apenas entre si. RAM inteira, 17 registradores, contador, clock e snapshot
público integral da CPU coincidem nas fronteiras de aquecimento e término.
Os **20.006 acessos MMIO**, incluindo valores e timestamps, também coincidem.
O período configurado e a frequência de IRQ permanecem inalterados.

## Síndrome transitória de I/O: correção nativa privada

A primeira execução em blocos coincidia em RAM/registradores/clock/MMIO, mas
diferia nos bytes 933/934 dos snapshots integrais. `cpu_io_recompile` rebobina
a instrução e o contador com `cpu_restore_state_from_tb`; essa operação também
carrega uma síndrome sintética de memória, embora não esteja ocorrendo uma
exceção do firmware.

O experimento conserva a síndrome anterior **somente ao redor dessa restauração
de replay**, com a restauração precisa de PC/icount chamada **uma única vez**.
Não restaura o contador novamente, não zera um valor fixo e não mascara bytes no
oráculo. O escopo exige CPU M-profile v7 única no dono, em execução, fora de frame
vivo/checkpoint. O provedor é privado; isso não certifica outros modelos/ISAs.

Uma falha real continua passando pela restauração arquitetural própria em
`arm_cpu_do_transaction_failed`. Um firmware próprio provoca acesso a
`0x60000000`, lê CFSR/BFAR/HFSR/IPSR e entra em WFI no handler. Passaram quatro
processos unitários/em blocos, com/sem correção. Na variante corrigida o estado
integral coincide: CFSR `0x8200`, BFAR `0x60000000`, HFSR `0x40000000` e IPSR 3,
confirmando a escalada para HardFault e a preservação da falha precisa.

Dois controles adicionais passaram:

- Sem invalidação do deadline após escrita, o timer não entrega as IRQs
  esperadas. A contagem do firmware recusa a execução, com teardown limpo.
- Sem preservação da síndrome, RAM, registradores, clock e MMIO continuam
  iguais, mas o snapshot integral detecta novamente a divergência. O teste
  não aprova esse resultado parcial.

Passaram ainda **48 processos** do corpus vivo v1 a 12/16/168 MHz, com ALU, FPU,
MMIO, sleep, SMC, descarte, revisão e exit. Duas unidades nativas recompiladas
por variante, 720 objetos reutilizados; os 207 exports anteriores, ordinais,
imports e recursos permanecem iguais. Não há novo export nesta etapa.

## Limites e próximo trabalho

Este é um **limite experimental fechado**, não uma autorização para executar o
produto adiante de eventos desconhecidos. Não estão entregues nesta composição:

- Registro/reserva do domínio no Scheduler real, concorrência com comandos,
  debug, entradas externas, solver, gráficos, áudio e outros participantes.
- Checkpoint/rollback conjunto de CPU, RAM, modelos, filas, clocks e flags de
  publicação; ingresso tardio antes da mutação e testes de empate/recuperação.
- Comparação de snapshots internos completos dos periféricos. Reutilizar os
  modelos e coincidir no trace é evidência útil, mas não substitui esse gate.
- SysTick nativo ativo, mudança da frequência da CPU, DMA/USART, multicore,
  outras plataformas, lifecycle geral e execução prolongada/RSS.

O firmware desta prova não habilita SysTick nem muda o HSI nominal. O avanço
de idle/CPU não certifica a ordenação de todos os timers nativos com os modelos.
Uma concessão a outro firmware exige primeiro esses limites e a recuperação.

O próximo ganho a experimentar é combinar o domínio com um caminho nativo
para **MMIO possuído**, tratando deassert de IRQ e novo deadline no mesmo dono,
sem obrigar duas saídas `run` por IRQ. Requer limitar/retrair o restante da
concessão quando uma escrita cria prazo mais cedo; deixar o grant antigo ativo
poderia ultrapassar o timer. Nunca adiar a desativação da IRQ até depois do
retorno da exceção nem permitir reentrada pública arbitrária na CPU em execução.
Esse caminho ainda não está implementado.

Depois, integrar reserva, snapshots dos modelos e recuperação no Scheduler.
Os campos candidatos de `ClockSignals` não são um checkpoint completo: há
ponteiros para timers, barramentos e flags que exigem tratamento explícito.
Não copiar o objeto inteiro por `memcpy`, nem congelar produtores desconhecidos
para manter um número alto no benchmark.

3x requer aproximadamente **2,1 vezes** mais throughput que o atingido nesta
composição, antes dos custos da integração geral. O contrato global continua:
1 segundo real = 3 segundos virtuais, frequências configuradas preservadas,
modos 1/1,5/2/2,5/3/livre e publicações nos instantes virtuais corretos para MCU,
FPGA, CLP e demais participantes. A auditoria integral permanece ativa, com os
gates de suporte/fidelidade, ciclo de vida e distribuição ainda abertos.

## Evidência e reprodução

[Manifesto](execucao/r10-dominio-owner-v1/manifesto.json) e
[pacote textual](execucao/r10-dominio-owner-v1/evidencias.zip), **352 entradas**.
SHA-256 do ZIP: `c28ce44fd9e494eb3916a7e2f2da0c824bcc4c01a9ecba21149592619eebae0b`.
O corpo externo `translate-all.c` é representado por patch e hashes, sem cópia
integral. Não há DLL/OBJ, SDK completo nem telemetria do computador no pacote.

Cliente final `client-v5`, provedor `native-v1`, campanha `campaign-v2`, ablação
`deadlines-v1`, controles `controls-v1`, BusFault `fault-v1`, regressão
`regression-v1`. Tentativas recusadas e a campanha inicial foram preservadas.
Fontes/ferramentas: `core_checked_owner_domain.cpp`, `core_checked_owner_fault.cpp`,
`owner_domain_fault.S` e scripts `*owner_domain*`, `*owner_fault*`,
`test_owner_controls.py`, `test_owner_deadlines.py`, `owner_domain_io.h/.inc`.
