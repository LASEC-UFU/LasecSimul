# Histórico IPC sem segunda serialização — R09

Esta etapa remove uma passagem redundante pelas respostas de histórico nativo. O payload já era produzido por `json::dump()` no handler; o servidor o parseava novamente e serializava todo o envelope. A captura, timestamps, valores, orçamento de resposta e ponto de registro do prefixo entregue continuam com os mesmos contratos. O protocolo de linha permanece na versão 2. A auditoria integral continua ativa.

## Implementação e validação

`JsonPayload` é uma representação interna C++ cujo construtor de texto é privado. `JsonPayloadEncoder` só a cria a partir de um valor JSON tipado, usando o mesmo `dump()` que valida UTF-8 e aplica escapes. O servidor serializa o envelope pequeno e incorpora esse resultado compacto. Não é possível escolher esse caminho por um campo da requisição. Não se introduziu um sinalizador público para tratar texto arbitrário como JSON confiável.

O caminho anterior de `payloadJson` continua parseando textos fornecidos por outros handlers, preservando normalização, chaves duplicadas, whitespace e falhas de sintaxe. Duas representações simultâneas são recusadas. O caminho novo foi aplicado somente às respostas de `getInstrumentHistory`/`readInstrumentHistory`; o limite de bytes continua sendo conferido antes de `noteInstrumentHistoryDelivered`. Nenhum ACK foi antecipado e não houve aumento de grants, capacidade do ring ou passo temporal.

O teste hermético `ipc_response_encoding` compara a resposta inteira byte a byte em 1.029 casos em GCC/MSVC Release: sucesso/erro, campos vazios, Unicode, escapes de linha/NUL, uint64 máximo, zero negativo, floats, objetos e um histórico de 131.206 bytes. Verifica também texto legado malformado, UTF-8 inválido no encoder e representações conflitantes. A construção direta de `JsonPayload` por string é recusada em compilação. Isso demonstra os casos exercitados; não é uma alegação de prova formal de todo JSON possível.

O microteste alterna sete pares de 200 montagens do envelope, sem regenerar o payload em cada montagem, reproduzindo o custo que o contador de serialização do servidor mede. Em MSVC, a mediana do bloco passou de aproximadamente 470,85 ms para 0,99 ms; em GCC, de 484,69 ms para 1,61 ms. São tempos da função em execução local, não fatores de aceleração da simulação ou garantia de CPU exclusiva. O handler continua pagando o primeiro `dump()`.

## Composição e correção do teste de retenção

O Core foi compilado num diretório novo e isolado, em Release, com dois jobs. Os providers e executáveis de referência aceitos foram protegidos por hash. A configuração inicialmente recusou o teste novo por faltar sua classificação na lista hermética; o cadastro foi corrigido antes da compilação aceita.

A primeira campanha encontrou uma falha intermitente no helper de áudio em Livre: a ocupação era calculada como `toSeq − startSeq`, usando o início original da captura mesmo após ACKs. Doze repetições por binário, tanto na referência quanto no candidato, não reproduziram a falha; portanto não se atribui aquela execução isolada a uma causa de hardware ou a uma regressão comprovada do encoder.

O erro da expressão foi corrigido para `toSeq − min(ackFast, ackSlow)`, mantendo a verificação real de retenção `<= capacidade`. O próximo índice racional também usa o total produzido, em vez do tamanho atual do ring. Um teste determinístico confirma o estado válido após o primeiro ACK: a produção acumulada supera um ring, o prefixo confirmado avançou e a ocupação ainda retida permanece dentro do limite. A expressão anterior rejeitaria esse estado. Valores, timestamps, hashes de trace, retenção por ambos os consumidores e parada exata continuam sendo verificados.

Depois disso, somente o helper do teste precisou ser recompilado: os 80 objetos comuns do Core otimizado permaneceram idênticos. A linhagem registra a compilação limpa, a falha inicial e a diferença de inputs restrita a `AudioCaptureTest.cpp`. Passaram 60 épocas AVR GPIO, 264 Timer0, 60 relógio C, 60 lógica C, 32 IPC, 56 áudio e 12 casos F411. Isso não aprova placas/ISA completas ou bancada física.

A extensão passou novamente com o Core novo: compilações TypeScript, buffer/encoder/fluxos/painel/agendador/CoreClient, controle negativo DC, captura Core, arquivo Core, player gravado e Worklet/Chromium/VS Code reais. O arquivo de 17 milhões de amostras, falhas de escrita/sync, recuperação após encerramento forçado e compatibilidade V1/V2 passaram. A escrita/releitura longa levou cerca de 33,2 s; os pontos após GC retiveram até 1.358.326 bytes de ArrayBuffers. Não é pico RSS, memória total ou throughput da simulação. Os sete cenários de arquivo/Core totalizaram 134.896 amostras, com prefixos comuns iguais e comprimentos finais determinados pelo Stop do host.

Osciloscópio e analisador lógico também passaram na regressão real de retenção: 3.070 linhas, respostas de registro/ACK perdidas, cauda após remoção e primeiro Run. O adaptador de lançamento muda somente `--serve-core ... --resource-profile ...` para `--pipe ...` e identifica o perfil como padrão do helper; suas asserções compiladas foram preservadas. Não se alega teste do executável instalado ou de todo o produto.

## Perfil antes/depois

O runner `profile_audio_native.py` reutiliza fontes e compilados da extensão somente após conferir os hashes da campanha aceita, além de ferramentas e Core selecionado. Recusa inputs de produção novos ou diferentes. O harness diagnóstico usa os contadores já existentes, sem reconstruir binários. Cada composição executa quatro processos novos na ordem instrumentação desligada/ligada/ligada/desligada, com janelas de 1,5 s, e mantém gravação em páginas de 4.096. O relatório identifica `nativeProfile` e a ativação real dos contadores.

O perfil anterior mostrou, em uma janela Livre com monitor, aproximadamente 492 ms na montagem dos envelopes IPC, 362 ms no handler e 87 ms em settle. São escopos inclusivos de threads diferentes: não devem ser somados como orçamento exclusivo de CPU. O handler também inclui espera por operações no owner; o contador de serialização não inclui o envio pelo pipe. Parsing das requisições foi pequeno nesse corpus, mas isso não é conclusão sobre todo firmware ou dispositivo.

Com instrumentação ligada, a mediana de montagem em Livre com monitor caiu de 489,93 para 10,04 ms por janela; normalizada pelos bytes enviados, de 17,285 para 0,279 ms/MiB. Os contadores de atendimento continuam relevantes e a composição processa mais dados depois da mudança. Isso confirma a remoção do custo redundante, sem provar que todo atraso restante está no mesmo lugar.

Sem instrumentação interna, as medianas de quatro janelas por condição foram:

| Composição | 3x sem monitor | 3x com monitor | Livre sem monitor | Livre com monitor |
|---|---:|---:|---:|---:|
| Anterior | 2,954x | 2,806x | 6,559x | 5,661x |
| Encoder tipado | 2,952x | 2,818x | 8,292x | 7,881x |

O aumento observado em Livre com monitor foi de aproximadamente 39%. As composições antes/depois foram executadas em momentos diferentes, enquanto a ordem invertida controla a instrumentação dentro de cada composição. Não é uma estimativa estatística de ganho universal. A ausência de ganho relevante nas colunas de 3x também é preservada.

No caminho normal do VS Code, o trecho inicial de 3x mediu 2,397x e Livre 8,094x. Nas janelas posteriores, 3x com monitor mediu 3,005x/3,001x e Livre 8,347x/8,322x. No Chromium 149 com adaptador, 3x mediu 2,968x com uma falta nova; 1x também teve faltas. O gate agregado de cadência permaneceu **false**. Não se aprovam 3x sustentado ou áudio contínuo usando somente os melhores trechos.

## Evidências e pendências

O diretório [r09-ipc-encoding](execucao/r09-ipc-encoding/) contém relatórios do Core, GCC, extensão, instrumentos e perfis antes/depois. `build-lineage.json` explicita a correção do teste; `comparison-summary.json` contém medianas e tempos por MiB; `publication.json` vincula bytes originais/publicados e `logs.jsonl` conserva logs textuais com hashes. Binários, providers, perfis do VS Code, áudio bruto dos ensaios longos e diagnóstico privado do PC não foram publicados.

Continuam abertos transporte/consumidores e transições, custo de alocação, áudio contínuo/pitch, corpus misto MCU/FPGA/CLP com áudio, execução prolongada, IRQ100k e todos os gates restantes de hardware, ISA/periféricos, bancada e distribuição. Não houve nova medição de IRQ100k nesta etapa. A meta integral permanece ativa.
