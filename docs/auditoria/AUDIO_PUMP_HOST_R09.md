# Consulta de áudio pela extensão — R09

A gravação e o monitor agora têm consulta periódica no host da extensão, independente do timer visual da Webview. O intervalo anterior de 60 ms sem monitor excedia o horizonte de aproximadamente 56,89 ms do ring a 48 kHz/3x. A mudança remove essa dependência, preservando a captura completa e os recibos. O Core/providers não foram modificados ou recompilados. A auditoria integral continua ativa.

## Contrato

Cada janela de áudio possui no máximo um timer do `AudioHistoryPump`. Em execução com fator positivo, o intervalo em milissegundos é `max(1, min(40, floor(8192 * 1000 / (taxaHz * fator) / 4)))`. A divisão por quatro reserva três quartos do horizonte nominal para transporte e consumidor. A 48 kHz/3x são 14 ms; a 192 kHz/3x, 3 ms. Até receber uma taxa válida, o cálculo usa o máximo suportado de 192 kHz. Em Livre, tenta nova consulta após 1 ms quando o loop retorna; isso não fixa um fator de velocidade da simulação.

O timer chama a mesma solicitação do painel. O fluxo existente continua coalescendo leituras, retendo no máximo uma página pendente por consumidor e liberando créditos somente após armazenamento/aceitação. `more` continua drenando páginas disponíveis sem esperar o timer. Não há novo grant de CPU, salto de tempo virtual ou confirmação antecipada.

O agendador para em pausa, Stop, execução inativa, vínculo que deixou de ser atual, cliente desconectado, seleção/encerramento do arquivo e fechamento da janela do instrumento. A reconstrução para o timer antes de congelar/drenar a cauda. Nova execução pode reativá-lo depois de estabelecer o novo vínculo. Um token de geração impede callbacks antigos de agendarem outro timer; promessas atrasadas não reativam um objeto descartado. Chamadas assíncronas que retornam promessa são aguardadas antes de reagendar. Erros lançados pela solicitação param aquele loop e são reportados ao painel.

Na Webview permanece uma consulta de contingência a cada 60 ms, tanto com quanto sem monitor. Ela permite iniciar/reapresentar o histórico e consultar a cauda quando o timer de execução está parado; não governa a aquisição em execução. Recibos do navegador continuam necessários no modo de memória: uma janela que não armazena/confirma os dados mantém a retenção. No modo de arquivo, o journal sincronizado confirma os dados independentemente do recibo de progresso visual.

O período calculado é uma política de solicitação, não garantia de prazo do sistema operacional, IPC, renderização ou produtor. Transporte mais lento que o horizonte ainda pode reter tempo ou causar falta no monitor. A biblioteca de fila e o resampler não foram alterados nesta etapa.

## Validação

O teste com relógio controlado verifica horizonte, um único timer, mudança de fator/taxa, pausa/retomada, Stop/dispose, callback obsoleto, cancelamento reentrante, conclusão assíncrona e falha atrasada após dispose. O teste real do adaptador de painel escreve/sincroniza inicialmente 5.000 amostras e, depois de terminar a cauda, produz mais 1.000 sem novo pedido ou recibo da Webview: o host encontra e grava as 6.000, mantendo somente uma mensagem de progresso pendente. Esse teste usa cliente nativo simulado e arquivo real; não equivale a ensaio prolongado de arquivo em uma Webview real oculta com Core real.

Passaram as três compilações TypeScript, os testes de buffer/resampler/encoder/agendador/fluxo/assinatura/painel/CoreClient, controle negativo DC, sete cenários de captura Core e sete de disco/Core, reprodução gravada e Worklet/Chromium/VS Code reais. A regressão de arquivo gravou/releu 17 milhões de amostras em páginas de 4.096, incluindo falhas de escrita/sync, 222 cortes do bloco curto, cortes do bloco grande, recuperação após encerramento forçado e golden V1. A escrita/releitura longa levou aproximadamente 28,3 s; os pontos após GC retiveram no máximo 1.687.299 bytes de ArrayBuffers. Não é throughput da simulação, pico RSS ou memória total do produto.

Os sete cenários de arquivo/Core totalizaram 136.519 amostras, com timestamps/valores conferidos e prefixos comuns iguais; a duração final depende do Stop solicitado pelo host. Os binários do Core foram reutilizados por hash.

A regressão compartilhada de osciloscópio/analisador lógico também passou com Core real: três retenções sem recibo, cauda de 3.070 linhas preservada após remoção, respostas de registro/ACK perdidas e reabertura antes do próximo Run. Foi usado o mesmo helper nativo aceito, adaptando somente o lançamento `--serve-core ... --resource-profile ...` para `--pipe ...` e o rótulo do perfil para `audio-helper-default`; as asserções compiladas foram preservadas. O relatório complementar conserva comando, hashes e fonte dessa adaptação, sem alegar ensaio do perfil desktop do executável de distribuição.

## Comparação

`test_audio_extension.py --disk --live --pump-profile --pump-baseline-report <relatório anterior>` executa quatro fixtures em ordem anterior/produção/produção/anterior. Ambos mantêm gravação em páginas de 4.096. O controle restaura somente o timer anterior da Webview e substitui o agendador novo por um objeto sem timer; o HTML restaurado precisa ter exatamente o hash do arquivo aceito na campanha anterior. Não é um checkout integral antigo. Os relatórios identificam `pumpMode`, `profileOnly` e o hash do HTML.

Cada fixture alterna monitor desligado/ligado/desligado/ligado e mede 3x/Livre após aquecimento de 250 ms, por aproximadamente 650 ms. Há quatro janelas por célula, com agregação RPC e limites monotônicos das consultas. As medianas observadas foram:

| Consulta | 3x sem monitor | 3x com monitor | Livre sem monitor | Livre com monitor |
|---|---:|---:|---:|---:|
| Timer anterior na Webview | 2,470x | 2,963x | 6,585x | 6,389x |
| Agendador no host | 2,816x | 2,995x | 6,961x | 6,252x |

A melhora observada de aproximadamente 14% no caso 3x sem monitor não é promessa de ganho sustentado. Em Livre com monitor houve mediana menor, com intervalos sobrepostos: 5,912–6,951x no controle e 5,967–6,322x na produção. Não se escolhe somente a coluna favorável, nem se atribui toda a dispersão ao agendador.

No caminho normal de produção, a janela inicial de 3x mediu 2,462x e Livre 6,680x. No Chromium 149 com adaptador, 3x mediu 2,882x sem episódio novo de falta naquele trecho, mas 1,5x e 2,5x tiveram faltas; o gate agregado `shortWindowCadenceGatePassed` permaneceu **false**. Fonte, Core/IPC e AudioWorklet reais, pausa e fechamento passaram; áudio contínuo e 3x sustentado continuam sem aceite.

## Evidências

[Manifesto](execucao/r09-audio-pump/manifesto.json), [resumo das comparações](execucao/r09-audio-pump/pump-summary.json), [produção VS Code](execucao/r09-audio-pump/live-vscode-report.json), [Core/Chromium](execucao/r09-audio-pump/live-browser-report.json), [arquivo/recuperação](execucao/r09-audio-pump/journal-report.json), [regressão dos instrumentos](execucao/r09-audio-pump/regression-instruments-report.json) e [comandos](execucao/r09-audio-pump/commands.json). Os quatro relatórios comparativos ficam no mesmo diretório. `publication.json` liga bytes originais/publicados, `logs.jsonl` preserva os logs textuais com hashes e o resumo identifica o manifesto publicado usado no cálculo. Fontes, compilados, ferramentas, relatório anterior e executáveis são vinculados por hash. Binários, perfis, áudio bruto e diagnóstico privado do PC não foram publicados.

## Pendências

Continuam a investigação de atrasos e transições no transporte/consumidores, custo de CPU sob consulta frequente, qualidade/pitch e ensaio prolongado do sistema completo, incluindo arquivo numa Webview real oculta. A UI completa, corpus misto MCU/FPGA/CLP com áudio, IRQ100k e os gates de hardware/ISA/periféricos, bancada e distribuição da auditoria continuam abertos. A meta integral permanece ativa.
