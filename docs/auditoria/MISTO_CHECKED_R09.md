# Circuito FPGA/CLP/MCU checked — R04/R09

Continuação: o [primeiro ensaio misto com áudio e instrumentos](AUDIO_MISTO_NATIVO_R09.md)
passou em serviço/Livre, com retenção e Stop da cauda completa. A matriz dos
fatores com todos esses consumidores e o desempenho sustentado seguem abertos;
os 14 cenários descritos abaixo são a campanha anterior sem áudio.

O corpus misto agora exercita também o MCU checked, em modo exclusivo e pelo serviço de um core. Os 14 cenários passaram nos seis fatores e na troca em execução, com 112 amostras iguais e 28 retenções respeitadas. É um avanço de validação da composição atual; desempenho sustentado, áudio e o objetivo integral continuam abertos.

## Circuito e execução

O teste existente `FpgaComponentRealGhdlTest.cpp` ganhou seleção explícita dos dois caminhos checked. O circuito usa GHDL e VPI reais, o worker CLP nativo `hello` com TON de 500 ms e o descritor F411CE a HSI nominal de 16 MHz. O firmware próprio existente configura RCC/GPIO/EXTI0, aguarda com WFI e copia PA0 para PC13 no handler.

A ligação é FPGA (`led_and`) → CLP (`di0`, TON, `do0`) → F411 (`PA0`, EXTI0, `PC13`) → FPGA (`plc_ack`, `ack_echo`). O FPGA também conta as bordas de um clock de 10 Hz; o CLP faz scans a cada 100 ms virtuais. O MCU é criado com o adaptador RCC checked e carregado pela API real `loadCheckedMcuFirmware` ou `loadCheckedMcuFirmwareGroup`. Seu transporte fica sem arena legada; não há lançamento do EXE QEMU ou carregamento do adapter legado nesse caminho.

Passaram sete cenários por modo: 1x, 1,5x, 2x, 2,5x, 3x, Livre e uma execução que troca entre os fatores durante o avanço. Todos usam relógio racional e origem zero. Cada cenário inicia um processo nativo novo; isso não demonstra reinício do mesmo circuito misto dentro do processo ou múltiplos MCUs simultâneos no serviço.

Os oito pontos de observação, em 105.000.001 até 805.000.001 ns, preservaram contador FPGA, resultado combinacional, timestamp do scan CLP, saída do TON, saída do MCU e reconhecimento no FPGA. Os traces coincidiram entre todos os fatores e entre exclusivo/serviço. O teste também verificou assinatura SRAM `0x411ce`, IPSR 22, entrada alta e exatamente um atendimento EXTI0. A aquisição desses oito pontos não é um histórico integral de todas as bordas ou uma medida de latência física.

## Retenção, pausa e encerramento

O consumidor é representado pelo callback real de limite de avanço do Scheduler. Nos horizontes de 50/250 ms, o Core parou exatamente no limite, a posição publicada do checked ficou dentro dele e um comando de propriedade continuou sendo atendido. Liberar o limite com pausa explícita manteve Core/MCU parados até Resume. Também passaram a pausa intermediária de 20 ms de parede e o Stop em 805.000.001 ns sob retenção.

A posição checked usada aqui é `latestVirtualTimeNs()`, relativa à origem zero do fixture. `pacingPositionNs()` e `lockstepGrantedUntilNs()` pertencem ao transporte legado; o teste não inventa um grant checked a partir da posição. O recibo específico `CHECKED_CONSUMER_FENCE` registra somente limite, Core e posição. Esta rodada não observa diretamente um orçamento nativo pendente nem reproduz a fila/ACK da Webview.

O primeiro preflight expôs um erro de limpeza na adaptação do teste: chamar `Scheduler::stop()` antes do fechamento final retirava a thread proprietária do serviço. O teste passou a manter essa thread e a usar `SimulationSession::shutdown()` no fluxo checked, tanto no sucesso quanto na falha. A implementação de produção não foi alterada. Os controles negativos finais terminaram sem mensagens de shutdown perdido ou recursos em quarentena.

Dois controles negativos executaram uma cópia privada do mesmo firmware com a escrita de PC13 removida. Ambos foram rejeitados pela asserção de reconhecimento FPGA/CLP, após o circuito e a ISR executarem; não se aceitou uma falha de ambiente como detecção. O fixture original permaneceu intacto.

## Composição e regressão

`test_checked_three_engine_speed.py` compilou somente o cliente de teste e os dois ELF. Reutilizou os 80 objetos comuns do Core, o arquivo estático checked e o provider nativo aceito de SHA-256 `92959c25b003717e4045d48776643eb1431f0914b748240cd055ba93c92f7b87`. Todos são protegidos por hashes. Nenhum build aceito foi recompilado ou substituído.

O manifesto Core contém um snapshot de todos os testes, inclusive fontes que não fazem parte daqueles objetos comuns. O runner admite uma única diferença declarada: `FpgaComponentRealGhdlTest.cpp`, que recompila no cliente privado. Registra os hashes anterior/atual em `coreTestOnlySourceDelta` e exige identidade dos demais inputs, ferramentas, artefatos e objetos. O fonte foi normalizado para LF antes da campanha final; os bytes validados são os bytes publicados.

O GHDL e o VPI foram conferidos contra os hashes da campanha anterior e preservados. O worker foi reutilizado, identificado por hash e permaneceu inalterado na campanha; sua reconstrução e toda a cadeia transitiva dessas ferramentas não são aprovadas por esta rodada. A dependência de artefatos locais continua no gate de distribuição R02.

A regressão adicional sem MCU também passou no cliente novo: 112 linhas `FPGA_SAMPLE`, sete traces `FPGA_PACING`, sete `FPGA_PLC_PACING`, além dos casos combinacional/sequencial e de instâncias FPGA independentes. Os dois controles negativos e todos os testes positivos recusam sucesso por `PULADO`.

## Evidências e limites

[r09-misto-checked](execucao/r09-misto-checked/) conserva relatório, comandos, traces, fontes do cliente/runner/firmwares, preflight e hashes de publicação. Os 29 logs incluem a tentativa de limpeza recusada separadamente da campanha final. Binários, áudio, perfis do navegador e diagnóstico privado do PC permanecem fora do pacote.

Reproduzir com `test_checked_three_engine_speed.py --core-manifest <report-Core> --native-manifest <report-build-nativo> --worker <plc_worker_driver_hello.exe> --output <pasta-nova>`. Os manifests e seus artefatos precisam estar disponíveis e corresponder aos hashes. O runner usa um projeto CMake privado com até dois jobs.

Os fatores são os solicitados pelo pacing; a campanha não mede vazão ou certifica 3x sustentado. Faltam áudio no corpus misto, consumidor gráfico completo, cargas maiores, origens adicionais, reinício/soak misto, bancada e os demais gates de ISA/periféricos/hardware/distribuição. IRQ100k continua aberto. A auditoria integral permanece ativa.
