# Consulta limitada antes da espera Core/GHDL

R09/R10: incorporada uma otimização da sincronização Windows em `GhdlArenaBridge.cpp` e `lasecsimul_vpi.c`. O circuito simples com FPGA e aquisição a 48 kHz passou a acompanhar o fator solicitado de 3x nas três janelas curtas, com mediana 3,000x. Em Livre, a mediana foi 7,581x. Isso é avanço de um fixture real do Core principal; não encerra o gate de desempenho global ou a auditoria integral.

## Investigação e mudança

O [ensaio anterior](CADENCIA_FPGA_AUDIO_R10.md) encontrou cerca de 1,3–1,5x com FPGA/áudio, enquanto o FPGA sem áudio acompanhava 3x. Um novo controle ligou o mesmo clock diretamente ao AudioOut, sem FPGA ou processo GHDL. Em Livre com perfil habilitado, obteve 22,455x de mediana e leu 3.774.319 amostras, validando sequência, timestamps de 48 kHz e tensões finitas. Esse controle muda a composição e não é um ganho obtido no produto; ajudou a selecionar a fronteira Core/GHDL para investigação.

A candidata faz **no máximo 128 consultas**, com `YieldProcessor()`, ao contador compartilhado antes de recorrer à espera por evento. No Core consulta `replySeq` com acquire; no VPI consulta `commandSeq` com acquire e compara com o último comando já tratado. Os loops exteriores continuam decidindo se a resposta/comando está pronto. A mudança não publica, confirma ou consome comandos durante essa consulta. Contadores release/acquire, execução RTL, limites de avanço, watchdog, timeout e fallback continuam no protocolo existente. O caminho POSIX mantém sua espera anterior; a assinatura interna do helper VPI passa a receber o contador observado.

A quantidade é fixa; não há loop de consulta ilimitado. Isso limita o trabalho ativo por chamada, mas não constitui limite de CPU agregado nem comprovação de energia/temperatura em cargas prolongadas. Os tempos de CPU do benchmark têm resolução grosseira e não incluem o processo filho GHDL; valores zero nas janelas rápidas não significam ausência de consumo.

## Evidência antes da incorporação

As cópias privadas preservaram os fontes anteriores e reconstruíram os dois lados com os mesmos compiladores/opções por lado. Foram medidas quatro combinações: evento/evento, consulta/evento, evento/consulta e consulta/consulta. Sete rodadas alternaram/rotacionaram a ordem; cada processo aqueceu 64 comandos e mediu 4.096, com conferência exata dos replies e dos tempos virtuais. Afinidade da thread cliente foi restaurada; não houve controle de frequência do host.

| Combinação Core / VPI | Mediana por 4.096 comandos |
|---|---:|
| evento / evento | 44,136 ms |
| consulta limitada / evento | 4,957 ms |
| evento / consulta limitada | 14,869 ms |
| consulta limitada / consulta limitada | 4,456 ms |

A mediana das sete razões pareadas evento/evento sobre consulta/consulta foi **9,102x**. Não é multiplicador de velocidade do circuito. Os quatro RTLs deliberadamente incorretos foram rejeitados. O teste de arena passou com MSVC e GCC; o cliente candidato também confirmou 512 comandos exatos com o VPI antigo instalado e rejeitou o RTL incorreto nessa combinação.

Uma montagem incremental privada do executável principal reutilizou 84 objetos aceitos e recompilou somente o bridge com as opções do target principal, acrescentando o include do diretório original para resolver o header da cópia. Ligou o main real e criou recibos do par sobre nove arquivos de feature em uma árvore privada, incluindo as duas fontes candidatas. Não é build limpo nem substituição do main. O runner passou a aceitar essa árvore explícita, sem usar recibos de fontes antigas para a candidata.

## Core principal com áudio

Doze processos sequenciais, seis fatores × com/sem áudio, com 500 ms de aquecimento e três janelas de aproximadamente um segundo por processo. Reutiliza o intervalo calculado pela extensão, não a GUI ou seu fluxo completo de áudio. Medianas e faixas são das três janelas do mesmo processo, não de repetições independentes.

| Solicitado | Sem áudio | Com áudio | Faixa com áudio |
|---|---:|---:|---:|
| 1,00x | 1,000x | 1,000x | 0,999–1,000x |
| 1,50x | 1,499x | 1,499x | 1,498–1,501x |
| 2,00x | 2,003x | 2,000x | 1,936–2,064x |
| 2,50x | 2,500x | 2,499x | 2,411–2,499x |
| 3,00x | 2,998x | 3,000x | 2,993–3,003x |
| Livre | 45,228x | 7,581x | 6,061–8,354x |

As páginas lidas mantiveram sequência, geração, timestamps racionais exatos e `lost == 0`. As durações virtuais diferem por execução: seus hashes integrais são recibos, sem comparação indevida de janelas distintas. O resultado anterior de 1,326x com áudio solicitado a 3x é uma referência observada em outro bloco, não uma estimativa causal pareada do ganho do circuito.

## Regressões e incorporação

A matriz mista recompilou um cliente de teste sobre 79 objetos comuns aceitos e o bridge candidato; preservou a DLL ARM canônica. Passaram **14 cenários exclusivo/serviço**, nos fatores 1/1,5/2/2,5/3/Livre e troca 1→3. Os históricos completos coincidiram com a referência já publicada em R09:

- Áudio: 38.641 amostras por leitor/caso, hash `8650d7612f6b911966b8766b653c5729c3b0eafc4fed73441f4b82e62d388904`.
- Osciloscópio: 8.051 linhas/caso, hash `b639feb64047305f100978f8e60ca17c446ebda96f73ce2e06917cea03ba94ec`.
- Analisador: 8.051 linhas/caso, hash `3272eae4375754e7d5bb50c28a526d329cbb37fb16f19b2dc62a646b86d1f51b`.

Total: 540.974 amostras por leitor e 112.714 linhas de cada gráfico, com retenção do leitor lento, pausa e cauda de Stop preservadas. Dois firmwares sem eco foram recusados; a regressão FPGA/CLP sem MCU passou. A igualdade de dados não mede throughput sustentado do circuito misto.

Após esses gates, os **dois arquivos exatos medidos** foram copiados para o repositório. Sete cenários IPC sobre o main real passaram, com prefixo comum de 4.096 amostras, leitores iguais, retenção, pausa e fechamento. O builder normal recompilou o VPI a partir das fontes incorporadas e seu recibo foi validado contra o Core candidato. Os binários instalados não foram sobrescritos. Os relatórios de montagem/experimento conservam `promoted: false`, que descreve seu momento de criação; a incorporação posterior das fontes está registrada no manifesto desta etapa.

## Reprodução, limites e continuidade

Scripts: `experiment_fpga_bounded_poll.py`, `assemble_fpga_bounded_candidate.py`, `benchmark-fpga-cadence.cjs` e `test_checked_three_engine_speed.py --pair-candidate`. A campanha histórica parte dos snapshots anteriores guardados na evidência; executar novamente o gerador sobre as fontes já incorporadas não reproduz automaticamente o controle antigo. O Core/VPI corrente segue os builders e os recibos de [R02](PAR_CORE_VPI_R02.md). Não houve compilação concorrente às medidas; compilação usou no máximo dois jobs.

[Manifesto](execucao/r10-fpga-bounded-poll/manifesto.json) e [evidência textual](execucao/r10-fpga-bounded-poll/evidencia-texto.zip): **129 entradas**, ZIP SHA-256 `c539347211f5e254c0fbc53c1efad4d6ee54a0b6a9ccded1eee85540b2d7a423`. Fontes próprias, relatórios e logs selecionados; logs de compilador permanecem privados, com hashes. O publicador confere snapshots executados dos inputs históricos que mudaram após a incorporação e confere os bytes das duas fontes incorporadas contra a candidata medida. Sem binários, corpos de terceiros ou telemetria privada do computador.

Faltam repetições independentes e execução prolongada/RSS/CPU agregado, throughput da composição completa e interface/áudio real. Não foi medida melhora em IRQ100k nem resolvida a causalidade histórica de 1,714x. Lifecycle, suporte/fidelidade das plataformas prioritárias, hardware físico, distribuição, fonte correspondente/SDK, CI e licenças continuam abertos. A meta integral da auditoria permanece ativa.
