# Entrada persistente no dono e sincronizações reutilizadas — R10

Continuação: a [ablação do frame básico de IRQ](FRAME_IRQ_R10.md) chegou a
1,941369x com sete pares de janelas de um segundo virtual.

O domínio fechado CPU/timer chegou a **1,748643x**, com ganho pareado mediano
de **2,6227%** sobre o caminho público anterior no mesmo executável/provedor.
A entrada persistente isolada não apresentou vantagem consistente. A combinação
foi implementada e comparada diretamente, conforme a orientação de estudar
ganhos em conjunto. **3x e a integração ao produto continuam pendentes.**

## Mudança implementada

A API privada 210 acrescenta uma entrada limitada no runtime ARM exclusivo.
Dentro do callback, uma tabela estreita permite run, idle, IRQ e consulta de
idle usando o dispatch real da instância. O runtime fica ocupado durante o
callback: chamadas públicas e entradas persistentes aninhadas são recusadas.
Isso amortiza a entrada no runtime e as verificações do wrapper Core em um
caller fechado que não possui guardas de estado compartilhado.

A segunda mudança reutiliza uma sincronização concluída enquanto nada puder
alterar o tempo nativo. A entrada sincroniza normalmente. Run invalida antes
de executar qualquer instrução/MMIO e sincroniza ao terminar. Idle invalida
conservadoramente, mantendo a sincronização antes da operação seguinte.
IRQ e consulta de idle não avançam o relógio nem armam timers. A tabela não
oferece frequência, reset, mapa ou debug; chamadas públicas dessas operações
não entram no runtime ocupado. O estado não sobrevive ao callback.

As verificações existentes do dispatch e do runner foram mantidas. Uma época
atômica de pedido de saída interrompe a sequência antes da operação seguinte
e é conferida também ao retornar do callback. Há limite de operações por
entrada. Isso não é um watchdog contra um caller que bloqueie ou deixe de
chamar a tabela; o contrato é de caller síncrono confiável. O produto ainda
precisa integrar concessão de tempo/propriedade e revogação.

O cliente privado recompila o Session apenas para obter o handle do próprio
fixture; esse acesso não foi acrescentado ao produto. O grafo atual do Core
foi reutilizado. Por variante nativa, uma unidade própria foi recompilada e
721 reutilizadas. Exports 207, 208 e 209 continuam presentes.

## Comparação das combinações

Mesmo cliente, provedor e CPU/afinidade nas três opções. Sete rodadas alternam
e rotacionam as posições; cada janela principal mede um segundo virtual após
100 ms virtuais de aquecimento. Sem instrumentação de perfil ou compilação
durante a medição. O monitor do computador foi mantido.

| Opção | Mediana do fator efetivo | Razão pareada contra chamadas públicas |
|---|---:|---:|
| Chamadas públicas, MMIO possuído anterior | 1,701681x | referência |
| Entrada persistente, todas as sincronizações | 1,705245x | 1,000381 |
| Entrada persistente + sincronização reutilizada | **1,748643x** | **1,026227** |

A razão pareada da combinação sobre a entrada persistente foi 1,025450.
Todos os sete pares da combinação contra o caminho público foram positivos,
de 1,012861 a 1,083824. A entrada isolada apresentou grande variação e perdas:
não tratá-la como ganho robusto por si só. São somente sete rodadas, sem
certificação de desempenho em outros computadores.

A campanha com janelas de 100 ms virtuais deu razão pareada 1,029646 para a
combinação. As janelas foram ampliadas porque eram curtas e houve variação
relevante entre processos. São 42 janelas nas duas campanhas finais. Não
multiplicar razões de campanhas distintas nem atribuir 1,75x ao Core integrado:
esse fator é do domínio fechado deste documento.

## Correção e compatibilidade

- Em ambas as campanhas, cada opção conservou snapshot integral de CPU, RAM,
  relógio e trace MMIO/timestamps do Core. Passaram também as três opções no
  laço ocupado, com concessão 1.024, comparadas ao Core.
- Os controles verificam chamada fora da entrada, reentrada, chamada pública
  durante a entrada, thread errada, limite de operações e tentativa de usar a
  tabela durante callback MMIO. Todas as recusas esperadas foram observadas.
- O provedor que omite somente a guarda de época de saída falha no controle,
  com limpeza nativa. A variante correta interrompe a sequência. O pedido
  testado vem do próprio callback; origem concorrente real e integração da
  revogação ainda exigem cobertura própria.
- Passaram 48 processos do corpus vivo v1 e três processos da API 208,
  incluindo recuperação tardia de zero/uma unidade e consultas aceitas.
- Passaram dois processos de BusFault real pelo caminho público e dois pela
  entrada persistente. Unidade/bloco e público/persistente conservaram estado
  completo: CFSR, BFAR, HFSR, IPSR, relógio, RAM e snapshot integral.

O cliente captura exceções C++ antes da fronteira C e as relança depois da
limpeza do escopo; não lança através da ABI. As tentativas iniciais ficaram
preservadas: faltava o include de BQL; outra transformação encontrou dois
startups em vez da única entrada exclusiva pretendida. As seleções finais
foram corrigidas. Os scripts evoluíram durante as tentativas intermediárias;
não se afirma que seus hashes antigos coincidam com os arquivos atuais.

## Reaproveitamento e pendências

Entrar uma vez no dono pode servir a outros backends ou grupos FPGA/CLP com
contrato equivalente. Reutilizar sincronização depende da lista exata de
operações que alteram tempo, timers e participantes. Não generalizar o booleano
para modelos com produtores externos. A combinação fica registrada como G11
no [catálogo transversal](../desempenho/REGISTRO_GANHOS_REUTILIZAVEIS.md).

A economia é incremental. Chegar a 3x ainda exige aproximadamente 1,72 vez o
throughput atual, antes dos custos de integração geral. O
[perfil de exceções](PERFIL_EXCECOES_DOMINIO_R10.md) mantém o frame como próximo
alvo de investigação com potencial maior. Acesso em bloco ainda não foi
implementado: permissões, falhas parciais, efeitos, MPU/FPU/lazy stacking e
checkpoints precisam de fallback correto.

SysTick nativo ativo, frequência dinâmica, DMA/USART, observadores externos,
coortes/multicore, outras plataformas e recuperação conjunta não estão
certificados pelo novo caminho. Sem promoção. Os fatores globais
1/1,5/2/2,5/3/livre preservam frequências configuradas e instantes virtuais de
IRQ, DMA, áudio, gráficos e amostras. Suporte/fidelidade, lifecycle/soak/RSS e
fontes/SDK/notices/CI/distribuição continuam no objetivo integral ativo.

## Evidência

[Manifesto](execucao/r10-dono-persistente-v1/manifesto.json) e
[pacote textual](execucao/r10-dono-persistente-v1/evidencias.zip), 449 entradas.
SHA-256: `b396dbfb0d17e56c2b9f8b61aa6ea3f941e038f74fb50b9787c448388c5a39c5`.
Fonte `source-v3`, provedor `native-v3`, cliente `client-v3`, campanhas
`campaign-v2` e `campaign-long-v1`; corpus `regression-v1`, `accepted-v1`,
`fault-v1` e `persistent-fault-v1`, este com cliente `fault-client-v1`.
Receitas, fontes próprios, logs, hashes e RAM de teste em hex; sem DLL/OBJ,
SDK ou telemetria do computador. Relatórios finais e inputs revalidados.
