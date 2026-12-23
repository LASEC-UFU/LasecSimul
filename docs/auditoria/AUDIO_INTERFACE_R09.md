# Janela de gravação e reprodução de áudio — R09

Esta etapa conecta a aquisição nativa à extensão e à Webview: abrir o instrumento do componente `outputs.audio_out` dá acesso à gravação, preparação de uma cópia reproduzível e exportação WAV. O fluxo usa as mesmas assinaturas nativas por sequência e confirma cada lote somente depois de validá-lo e armazená-lo na janela. Monitoramento sonoro ao vivo sincronizado com a simulação continua pendente; esta janela reproduz uma cópia da gravação preparada pelo usuário.

Etapa posterior: [AUDIO_DISCO_R09.md](AUDIO_DISCO_R09.md) acrescenta gravação contínua em arquivo sincronizado, recuperação do prefixo verificado e exportação incremental CSV/WAV. Em modo de arquivo, o recibo depende do disco e o navegador recebe progresso limitado; os limites e números abaixo conservam o escopo da implementação original em memória.

## Dados e limites

Os timestamps atravessam Extension → Webview como strings decimais de uint64 e são armazenados em `BigUint64Array`; os volts permanecem em `Float64Array`. Isso evita a perda de precisão de converter timestamps grandes para `number`. Cada página valida tamanho, taxa, sequência, geração, valores finitos e continuidade da grade temporal, antes de alterar a gravação ou emitir recibo. Repetir um lote recebido devolve o mesmo recibo e não duplica dados.

A gravação comporta até 16 milhões de amostras, 256 MB de timestamps/valores brutos, além dos custos da interface e da cópia de reprodução. A 48 kHz, o limite corresponde a cerca de 5 min 33 s virtuais. Ao esgotar a capacidade, o lote seguinte não é confirmado: o Core fica retido, com aviso para exportar e descartar explicitamente antes de continuar. Não há descarte circular silencioso nesta janela. Fechar/recarregar a janela perde os dados em memória e cancela sua assinatura; essa limitação é exibida ao usuário. Ainda falta gravação contínua em disco para sessões maiores.

Uma nova execução não apaga automaticamente uma gravação existente. Seus lotes ficam sem recibo até o usuário descartar a gravação anterior. Descartar dados da mesma execução preserva o cursor e o último recibo, para que uma retransmissão causada por resposta perdida não restaure amostras já descartadas explicitamente.

## WAV e reprodução

O WAV mono usa IEEE float32, chunks `fmt`, `fact` e `data`, com a taxa virtual original. Uma escala explícita converte volts em amplitude; valores excedentes são limitados e contabilizados. Essa conversão não modifica os volts/timestamps brutos na gravação. A exportação atravessa o canal de mensagens em base64, abre o diálogo de salvamento da extensão e grava o arquivo como bytes binários.

O player oferece 1x, 1,5x, 2x, 2,5x e 3x e a opção de manter o tom, habilitada inicialmente. Essa velocidade se aplica à cópia preparada, independentemente da captura e do ritmo escolhido para a simulação. Livre continua sendo um modo de execução do sistema; não se inventa uma taxa sonora constante para representá-lo. Preparar novamente inclui as amostras adquiridas desde a cópia anterior.

A reprodução usa `HTMLMediaElement.playbackRate` e `preservesPitch`, conforme a [documentação da API](https://developer.mozilla.org/en-US/docs/Web/API/HTMLMediaElement/preservesPitch). O controle de pitch é delegado ao navegador; não se adicionou uma biblioteca de processamento de áudio ao Core.

## Correção do reinício DC

O teste de integração encontrou um defeito não coberto pela campanha anterior: depois de Stop, um circuito DC sem mudanças podia reiniciar com a leitura candidata de áudio limpa e sem qualquer trabalho elétrico sujo. O temporizador chegava à primeira amostra sem uma nova solução para adquirir. A preparação da amostragem agora marca o componente de áudio para resolução quando a captura está aberta e ainda vazia. A correção exige resolução real; não reutiliza uma solução especulativa ou inventa amostras anteriores.

## Validação

Passou a campanha final com o Core MSVC reconstruído em diretório novo: 56 épocas de áudio a 44,1/48 kHz, 60 épocas AVR GPIO, 264 Timer0, 60 relógio C, 60 lógica C, 32 IPC e 12 casos F411. O teste de retenção foi tornado explícito: calcula o horizonte pelos créditos dos dois consumidores e aguarda concluir qualquer amostra devida naquele instante. O indicador `flowControlWaiting` sozinho pode descrever a iteração anterior; não constitui prova de que o relógio já atingiu o horizonte final. Os 80 objetos comuns foram reutilizados sem mudança durante a recompilação desse fixture e durante as regressões dos instrumentos.

O novo teste da extensão atravessa CoreClient, IPC, assinatura, fluxo de lotes, decoder e buffer da janela. Nos seis fatores mais troca em execução, passou com 8.191 amostras por execução: 57.337 no total, timestamps exatos e tensão de 1 V no divisor real. Os WAVs dos sete casos são idênticos. Leitura/postagem sem recibo não libera a retenção; recibo errado e duplicado são recusados; Stop permite drenar a cauda. O mesmo teste falha por ausência de aquisição na segunda execução quando usa o binário anterior, identificado por hash. O IPC com biblioteca de dispositivos carregada também passou novamente com o Core corrigido.

Passaram os testes de buffer nas cinco taxas, validação transacional, uint64 acima de `Number.MAX_SAFE_INTEGER`, capacidade, épocas, retransmissão depois de descarte e normalização sem alterar os valores brutos. Passaram ainda CoreClient, fluxo/assinatura de histórico, adaptador do painel e os quatro testes nativos existentes de filtro, analisador vetorial, fontes/medidores e gravador de sinais.

O HTML e os módulos reais foram executados em Chromium 149: 96 mil amostras em 94 lotes, WAV de 2 s com todos os valores conferidos, cerca de 2,006 s de parede em 1x e 0,671 s em 3x. Um tom de 400 Hz foi medido em aproximadamente 398,44 Hz com a preservação ligada, tanto em 1x quanto em 3x; com a opção desligada em 3x, foi medido em aproximadamente 1.201,17 Hz, dentro da resolução do analisador. A nova execução foi mantida sem recibo até o descarte explícito da gravação anterior. Não ocorreram erros de página.

O teste do adaptador do painel usa uma API VS Code simulada e confere os bytes enviados ao salvamento. O teste de navegador usa o HTML real em Chromium, sem uma sessão interativa completa do VS Code. Não se alega teste com saída sonora física, gravação prolongada no limite de memória ou throughput sustentado da simulação.

## Evidências

- [Construção inicial isolada](execucao/r09-audio-ui-core-built/publication.json), incluindo a falha inicial do fixture de espera; não é o aceite final.
- [Matriz final do Core](execucao/r09-audio-ui-core/manifesto.json), após tornar o horizonte de retenção explícito no fixture.
- [Extensão, controle negativo e navegador](execucao/r09-audio-interface/manifesto.json), com [medições do navegador](execucao/r09-audio-interface/browser-report.json).
- [Comparação dos 56 traces e regressões dos instrumentos](execucao/r09-audio-ui-instruments/manifesto.json).
- [IPC após carregar a biblioteca](execucao/r09-audio-ui-ipc/manifesto.json).

Os diretórios preservam comandos, hashes de fontes/artefatos e logs textuais em JSONL. `publication.json` vincula bytes originais e publicados; caminhos do repositório são normalizados como `@REPO@`. Binários, dados de diagnóstico do computador e dependências externas não foram publicados. O pacote reconstruível de R02 continua pendente.

Permanecem abertos: áudio ao vivo e sua sincronização com pausa/fatores/Livre, consumidor com gravação contínua em disco e recuperação após falha, exportação dos dados brutos, ensaios prolongados e corpus misto MCU/FPGA/CLP com áudio. Esta etapa não demonstra desempenho sustentado nem encerra R09 ou a auditoria integral.
