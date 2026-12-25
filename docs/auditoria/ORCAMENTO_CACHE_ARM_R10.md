# Orçamento de cache TCG no backend ARM

R02/R10 parcial: os bootstraps ARM legado e serviço passam a especificar **`tb-size=64`**, orçamento de 64 MiB para o cache de tradução. Nas seis comparações do host real, a mediana da redução de memória privada comprometida foi **961,934 MiB por processo**. Os dados do corpus e os gates MMIO/RAM foram preservados. A DLL instalada e os pacotes-fonte congelados anteriores permanecem inalterados; a opção passa a valer nas novas builds nativas que incorporem estes dois fontes.

## Mudança e composição

O [ensaio de mil reaberturas](MIL_REAPERTURAS_SERVICO_R10.md) identificou cerca de 1 GiB de compromisso privado e confirmou a definição-base TCG de 1 GiB no grafo utilizado. A mudança acrescenta a propriedade de acelerador nos arrays de argumentos de `arm_runtime.c` e `arm_service.inc`. Mantém `thread=single`, icount, clocks, grants e demais operações. Xtensa permanece com sua configuração anterior.

A candidata privada, SHA-256 `d614df5492d4cb4d3c9480b9c4d9eef7345ad8db6ebb5c5239553f0976272027`, recompilou uma unidade própria (`arm_runtime.c`, que compõe o serviço) e reutilizou 721 objetos verificados. Os dois fontes gerados foram posteriormente copiados, com os mesmos bytes medidos, para o repositório. Não houve rebuild limpo, troca de provider instalado ou promoção dos marcadores nativos anteriores.

A primeira preparação rejeitou um scan de dependências que usava caminhos antigos do comando de scan registrado. O builder foi corrigido para derivar o scan do **comando de compilação efetivo**, retirando suas opções de escrita e conservando os includes. A closure aceita inclui os dois fontes candidatos e os headers verificados da composição; as tentativas anteriores ficaram privadas e preservadas.

## Memória e comportamento do host

O mesmo cliente Core GCC/MSVC da campanha anterior executou 64 reaberturas com peer persistente, em três modos e dois providers: 12 processos sequenciais. As observações de memória ocorrem na rodada 64, no mesmo ponto lógico. A saída funcional coincidiu após retirar as linhas privadas de recursos e verificar a mudança esperada do tamanho liberado do cache.

| Compilador / modo | Padrão anterior | Cache 64 MiB | Redução privada |
|---|---:|---:|---:|
| GCC / normal | 1.047,895 MiB | 86,008 MiB | 961,887 MiB |
| GCC / fronteira | 1.049,578 MiB | 86,031 MiB | 963,547 MiB |
| GCC / exceção | 1.047,879 MiB | 87,875 MiB | 960,004 MiB |
| MSVC / normal | 1.049,562 MiB | 87,582 MiB | 961,980 MiB |
| MSVC / fronteira | 1.049,371 MiB | 85,898 MiB | 963,473 MiB |
| MSVC / exceção | 1.047,781 MiB | 87,410 MiB | 960,371 MiB |

Compromisso privado e working set residente são grandezas diferentes. O resultado não significa que aproximadamente 960 MiB de RAM física estavam residentes ou foram liberados. O manifesto guarda as observações de residência e handles por comparação. Também não diagnostica a causa dos travamentos do PC, temperatura ou saúde global do computador.

O comparador inicial de memória recusou corretamente a diferença de bytes na mensagem de cleanup. A versão final exige o valor exato anterior de 1.073.741.824 bytes e o novo de 67.108.864; preserva a mensagem de liberação e o marcador de JIT removido. Não ignora o cleanup inteiro.

## Corpus, MMIO e tempo

Passaram **147 processos** do corpus congelado: 20 clientes nativos, 12 Scheduler, 48 Arduino e 67 HAL. Os executáveis, descritores, firmwares e ambientes foram verificados por hash. O replay compara todos os bytes, com duas exceções delimitadas: o tamanho exato esperado na mensagem de liberação do cache e o contador diagnóstico de tentativas do cliente idle já usado no comparador anterior. Estado guest, MMIO, IRQ, snapshots, encerramento e demais mensagens continuam comparados. Controles recusaram tamanho de cache incorreto e perda do marcador de JIT removido.

Nos quatro processos instrumentados padrão/cache64 × exclusivo/serviço, as 20.006 escritas MMIO, incluindo ordem e timestamps, coincidiram. As imagens completas de RAM em 100/200 ms também coincidiram. Sete corrupções do trace e quatro firmwares de incremento incorreto foram recusados. O fixture de IRQ não lê MMIO e não equivale a um trace completo de NVIC/IRQ.

Foram medidas **56 janelas de IRQ100k**, 14 pares por backend, com 100 ms virtuais de aquecimento e 100 ms medidos, clock nominal de 16 MHz, Livre. O owner restaurou sua afinidade; não houve compilação durante as medidas. Frequência/carga e plano de energia não foram isolados.

| Caminho | Mediana anterior | Mediana cache64 | Mediana da razão pareada | Pares cache64 mais rápidos |
|---|---:|---:|---:|---:|
| Exclusivo | 0,312461x | 0,312440x | 1,002723 (+0,272%) | 7/14 |
| Serviço | 0,310086x | 0,310980x | 1,005842 (+0,584%) | 11/14 |

No exclusivo, o primeiro bloco favoreceu cache64 e o segundo favoreceu a referência. No serviço, as medianas de ambos os blocos favoreceram cache64 por valores pequenos. Isso não demonstra ganho universal de velocidade; não apareceu regressão consistente nessa carga. IRQ100k continua abaixo de tempo real, e a causa histórica de 1,714x permanece aberta.

## Pressão, reciclagem e invalidação

`native_cache_pressure.cpp` executa 32.760 blocos guest distintos em duas passagens, com literal único por bloco. A segunda passagem altera os literais e invalida a faixa. Em cada bloco confere R0, a palavra gravada em RAM, PC de saída e quantidade nominal de execução. São 65.520 blocos e 262.080 unidades de execução por variante; não são ciclos físicos certificados do Cortex-M.

O provider real de 64 MiB e dois providers diagnósticos privados passaram com o mesmo checksum `98383338963000`. Nos diagnósticos, um contador de leitura observa reciclagens do TCG: **18 em cada passagem com 1 MiB**, contra zero em cada passagem com 64 MiB. O contador não foi adicionado aos fontes de produção, e seu lookup foi recusado pelo provider real. A comparação força reciclagem sob pressão e preserva os dados após retradução e invalidação. Os três programas com literal deliberadamente incorreto foram recusados.

É pressão de uma CPU isolada, sem MMIO/entradas externas; seu grant de quatro unidades não foi aplicado ao Core/circuito. Não certifica pressão em coortes, todas as cargas ou outras arquiteturas.

## Reprodução e evidência

Runners: `build_arm_cache_candidate.py`, `test_arm_cache_candidate.py`, `test_native_cache_pressure.py` e `publish_arm_cache_budget.py`. O builder é um experimento sobre a baseline anterior: exige os fontes próprios correspondentes àquela baseline. Para repetir a campanha após a incorporação, usar um checkout isolado anterior (`4a2937c4c`) com os runners novos e os inputs congelados, ou restaurar os snapshots `before-*` em uma árvore isolada. Não restaurar fontes sobre o checkout em uso nem sobrescrever artefatos aceitos. Ainda não é bootstrap limpo ou atualização dos pacotes-fonte nativos congelados.

[Manifesto](execucao/r10-arm-cache64/manifesto.json) e [evidência textual](execucao/r10-arm-cache64/evidencia-texto.zip): **264 entradas**, ZIP SHA-256 `279277dacad1a64b61501207d4e9ab1d400b782c378c775ba1fcd77c3fa31831`. Incluem fontes próprios anteriores/candidatos/incorporados, metadados de build, corpus, traces, snapshots de RAM, janelas e pressão. Os logs sem amostras privadas conservam seus bytes; os 12 logs filtrados têm hashes original/publicado e contagem de linhas retiradas. O relatório público substitui as amostras brutas de recursos pelas seis comparações; seu hash privado original permanece registrado. Sem binários, corpos de SDK/QEMU, sensores ou logs privados do PC.

Próximos gates: incorporar a mudança à recipe/pacote-fonte reconstruível e à seleção/distribuição do provider, ampliar soak e pressão integrada, avaliar Xtensa e demais perfis. Lifecycle/restart/unload completos, IRQ100k em tempo real, plataformas/fidelidade física, fatores na composição completa, fontes/SDK/licenças/CI e a meta integral continuam abertos.
