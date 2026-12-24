# Monitor UART do SAM3X no editor — R08/R09

Atualiza??o R09: a fila SAM3X de 8.192 bytes descrita nesta campanha hist?rica foi substitu?da por [armazenamento tempor?rio com drenagem transacional](SAM3X_MONITOR_ARMAZENAMENTO_R09.md). Os resultados abaixo continuam sendo os do checkpoint R08; observa??o sem perdas ponta a ponta permanece pendente.

Esta etapa liga a [UART já implementada](SAM3X_UART_ARDUINO_R08.md) ao fluxo público do editor. A consulta fria `inspectCheckedMcu` informa as portas efetivamente presentes no descritor checked. O perfil com UART anuncia `UART0`, índice zero, com envio pelo monitor indisponível; os perfis SAM anteriores e AVR GPIO anunciam uma lista vazia. A criação conserva somente os dois campos de protocolo `profile` e `chipDescriptor`.

O editor conserva essas capacidades como uma indicação de runtime por instância, fora de `ProjectCheckedMcuConfig`. Elas não são salvas no projeto, não incluem caminho de DLL e são consultadas novamente antes de criar uma instância ao reconstruir o circuito. A consulta ocorre antes da criação para que uma recusa não deixe um componente parcialmente inserido. Menu e monitor usam essa indicação; ela não concede permissão de escrita. A tentativa direta de injeção pelo Core também é recusada pelo módulo.

## Captura e interface

O modelo mantém uma sequência de conclusão RX e o último byte concluído, independente do RHR. O adaptador captura os bytes somente quando o modelo conclui quadros em uma operação aceita. Ler o monitor não limpa RXRDY nem altera a IRQ do guest. Uma operação pode concluir o shift TX e o antigo THR; ambos são capturados na ordem, mesmo quando um avanço cobre os dois quadros. Preparar uma mudança de clock não publica bytes; somente o commit bem-sucedido publica a candidata. Entradas após encerrar a época não avançam a UART nem fabricam conclusões. Um novo início limpa buffers e contadores do monitor.

As propriedades existentes `uart0_tx_monitor_hex` e `uart0_rx_monitor_hex` alimentam as duas áreas do monitor. O editor apresenta o menu da porta por instância, mostra os bytes e desabilita os controles de envio conforme a capacidade informada. A proteção de envio também existe no comando da Extension e no módulo Core. Não se introduziu uma escrita instantânea no RHR nem uma recepção sintética para fazer o SDK passar.

Os buffers de observação são separados do holding/shift/RHR e limitados a 8.192 bytes por direção. Quando cheios, descartam a observação mais antiga e incrementam um contador saturável; as novas propriedades `uartN_tx_monitor_dropped_count` e `uartN_rx_monitor_dropped_count` expõem essa perda. O monitor checked mostra o overflow, conservando a maior contagem observada enquanto aberto. Esse limite, particularmente em tráfego sustentado, aceleração ou Livre, **não atende sozinho ao requisito global de observação sem perdas**. Backpressure/armazenamento e o restante de R09 continuam abertos. As formas de onda elétricas e o comportamento do periférico não são substituídos pelos buffers de monitor.

## Perda encontrada na leitura do monitor

O código anterior buscava TX e RX com `Promise.all`. Cada propriedade drena sua fila. Se TX já drenou bytes, mas RX retorna `busy`, a Promise conjunta rejeita e o resultado TX não chega ao painel; aqueles bytes já não estão no Core. Um controle determinístico reproduziu a perda: TX retorna `0055`, RX retorna `busy` e o painel não recebe o TX.

A leitura agora trata cada direção separadamente e publica um resultado bem-sucedido antes de tentar a outra. `busy` de uma direção não anula a observação da outra. Polls não se sobrepõem e respostas de uma inscrição fechada não entram em uma inscrição nova. O mesmo caminho atende os monitores legados; o envio legado continua habilitado. Não é uma alteração do relógio, do throughput do backend ou da capacidade real do PC.

## Validação e reprodução

O runner `engine/integration/qemu-static/test_sam3x_uart_monitor.py` recebe o relatório UART anterior, um contrato C novo, a referência do editor e uma saída isolada. Copia o build, verifica hashes, reconfigura e compila com até dois jobs. Os testes são sequenciais. A opção `--build-base` permite copiar uma fase concluída, com fontes anteriores preservados e alterações verificadas; nunca modifica o diretório de origem. A referência Git padrão é o checkpoint UART `c96c2d1ef09943a4969a42d1fbea9b11df0b8b10`, permitindo repetir o vínculo após novos commits.

Os vetores C GCC/MSVC continuam percorrendo todos os bytes e cinco paridades; agora também verificam a sequência RX e o byte concluído. O perfil Core verifica conclusão sem consumo de RHR/IRQ, duas conclusões TX em avanço único, rollback sem publicação, reset, época encerrada, overflow de 8.193 quadros e injeção recusada. O teste TypeScript força `busy` apenas de um lado, polls sobrepostos, inscrição fechada/reaberta, envio recusado no checked e envio legado mantido. O controle incorreto foi executado antes da correção e preservado.

O fluxo real usa `CoreProcess`/`CoreClient`, inserção, escolha de firmware, serialização e mudança de pasta do projeto, reconstrução fria, carregamento pelo serviço público e duas sessões. O SDK Arduino, seu handler e o firmware são os mesmos do checkpoint anterior. São comparados 80 bytes TX e 80 RX por época, incluindo bytes zero, nas cinco paridades. Mudanças de ELF/descritor sem reinício são recusadas. A troca de taxa em execução passa por 1→3→Livre. A superfície VSCode é simulada no harness; o processo Core, o provedor, a ligação elétrica e os caminhos de produção da Extension são reais.

O teste de browser usa os bundles efetivos, o estado produzido pelo Core/editor e mensagens capturadas do monitor. Verifica o menu, os dois painéis em hexadecimal, os controles de envio desabilitados e a ausência de pedido de escrita mesmo diante de um clique sintetizado. Essa composição por replay não é uma sessão interativa completa de VSCode nem prova física de placa.

## Resultado e evidências

Passaram **33 processos / 54 épocas** na campanha principal:

| Verificação | Processos | Épocas |
|---|---:|---:|
| Perfil Core UART/monitor | 1 | — |
| Unitários da Extension: inserção, projeto, firmware e monitor | 4 | — |
| Editor UART: seis fatores + troca, idle off/on | 14 | 28 |
| Browser: menu, bytes HEX e envio desabilitado | 1 | — |
| Editor anterior: SAM ADC, AVR328 e AVR32U4 | 3 | 6 |
| Replays UART, negativos sem fio e ADC | 10 | 20 |

Os dez replays nativos mantiveram os traces MMIO/estados da referência; os seis replays UART/sem fio também exigiram dreno completo dos monitores, sem duplicação e sem overflow. Os seis processos C GCC/MSVC passaram separadamente, assim como o teste C++ anterior `McuUsartMonitorTest` com `adapter.dll` ESP32 real e arena sintética, incluindo injeção legada. Esse último reaproveitou, somente para leitura/link, os 80 objetos comuns e a biblioteca da campanha; não modificou o build aceito nem executou firmware de CPU ESP32. O controle incorreto de dreno falhou conforme esperado e não é contado como teste positivo.

Foram conservadas três fases não aceitas: consulta fria com campo `pins` indevido, timeout do monitor por perda na leitura paralela e asserção do harness que contava também erros intencionais de mudança de arquivos. O diagnóstico intermediário do cliente nativo encontrou 80/80 bytes enquanto o editor anterior perdia parte da sequência. A campanha completa acima foi executada depois das correções. O coletor também recusou a DLL do adaptador dentro do repositório; a inclusão de fontes passou a ser limitada explicitamente a extensões textuais, e o pacote foi gerado novamente.

Na conferência do índice Git, `extension/src/state.ts` ainda continha CRLF. A normalização final para LF foi verificada contra a cópia original e uma recompilação: os **449 arquivos JavaScript emitidos são byte idênticos** aos usados na campanha, sem mudança de código executável. O relatório original foi conservado, e a exceção de hash é ligada exclusivamente a essa transformação, ao snapshot anterior e à prova de igualdade dos arquivos emitidos.

Evidências: [manifesto](execucao/r08-sam-uart-monitor/manifesto.json) e [pacote textual](execucao/r08-sam-uart-monitor/evidencia-texto.zip), **1.342 entradas**, SHA-256 `9b0e0878fc767875898804eee3f80d2512e6b5cdd1c12716aafa88f74a28470a`. Inclui comandos, hashes, fontes próprios, mensagens do monitor e versões anteriores relevantes; exclui DLLs, ELF/objetos, corpos do SDK, imagens e logs privados do PC. O provedor ARM é o mesmo do checkpoint UART anterior, com hash conferido. Não se atribuem os resultados ao conjunto completo das sete plataformas.

## Limites da entrega

O envio de caracteres pelo monitor, fonte externa temporizada correspondente, PDC/USARTs, break/ruído/calibração e corpus completo de placa permanecem pendentes. O backend ARM é o provedor reconstruído anteriormente, sem novo build nativo nesta etapa. Não há alegação de ganho ou correção da regressão IRQ100k. Os gates de fontes/checkout limpo/CI/notices, lifecycle global, sete plataformas, soak/RSS, hardware físico e velocidade/observação global de gráficos, FPGA, CLP e áudio continuam abertos. A meta integral permanece ativa.
