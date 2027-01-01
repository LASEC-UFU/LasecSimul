# Perfil de exceções no domínio CPU/timer — R10

Nova medição: [ablação do frame básico](FRAME_IRQ_R10.md), 1,941369x no fixture
IRQ100k. Permissões/translation cache em RAM contígua foram medidas separadas e
juntas. Faltam controles MPU ativa e invalidação de código; ainda sem promoção.

Continuação implementada: [entrada persistente e sincronizações](DONO_PERSISTENTE_R10.md),
1,748643x no domínio fechado, ganho pareado 2,6227% para a combinação. A entrada
isolada não apresentou vantagem consistente. O frame em bloco segue pendente.

O resultado sem instrumentação continua sendo **1,692973x** no experimento
fechado de [MMIO possuído](MMIO_DOMINIO_R10.md). Esta campanha localiza custos
internos; não constitui uma nova medição de velocidade nem promoção ao produto.

Depois do [perfil no cliente](PERFIL_DOMINIO_R10.md), foram instrumentadas sete
unidades nativas do mesmo grafo de 722 unidades, reutilizando 715 por variante.
O cliente e o Core permaneceram inalterados. Duas variantes amostram uma a cada
67 ou 61 chamadas. Passaram seis processos: dois com snapshot integral e trace
MMIO comparados ao Core de referência e quatro sem trace para diagnóstico.

## Resultado e interpretação

Medianas das médias amostradas dos quatro processos sem trace, descontando o
par vazio de timestamps. São fases **inclusivas e aninhadas**, não parcelas
aditivas. Não subtrair médias de amostras independentes para obter um residual.

| Fase | Tempo aproximado por chamada |
|---|---:|
| Chamada pública de execução nativa | 5,39 µs |
| Execução da instância | 4,87 µs |
| Slice | 4,79 µs |
| Executor TCG, incluindo helpers e MMIO | 3,70 µs |
| Helper de interrupção, entrada ou retorno | 1,11 µs |
| Escrita MMIO nativa, incluindo callback | 0,85 µs |
| Callback de escrita no cliente | 0,69 µs |
| Empilhamento da exceção | 0,68 µs |
| Chamada pública de idle | 0,61 µs |
| Conclusão da exceção/NVIC | 0,28 µs |
| Recomposição do estado do NVIC | 0,15 µs |
| Sincronização do tempo nativo | 0,14 µs |
| Preparação do contador de instruções | 0,11 µs |
| Escrita de uma palavra da pilha | 0,064 µs |
| Leitura de uma palavra da pilha | 0,048 µs |

As contagens dos 200 ms virtuais, incluindo aquecimento, dão contexto aos
custos: 20.001 execuções, 19.999 idles, 60.001 sincronizações, 39.998 chamadas
ao helper de interrupção, 19.999 empilhamentos e 159.992 escritas e leituras
individuais da pilha. O NVIC recompôs o estado 59.998 vezes. A captura de
síndrome tem somente nove chamadas; sua média não é publicada por cobertura
insuficiente. Tempos pequenos estão próximos da resolução do contador e não
devem sustentar isoladamente uma decisão arquitetural.

O custo não está concentrado apenas na busca da IRQ pendente. A sequência de
exceção e os acessos individuais à pilha justificam investigação em conjunto
com a redução de passagens entre execução, idle e sincronização. Otimizar
somente o scan do NVIC não demonstra capacidade de atingir 3x.

## Próximas mudanças, antes de implementá-las

1. Experimentar uma entrada persistente no dono para executar uma sequência
   limitada de execução/idle/eventos. Conservar a semântica das sincronizações
   necessárias; não simplesmente suprimi-las. Parar em observação externa,
   pedido de saída, alteração de frequência e fim da concessão. Primeiro usar
   o domínio fechado; integração real exige propriedade, revogação e recuperação.
2. Investigar acesso em bloco ao frame de exceção somente quando for possível
   provar RAM contígua, permissões e ausência de efeitos/observadores para cada
   palavra. Preservar ordem, falhas parciais, MPU, FPU/lazy stacking, endian e
   checkpoints; fallback normal obrigatório. Uma cópia direta de memória sem
   essas condições não satisfaz o contrato.
3. Comparar cada mudança e sua combinação no mesmo binário/provedor quando
   possível, com baseline alternado, snapshot completo e casos negativos.
   Medir throughput sem instrumentação. Não multiplicar resultados de campanhas
   distintas para prever o ganho combinado.

Esses itens são hipóteses orientadas pelo perfil, **ainda não implementadas**.
Entrada persistente pode servir a outros backends; o frame de exceção depende
da ISA e não deve ser transplantado para FPGA/CLP como uma implementação comum.
O [catálogo transversal](../desempenho/REGISTRO_GANHOS_REUTILIZAVEIS.md) registra
o método e essas condições para futuros estudos.

## Validação e tentativas preservadas

Cada fase verifica que o número de amostras concluídas corresponde ao número
de chamadas e ao stride. Isso detecta uma amostra abandonada por longjmp neste
fixture; não certifica instrumentação em caminhos de falha ainda não executados.
Todos os scopes amostrados fecharam. As duas execuções com trace conservaram
CPU/snapshot, RAM, relógio e todos os acessos MMIO/timestamps do Core.

Uma chamada extra de limite é a recusa fora da execução verificada pelo cliente:
20.001 entradas nativas correspondem a 20.000 limites efetivos. O primeiro
verificador esperava somente os limites efetivos; foi corrigido sem descartar
a chamada nem alterar a execução. O log inicial está preservado.

As primeiras compilações diagnósticas identificaram colisão entre nomes de
helpers de composições antigas e resolução relativa de `trace.h` após mover o
fonte NVIC. A preparação final prioriza os helpers da instância atual e mantém
o include de trace do NVIC explicitamente associado ao fonte original. As
tentativas com erro foram preservadas; os provedores finais passaram a comparação
completa. Os fontes externos alterados são arquivados apenas como patches.

[Manifesto](execucao/r10-perfil-nativo-dominio-v1/manifesto.json) e
[evidência textual](execucao/r10-perfil-nativo-dominio-v1/evidencias.zip):
135 entradas, SHA-256
`076f11ac93936c68bb61d34eac22ddf1b6b33fca22a6435a55ef250106d849a8`.
Preparação `source-v6`, build `native-v3`, campanha `profile-v2`.
Ferramentas `owned_native_profile.h`, `prepare_owned_native_profile.py`,
`test_owned_native_profile.py` e `publish_owned_native_profile.py` em
`engine/integration/qemu-static/`.

Sem promoção de DLL/Core, sem nova alegação de throughput. IRQ100k 3x,
Scheduler/domínio com recuperação conjunta, velocidades globais, sete
plataformas/fidelidade, lifecycle/soak/RSS e distribuição continuam abertos.
A meta integral da auditoria permanece ativa.
