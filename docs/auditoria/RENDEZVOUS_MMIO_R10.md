# Parar antes de MMIO não admitido — prova nativa R10

O protótipo demonstrou, em oito programas Thumb próprios, que a CPU pode
executar instruções sem I/O em lote e parar **antes** de chamar um periférico
cujo instante ainda não foi admitido. Depois da admissão, retoma a instrução
sem repetir ou perder seus efeitos. É uma prova isolada do mecanismo nativo;
não amplia os grants de produção nem integra lookahead ao Scheduler.

## Por que esta fronteira é necessária

O caminho contínuo do circuito limita grants a um ciclo para manter MMIO
no instante assentado do solver. Os [ensaios por grant](CAMINHOS_GRANTS_NATIVOS_R10.md)
mostram alto custo por chamada pequena. O [guarda de contabilização](CONTABILIZACAO_PREPARADA_R10.md)
não demonstrou ganho estável suficiente. Simplesmente aumentar o grant
permitiria que o periférico fosse lido/escrito fora do instante aceito.

Esta prova não altera tradutor, modelo de clock ou interfaces checked v2.
Gera uma cópia privada de `host_io.c` e inclui `mmio_rendezvous_probe.inc`.
O guarda é chamado depois da validação do acesso, **antes de
`icount_update()` e do callback de leitura/escrita**. Calcula o ciclo
zero-based pelo grant, retração e decrementer existentes.

Se o ciclo exceder o permitido, registra endereço/largura/direção e sai
por `cpu_loop_exit_restore(cpu, cpu->mem_io_pc)`, com `EXCP_INTERRUPT`.
O TCG restaura PC/estado da instrução e decrementer; o caminho normal
contabiliza apenas as instruções anteriores efetivamente executadas.
O cleanup nativo de longjmp mantém o fechamento das regiões de I/O/locks.
Não se desfaz um callback que já aconteceu: a recusa ocorre antes dele.

Uma função de teste exportada configura a fronteira e consulta contadores.
Seu estado é TLS do owner, não uma capability pública vinculada ao handle.
A DLL diagnóstica acrescenta **um export privado**; tabelas/layouts v2
permanecem intactos. Esse desenho não é um contrato pronto para múltiplos
cores, reset, persistência ou uso em produção.

## Matriz e oráculos

Passaram **164 processos**: 96 positivos e 68 controles negativos.
São oito padrões × 16/12 MHz × exclusivo/serviço de um core. Cada grupo
positivo compara a DLL de referência com grant 1, a DLL diagnóstica com
guarda desligado/grant 1 e a mesma DLL com recusa/grant até 64.

O periférico é um host de teste na região `0x40000000`, não os modelos
GPIO/TIM2 do Core. O processador e o NVIC são nativos; esta campanha não
executa HAL nem valida periféricos STM32 completos.

| Padrão | Variação exercitada |
|---|---|
| 0 | ALU, store/load de 32 bits, store byte e load halfword |
| 1 | Endereço com writeback pós-indexado |
| 2 | Endereço com writeback pré-indexado |
| 3 | Store e ALU condicionais em bloco IT |
| 4 | STM/LDM com dois acessos da mesma instrução |
| 5 | Primeiro acesso é leitura; load byte e store halfword |
| 6 | IRQ externa enquanto o primeiro MMIO está pendente |
| 7 | IRQ externa com prazo no meio do bloco de ALU |

Leituras incrementam um contador do host. A igualdade de valores e de
duas leituras efetivas verifica que as recusas não executaram efeitos de
leitura ocultos. Acessos de uma mesma instrução usam a mesma admissão por
ciclo; o teste não demonstra recusa depois de um primeiro acesso já aceito
daquela instrução.

Os traces verificam valores, endereço, largura, direção e ciclo de cada
callback contra o oráculo próprio. Nos pontos de retorno, os 16
registradores gerais, xPSR/flags, posição exata do clock e checksum da RAM
formam uma subsequência ordenada dos estados da referência. Toda a RAM
final de 4 KiB é comparada byte a byte, incluindo frames de exceção.
Cada recusa é repetida antes da admissão: consome zero instruções/ciclos,
mantém o estado e não chama o host.

A 12 MHz há fases fracionárias. O cliente usa inteiros de 128 bits e o
publicador frações exatas para conferir posição/fase contra o número de
instruções, sem tolerância em ponto flutuante. Isso valida o clock contado
por instrução do modelo, **não ciclos físicos ou precisão de silício**.
São duas frequências fixas por processo, não mudanças de frequência com
MMIO pendente.

No padrão 6, uma IRQ é entregue no ciclo 39, antes de admitir o MMIO
recusado. O handler altera R7, escreve no periférico e retorna. Os acessos
do handler e do programa principal, seus frames e flags coincidem com a
referência. No padrão 7, o cliente limita primeiro o grant ao prazo de
entrada no ciclo 20, dentro das instruções ALU; só então injeta a IRQ.
O guarda de MMIO não substitui esse limite externo.

No padrão 0 a 16 MHz/exclusivo foram observadas **44 chamadas run na
referência e 10 no protótipo**, para as mesmas 43 instruções e quatro
callbacks, incluindo as recusas repetidas de propósito. No padrão 4,
42→6 chamadas para 41 instruções. São contagens de chamadas neste
fixture; não são fatores de aceleração ou medições de throughput.

## Controles negativos

Todos os controles fecham handles pelo contrato de retry do backend:

- 32 processos pulam deliberadamente a restauração da instrução; o
  contador deixa de parar no ciclo pendente e o oráculo recusa.
- 32 desligam a admissão mantendo o host no instante anterior; há callback
  antecipado, inclusive leitura com efeito, e o oráculo recusa.
- Quatro do padrão 7 ignoram o prazo de IRQ no ciclo 20. São recusados por
  ultrapassar o limite, mesmo com a proteção de MMIO ainda ligada.

Os dois primeiros smokes também preservam falhas do runner, sem aceitá-las
como falhas da capacidade: o SDK reduzido precisava de sysroot explícito
para o cliente Windows; o cliente passou a usar o GCC completo identificado
por hash/dependências. Depois, o cliente passou a respeitar `EAGAIN/EBUSY`
no fechamento, como exige a ABI. A DLL nativa já compilada foi reutilizada,
após conferência de hashes e dos fontes exatos. As tentativas anteriores
ficaram privadas; a evidência publicada abaixo é da matriz final.

## Construção e evidência

Uma unidade nativa foi compilada e 721 objetos foram reutilizados do
[perfil próprio v2](PACOTE_REPLAY_PROPRIO_R02.md), cuja DLL de referência é
`07754d767720afd56cf81ddcfe74a6548dcb53fa56da8d7720051462ceb71fc7`.
As ampliações seguintes reutilizaram essa DLL diagnóstica, conferindo
fonte gerado e include. Cliente C e oito firmwares próprios foram
compilados para a rodada final. Não é outro build limpo do provider.
DLL diagnóstica: `22954426e95d02aa397cdf0fee3a5bf5535a50362b799a0090d23394eee71405`.

[Manifesto e pacote textual final](execucao/r10-mmio-rendezvous-final/manifesto.json):
175 entradas; ZIP SHA-256
`eaf5c2a9629db3f08eb9f9ad78b9e34f76b798674d25085fcf8fca8eda81fd04`.
Contém todos os 164 logs funcionais, estados, comandos, hashes e fontes
próprios executados/de referência. Não publica binários, corpos de SDK/
terceiros, saída bruta de compilador ou logs/sensores do PC.

O [pacote inicial](execucao/r10-mmio-rendezvous/manifesto.json) foi
preservado. Uma linha em branco com espaços no runner foi limpa na
conferência final; a matriz foi novamente executada e o pacote final
vincula exatamente esse fonte limpo, sem sobrescrever a publicação anterior.

```text
python engine/integration/qemu-static/prototype_mmio_rendezvous.py --native RELATORIO_DLL_V2 --descriptor F411_LQCHIP --output PASTA_NOVA
python engine/integration/qemu-static/publish_mmio_rendezvous.py --report PASTA_NOVA/report.json --output EVIDENCIA_NOVA
```

`--reuse-native RELATORIO_DIAGNOSTICO` evita recompilar uma DLL privada
idêntica, após verificar objetos, dependências e fonte/include do probe.
O runner não altera outputs anteriores. SDKs/artefatos externos continuam
necessários e identificados por hash; não encerra o gate R02.

## Próxima integração e limites

Antes de usar isso no circuito, falta uma capability por instância,
com geração/lifetime, estado pendente explícito e distinção de exit comum,
MMIO concluído e MMIO recusado. Reset/Stop precisa invalidá-la. O Scheduler
deve planejar essa fronteira **antes** de comprometer avanço do solver:
descobrir um MMIO anterior depois que o Core já passou dele não é válido.
Entradas/IRQs externas, eventos e aquisições limitam o lote. Mutações do
host durante a janela exigem admissão serializada, sem efeitos retroativos.
Circuitos com horizonte de entrada desconhecido precisam de fallback
conservador; esta prova não fornece previsão de cruzamentos analógicos.

Permanecem testes de SysTick/timers nativos, DMA, exclusivas/atomics, debug,
código automodificável, mudanças de clock, coortes de múltiplos cores,
Stop/Start com operação pendente e entrada em ns na borda de fases
fracionárias do Core. Nenhum desses gates é substituído pelos oito
programas. Não houve campanha de throughput/IRQ100k do circuito com esta
capacidade, pois ela ainda não está integrada. Grants/provider instalados
ficaram intactos; IRQ100k em tempo real e a meta integral permanecem abertos,
assim como plataformas/fidelidade, velocidades globais, soak, lifecycle
terminal e fonte/build/CI/notices/licenças independentes.
