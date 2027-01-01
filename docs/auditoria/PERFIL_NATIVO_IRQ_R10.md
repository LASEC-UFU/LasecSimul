# Perfil nativo da composição IRQ100k — R10

Continuidade: o [recibo aceito foi implementado e medido](ESTADO_ACEITO_IRQ_R10.md).
A captura seletiva não trouxe ganho grande; não ativar no produto. O plano ao
fim deste diagnóstico é histórico. A próxima prova envolve CPU/periféricos no
mesmo domínio temporal, conservando os gates de causalidade e publicação.

O experimento com [blocos amortizados](BLOCOS_AMORTIZADOS_IRQ_R10.md) reduziu
40.000 blocos aceitos para 19.999. A próxima mudança precisa atacar também
consultas e execuções unitárias. O perfil desta etapa identifica esses custos;
**não é uma nova medição de velocidade**. O último resultado pareado sem
instrumentação continua sendo 0,342118x e razão 1,161691 sobre blocos curtos.
3x e a auditoria integral permanecem abertos.

## Escopo e prova

Instrumentação privada da composição nativa final da etapa anterior, com o
cliente gerenciado de limiar quatro ligado ao Main atual. Duas variantes de
amostragem, a cada 67 e 61 chamadas; três processos por variante. Dois processos
com tracing comparam RAM completa, snapshot público integral da CPU, 17
registradores, contador/clock e MMIO/timestamps com a referência sem perfil.
Quatro processos sem tracing fornecem os tempos diagnósticos. Todos passaram.

Cinco unidades nativas recompiladas por variante; 717 objetos reutilizados.
Exports, ordinais, recursos e imports preservados. Não houve mudança de fonte
do produto, promoção do provedor ou publicação de telemetria do computador.
Os dois headers pendentes de memória gerenciada continuam inputs identificados
da composição anterior, sem serem incluídos neste commit como alteração própria.

## Contagens por 200 ms virtuais

Incluem 100 ms de aquecimento e 100 ms da janela. As contagens abaixo são do
processo diagnóstico sem tracing; snapshots acrescentam chamadas de observação.

| Operação | Chamadas |
|---|---:|
| Despacho nativo genérico | 340.091 |
| Consulta de registrador, principalmente PC do planejador | 80.015 |
| Consulta de espera/deadline | 100.017 |
| Consulta do contador | 40.001 |
| Execução RUN no despacho | 80.039 |
| Avanço IDLE no despacho | 40.000 |
| Execução efetiva TCG | 80.038 |
| TCG futuro que termina sinalizando MMIO | 21 |
| TCG futuro sem sinal de saída MMIO | 20.001 |
| TCG normal que termina sinalizando MMIO | 20.006 |
| TCG normal sem sinal de saída MMIO | 40.010 |
| Abertura de futuro | 20.021 |
| Execução normal pelo protocolo vivo | 60.016 |
| Resolução do futuro | 20.021 |

As três consultas somam **220.033**, cerca de **64,7% dos despachos**. Isso mede
quantidade, não participação no tempo total. A categoria TCG/MMIO usa o sinal
`io->mmio_exit` ao retornar do executor; não conta cada acesso interno. IRQ
entra pela API de ingresso e por isso o contador do case IRQ genérico é zero.

## Tempos diagnósticos

Mediana das médias amostradas dos quatro processos sem tracing, descontando
o par vazio de timestamps. Resumo exige pelo menos 32 amostras em cada processo.
Categorias insuficientes aparecem como `null`, nunca como operação de custo zero.

| Fase | Aproximadamente |
|---|---:|
| Abertura + execução de futuro, incluindo passagem ao dono | 6,44 µs |
| Execução normal, incluindo passagem ao dono | 2,51 µs |
| Resolução, incluindo passagem ao dono | 1,28 µs |
| Abertura do checkpoint | 1,59 µs |
| Captura do frame | 0,47 µs |
| TCG futuro sem saída MMIO | 2,26 µs |
| TCG normal com saída MMIO | 1,17 µs |
| TCG normal sem saída MMIO | 0,98 µs |
| Case GET dentro do despacho | 0,30 µs |
| Case IDLE_QUERY dentro do despacho | 0,19 µs |

Fases são aninhadas e inclusivas. TCG com MMIO inclui callback do Core; não é
tempo isolado de tradução ou de código gerado. Tempos dos cases não incluem
toda a passagem pela fibra. Não somar fases, atribuir todo o custo ao TCG ou
calcular limite físico de velocidade com este build instrumentado. A captura
do frame é apenas parte da abertura; otimizar somente a cópia não elimina o
custo recorrente de protocolo e execução.

## Falha encontrada no diagnóstico

A primeira classificação acrescentada retornou contagens corretas de chamadas,
mas zero amostras nas quatro categorias, contrariando o total TCG. O teste
recusou a execução. A inspeção do objeto MinGW mostrou atualizações vetoriais
de amostras usando referência ao template TLS em vez do endereço resolvido
da thread. Um accessor sem inlining conserva esse endereço nas atualizações.

A versão final exige que chamadas, amostras **e ticks** das quatro categorias
somem exatamente o total TCG em cada processo. Também concilia todos os cases
com o total de despachos. A tentativa recusada e seus fontes/logs foram
preservados. Isso corrige a ferramenta de diagnóstico, não demonstra defeito
equivalente no provedor de produção nem autoriza extrapolação a outros dados TLS.

## Próxima alteração combinada

1. **Recibo de estado aceito:** experimentar uma extensão privada versionada,
   preservando as APIs anteriores, para devolver PC, contador e idle/deadline
   junto da conclusão de RUN, resolução, ingresso e IDLE. Coletar sob o dono
   depois das mutações/timers. Estado privado ativo nunca pode ser apresentado
   como aceito, nem uma consulta em cache contornar a guarda de acesso.
2. **Validade explícita:** vincular o recibo a instância, geração, revisão e
   sequência de mutação. Invalidar antes de qualquer mutação, execução futura,
   reset, frequência, debug, mapa ou falha parcial. Pedido assíncrono de saída
   precisa de epoch atômica ou recusa conservadora do cache; pode alterar a
   resposta de espera sem passar pelo dono. Serviço/multicore ficam no fallback
   até terem contrato e prova próprios.
3. **Reduzir entradas unitárias em conjunto:** medir a composição com a fronteira
   STR e o mínimo quatro já existentes. O recibo sozinho não remove as 80 mil
   entradas TCG. Avaliar execução até uma fronteira causal com publicação dos
   efeitos no instante virtual correto; mudanças nos produtores/periféricos
   precisam participar da reserva. Não atravessar IRQ/DMA/observação desconhecida
   por uma suposição de circuito fechado.
4. **Gates antes da promoção:** diferencial completo, recuperação em empate de
   timestamp e no interior de IRQ, invalidações e saída assíncrona; controles
   negativos de recibo obsoleto/futuro; regressão por frequência e perfil; depois
   benchmark pareado sem instrumentação e ablação das peças combinadas.

Esse é o próximo experimento de arquitetura, **ainda não implementado** nesta
etapa. A meta continua 1 segundo real = 3 segundos virtuais com frequências
configuradas preservadas, IRQ/DMA/amostras ordenados e escala global para MCU,
FPGA, CLP e demais participantes. Não substituir isso por cache de fixture ou
por aumento fictício da frequência configurada.

## Evidência preservada

[Manifesto](execucao/r10-perfil-nativo-v1/manifesto.json) e
[pacote textual](execucao/r10-perfil-nativo-v1/evidencias.zip), 113 entradas.
SHA-256 do ZIP: `2f430a0463d4477a74a935a3f4f358a974c15dabc094fd609020e8eebd00f43b`.
O pacote contém comandos, fontes próprios instrumentados, recibos, logs e
snapshots; não contém DLL/OBJ, SDK integral, corpo externo cputlb.c ou logPC.

Ferramentas: `prepare_live_native_profile.py`, `live_native_profile.h`,
`test_live_native_profile.py`, `publish_live_native_profile.py`, em
`engine/integration/qemu-static/`. O manifesto verifica hashes e resultados da
composição atual. As tentativas anteriores são históricas e não substituem a
campanha final `campaign-v4` / Native `native-v3` / fonte `source-v5`.

Sete plataformas/fidelidade, reserva geral, integração do runtime do produto,
lifecycle/soak/RSS e fontes/SDK/notices/CI/distribuição continuam pendentes.
