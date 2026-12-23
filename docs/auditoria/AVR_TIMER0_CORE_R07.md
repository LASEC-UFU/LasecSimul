# Timer0 no componente AVR do Core — R07 parcial

O perfil experimental existente `avr-gpio`, usado por `mcu.checked`, passa a ligar o [contador Timer0](AVR_TIMER0_CONTADOR_R07.md) ao componente real do Core. Nome/configuração de projeto e pinos permanecem os mesmos; a capacidade acrescentada é contagem/IRQ com relógio interno, não uma placa Arduino ou saída PWM nos pads.

## Caminho implementado

`CheckedAvrGpioAdapter` cria três módulos de byte para os registradores Timer0, com estado compartilhado: controle/contador/OCR em `0x800043..48`, flags em `0x800035` e máscara em `0x80006e`. Outras faixas não são preenchidas com zeros. Modos/saídas/fontes ausentes retornam falha explícita. GPIO continua usando o feedback físico aceito dos pads.

Uma capacidade privada `CheckedEpochSource` informa início/fim de execução ao adaptador. Não amplia a ABI de plugins nem anuncia clock dinâmico nativo. O Runtime captura a origem no Scheduler antes de obter o mutex do componente e então inicia a época sob esse mutex. O contador reinicia em ciclo local zero; parar aposenta a época e esquece os wakeups. Reset dos módulos também invalida a época anterior.

A conversão usa `floor((ns-origem) × 2 / 125)` para ciclos de 16 MHz, calculada por quociente/resto para evitar overflow. Deadlines usam o teto racional correspondente: ciclos ímpares têm a borda arredondada para cima em meio nanossegundo. Não há alteração dessa frequência quando muda o fator de tempo real/Livre.

O módulo principal agenda wakeups para novas flags. Consultar um prazo avança uma **cópia**, sem consumir uma borda futura no estado real. Se uma nova flag já deveria estar publicada, pede despertar no instante atual. Wakeups e amostragem de IRQ avançam o estado somente em tempo aceito. Flag/máscara fornecem os três níveis ao driver entre chamadas nativas.

O [recibo de IRQ concluída](AVR_CONFIRMACAO_IRQ_R07.md) reconhece a linha no adaptador após a entrada efetiva da CPU. Isso limpa a flag correspondente e rearma os prazos. Instruções normais e planos cancelados não geram reconhecimento. A implementação mantém a convenção instrução-atômica da etapa anterior; não certifica fases físicas de entrada no vetor.

**Compatibilidade:** o adaptador agora exige planejamento e recibo de IRQ desde o início, inclusive quando um firmware usa somente GPIO. É necessário selecionar uma DLL AVR que exporte `lq_cpu_step_events_api`; a versão anterior sem essa capacidade é recusada, sem execução parcial. A capacidade continua opcional na API geral para consumidores que não a exigem. O provider ARM e a configuração padrão AVR desligada não foram convertidos em outro backend.

## Validação

- [Core, firmware e regressões](execucao/r07-avr-timer0-core/manifesto.json).
- [Controles semânticos do Core](execucao/r07-avr-timer0-core-controles/manifesto.json).
- [Build do executável oficial](execucao/r07-avr-timer0-produto/manifesto.json).
- [Compilação GCC dos dois fontes host alterados](execucao/r07-avr-timer0-gcc-host/manifesto.json), sem execução do Core GCC nesta campanha.

`test_avr_gpio_core.py --timer0 --ipc ...` compila o fixture próprio `avr_timer0_core.S`, sem CRT/framework, separadamente para os dois chips e modos 0/2/3/7. A fonte usa os headers locais do toolchain para os endereços e vetores. O fixture configura Timer0, deixa a CPU em um laço, recebe IRQ, incrementa SRAM e alterna PB5 pela escrita PINB. O teste verifica SRAM e tensão do circuito nos instantes calculados, não somente o estado final.

O relógio /8 é habilitado no ciclo 14; a primeira flag relevante ocorre no ciclo 264 para CTC/TOP variável e 2056 para Normal/Fast PWM fixo. O teste prevê a admissão na próxima fronteira de instrução, os quatro ciclos de entrada, salto ao ISR, escritas e retorno. Cada execução confirma cinco atendimentos com observações imediatamente antes/depois das escritas em SRAM e GPIO; retirada do reconhecimento causa atendimentos adicionais e é detectada.

A matriz MSVC/Core com providers GCC/MSVC passou em:

- **256 épocas positivas Timer0:** dois chips × quatro modos × fatores 1/1,5/2/2,5/3/Livre/troca × duas origens × dois reinícios, mais casos cruzados entre compiladores e carga RC. As épocas seguintes usam outra origem global, acrescida de 12.345 ns.
- **Quatro épocas de falha explícita:** COM não implementado encerra o firmware com saúde Faulted, sem ISR. A observação de RAM mantém uma lease própria até concluir a inspeção, evitando leitura após aposentadoria do provider.
- **Quatro épocas de recusa:** provider antigo sem recibos retorna ENOTSUP antes de executar. O teste usa o valor de errno do compilador host, em vez de fixar um número Unix no MSVC.
- **60 épocas GPIO, 32 IPC e 12 casos F411** continuaram passando. Os casos positivos conferem retirada das leases e unload da DLL AVR ao parar.

No contrato direto dos módulos também passaram origem zero/1/123.456.789/próxima de UINT64_MAX, bordas 62/63/124/125 ns, leitura sem época, tempo regressivo, consulta futura sem mutação, largura inválida, modo ausente, máscara/flags/ack individual e início duplicado.

`test_avr_timer_controls.py --baseline <campanha> --output <pasta-nova> --eigen <fonte> --json <fonte>` recompila cinco variantes contra os objetos comuns reais do Core: origem global usada como local, período arredondado para 63 ns, consulta que consome o futuro, Runtime sem ack e Runtime sem início de época. Todas precisam compilar e falhar por comportamento no caso identificado. Não se modifica o Core instalado ou os providers aceitos para produzir esses controles.

A campanha aceita reaproveitou o build isolado iniciado nesta etapa: **80 objetos comuns conservaram o hash**. Não se anuncia um segundo build limpo. A primeira rodada detectou um número de errno fixo no teste de recusa; outra rodada de controles ajustou o ponto esperado de falha da consulta destrutiva. Uma revisão do início de época moveu a leitura do Scheduler para antes do mutex do componente; a matriz foi repetida com os fontes finais. O alvo oficial `lasecsimul-core` também foi compilado na pasta isolada e seu hash foi registrado, sem substituir a instalação.

## Ganhos, custos e gates abertos

O componente passa a executar firmware próprio com Timer0/IRQ, sem temporização por relógio de parede e sem processo QEMU externo para AVR. Cada callback de amostragem acrescenta avanço do contador e três níveis de IRQ; a busca de deadline pode examinar uma órbita local. Não houve benchmark de throughput nesta entrega e não se afirma ganho de velocidade sustentada nem correção da regressão IRQ100k.

Os casos RC usam capacitor real do circuito e verificam os mesmos instantes de escrita/contagem; não certificam uma rejeição adaptativa forçada, pois esta campanha não a contou. A captura visual/editor e exportação de gráficos com este firmware não foram refeitas; GPIO/persistência/IPC continuam cobertos pelas etapas anteriores e pela regressão atual, sem promover isso a validação de todos os instrumentos.

Ainda faltam phase-correct, OC/pin mux/PWM elétrico, clock externo/sincronização, PRR, interação com os outros timers e arbitragem física em bordas coincidentes. Arduino/millis e corpus compilado amplo continuam pendentes, assim como ISA/periféricos/placas restantes. Permanecem ativos Xtensa/Due/F411 completos, comparação independente, velocidades globais e gráficos/áudio/FPGA/CLP, desempenho, soak, bancada e reconstrução/distribuição/licenças da auditoria integral.
