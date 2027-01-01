# Guardas de checkpoint no frame de IRQ — R10

O domínio fechado do fast path já recusa frame otimizado com checkpoint ativo e
não permite entrada externa/reentrante enquanto executa. Nesse contrato, as
oito chamadas por palavra a `lq_tcg_arm_checkpoint_before_helper_memory` repetem
a consulta de uma condição que permanece falsa pela duração do callback.
Configurar a variante privada para omitir essas chamadas elevou a mediana do
fixture para **1,973748x**.

Contra a variante anterior, com invalidação agrupada, a razão pareada foi
**1,015003** (+1,5003%). Seis pares foram positivos e um teve -2,8140%.
Contra o provedor original foi 1,132880, mas essa comparação acumula várias
mudanças e não mede o efeito isolado da guarda. Esta é uma otimização
incremental, menor que a variação de alguns pares e insuficiente para 3x.

As 49 janelas de 1 s virtual foram intercaladas em sete modos. Cada um também
passou snapshot integral e trace MMIO contra o Core; as seis variantes do laço
ocupado mantiveram a equivalência. As 48 regressões do corpus vivo passaram com
o provedor mais recente. As contagens mostram 1.759.984 palavras de frame e
219.998 tentativas de frame por janela. Não há contadores de chamadas do guard
na build de velocidade; a redução de oito para zero é derivada da única
diferença de código entre modos 7 e 15, não de instrumentação temporal.

A hipótese depende de condições reais da nova entrada. Uma sessão pública pode
usar checkpoints, e esse caminho não deve omitir as guardas. A API privada só
permite configurar o modo quando está no dono exclusivo, antes da execução,
fora de checkpoint e sem memória gerenciada. O runtime serializa o callback,
as operações públicas recusam entrada e o modo não pode ser alterado durante a
sequência. O Core agora impõe um portão comum em `CheckedCpuSession` para recusar operações síncronas reentrantes durante `run/idle`, incluindo checkpoint, IRQ e fechamento. Isso valida a exclusão na fronteira gerenciada, mas não prova que código interno de qualquer provider não inicie checkpoint. A evidência e o alcance por plataforma estão em [exclusão contínua global R10](EXCLUSAO_CONTINUA_GLOBAL_R10.md).

Faltam ainda os negativos de MPU ativa e pilha sobre código executando, além de
fault no meio do frame, retirement, estado FPU/lazy e variantes seguras. Por
isso, nenhum modo experimental foi promovido ao Core. O fator é de host/fixture
específicos: IRQ100k continua abaixo de 3x, e FPGA, CLP e demais plataformas não
foram testadas por esta mudança ARM.

G14 no [catálogo transversal](../desempenho/REGISTRO_GANHOS_REUTILIZAVEIS.md)
registra a otimização como ideia de validade contextual. O guard não deve ser
removido de uma função comum sem provar exclusão mútua e ausência de checkpoint
por toda a operação.

## Evidência

[Manifesto](execucao/r10-frame-irq-v5/manifesto.json) e pacote com 537 entradas
em [evidências](execucao/r10-frame-irq-v5/evidencias.zip), SHA-256
`caef771e779d1c2b9b54a10b3ad079eff8824490143d0d5b595f2edf474ef7ff`.
Inclui a campanha anterior e as sete opções da ablação nova.

## Revalidação da exclusão contínua — v8

A nova variante consulta uma vez se a CPU está no próprio caminho de execução
nativo e se não há checkpoint ARM ativo. Se a exclusão não puder ser provada,
as oito barreiras normais continuam ativas. Se puder, os acessos RAM do frame
seguem sem checkpoint nem callback entre as palavras. O predicado exige CPU
marcada como em execução, `current_cpu` igual ao CPU do frame, thread dona e
`arm_checkpoint == NULL`.

Com o Core reconstruído no grafo Main atual, um cliente ligado a esse grafo e
os quatro provedores recompostos pela receita atual, a campanha mediu 49
janelas de 1 s virtual em sete pares. No fixture ARM fechado, o modo combinado
chegou à mediana de **1,955424x**; a omissão das consultas repetidas acrescentou
**0,848%** pareado sobre a variante anterior (mediana `15/7 = 1,008475`). Duas
das sete razões individuais ficaram abaixo de 1, incluindo uma de 0,918; por
isso o ganho é pequeno e sensível à variação do host. As 14 comparações
funcionais preservaram CPU, RAM, clock, MMIO e o laço de espera contra o Core.
Os 48 processos do corpus ao vivo também passaram.

Isso confirma a guarda no caminho examinado, mas não promove o fast path ao
produto: o relatório mantém `productionPromotion=false` e
`coreSchedulerIntegration=false`. Ainda faltam negativos com MPU ativa e
dirty/autoinvalidação de código, faults intermediários, frames estendidos,
Secure/FPU lazy, integração no Scheduler real e throughput IRQ100k medido com
essa variante. O número de 2,111x é deste fixture, não o fator global 3x. As
referências históricas foram usadas somente como oráculos/artefatos; os pares
de velocidade usam o mesmo cliente atual para as variantes comparadas.

[Manifesto v8](execucao/r10-frame-irq-v8/manifesto.json) e pacote de 415
entradas [evidencias.zip](execucao/r10-frame-irq-v8/evidencias.zip), SHA-256
`460af55100e908c7d5944f1e5d4ec9c6aedc2df6c089e6de5e2eb81efd999a57`.
