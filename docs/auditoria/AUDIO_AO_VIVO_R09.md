# Monitoramento de áudio ao vivo — R09

Continuação de aquisição: o [ensaio nativo misto](AUDIO_MISTO_NATIVO_R09.md)
liga F411, CLP, GHDL, AudioOut e instrumentos em um cenário serviço/Livre.
Ele valida histórico/ACK/Stop; não exercita este monitor ou a Webview.

O monitor do AudioOut usa o histórico nativo do Core e um AudioWorklet na Webview. É avanço funcional de R09; a auditoria integral continua ativa. A aprovação funcional não aprova velocidade sustentada, qualidade acústica ou suporte completo das placas.

## Contrato

O usuário ativa o monitor na janela de áudio. O volume pertence ao monitor, começa em 10% e não altera o volume do Windows. A entrada diferencial e a gravação bruta mantêm os volts e timestamps virtuais originais. Somente a prévia sonora converte para float32, normaliza pela escala e limita a amplitude; a interface conta as amostras limitadas.

O monitor tem assinatura e recibos independentes da gravação em memória ou disco. O host valida todas as linhas, incluindo timestamps uint64 e sequência, antes de enviar valores double em um ArrayBuffer com os extremos temporais. Cada recibo libera o lote nativo somente depois de sua aceitação na fila do Worklet. Há até 8.192 amostras de entrada na fila, uma página pendente de até 4.096 e uma mensagem de controle em processamento, com o estado mais recente coalescido. O limite de fila não é uma medida da memória total da aplicação. A [etapa de páginas maiores](AUDIO_PAGINAS_R09.md) também permite 4.096 linhas na gravação em memória/disco, mantendo seus recibos independentes.

Pausa suspende o relógio de áudio e conserva a posição; retomada continua a fila. Stop descarta a prévia, suspende o contexto e libera sua assinatura. A preferência permanece habilitada para o próximo Run. Desativar fecha o contexto e libera a assinatura; os consumidores de gravação continuam independentes. Uma fila cheia pode reter o Core, sem descarte silencioso no caminho confirmado.

A [consulta pelo host](AUDIO_PUMP_HOST_R09.md) mantém o histórico em execução independentemente do timer visual e do monitor estar habilitado. A Webview conserva uma consulta de contingência de 60 ms. Isso não remove a necessidade de confirmação do armazenamento nem aprova som contínuo em toda carga.

Nos fatores fixos, interpolação linear usa a razão entre frequência de entrada, frequência de saída e fator solicitado. O cursor fracionário e os saltos atravessam páginas sem reiniciar a fase. Isso altera o tom; não há preservação de pitch nem filtro dedicado antialias no monitor. A reprodução de gravação preparada continua oferecendo sua opção separada de manter tom.

Em Livre, cada quantum de saída comprime as amostras atualmente disponíveis. Não existe fator máximo arbitrário. O fator sonoro e o tom variam com a produção; não se promete tom constante ou som contínuo. A pré-carga dos fatores fixos procura acumular 40 ms no fator pedido. A [correção posterior](AUDIO_PRE_CARGA_R09.md) limita o alvo a 4.097 amostras, garantindo espaço para admitir outra página inteira enquanto ainda aguarda a pré-carga. Ao faltar dados, a saída fica silenciosa e volta à pré-carga. A interface informa faltas de dados e mostra o fator como solicitado. A latência também inclui transporte e filas; não há promessa de latência zero entre gráfico e som.

## Validação e desempenho

A campanha reproduzível está em `engine/integration/qemu-static/test_audio_extension.py --disk --live`, com argumentos explícitos para os relatórios e executáveis do Core aceito e do controle negativo. Identifica fontes, compilados, Node, compilador TypeScript e VS Code por SHA256, verificando novamente os inputs ao terminar. O Core não foi alterado nem recompilado nesta etapa.

O teste do resampler compara valores entre sinal completo e páginas de 73 linhas em 30 combinações de frequências/fatores, além de limites, duplicação, Livre e troca de fator. O encoder testa valores double, zero negativo, tempos acima de 2^53 e rejeição de grade interior inválida/NaN/captura incorreta. Os testes do painel conferem assinaturas e recibos independentes e coalescimento do controle.

Dois ensaios complementares exercitam Core e IPC reais: Chromium com adaptador da API VS Code e uma instância isolada do VS Code com Webview/AudioWorklet reais. Esta última usa uma extensão de teste mínima, módulos de produção copiados sem alteração e um substituto apenas para posicionamento da janela auxiliar. Não equivale à ativação completa do produto nem à interação com todos os editores. Os testes verificam os seis fatores, pausa com relógio congelado, retomada, limite de fila e fechamento. O analisador mede o sinal digital do navegador, não o som físico da placa de áudio.

O relatório separa passagem funcional do gate de cadência. Janelas curtas medem avanço virtual/tempo de parede, registram faltas e comparam monitor ligado/desligado. Resultados abaixo do solicitado permanecem falhas de desempenho abertas; não são convertidos em aprovação por o som ter sido produzido. Comparações desta carga não medem IRQ100k, MCU/FPGA/CLP mistos nem comportamento sustentado.

Os resultados abaixo pertencem à campanha do commit `73d62466f`, no VS Code 1.128.0, anterior à correção de pré-carga e à delimitação monotônica das consultas. Permanecem preservados como evidência histórica; os resultados posteriores estão em [AUDIO_PRE_CARGA_R09.md](AUDIO_PRE_CARGA_R09.md).

| Fator solicitado | Avanço virtual / parede |
|---|---:|
| 1x | 0,967x |
| 1,5x | 1,502x |
| 2x | 1,971x |
| 2,5x | 2,414x |
| 3x | 1,578x |
| Livre | 4,710x |

Os trechos comparativos posteriores, com aquecimento de 250 ms e janela de 650 ms, deram 2,934x/2,964x sem monitor e 2,817x/2,922x com monitor ao solicitar 3x. Em Livre deram 4,989x/5,857x sem monitor e 4,735x/4,856x com monitor. A diferença entre o trecho inicial de 3x e os posteriores evidencia dispersão/efeitos de transição ainda sem causa isolada; não autoriza escolher somente os números maiores. Reduzir mensagens com páginas binárias de até 4.096 linhas não comprovou eliminação do gargalo.

No Chromium 149 com adaptador, o trecho de 3x alcançou 2,224x e teve três episódios novos de falta de dados; o gate `shortWindowCadenceGatePassed` ficou **false**. Os trechos estáveis de fatores inferiores passaram na verificação de frequência quando não houve falta. Em Livre o fator sonoro variável não é validado como tom fixo.

A regressão de gravação passou novamente: 17 milhões de amostras, 222 cortes da última página, recuperação de 12 amostras sincronizadas após término forçado e sete cenários Core/IPC, totalizando 146.291 amostras. Os prefixos comuns de 8.191 linhas tiveram hashes iguais; as durações finais variam com a parada solicitada pelo host. A campanha longa de arquivo reteve no máximo 1.466.230 bytes de ArrayBuffers nos pontos amostrados após GC; não é pico RSS nem medida de memória da simulação completa.

## Evidências

[Manifesto](execucao/r09-audio-live/manifesto.json), [Core/Chromium](execucao/r09-audio-live/live-browser-report.json), [Core/VS Code](execucao/r09-audio-live/live-vscode-report.json), [gravação longa e recuperação](execucao/r09-audio-live/journal-report.json), [gravação Core](execucao/r09-audio-live/disk-core-report.json) e [comandos](execucao/r09-audio-live/commands.json). O diretório contém somente relatórios e logs textuais; `publication.json` vincula os bytes originais aos publicados e `logs.jsonl` conserva o hash de cada log. Binários, perfis do navegador/VS Code, gravações e diagnóstico privado do computador não foram publicados.

## Pendências

Sustentar os fatores até 3x sem faltas na carga aceita, reduzir o custo do transporte/consumidor com perfil e preservar os traces. Validar áudio no circuito misto MCU/FPGA/CLP, execução prolongada da aplicação completa, qualidade/pitch e dispositivos físicos. Permanecem também a regressão IRQ100k e todos os gates de hardware, ISA/periféricos, bancada, distribuição e licenças da auditoria.
