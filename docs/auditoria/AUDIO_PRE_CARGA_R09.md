# Progresso da fila de áudio e medição de cadência — R09

Esta etapa corrige uma condição de espera circular no monitor ao vivo e delimita as amostras de tempo usadas pelos testes. A aquisição bruta, o tamanho da fila, os recibos e o Core permanecem com os mesmos contratos. A auditoria integral continua ativa.

## Causa e correção

A 48 kHz e 3x, a pré-carga anterior aguardava 5.760 amostras antes de começar a renderizar. Com 4.500 amostras já aceitas, o próximo lote de 4.096 não cabia na fila de 8.192: a soma seria 8.596. O Worklet não consumia por ainda aguardar a pré-carga, enquanto o monitor não podia admitir a próxima página. Nenhum recibo de consumo liberava espaço. A situação podia ocorrer na partida ou depois de uma falta de dados; alterar para Livre reduzia o alvo de pré-carga e desfazia a espera, escondendo o defeito em trechos posteriores.

O alvo agora é limitado por `capacidade − maior página admitida + 1`. Para capacidade 8.192 e página 4.096, o máximo é 4.097. Assim, qualquer preenchimento inteiro abaixo do alvo ainda admite uma página máxima: `q < alvo` implica `q + página <= capacidade`. Ao atingir o alvo, o Worklet começa a renderizar. Mantém-se a procura por 40 ms quando couber nesse limite; a 48 kHz/3x o teto corresponde a aproximadamente 28,45 ms. Isso não é garantia de latência total nem elimina as faltas causadas por produtor ou transporte lentos.

O ensaio `run-audio-live-prefill.cjs` carrega o Worklet real em Chromium e entrega páginas de 3.000 e 1.500 amostras, com o consumo inicialmente desativado. A terceira página, de 4.096, é recusada por falta de espaço. Ao ativar o consumo, a versão corrigida rende e permite repetir/admitir a página pendente. O controle negativo restaura somente a expressão de pré-carga anterior: a fila permanece sem consumir por 250 ms, sem admitir a página. O mesmo caso é repetido depois de esvaziar uma fila e observar a falta de dados. Não são pedidos de áudio sintético ao Core; este ensaio isola o progresso do Worklet e não mede throughput da simulação.

O teste puro do resampler verifica o invariante de admissão em quatro capacidades, três taxas de entrada e seis fatores, além dos casos anteriores de fase/valores entre páginas. Não houve aumento da capacidade da fila nem descarte para resolver o problema.

## Medição

Os testes anteriores calculavam o denominador no processo controlador depois de analisar o sinal no navegador. No VS Code, incluíam ainda a latência do arquivo de controle e de sua leitura pelo controlador. Esses intervalos não delimitavam exatamente as duas consultas ao tempo virtual. A diferença contaminava a estimativa; não prova que toda a lentidão anterior era erro de medição.

O helper `audio-live-timing.cjs` coleta timestamps monotônicos imediatamente antes e depois de cada consulta ao Core, no mesmo processo que faz a consulta. O instante real da amostra pertence a esse intervalo. Dois pares fornecem o menor e o maior intervalo de parede possíveis e, portanto, limites inferior/superior para a razão virtual/parede. O valor central usa os pontos médios. FFT, atualização de relatório e transporte de controle ficam fora desses limites. O relatório também conserva a estimativa contaminada e o custo da análise para comparação.

O teste Node usa um relógio de referência a 2x, intervalos conhecidos e limites inválidos. Seu controle negativo mostra que adicionar 100 ms de análise a uma janela conhecida de 100 ms reduz artificialmente a estimativa de 2x para 1x. O gate curto de cadência usa agora o limite inferior, além da ausência de novas faltas, sem relaxar o limiar anterior de 90% do fator solicitado.

O fixture VS Code registra agregados de chamadas de leitura/ACK por consumidor e snapshots de métricas já existentes no Core. Latências RPC são inclusivas e podem se sobrepor; não são tempos exclusivos de CPU nem devem ser somadas como orçamento de execução. Respostas ainda não prontas são contadas separadamente, sem introduzir NaN na contagem de linhas. O perfil interno detalhado do Core permanece desativado. Em particular, zero em `advanceLimitWaitNanoseconds` não prova ausência de retenção por consumidor: o Scheduler possui outro caminho de espera para esse caso, sem esse contador.

## Campanha final

Passaram as três compilações TypeScript, testes de buffer/resampler/encoder/fluxos/painel/CoreClient, o controle negativo do reinício DC, captura Core real, gravação em disco e reprodução gravada. O arquivo longo voltou a gravar/reler 17 milhões de amostras, com 222 cortes da última página, falhas de escrita/sync e recuperação após encerramento forçado. Os sete cenários de disco/Core totalizaram 144.251 amostras, com tempos/valores conferidos e prefixos comuns iguais. O teste de ArrayBuffers reteve no máximo 1.293.398 bytes nos pontos após GC; não é pico RSS ou memória total do produto.

O Worklet real passou nos quatro casos de pré-carga: expressão anterior/corrigida, na partida/depois de faltar dados. A expressão anterior ficou sem consumir/admitir; a corrigida consumiu e aceitou a página repetida, mantendo a mesma capacidade.

No VS Code 1.128.0, as janelas iniciais com áudio mediram:

| Solicitado | Razão central | Limites pela consulta IPC |
|---|---:|---:|
| 1x | 1,002x | 0,996–1,007x |
| 1,5x | 1,501x | 1,495–1,506x |
| 2x | 1,998x | 1,987–2,009x |
| 2,5x | 2,505x | 2,484–2,526x |
| 3x | 1,802x | 1,794–1,809x |
| Livre | 4,484x | 4,462–4,507x |

Os limites foram arredondados para fora e representam somente a incerteza temporal da consulta, não intervalo estatístico nem garantia entre máquinas. Na janela inicial de 3x, a análise posterior levou 2,28 ms; a lentidão continuou na medição delimitada, portanto não foi explicada por esse custo. Nas comparações posteriores, sem monitor, 3x mediu 2,934x/2,980x e Livre 6,196x/6,031x; com monitor, 3x mediu 2,629x/2,848x e Livre 4,185x/4,181x. São dois trechos curtos por condição, com dispersão e transições; não há aceite sustentado ou ganho percentual comprovado contra a campanha anterior, que usava outra delimitação de tempo.

No Chromium 149 com adaptador, 3x mediu 2,450x com quatro episódios novos de falta; Livre 2,720x com 24. O gate curto de cadência ficou **false**. A passagem funcional não esconde esse resultado.

Na janela inicial de 3x do VS Code, o perfil contou 57 leituras da gravação, todas com `more`, e 23 leituras do monitor, nenhuma com `more`. As latências inclusivas acumuladas foram aproximadamente 302 ms/262 ms, respectivamente; o maior RPC de leitura do monitor observado até aquele ponto foi 125,7 ms. O próximo alvo é distinguir o custo/backlog do consumidor de gravação e o serviço das chamadas IPC. Esses contadores orientam o próximo experimento; não identificam, sozinhos, tempo exclusivo de CPU ou a única causa da cadência insuficiente.

## Evidências

[Manifesto](execucao/r09-audio-prefill/manifesto.json), [pré-carga e controle negativo](execucao/r09-audio-prefill/live-prefill-report.json), [Core/Chromium](execucao/r09-audio-prefill/live-browser-report.json), [Core/VS Code e perfis](execucao/r09-audio-prefill/live-vscode-report.json), [comandos](execucao/r09-audio-prefill/commands.json) e [gravação longa/recuperação](execucao/r09-audio-prefill/journal-report.json). Hashes dos inputs, compilados, ferramentas e binários identificam o ensaio; `publication.json` liga os arquivos originais aos publicados e `logs.jsonl` conserva logs textuais com hashes. Core/providers foram reutilizados sem alteração ou recompilação. Binários, perfis, áudio bruto e logs privados do PC não foram publicados.

## Pendências

Esta correção remove uma causa demonstrada de imobilidade; desempenho sustentado e ausência de faltas exigem evidência própria. Continuam os testes prolongados e mistos MCU/FPGA/CLP com áudio, qualidade sonora, IRQ100k, ISA/periféricos, bancada, distribuição e demais gates da auditoria.
