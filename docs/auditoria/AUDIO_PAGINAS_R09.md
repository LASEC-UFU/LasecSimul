# Páginas de áudio, backlog e arquivo V2 — R09

Esta etapa amplia a página máxima da gravação de áudio de 1.024 para 4.096 linhas, em memória e disco, depois de comparar o custo dos consumidores. Mantém o limite de 16 milhões de amostras da gravação em memória, ring nativo de 8.192, fila sonora de 8.192, timestamps/volts exatos e confirmação posterior ao armazenamento. O Core e os providers não foram alterados ou recompilados. A auditoria integral continua ativa.

## Mudança e compatibilidade

Uma consulta entrega até 4.096 linhas já disponíveis; não espera encher a página. A gravação usa menos pares de leitura/recibo quando há backlog. Osciloscópio e analisador lógico continuam com páginas de 1.024; não foram ampliados grants de CPU, períodos de aquisição ou passos do circuito. O monitor continua com assinatura/recibos próprios. A gravação não é descartada ou desativada para apresentar ganho de velocidade.

O journal continua com uma escrita em andamento e `sync` antes de confirmar o lote nativo inteiro. Para permitir blocos de 4.096 sem alterar silenciosamente a interpretação do formato anterior, novos arquivos usam o cabeçalho `LSAUD002`/versão 2. Os campos do bloco, digest, uint64/double e validação de grade temporal conservam seu layout. O leitor reconhece V1 e V2, exigindo respectivamente até 1.024 e 4.096 linhas por bloco. Um bloco grande com cabeçalho V1 é recusado. Leitores antigos limitados a V1 recusam V2; o leitor atual exporta ambos para CSV/WAV.

Não há conversão ou retomada de escrita sobre um arquivo existente: criação continua exclusiva, e recuperação/exportação continuam somente leitura. O fixture `test/fixtures/audio-journal-v1.json` conserva em base64 os bytes de um arquivo sintético de cinco amostras produzido pelo commit anterior `146f10ead`, com SHA256 e origem explícitos. Assim, o teste de compatibilidade não gera seu arquivo antigo com o writer novo.

## Experimento dos consumidores

O fixture do VS Code possui um modo de diagnóstico que substitui apenas o tamanho de página da assinatura de gravação, ou omite essa assinatura para isolar seu custo. Os módulos de produção copiados, Core, sinal e monitor permanecem identificados. O modo sem gravação não é uma solução de produto e não aprova velocidade com captura completa. Os relatórios identificam `recordingExperiment`, `productionRecording` e `profileOnly`; o runner normal remove variáveis de experimento e exige o caminho de produção.

`--consumer-profile`, junto de `--live`, executa em sequência as variantes 1.024/produção/sem gravação/sem gravação/produção/1.024, em processos novos. Cada uma alterna monitor desligado/ligado/desligado/ligado, medindo 3x e Livre. Cada janela tem aquecimento de 250 ms e medição de aproximadamente 650 ms. Essa ordem reduz a confusão entre variante e ordem da execução, mas não elimina ruído ou constitui benchmark prolongado.

Os agregados RPC agora incluem a última página e o maior número observado de linhas ainda não lidas. São valores cumulativos: sem chamadas novas, a última página continua sendo a resposta anterior. Latências são inclusivas, não tempo exclusivo de CPU. A razão virtual/parede conserva os limites monotônicos introduzidos na etapa de pré-carga.

O fixture inclui agregação de métricas e não mede o produto completo sem instrumentação. Comparar as variantes nesse fixture orienta a mudança; não certifica rendimento absoluto, consumo de CPU ou placas prioritárias.

## Validação

Os testes exercitam páginas de 4.096, falha/repetição de sync, escritas curtas, dez cortes selecionados do arquivo grande, os 222 cortes exaustivos da última página curta, duplicação, corrupção, continuidade, recuperação após encerrar um processo e leitura do golden V1 sem mutação. O WAV exportado do golden é comparado à captura esperada. A campanha longa usa 17 milhões de amostras em páginas de até 4.096. O painel verifica recibos 4.096/5.000 e progresso coalescido sem recibo do navegador; os cenários Core/IPC usam agora páginas de 4.096.

Na campanha final, passaram as três compilações TypeScript, os testes unitários, o controle negativo DC, os sete cenários de captura e de arquivo no Core, o player gravado e os ensaios reais de Worklet/Chromium/VS Code. A gravação de arquivo e releitura das 17 milhões de amostras levou aproximadamente 27,8 s; não mede throughput da simulação. ArrayBuffers retidos nos quatro pontos após GC explícito chegaram a 731.998 bytes; não é pico RSS nem memória total. Os cenários de arquivo/Core totalizaram 132.686 amostras, com prefixos comuns de 8.191 linhas iguais e duração final variável conforme o Stop do host.

As medianas das comparações em ordem invertida foram:

| Assinatura de gravação | 3x sem monitor | 3x com monitor | Livre sem monitor | Livre com monitor |
|---|---:|---:|---:|---:|
| Página 1.024, controle anterior | 2,484x | 2,725x | 5,481x | 4,451x |
| Página 4.096, produção | 2,609x | 3,000x | 6,595x | 6,460x |
| Sem gravação, diagnóstico | 2,999x | 3,002x | 31,011x | 11,395x |

São quatro janelas curtas por célula, não uma distribuição de desempenho sustentado. A mediana Livre com monitor aumentou cerca de 45% nessa comparação instrumentada. Nos quatro finais de janela de 3x com monitor, o controle de 1.024 ainda tinha 5.833–6.299 linhas não lidas na última resposta; a produção tinha 0–272. Em Livre com monitor, os intervalos foram 6.290–7.168 e 84–107, respectivamente. Isso sustenta a redução do backlog; não prova que o transporte é o único custo.

O caminho normal da produção, que também executa os seis fatores em sequência, mediu 2,345x no trecho inicial de 3x e 5,480x em Livre. Portanto, as melhores janelas posteriores não apagam o problema de transição/cadência. No Chromium 149 com adaptador, 3x alcançou 2,919x com dois episódios novos de falta de dados; o gate `shortWindowCadenceGatePassed` ficou **false**. Pausa, recibos e fechamento passaram, sem aceitar áudio contínuo a 3x.

Foi identificado um próximo limite no código atual: `audio-capture.html` consulta a cada 60 ms quando o monitor está desligado, contra 10 ms quando está ligado. A 48 kHz/3x, o ring de 8.192 amostras cobre somente 56,89 ms de parede. Se a drenagem parar na página sem `more`, o próximo pedido pode chegar depois desse horizonte, mesmo com produtor capaz. O Core retém tempo e reancora o pacing ao liberar a espera; aumentar a página não muda esse intervalo. Isso explica por que é necessário ensaiar a cadência de consulta separadamente, preservando capacidade, captura e recibos, antes de aceitar o caso sem monitor.

A etapa posterior de [consulta pelo host](AUDIO_PUMP_HOST_R09.md) remove essa dependência do timer visual e preserva acima os resultados anteriores. A comparação melhora a mediana de 3x sem monitor, mas não aprova velocidade sustentada ou áudio contínuo.

## Evidências

[Manifesto](execucao/r09-audio-pages/manifesto.json), [resumo dos consumidores](execucao/r09-audio-pages/consumer-summary.json), [produção no VS Code](execucao/r09-audio-pages/live-vscode-report.json), [Core/Chromium](execucao/r09-audio-pages/live-browser-report.json), [V1/V2 e arquivo longo](execucao/r09-audio-pages/journal-report.json), [arquivo/Core](execucao/r09-audio-pages/disk-core-report.json) e [comandos](execucao/r09-audio-pages/commands.json). Os seis relatórios de consumidores e logs textuais ficam no mesmo diretório; `publication.json` vincula os bytes originais aos publicados. O resumo identifica o manifesto publicado e a fórmula das medianas. Binários, perfis, áudio bruto dos ensaios longos e diagnóstico privado do PC não foram publicados.

## Pendências

Páginas maiores não aprovam automaticamente 3x sustentado, som sem faltas ou a simulação mista. Continuam os gates de áudio/MCU/FPGA/CLP, execução prolongada, qualidade/pitch, IRQ100k, hardware/ISA/periféricos, bancada, distribuição e licenças da auditoria.
