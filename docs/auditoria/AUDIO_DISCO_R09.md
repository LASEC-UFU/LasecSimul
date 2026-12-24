# Gravação contínua, recuperação e exportação bruta — R09

A janela de áudio passa a oferecer gravação contínua em um arquivo local `.lqaudio`. Nesse modo, o arquivo sincronizado assume o recibo do lote: o limite de memória da Webview e uma janela oculta não descartam amostras nem limitam o tamanho da gravação ao buffer anterior. A velocidade solicitada continua sendo uma meta sujeita à capacidade disponível, incluindo o custo de gravar e sincronizar o arquivo.

## Uso e limites

Escolher o arquivo antes de iniciar a simulação permite gravar desde o início da captura admitida. Ativar a gravação no meio de uma execução começa no próximo lote; os dados já confirmados e presentes somente na memória não são copiados retroativamente. A gravação anterior em memória permanece disponível. Novas execuções entram em trechos separados, com seus identificadores, gerações e taxas; não se concatenam taxas diferentes em um WAV sem escolha do trecho.

O arquivo é criado com exclusividade: um arquivo existente não é sobrescrito. Há no máximo um lote em escrita, agora de até 4.096 amostras na [etapa de páginas maiores](AUDIO_PAGINAS_R09.md). Timestamp uint64 e volts float64 são mantidos no formato binário original. A gravação solicita sincronização do arquivo antes de confirmar o lote ao Core. Escrita parcial ou sincronização recusada mantém o lote pendente; a tentativa seguinte exige os mesmos dados e só remove o sufixo ainda não confirmado daquela própria escrita. Prefixos já confirmados não são reescritos.

Encerrar o arquivo ou fechar a janela aguarda as escritas já admitidas e fecha o handle. Os dados sincronizados permanecem no disco. Não se implementou checkpoint/reinício do estado da simulação nem retomada em escrita sobre um arquivo antigo; uma execução posterior pode criar um novo arquivo, preservando o anterior.

O encerramento manual da assinatura termina no último lote admitido; não promete um corte no instante exato do clique. Na reconstrução de um circuito já parado, a cauda nativa congelada é drenada antes de liberar a nova execução. Se o destino continuar recusando a escrita, a reconstrução falha após uma espera limitada e mantém essa cauda em memória para nova tentativa; não a descarta para iniciar outro Run.

O progresso exibido é separado dos recibos de dados. Há no máximo uma mensagem de progresso ainda não processada pela Webview e o último valor coalescido. Uma janela oculta não acumula uma mensagem por página gravada. Recarregar a janela reapresenta o estado mais recente; confirmar a telemetria não libera créditos de dados do Core.

## Formato e recuperação

O cabeçalho fixo tem 32 bytes (`LSAUD002` nos novos arquivos; leitura também aceita `LSAUD001`, versão, tamanho do cabeçalho e layout). V1 conserva o limite de 1.024 linhas por bloco; V2 permite 4.096. Cada bloco tem um prefixo de 16 bytes com limites de tamanho, digest SHA-256 de 32 bytes e payload com metadados JSON e pares binários de 16 bytes (`uint64 ns`, `double volts`, little-endian). O digest cobre prefixo e payload; a leitura também verifica sequência, época, taxa, valores finitos e continuidade temporal. A verificação de integridade não substitui essas validações semânticas. Leitores antigos que conhecem apenas V1 recusam os novos arquivos V2; exportação CSV/WAV permanece disponível no leitor atual.

A recuperação é somente leitura. Um último cabeçalho/payload incompleto fica fora do prefixo recuperável, com contagem explícita dos bytes restantes. Corrupção de um bloco completo interrompe a leitura com posição do erro; não se pula o bloco para produzir uma gravação aparentemente contínua. O arquivo original nunca é truncado pela recuperação ou exportação.

`Exportar ou recuperar arquivo` permite escolher o trecho e gerar CSV bruto (`tempo_ns,volts`) ou WAV mono float32 normalizado pela escala da janela. CSV mantém timestamps decimais exatos e valores double, inclusive zero negativo. WAV usa a taxa virtual, normalização/clipping explícitos e o mesmo cabeçalho da reprodução em memória. A exportação é incremental, com buffers de uma página; WAV acima do limite RIFF de 32 bits é recusado. O `.lqaudio` e CSV não recebem esse limite de WAV.

O índice usado para escolher trechos cresce com o número de execuções no arquivo. A limitação de uma página refere-se aos buffers de amostras e à escrita em andamento, não a uma promessa de consumo constante de memória de toda a extensão.

Sincronização bem-sucedida prova que a API do sistema operacional aceitou o flush. Esta campanha não contém corte de energia físico e não certifica o comportamento do cache/controlador do SSD nessas condições.

## Validação

Os resultados originais abaixo são da campanha V1. A regressão V1/V2 e as medições posteriores estão em [AUDIO_PAGINAS_R09.md](AUDIO_PAGINAS_R09.md).

Passaram as três compilações TypeScript, os testes de buffer/fluxo/assinatura/painel/CoreClient, o consumidor de áudio anterior e a janela real em Chromium 149. O adaptador do painel gravou 5.000 amostras sem nenhum recibo de dados do navegador e manteve somente uma mensagem de progresso pendente. Depois do recibo de telemetria, publicou o valor mais recente. O teste de cauda congelada verifica timeout sem descarte e conclusão após liberar o consumidor.

Passaram escritas curtas de sete bytes, falha de sincronização e repetição idempotente, recusa de um lote alterado, corrupção de bloco completo, ausência de sobrescrita, CSV/WAV conferidos contra os dados brutos, épocas/taxas diferentes e zero negativo. Foram testadas todas as 222 posições possíveis de corte do último bloco curto: o mesmo prefixo anterior foi recuperado, com contagem exata da cauda incompleta.

Um processo filho real foi mantido ativo depois de escrever parcialmente o quarto bloco, encerrado pelo processo de teste e observado terminando por `SIGTERM`. As 12 amostras dos três blocos previamente sincronizados foram recuperadas. Isso é teste de falha de processo, não corte físico de energia.

A campanha longa gravou e releu **17 milhões de amostras**, 354,167 s virtuais a 48 kHz, ultrapassando o limite anterior de 16 milhões da Webview. A escrita e verificação levaram aproximadamente 43,4 s nesse teste isolado. Nos pontos amostrados após GC explícito, o maior total de `ArrayBuffer` retido foi 901.649 bytes. Esse número não mede pico RSS nem consumo total da aplicação; o teste também não mede throughput do Core, MCU ou circuito misto.

Com Core/IPC reais, passaram os seis fatores e troca em execução: 143.713 amostras no total. Cada arquivo teve sequência/timestamps/valores conferidos; os prefixos de 8.191 amostras são idênticos entre fatores. O teste bloqueia o primeiro flush, verifica ausência de ACK e imobilidade do tempo no horizonte retido, libera a escrita, atravessa mais de um ring nativo e drena a cauda após Stop. Os comprimentos finais variaram porque o host pediu a parada depois de observar pelo menos 16.384 amostras persistidas; não se alega igualdade dos arquivos inteiros ou das durações finais entre fatores.

As fontes e os binários do Core permaneceram inalterados e foram identificados por hash. Não houve recompilação do Core nem nova medição da regressão IRQ100k nesta etapa.

## Evidências

[Manifesto da campanha final](execucao/r09-audio-disk/manifesto.json), [falhas/recuperação/campanha longa](execucao/r09-audio-disk/journal-report.json), [Core real](execucao/r09-audio-disk/disk-core-report.json) e [navegador](execucao/r09-audio-disk/browser-report.json). O mesmo diretório preserva comandos e logs JSONL; `publication.json` vincula bytes originais aos publicados. Dados binários dos testes, fontes externos, providers e logs de diagnóstico do computador não foram publicados.

Continuam pendentes: monitoramento sonoro ao vivo sincronizado com pausa/fatores/Livre, integração interativa completa no VS Code, corpus misto MCU/FPGA/CLP com áudio, execução prolongada de toda a simulação, desempenho sustentado, checkpoint da simulação e demais gates de hardware/distribuição da auditoria. R09 e a meta integral permanecem ativos.
