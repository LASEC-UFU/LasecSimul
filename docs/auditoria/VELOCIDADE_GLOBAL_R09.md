# Velocidade global — espera fixa e gráficos

A seleção de 1,00x/1,50x/2,00x/2,50x/3,00x agora remove `targetStepUs`, assim como Livre já fazia. Antes, uma espera fixa configurada anteriormente podia continuar limitando o avanço mesmo depois de selecionar um fator. A alteração acontece apenas quando o usuário escolhe uma velocidade; os parâmetros numéricos da integração permanecem próprios do solver.

Passaram a compilação da extensão e o controlador real com API VS Code simulada. O teste inicia cada fator com espera antiga de 1.000 µs e verifica sua retirada, além de seleção, cancelamento e medição. A configuração padrão continua 1,00x; Livre continua sendo zero na API de pacing.

O teste de gráficos com o Core recém-compilado passou nos seis fatores: valores e timestamps preservados, backpressure sem avanço além do horizonte retido, troca de fator durante retenção, pausa explícita, confirmação repetida e gerações novas no reinício. Essa campanha usa uma fonte constante e IPC real; não demonstra desempenho sustentado nem o conjunto FPGA/CLP/áudio.

Comandos, hashes e logs estão no [manifesto](execucao/r09-factor-pacing/manifesto.json). R09 permanece aberto para ampliar produtores, corpus e aceite global. A meta de cinco minutos virtuais em um minuto real a 5x depende da capacidade disponível; Livre não altera a escala dos timestamps virtuais.

## CLP e FPGA real

A campanha posterior `test_global_speed_backends.py` compilou os testes CLP/FPGA e seus workers contra o mesmo grafo Core aceito, reutilizando explicitamente seus objetos comuns. O GHDL e o módulo VPI existentes foram identificados por SHA256; não se alega reconstrução do VPI nesta rodada. O runner recusa sucesso por teste pulado.

Passaram sete traces CLP (seis fatores e uma troca em execução), com 56 amostras, oito por trace. O teste confere timestamps de scan, ordem, saída do TON de 500 ms, pausa e igualdade entre fatores. A suíte também exercita instâncias independentes, falhas, retirada, modos de host e número de workers.

O FPGA foi executado com GHDL real, sem mock, em sete traces isolados e sete conectado ao CLP: 112 amostras no total. Os testes comparam o trace de cada fator e da troca em execução ao de 1x, incluindo contador, saída combinacional, scan CLP e reconhecimento do sinal conectado. Também passaram duas instâncias da mesma compilação com entradas e diretórios de execução independentes. Isso não demonstra ciclos físicos de FPGA nem capacidade sustentada a 3x.

Evidência: [manifesto CLP/FPGA](execucao/r09-plc-fpga/manifesto.json), comandos, logs completos, hashes do grafo e runner no mesmo diretório. Não houve alteração do produto nesta campanha; ela acrescenta evidência do estado atual. Permanecem abertos áudio, corpus misto com MCU e consumidor real integrado, cargas maiores e throughput prolongado.

## Circuito misto e retenção do consumidor

O runner `test_three_engine_speed.py` agora aceita `--core-build`, permitindo usar o Core atualizado sem recompilar ou substituir a instalação. A campanha usou o mesmo grafo Core das verificações anteriores, GHDL/VPI reais, worker CLP, adaptador STM32F405 e o par legado EXE/DLL MCU identificado por hash. Cada lançamento MCU ocorreu em processo nativo novo; isso não exercita o serviço checked reutilizável.

Passaram 14 combinações: seis fatores mais troca em execução, em clocks legado e racional. Os 14 traces de oito amostras foram comparados e são idênticos, incluindo timestamps, contador FPGA, scan e saída CLP, eco MCU e reconhecimento FPGA. As 28 retenções do consumidor em 50/250 ms verificaram que Core não ultrapassou o limite, nem o tempo/grant do MCU; comandos continuaram atendidos. O teste também conferiu pausa, retomada, stop no horizonte aceito e encerramento das fibras/threads. O firmware é o eco GPIO próprio de `mixed_gpio_echo.c`, com HAL de placa do fixture anterior.

Fontes e artefatos protegidos permaneceram inalterados. O [manifesto misto](execucao/r09-mixed-fence/manifesto.json) e o relatório completo preservam comandos, hashes e saídas. Somente textos foram publicados; os binários e o snapshot privado não integram esse pacote. Dependências privadas continuam sendo uma pendência de R02.

Áudio segue incompleto: o `KIND_AUDIO` de `devices/simulide-complex/src/lib.c` modela a impedância e não fornece uma sequência de amostras/timestamps para reprodução. A existência de `audio_out.lsdevice` e a retirada do áudio host do QEMU não provam atendimento. Faltam captura temporal, política de reprodução acelerada, fila/backpressure e testes integrados. Também permanecem pendentes esse corpus misto no serviço checked, histórico gráfico completo sob retenção, cargas prolongadas e bancada.

## Captura nativa de áudio

A etapa posterior [AUDIO_CAPTURA_R09.md](AUDIO_CAPTURA_R09.md) implementa a aquisição no Core, com grade racional, histórico de volts e retenção por ACK. Passaram 56 épocas a 44,1/48 kHz nos seis fatores mais troca durante a execução, incluindo dois consumidores, pausa e Stop; o IPC real preservou 8.191 amostras em 17 páginas após carregar a biblioteca de dispositivos. A captura mantém timestamps virtuais independentemente do fator de parede. O plugin C legado não foi convertido em provedor desse histórico; a fábrica nativa e os metadados do Core fornecem essa capacidade. Reprodução sonora acelerada, política de pitch, interface, corpus misto com áudio e desempenho sustentado continuam pendentes. R09 e a auditoria integral seguem abertos.

A [janela de gravação](AUDIO_INTERFACE_R09.md) acrescenta o consumidor na Webview, WAV e reprodução de uma cópia preparada, com fatores 1x–3x e preservação de tom opcional. Core/Extension passaram nos sete cenários, com 57.337 amostras e WAVs idênticos entre fatores; o navegador passou com 96 mil amostras e medições de duração/frequência. O reinício DC sem mudanças foi corrigido e o binário anterior rejeitado como controle negativo. Isso ainda não entrega monitoramento sonoro ao vivo sincronizado com fatores/pausa/Livre. Também faltam gravação contínua em disco, corpus misto com áudio e throughput sustentado; a auditoria integral permanece ativa.

A [gravação contínua em disco](AUDIO_DISCO_R09.md) retira a dependência do limite de memória da janela quando o arquivo está ativo: lotes são confirmados após sincronização e falhas mantêm a retenção. Passaram 17 milhões de amostras no teste de arquivo, recuperação após encerramento forçado e 143.713 amostras com Core real nos sete cenários. CSV bruto e WAV são exportados incrementalmente; o progresso da janela é limitado e a cauda de Stop é drenada antes da reconstrução. Esses testes não aprovam áudio ao vivo, corpus misto com áudio ou velocidade sustentada da simulação. R09 e a auditoria integral continuam ativos.

A etapa posterior de [monitoramento ao vivo](AUDIO_AO_VIVO_R09.md) conecta uma assinatura independente ao AudioWorklet, com fila limitada, recibos após aceitação e controles de pausa/Stop/fatores/Livre. O monitor altera o tom por reamostragem; Livre comprime a fila disponível por quantum, sem teto fixo. A gravação conserva o tempo virtual original. A passagem funcional não aprova cadência: o avanço real e as faltas são registrados separadamente, e 3x sustentado, qualidade e corpus misto com áudio continuam abertos. A auditoria integral permanece ativa.

A [correção de pré-carga](AUDIO_PRE_CARGA_R09.md) remove a espera circular demonstrada no Worklet, preservando a capacidade da fila e os recibos. O ensaio foi ampliado com controles negativos e limites monotônicos nas consultas ao Core, separando cadência de análise do navegador. Os testes funcionais passaram, mas as medições de 3x continuam abaixo do solicitado e com faltas; consumidor de gravação/IPC, corpus misto, execução prolongada e os demais gates continuam abertos.

As [páginas de 4.096 na gravação](AUDIO_PAGINAS_R09.md) reduzem o backlog sem omitir captura ou aumentar o ring. O arquivo novo usa V2; V1 continua legível/exportável. A comparação instrumentada observou mediana Livre com monitor de 4,451x para 6,460x em quatro janelas por condição, com menor número de linhas não lidas. Não houve aceite sustentado: o trecho inicial de 3x ficou abaixo do pedido e o navegador ainda teve faltas. A consulta de 60 ms sem monitor excede o horizonte de 56,89 ms do ring a 48 kHz/3x e é o próximo ponto de investigação. A auditoria integral permanece ativa.

A [consulta pelo host](AUDIO_PUMP_HOST_R09.md) passa a solicitar histórico conforme taxa/fator, com um timer por janela e cancelamento em pausa/Stop/troca/fechamento. A Webview fica com contingência de 60 ms; a gravação em arquivo não depende de seu recibo de progresso. A comparação curta observou mediana de 3x sem monitor 2,470x→2,816x, sem ganho universal nas demais condições. Os testes funcionais passaram, mas 3x sustentado, áudio sem faltas, corpus misto e o objetivo integral continuam abertos.
