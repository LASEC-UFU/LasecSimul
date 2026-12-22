# F411: HAL de timer, USART e DMA — R03/R05 parcial

Os perfis `stm32f411ce-hal-io.xml` e `stm32f411ce-hal-dma.xml` ampliam a fatia CE/UFQFPN48, sem herdar descritores F401. Reutilizam os IPs existentes e o perfil de clock F411 de 100 MHz. As aplicações são compiladas para `STM32F411xE` com HAL/CMSIS reais nas revisões já fixadas no [marco HAL](HAL_F411_R03.md).

O recorte inclui TIM2 de 32 bits com IRQ 28, USART2 em PA2/PA3 AF7 com IRQ 38 e DMA1 canal 4 nos streams 5/RX e 6/TX, IRQs 16/17. O domínio DMA usa os 128 KiB de SRAM e 512 KiB de flash do CE, conservando os limites do descritor. Referências: [RM0383, mapeamento de requisições DMA](https://www.st.com/resource/en/reference_manual/dm00119316-stm32f411xce-advanced-armbased-32bit-mcus-stmicroelectronics.pdf#page=171) e [DS10314, funções alternativas](https://www.st.com/resource/en/datasheet/stm32f411ce.pdf#page=48).

## Aplicações e contrato temporal

As fixtures próprias `f411_hal_io` e `f411_hal_dma` inicializam HSE/PLL, FLASH/VOS, timer e serial com HAL. TIM2 usa prescaler 99 e ARR 99 sobre o clock de timer a 100 MHz: cinco interrupções nominais de 100 µs, seguidas de stop pela callback HAL. USART2 usa 1 Mbaud, 8N1 e oversampling 16. Oito bytes conhecidos percorrem o loopback elétrico PA2→PA3 no circuito real, com resistor/terra. A aplicação de DMA usa modo direto ou FIFO e callbacks de metade/conclusão, com os buffers reais de SRAM/flash.

Os oráculos usam frações racionais e derivam os osciladores de barramento das escritas RCC e da transição de clock observada. Calculam prazos de timer, frames/centros de stop bit, grants DMA, IRQs, limites de buffers e ranges de invalidação. As bordas elétricas são amostradas a 5 ns. Isso verifica o modelo nominal; não representa latências em ciclos físicos ou arbitragem completa do barramento.

Uma hipótese inicial do oráculo IO exigia a publicação da IRQ exatamente no deadline do periférico. O primeiro caso mostrou deadline de timer em 140.864 ns e amostragem da IRQ em 140.865 ns. O contrato do driver publica o nível antes do próximo grant de CPU; após essa transição única para 100 MHz, suas bordas ficam espaçadas de 10 ns. O oráculo passou a derivar essa admissão separadamente, mantendo o deadline original. Aplica a mesma regra ao RX da USART. Não foi alterado o produto nem acrescentada uma tolerância livre para aprovar o caso. Controles que deslocam essa admissão em apenas 1 ns são recusados.

## Resultado

| Ensaio | Resultado |
|---|---|
| IO, DMA direto e DMA FIFO × seis fatores × duas origens | 36 casos; traces completos idênticos por variante |
| Cabo desconectado em IO e DMA | TX/timer continuam; RX não recebe dados inexistentes |
| Canal TX sem a requisição selecionada | não fabrica transferência ou conclusão DMA |
| Stop durante IO e durante DMA | callbacks inertes, sem wakeups posteriores e memória retirada |
| Clock legado sem a capacidade necessária | duas recusas de inicialização |
| IO normal/stop e DMA normal/FIFO/stop no F401 | cinco regressões com os oráculos anteriores |
| Dez corrupções dos oráculos | dez rejeições esperadas, incluindo deslocamentos de IRQ de 1 ns |

São 48 execuções Core. Os fatores são `1`, `1.5`, `2`, `2.5`, `3` e Livre (`0`), com origens `0` e `123456789` ns. Compararam-se RAM, escritas, leituras, bordas, IRQs, clock e, no DMA, invalidações. O canal incorreto é um cenário sem requisição para aquela seleção, não uma promessa de todos os canais/IPs DMA do chip.

[Manifesto](execucao/r03-f411-io-dma/manifesto.json) e [evidência textual](execucao/r03-f411-io-dma/evidence.zip) contêm fontes próprias congeladas, comandos, traces, oráculos, controles e o diagnóstico inicial. O Core foi compilado em diretório novo, em 114 tarefas MSVC. O provedor ARM permaneceu no hash aceito de idle, e os cinco artefatos protegidos ficaram intactos. Vendors permanecem locais e identificados por revisão/hashes.

`CheckedStm32HalIoTrace.hpp` concentra a observação comum de IO/DMA. O caminho IO não cria uma visão DMA de memória: as operações de observação dessa interface são vazias quando o adaptador interno não a implementa. Os mesmos testes F401 foram recompilados e verificados após essa extração. Não houve alteração dos IPs de produto nesta rodada; as mudanças de composição são perfis, fixtures e observação/testes.

Reprodução: `test_f411_hal_io_dma.py --help` e `collect_f411_hal_io_dma.py --help`, com saída nova, provedor verificado, dependências locais e toolchain ARM. A coleta verifica hashes e identidades antes de publicar apenas texto e seus snapshots.

## Ganho e limites

O ganho é reunir timer, serial elétrica e DMA/FIFO em aplicações HAL F411 próprias, com dados e ordem temporal conferidos. O custo adicional é manter esses perfis/corpus e os oráculos específicos; o helper compartilhado reduz duplicação de observação entre F401/F411.

Permanecem sem aprovação: todos os canais/módulos STM32, concorrência/arbitragem completa DMA, todos os modos de timer/serial, programação de flash, USB, NRST, bancada física e placa completa. O serviço compartilhado continua sem clock variável. A campanha curta não mede throughput sustentado nem corrige por si a regressão de IRQ a 100 kHz. Gráficos/FPGA/CLP/áudio, demais ISAs, lifecycle/soak e distribuição continuam no objetivo integral da auditoria.
