# Otimização entre unidades na fronteira ARM

R10 parcial: LTO nos sete arquivos próprios que envolvem a execução ARM **não demonstrou ganho consistente em IRQ100k**. A fonte, os grants, as verificações nativas e o provider de produção permaneceram inalterados. A candidata privada não foi promovida.

## Hipótese e composição

O [perfil de preparação](IRQ_COMPILADORES_PREPARACAO_R10.md) aponta custos na preparação e execução de cada slice. O experimento testou se otimizar chamadas entre unidades, sem remover contratos, amortizaria parte desses custos. Foram usados `arm_engine.c`, `arm_runtime.c`, `arm_instance.c`, `arm_slice.c`, `arm_run.c`, `host_io.c` e `prepared_run.c`, todos próprios e com bytes iguais aos da fonte canônica.

As duas variantes recompilaram essas sete unidades, usando os comandos registrados, incluindo `-O2`, os mesmos headers e as mesmas demais opções. A variante LTO acrescentou `-flto=2` na compilação e link; a padrão não. O include da árvore própria canônica foi priorizado em ambas. Os outros 715 objetos do grafo de 722 unidades foram reutilizados, incluindo o recurso. Não houve rebuild limpo nem alteração de fonte, remoção manual de verificações, ampliação de grant, execução especulativa ou supressão de timers/MMIO.

A referência canônica continua sendo a DLL `6a62e74826a91982ee28427a20e1181d2f0ac53e720be6ca20aec93bf6217aeb`. Foram verificadas suas fontes, dependências, objetos, inputs de link e bytes. O registro da composição reduzida fornece os comandos dos objetos reutilizados; os comandos posteriores prevalecem para unidades atualizadas. Cada scan novo foi confrontado com os hashes dos dois registros aceitos.

## Gates funcionais e recuperação da execução

O mesmo executável Core benchmark da [comparação anterior](CONTABILIZACAO_POSICAO_R10.md), em sua variante de referência, executou os dois providers. O cliente instrumentado correspondente foi usado separadamente para traces e RAM; os tempos desses processos não entram na comparação de throughput.

Passaram seis processos de trace: canônico/padrão/LTO × exclusivo/serviço. Cada um produziu 20.006 escritas MMIO aceitas pelo Core; endereços, larguras, valores, timestamps e ordem coincidiram. As imagens completas de RAM em 100/200 ms coincidiram. Os sete controles do comparador rejeitaram timestamp, endereço, largura, valor, perda, duplicação e ordem incorretos. Os quatro processos com firmware de incremento incorreto foram recusados. O fixture não lê MMIO e não fornece trace completo de NVIC/entrega de IRQ.

A primeira execução terminou por erro do runner ao registrar sua primeira janela: o JSON já continha `backend`, e a construção do registro repetia esse nome. Compilações, links e controles anteriores ficaram preservados. O campo auxiliar foi corrigido para `backendName`, e a nova execução reutilizou os 14 objetos e duas DLLs já produzidos. Antes do reúso, conferiu igualdade exata dos 30 comandos de scan/compilação/link, logs por hash, fontes próprias, closures, respostas de link e artefatos. Não recompilou ou sobrescreveu o build anterior; os controles funcionais foram executados novamente. A primeira janela isolada não integra as estatísticas finais.

## Comparação de throughput

Foram 56 janelas: 14 pares × dois backends × duas variantes. Cada processo aquece 100 ms virtuais e mede outros 100 ms, IRQ100k e clock nominal de 16 MHz, Livre. Confirmaram 10.000 IRQs, intervalo virtual exato, ausência de profiling/snapshot na janela e encerramento completo. O owner foi fixado na CPU lógica 4 e sua afinidade restaurada. Não houve compilação durante as medidas. Frequência/carga do host e plano de energia não foram isolados nem registrados por esse runner.

| Caminho | Mediana padrão | Mediana LTO | Mediana da razão pareada LTO/padrão | Pares mais rápidos com LTO |
|---|---:|---:|---:|---:|
| Exclusivo | 0,312217x | 0,311413x | 0,997089 (−0,291%) | 6/14 |
| Serviço | 0,310426x | 0,309624x | 1,003579 (+0,358%) | 7/14 |

As medianas por bloco de sete pares também não sustentaram promoção:

| Caminho / bloco | Padrão | LTO |
|---|---:|---:|
| Exclusivo / primeiro | 0,311775x | 0,311702x |
| Exclusivo / segundo | 0,313259x | 0,309378x |
| Serviço / primeiro | 0,309396x | 0,309025x |
| Serviço / segundo | 0,310562x | 0,310167x |

Razões pareadas e razões entre medianas são estatísticas distintas; o sinal positivo da mediana pareada no serviço não contradiz suas medianas absolutas menores. Houve dispersão importante: razões individuais de 0,8934 a 1,2349 no exclusivo e de 0,7928 a 1,3827 no serviço, todas preservadas. Não se usa o maior par como ganho representativo. Tampouco se atribui causalmente a diferença entre este bloco perto de 0,31x e campanhas antigas perto de 0,28x a LTO ou a uma correção histórica.

## Decisão e evidência

Não alterar a recipe de produção ou promover a DLL candidata com base neste resultado. Não foi executado o corpus completo da candidata, pois o gate inicial de desempenho não foi atingido. O teste não prova que toda forma de LTO seja inútil; limita-se a sete unidades, estas opções e esta carga. Também não determina uma única causa para todo o custo de slice. A próxima mudança deve reduzir trabalho efetivo demonstrado, preservando admissão de entradas, fronteiras MMIO/clock e ordenação de IRQ; ampliar grants indiscriminadamente continua fora do contrato do circuito.

Scripts: `experiment_native_boundary_lto.py` e `publish_native_boundary_lto.py`. O primeiro recebe `--native`, `--registry`, `--benchmark` e `--output`; `--reuse-build` aceita um build anterior somente quando comandos, dependências e respostas coincidem. Os três relatórios e seus arquivos imutáveis continuam necessários; não é bootstrap de checkout limpo.

[Manifesto](execucao/r10-native-boundary-lto/manifesto.json) e [evidência textual](execucao/r10-native-boundary-lto/evidencia-texto.zip): **106 entradas**, ZIP SHA-256 `14a40cf8f567060cf8a363a5eb191fdb02d16239b877d19979b4c5316e1d6f2c`. Incluem fontes próprias, registros de compilação preservados, closures, respostas, dados funcionais e todas as janelas finais. Logs de compilação/link/scan ficam privados, com recibos SHA; não inclui binários, corpos de terceiros ou telemetria do PC. O monitor privado foi mantido ativo.

IRQ100k em tempo real, causalidade de 1,714x, composição global de velocidades, lifecycle completo, mil ciclos/soak prolongado, plataformas e fidelidade física, distribuição/fontes/SDK/licenças/CI permanecem abertos. A meta integral da auditoria continua ativa.
