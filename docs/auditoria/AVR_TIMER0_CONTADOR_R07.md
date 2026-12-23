# Timer0 AVR: contador interno e IRQ — R07 parcial

Esta etapa implementa `engine/cpu/avr/timer0.[ch]`, um modelo próprio C11 de registradores/contagem. **Ainda não está ligado ao adaptador AVR do Core, à DLL de CPU ou ao componente do editor.** O perfil visual permanece GPIO experimental. Não há aceite de Arduino, `millis`, Uno ou Leonardo.

O contrato foi confrontado com as seções de prescaler e Timer0 dos [ATmega328P, 7810D](https://www.microchip.com/content/dam/mchp/documents/MCU08/ProductDocuments/DataSheets/Atmel-7810-Automotive-Microcontrollers-ATmega328P_Datasheet.pdf#page=74) e [ATmega32U4, 7766J](https://ww1.microchip.com/downloads/en/DeviceDoc/Atmel-7766-8-bit-AVR-ATmega16U4-32U4_Datasheet.pdf#page=92). Não foram copiados modelos de outro emulador. Endereços e números de vetores também foram conferidos nos headers locais `iom328p.h`/`iom32u4.h`; essa conferência não substitui validação independente ou bancada.

## Implementação

- Registradores de dados `TIFR0=0x35`, `GTCCR=0x43`, `TCCR0A=0x44`, `TCCR0B=0x45`, `TCNT0=0x46`, `OCR0A/B=0x47/48` e `TIMSK0=0x6e`, com operações de byte.
- Modos 0 (Normal), 2 (CTC), 3 (Fast PWM, TOP fixo) e 7 (Fast PWM, TOP OCR0A), nesta etapa com saídas OC desconectadas.
- Relógio interno /1, /8, /64, /256 e /1024, em ciclos fornecidos pelo chamador. O prescaler continua enquanto CS=0; selecionar CS não reinicia sua fase. `PSRSYNC` reinicia a fase e `TSM+PSRSYNC` mantém o reset. TSM sozinho não suspende o contador.
- Compare flags a partir do valor anterior do contador; escrita em TCNT bloqueia a comparação no próximo pulso. CTC pode perder um TOP reduzido e passar por MAX. Fast PWM conserva o OCR ativo até a transferência na passagem TOP→BOTTOM.
- Flags persistentes e W1C; níveis de IRQ dependem de flag e máscara, sem consultar SREG.I. Reconhecimento explícito limpa somente a flag da linha atendida. As linhas excluem reset: A/B/overflow = 13/14/15 no 328P e 20/21/22 no U4.
- Consulta sem efeitos para o próximo ciclo que acrescentará uma flag. Não agenda polling quando nenhuma flag nova é alcançável. Saltos longos executam uma órbita para acumular flags e reduzem as órbitas restantes aritmeticamente, sem laço proporcional ao tempo transcorrido.
- Recusas não consomem tempo nem alteram saídas/estado. Endereços desconhecidos, COM não zero, modos phase-correct, relógio externo e PSRASY retornam erro explícito. Não se simula silenciosamente um recurso ausente.

## Evidência reproduzível

[Manifesto, comandos, hashes e logs](execucao/r07-avr-timer0-contador/manifesto.json).

`python engine/integration/qemu-static/test_avr_timer0.py --output <pasta-nova>` faz builds isolados GCC/MSVC, com `-Werror` ou `/WX` no ensaio direto. A campanha completa do engine usa AVR checked opt-in; o padrão do produto continua desligado.

Por compilador, o ensaio direto passou em:

- 89.600 combinações de contador inicial, compare, divisor e duração nos dois chips; o esperado Normal é calculado por distâncias modulares, separado da implementação por pulsos.
- 10.240 fronteiras de deadline, verificando ausência de flag imediatamente antes e presença na borda indicada, sem mutação na consulta.
- 10.240 comparações entre avanço único até `UINT64_MAX` e avanço repartido em muitos instantes, verificando igualdade integral do estado, inclusive buffers e fase.
- Casos dirigidos CTC/TOP perdido, supressão, fase livre/PSRSYNC/TSM, buffer Fast PWM, TOP variável, W1C, máscara, reconhecimento individual, recusas e limites de uint64.

Passaram **64/64 testes do engine em GCC e 64/64 em MSVC**, em builds novos. Dez variantes semânticas por compilador foram compiladas com sucesso e rejeitadas pelos testes: comparação deslocada, supressão removida, fase reiniciada ao selecionar CS, buffer imediato, W1C incorreto, reconhecimento que limpa todas as fontes, deadline antecipado, comparação `>=`, TSM que suspende sozinho e período Fast PWM incorreto. Total: **20 controles negativos**.

A primeira tentativa identificou conversões implícitas de valores limitados a byte no código do teste, recusadas pelo `/WX`; foram tornadas explícitas. A campanha aceita foi repetida com fontes congelados. Não se usou a primeira tentativa como evidência MSVC aprovada.

Não houve execução de firmware contra este timer, comparação com backend independente, medição física ou benchmark de throughput. Os testes da CPU checked continuam sendo regressão da CPU; não provam sua ligação ao novo periférico.

## Ganhos, custos e trabalho seguinte

O contador e sua fase podem avançar sem executar todos os pulsos intermediários. Isso é uma propriedade verificada do modelo isolado, não uma medição de ganho do LasecSimul. Consultar deadline ainda pode examinar até 513 pulsos de uma cópia local; o custo dentro do Core precisa ser medido após integração.

O próximo gate é ligar o contador ao tempo aceito do Core: origem local por execução, conversão racional de 16 MHz para nanossegundos, MMIO de byte, wakeups, publicação de níveis e uso do [recibo de IRQ concluída](AVR_CONFIRMACAO_IRQ_R07.md). Não se deve obter essa origem fingindo que o provider AVR já suporta clock dinâmico. Também são necessários ensaios de firmware, reinício em origem global não zero, rejeição adaptativa e fatores/troca/Livre, antes de anunciar suporte do componente.

Continuam faltando phase-correct, saídas/pin mux OC, T0 externo/sincronização, power reduction, interação dos demais timers com o prescaler compartilhado e precisão de coincidências físicas de barramento. A convenção isolada processa pulsos até o ciclo informado antes da operação de registrador; não certifica arbitragem física de escritas/flags coincidentes. Demais ISA/periféricos/placas, Xtensa/Due/F411 completos, desempenho IRQ100k, velocidades globais/áudio/gráficos/FPGA/CLP, soak, bancada e distribuição permanecem no objetivo integral ativo.
