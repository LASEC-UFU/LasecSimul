/*
 * ABI publica de adaptadores de MCU nativos do LasecSimul (DLL/SO).
 * Mesma familia/regras do device_abi.h — fronteira 100% C.
 *
 * Mecanismo validado contra o SimulIDE real, codigo lido diretamente (nao suposicao) --
 * C:\SourceCode\simulide_2\src\microsim\cores\qemu\{qemudevice,qemumodule,esp32\esp32gpio}.{h,cpp}
 * e o protocolo do fork QEMU em C:\SourceCode\qemu_simulide (system/simuliface.{h,c}):
 *
 * O QEMU manda registrador BRUTO (endereco + valor, ver qemu_arena_abi.h SIM_READ/SIM_WRITE) --
 * ele NAO decodifica nada antes de mandar (confirmado lendo hw/gpio/esp32_gpio.c: escreve
 * writeReg(GPIO_OFFSET+0x04, valor) direto, sem nenhuma logica de IOMUX/pin-matrix do lado QEMU).
 * Quem decodifica e' o MODULO (LsdnQemuModuleVTable, ex: GPIO do ESP32) dono daquela faixa de
 * endereco -- isso e' CHIP-ESPECIFICO de proposito, nao da pra ser generico (registrador de
 * GPIO/IOMUX varia por chip e familia). Nao existe "modulo generico do Core" nenhum: o adaptador
 * declara as faixas (get_memory_regions/get_pin_map) E os modulos concretos que decodificam cada
 * uma (create_modules) -- tudo do lado do plugin.
 *
 * Neutralidade obrigatoria (isso sim nunca muda por chip): Scheduler/Netlist/IPC/UI e o proprio
 * `McuComponent` (que implementa IComponentModel pra entrar no circuito com pinos reais via
 * pinMap()) -- ele so repassa registrador pro LsdnQemuModuleHandle certo, nunca interpreta nada.
 *
 * Ver .spec/archive/legacy-v2/lasecsimul.spec, secao 8, e .spec/archive/legacy-v2/lasecsimul-native-devices.spec, secao 8.1 e 20.
 */
#ifndef LASECSIMUL_MCU_ABI_H
#define LASECSIMUL_MCU_ABI_H

#include <stddef.h>
#include <stdint.h>
#include "device_abi.h" /* reaproveita LSDN_EXPORT */

#ifdef __cplusplus
extern "C" {
#endif

#define LSDN_MCU_ABI_VERSION_MAJOR 3
#define LSDN_MCU_ABI_VERSION_MINOR 13
/* Minor 12 (2026-12-17): set_pin_feeds_back -- de quais pinos uma mudanca pode voltar ao firmware pelo circuito (a outro
 * pino de MCU, por qualquer componente que nao seja so' um instrumento, parando no terra e nos trilhos). Uma escrita que so'
 * move pinos que nao voltam nao precisa esperar o Core: o adaptador diz ao QEMU quais saidas estao quietas (no snapshot de
 * get_guest_inputs, no formato do chip), e o firmware que imprime ou acende um LED deixa de sincronizar a cada escrita.
 */
/* Minor 13 (2026-12-17): a entrega do byte: num fio que so' liga pinos de MCU (set_pin_uart_link), o transmissor diz cada quadro
 * que poe nele (drain_uart_frames), o receptor o decodifica de antemao (accept_uart_frame) e o byte vai ao guest dele com a
 * hora marcada (LSDN_GUEST_EVENT_UART_RX_AT) -- o receptor nao para no fim de cada quadro. */
/* Minor 11 (2026-12-16): set_pin_steady -- de quais pinos o nivel nao depende de nada de fora. Um mestre SPI com o MISO
 * solto (uma tela) sabe de antemao o que le, e o guest nao precisa parar a cada byte para perguntar. */
/* Minor 10 (2026-12-15): o pino de reset de um chip que nao corta a energia. O EN do ESP32 desliga o chip, e o Core
 * para o emulador e o comeca de novo; o NRST do STM32 segura o nucleo em reset e, ao subir, ele recomeca com a SRAM
 * como estava e a causa do reset no RCC_CSR. LsdnGuestInterface::reset_pin_address diz para onde o Core manda o
 * nivel do pino; 0 = o comportamento de antes. */
/* Minor 9 (2026-12-14): o I2S no pino. Um pedaco de drain_spi_bytes pode levar uma terceira linha, a do quadro (o WS do
 * I2S): LSDN_SPI_WIRE_FRAME diz que `rx_seq` e' o pino dela, e LSDN_SPI_WIRE_FRAME_HIGH o nivel dela no pedaco inteiro.
 * Qualquer modulo pode anunciar pedacos (antes, so' os de SPI): o do I2S anuncia BCLK, o dado e o WS so' quando algum
 * desses pinos e' observado. Um pedaco com quadro nao vai a escravo de SPI nenhum. */
/* Minor 8 (2026-12-13): o Core deixou de conhecer os registradores de um chip. Ele tinha os enderecos do ESP32
 * (GPIO_IN, e os canais privados do RMT, PCNT, MCPWM, TWAI, I2C e I2S) para levar ao QEMU o que cada modulo tinha a
 * entregar; um segundo chip tinha de caber neles. Agora o adaptador entrega os eventos prontos, com o endereco
 * que o modelo do seu chip espera (drain_guest_events), e diz o que do snapshot vira evento quando muda e em que
 * endereco o chip avisa que voltou ao reset (get_guest_interface). O que sobra por tipo de modulo e' o protocolo
 * do Core com ele, LSDN_*_CORE_*, em deslocamentos acima dos registradores. */
/* Minor 7 (2026-12-12): o custo de cada borda. O Core fazia ~60 chamadas ao plugin por solve (as entradas
 * do snapshot do guest registrador a registrador, o proximo despertar modulo a modulo) e o motor SPI gastava
 * dois despertares por byte: um display por SPI redesenhado sem parar rodava a 0,01-0,15x do tempo real.
 * Entraram get_guest_inputs e get_wakeups (LsdnMcuVTable), uma chamada cada, e drain_spi_bytes
 * (LsdnQemuModuleVTable), que entrega de uma vez os bytes de um bloco com o instante de cada um.
 * set_pin_transitions_observed ganhou o valor LSDN_PIN_OBSERVED_SAMPLED. */
/* Minor 5 (2026-11-02): entrou get_pin_analog (LsdnQemuModuleVTable) e LSDN_PIN_STATE_ANALOG -- uma linha
 * dirigida por uma fonte analogica (tensao atras de uma resistencia) em vez da saida digital: o sensor de
 * toque do ESP32 carregando o pad na medicao, o DAC. O Core estampa o equivalente de Norton e continua
 * levando a tensao do pad ao modulo. O Core so' le este slot de um plugin com minor >= 5. */
/* Minor 4 (2026-10-31): entrou uart_tx_on_line (LsdnQemuModuleVTable) -- qual USART sai agora por
 * uma linha de GPIO. No ESP32 o U0TXD é o próprio GPIO1 (função do IO_MUX), e a matriz leva qualquer
 * TX a outro pino; o tap byte-exato e os frames sem bordas (minor 1) só reconheciam o pino dedicado
 * UART0_TX, e um LasecPlot no GPIO1 do chip avulso recebia cada bit como bordas (0,42x do tempo real
 * a 115200 contínuos, contra 0,95x no UART0_TX). Opcional -- NULL mantém só o pino dedicado. O Core
 * só lê este slot de um plugin com minor >= 4. */
/* Minor 3 (2026-10-30): entraram set_spi_byte_pairs (LsdnMcuVTable) e drain_spi_byte
 * (LsdnQemuModuleVTable) -- SPI mestre byte a byte. O Core informa, antes de cada Run, os pares de
 * pinos (clock, dado) cujos fios só ligam escravos SPI que aceitam bytes inteiros (device_abi.h
 * 4.1 spi_input/spi_clock_byte), mais túneis e resistores. Enquanto o clock e o MOSI de um SPI estão
 * roteados exatamente para um desses pares, o adaptador transmite cada byte sem as 16 bordas
 * (mesma duração, um despertar no fim) e guarda o byte; o Core o drena logo depois desse
 * despertar e o entrega aos escravos. Cada borda custava um solve do circuito: um quadro de display
 * por SPI de hardware andava ~100x mais devagar que o real. Opcional -- NULL, ou nenhum par, mantém
 * o caminho elétrico bit-a-bit. O Core só lê estes slots de um plugin com minor >= 3. */
/* Minor 2 (2026-10-29): entrou get_pin_states/set_input_voltages_at (LsdnQemuModuleVTable) --
 * leitura e escrita em lote dos pinos de um modulo. McuComponent::stamp() roda a cada solve do
 * circuito e consultava cada pino separadamente (is_output_enabled, output_level, get_pull_state,
 * set_input_voltage_at: ~120 chamadas por stamp no ESP32), e cada evento do QEMU comparava o
 * estado eletrico de todos os pinos antes e depois (mais ~170): era o maior custo do Core por
 * aluno no laboratorio de um servidor so'. Com o lote, 2 chamadas por modulo. Opcional -- NULL
 * mantem o caminho por pino. O Core so' le estes slots de um plugin que declara minor >= 2 (a
 * vtable de um plugin mais antigo termina antes deles). */
/* Minor 1 (2026-09-29): entrou set_pin_transitions_observed -- o Core informa, por pino fisico e
 * antes de cada Run (topologia imutavel durante o Run), se algum outro componente do no' eletrico
 * observa transicoes individuais. Com todos os pinos que carregam o TX de uma USART nao
 * observados, o adaptador pode transmitir cada frame sem bordas por bit (linha em repouso e um
 * unico evento no fim do frame, mesmo instante do caminho bit-a-bit); o byte continua saindo pelo
 * monitor/tap no tempo real do baud. Opcional -- NULL, ou nenhuma chamada, mantem todo pino
 * observado (caminho eletrico bit-a-bit de sempre). */
/* Major 3 (2026-08-26): entrou resolve_i2c_pin (LsdnMcuVTable) -- fast path de transferencia I2C
 * (ver device_abi.h ABI 4 LsdnI2cTransfer/i2c_transfer, docs/39-i2c-mttcg-throughput-ceiling-*.md
 * secao 9). So' o Core sabe qual componente esta' fisicamente ligado a um pino (Netlist/topologia,
 * neutro de chip); so' o adaptador sabe qual pino fisico carrega SDA/SCL de um barramento I2C
 * AGORA (roteamento dinamico da GPIO matrix, especifico do ESP32) -- por isso a resolucao precisa
 * das duas metades, cada uma no lado que ja tem a informacao. Opcional por natureza (ponteiro pode
 * ser NULL mesmo nesta versao): um adaptador que nao implementa simplesmente nunca habilita o fast
 * path pra esse chip, cai sempre no caminho eletrico bit-a-bit que ja funciona sem isto. */
/* Minor 9 (2026-07-29): entrou drain_wire_tap_byte -- segunda fila byte-exata de TX de uma USART,
 * independente de drain_monitor_byte. O Core usa esta fila apenas quando um receptor UART de
 * circuito (LasecPlot/terminal) esta' ligado diretamente ao pino TX dedicado da MCU: evita que
 * jitter entre a thread QEMU e o Scheduler corrompa uma amostragem eletrica bit-a-bit, sem fazer
 * o LasecPlot disputar/destruir os bytes da janela "Abrir monitor serial". Opcional -- NULL
 * preserva integralmente o caminho eletrico anterior.
 * Minor 8 (2026-07-25): entrou get_pull_state -- pull-up/pull-down INTERNO do pino (ex: IO_MUX
 * FUN_PU/FUN_PD do ESP32), consultado por McuComponent::stamp() quando o modulo NAO esta' dirigindo
 * o pino (mesmo branch que ja aplicava kFloatingConductance gen--rico) pra' decidir entre puxar
 * fraco pra VDD, pra GND, ou manter o floating generico de sempre. Sem isto, um pino configurado
 * com pull-up interno (comum em botoes/I2C sem resistor externo) sempre flutuava, dependendo 100%
 * de um resistor externo no circuito do usuario -- que o hardware real dispensa. Opcional -- NULL
 * e' tratado como "sem pull nenhum" (0 sempre), mesmo default de todo slot opcional desta ABI.
 * Minor 7 (2026-07-22): entrou inject_rx_bytes -- lado de ESCRITA do monitor de UART fora da banda
 * (minor 6 abaixo so tinha leitura). Injeta bytes direto no FIFO de entrada real do periferico
 * (ex: UsartState::rxFifo no adaptador ESP32), como se tivessem chegado por fio -- usado por
 * McuComponent::propertyDescriptors() pra expor `uart{N}_rx_inject_hex` (escrita), consumido pela
 * caixa de envio do Monitor Serial na Webview (equivalente a digitar no SerialMonitor real do
 * SimulIDE). Opcional -- NULL e' tratado como "nao aceita nada" (0 bytes sempre), mesmo default de
 * todo slot opcional desta ABI.
 * Minor 6 (2026-07-22): entrou drain_monitor_byte/monitor_dropped_count -- monitor de UART FORA DA
 * BANDA (independente do FIFO real de hardware, ver UsartState::txMonitor/rxMonitor no adaptador
 * ESP32) que um modulo USART pode manter, pra permitir "Abrir monitor serial" por indice de UART
 * (McuComponent::propertyDescriptors, uart{N}_tx_monitor_hex/uart{N}_rx_monitor_hex) sem exigir fio
 * nenhum -- equivalente ao SerialMonitor real do SimulIDE (gui/serial/serialmon.cpp), que le direto
 * do UsartModule do MCU. Opcional -- NULL e' tratado como "sem monitor" (0 bytes sempre), mesmo
 * default de todo slot opcional desta ABI (aggregate-init de C++ zera campos trailing nao
 * inicializados, ver kIoMuxModuleVTable/kGpioModuleVTable no adaptador -- nenhum vtable existente
 * precisa mudar).
 * Major 2 (2026-06-28): entrou LsdnQemuModuleVTable/LsdnQemuModuleHandle e
 * LsdnMcuVTable::create_modules -- antes desta versao um plugin de MCU so conseguia DECLARAR faixas
 * de endereco/pinos (get_memory_regions/get_pin_map), nunca decodificar registrador de verdade (o
 * Core nao tinha como chamar codigo do plugin pra isso) -- um adaptador de MCU via plugin ficava
 * eletricamente inerte (escritas de registrador descartadas, pinos sempre flutuantes). Com
 * create_modules, um plugin declara o mesmo QemuModule (chip-especifico) que um adaptador built-in
 * ja usava -- mesmo custo de chamada (ponteiro de funcao C, mesmo processo, sem IPC) que qualquer
 * outra funcao desta ABI. Ver docs/17-pendencias-pos-sessao-qemu-abi.md secao 3.4 (pendencia
 * original) e docs/18-guia-dispositivo-abi-e-mcu-qemu.md secao 2 (que esta correcao tornou
 * desatualizada -- atualizar junto).
 * Minor 4 (2026-06-29): entrou LSDN_MODULE_RESET -- pino de controle de hardware (EN do ESP32),
 * tratado especialmente por McuComponent::stamp() (nunca tem LsdnQemuModule proprio, nao ha
 * registrador por tras). Ver .spec/archive/legacy-v2/lasecsimul-native-devices.spec secao 8.1. */

typedef struct LsdnMcuAdapter LsdnMcuAdapter; /* opaco */

typedef enum LsdnModuleKind {
    LSDN_MODULE_GPIO = 0,
    LSDN_MODULE_IOMUX = 1,
    LSDN_MODULE_I2C = 2,
    LSDN_MODULE_SPI = 3,
    LSDN_MODULE_USART = 4,
    LSDN_MODULE_TIMER = 5,
    LSDN_MODULE_RESET = 6,
    LSDN_MODULE_ADC = 7,
    LSDN_MODULE_PWM = 8
} LsdnModuleKind;

/* Uma faixa de endereco MMIO do chip e o periferico generico do Core que deve trata-la.
 * Equivalente a m_memStart/m_memEnd de QemuModule no SimulIDE. */
typedef struct LsdnMemoryRegion {
    uint64_t start;
    uint64_t end;
    LsdnModuleKind moduleKind;
    uint32_t moduleIndex; /* qual instancia do periferico, ex: I2C0 vs I2C1 */
} LsdnMemoryRegion;

/* Um bit/linha de um periferico (tipicamente GPIO) mapeado para um pino fisico do circuito. */
typedef struct LsdnPinMapping {
    const char* pinId;   /* ex: "GPIO2" */
    LsdnModuleKind moduleKind;
    uint32_t moduleIndex;
    uint32_t bitOrLine;
} LsdnPinMapping;

typedef struct LsdnQemuLaunchSpec {
    const char* binary;        /* ex: "qemu-system-xtensa" */
    const char* const* args;   /* argv, terminado por NULL no ultimo elemento */
    uint32_t arg_count;
} LsdnQemuLaunchSpec;

typedef struct LsdnMcuHostApi {
    void     (*log)(void* host_ctx, int32_t level, const char* msg);
    uint64_t (*now_ns)(void* host_ctx);
} LsdnMcuHostApi;

/* Opaco: estado de UM modulo concreto (ex: GPIO do chip X) -- equivalente, do lado da ABI C, ao
 * QemuModule C++ (core/include/lasecsimul/QemuModule.hpp). Cada plugin de MCU que queira de fato
 * decodificar registrador (nao so declarar faixa de endereco) cria um destes por periferico. */
typedef struct LsdnQemuModule LsdnQemuModule;

/* The furthest a guest may run ahead of the circuit while nothing is announced to it (LsdnMcuVTable.get_wakeups): what
 * an adapter decides now, without the guest having asked, it gives at least this much later. */
#define LSDN_GUEST_MAX_LEAD_NS UINT64_C(5000000)

#define LSDN_QEMU_MODULE_NO_WAKEUP UINT64_MAX
#define LSDN_PIN_OBSERVED_SAMPLED 2

/* LsdnSpiWireByte.flags */
#define LSDN_SPI_WIRE_CPHA 1u     /* o bit e' posto na borda de ida e amostrado na de volta */
#define LSDN_SPI_WIRE_CPOL 2u     /* SCK ocioso em alto */
#define LSDN_SPI_WIRE_NO_CLOCK 4u /* so' o tempo dos bits passa, com SCK e o dado parados */
#define LSDN_SPI_WIRE_CAPTURE 8u  /* o mestre guarda o que o MISO trouxer (rx_seq) */
#define LSDN_SPI_WIRE_FRAME 16u        /* ABI 3.9: rx_seq e' o pino da linha do quadro (o WS do I2S); sem CAPTURE */
#define LSDN_SPI_WIRE_FRAME_HIGH 32u   /* ABI 3.9: o nivel dela durante o pedaco */
#define LSDN_SPI_WIRE_NO_PIN UINT32_MAX

/* Um byte (ou pedaco de `bits` bits, o primeiro no bit 7) que um SPI mestre transmite sem bordas
 * (drain_spi_bytes, ABI 3.7). A borda k de SCK (1..2*bits) acontece em start_ns + k * bit_period_ps / 2000;
 * os pinos estao no espaco de get_pin_map (LSDN_SPI_WIRE_NO_PIN: o sinal nao sai em pad nenhum). */
typedef struct LsdnSpiWireByte {
    uint64_t start_ns, bit_period_ps;
    uint32_t clock_pin, data_pin;
    uint32_t rx_seq;
    uint8_t byte, bits, flags, reserved;
} LsdnSpiWireByte;

/* As funcoes de UM modulo concreto -- mesmo papel dos metodos virtuais de QemuModule, so que como
 * ponteiro de funcao C pra cruzar a fronteira ABI. `is_output_enabled`/`output_level` devolvem
 * int32_t (0/1) por ser C; `set_input_level` recebe int32_t pela mesma razao.
 * `write_register`/`read_register` sao OBRIGATORIAS (mesma exigencia de QemuModule::writeRegister/
 * readRegister, virtuais puras no lado C++) -- e' o minimo pra um modulo existir. `reset`/
 * `is_output_enabled`/`output_level`/`set_input_level`/`destroy` sao opcionais (NULL e' tratado como
 * no-op/"sempre nao-driver", mesmo default de QemuModule em C++) -- um modulo que nao e GPIO-like
 * (ex: timer puro) deixa os tres do meio como NULL. */
typedef struct LsdnQemuModuleVTable {
    void     (*reset)(LsdnQemuModule* module);
    void     (*write_register)(LsdnQemuModule* module, uint64_t address, uint64_t value);
    uint64_t (*read_register)(LsdnQemuModule* module, uint64_t address);
    int32_t  (*is_output_enabled)(LsdnQemuModule* module, uint32_t bit_or_line);
    int32_t  (*output_level)(LsdnQemuModule* module, uint32_t bit_or_line);
    void     (*set_input_level)(LsdnQemuModule* module, uint32_t bit_or_line, int32_t level);
    void     (*destroy)(LsdnQemuModule* module);
    uint64_t (*next_wakeup_delay_ns)(LsdnQemuModule* module);
    void     (*on_wakeup)(LsdnQemuModule* module, uint64_t now_ns);
    void     (*write_register_at)(LsdnQemuModule* module, uint64_t address, uint64_t value, uint64_t now_ns);
    void     (*set_input_level_at)(LsdnQemuModule* module, uint32_t bit_or_line, int32_t level, uint64_t now_ns);
    uint64_t (*next_wakeup_delay_ns_at)(LsdnQemuModule* module, uint64_t now_ns);
    /* Minor 5: tensao eletrica real do pad. O callback antigo HIGH/LOW continua presente para
     * plugins digitais; adaptadores com ADC podem receber a amostra em volts sem quantizacao. */
    void     (*set_input_voltage_at)(LsdnQemuModule* module, uint32_t bit_or_line,
                                     double voltage, uint64_t now_ns);
    /* Minor 6: drena UM byte do buffer de monitor (tx!=0 = saida do dispositivo, tx==0 = entrada) --
     * devolve 0 se havia byte (escrito em *out_byte), 0 caso o buffer esteja vazio. Chamado em loop
     * pelo Core (McuComponent) ate' devolver 0, nunca pelo QEMU/guest. */
    int32_t  (*drain_monitor_byte)(LsdnQemuModule* module, int32_t tx, uint8_t* out_byte);
    /* Minor 6: quantos bytes foram descartados por overflow do buffer de monitor desde o ultimo
     * drain completo (tx!=0 = lado saida, tx==0 = lado entrada) -- só informativo, não é drenado. */
    uint32_t (*monitor_dropped_count)(LsdnQemuModule* module, int32_t tx);
    /* Minor 7: injeta bytes como se tivessem chegado pela entrada do periferico (ex: RX de uma
     * USART) -- bypassa qualquer temporizacao eletrica bit-a-bit de proposito (ferramenta de
     * monitor/dev, nao simulacao de fio: equivalente a digitar no SerialMonitor real do SimulIDE).
     * Devolve quantos bytes foram de fato aceitos (pode ser menos que count se o buffer de entrada
     * real do periferico estiver cheio -- mesma politica de descarte que a entrada eletrica ja usa).
     * Opcional -- NULL e' tratado como "nao aceita nada" (0 sempre). */
    size_t   (*inject_rx_bytes)(LsdnQemuModule* module, const uint8_t* bytes, size_t count);
    /* Minor 8: pull-up/pull-down INTERNO do pino, independente de estar ou nao sendo dirigido
     * agora -- bit0 = pull-up habilitado, bit1 = pull-down habilitado (os dois juntos sao
     * fisicamente validos: dois resistores fracos puxando em direcoes opostas, resultado real e'
     * so' um divisor de tensao mais forte). Chamado so' quando is_output_enabled() for falso (pino
     * flutuando do ponto de vista do proprio modulo) -- nunca sobrepoe um pino sendo dirigido de
     * verdade. Opcional -- NULL e' tratado como 0 (sem pull nenhum), mesmo default de sempre. */
    int32_t  (*get_pull_state)(LsdnQemuModule* module, uint32_t bit_or_line);
    /* Minor 9: drena UM byte da fila byte-exata de TX reservada aos receptores UART diretamente
     * ligados no circuito. Diferente de drain_monitor_byte(tx=1), esta fila tem consumidor
     * independente: abrir o monitor serial e usar LasecPlot ao mesmo tempo nao faz um roubar bytes
     * do outro. So' faz sentido para modulos USART; NULL = sem wire tap. */
    int32_t  (*drain_wire_tap_byte)(LsdnQemuModule* module, uint8_t* out_byte);
    /* ABI 3.2: estado eletrico de `count` linhas numa chamada so' -- out_states[i] descreve
     * bit_or_lines[i] com LSDN_PIN_STATE_*: OUTPUT_ENABLED/OUTPUT_HIGH = is_output_enabled/
     * output_level dessa linha agora; PULL_UP/PULL_DOWN = get_pull_state, so' com a linha nao
     * dirigida. O Core le todas as linhas antes de aplicar as entradas da mesma rodada: como no
     * chip real, uma entrada so' muda uma saida pelo proprio relogio do periferico (wakeup), nunca
     * na mesma chamada. Opcional -- NULL = uma chamada por linha. */
    void     (*get_pin_states)(LsdnQemuModule* module, const uint32_t* bit_or_lines, uint32_t count,
                               uint8_t* out_states);
    /* ABI 3.2: amostra de tensao de `count` pads nao dirigidos, aplicada na ordem dada -- mesmo
     * efeito de set_input_voltage_at(bit_or_lines[i], voltages[i], now_ns) para cada i. Opcional --
     * NULL = uma chamada por linha. */
    void     (*set_input_voltages_at)(LsdnQemuModule* module, const uint32_t* bit_or_lines,
                                      const double* voltages, uint32_t count, uint64_t now_ns);
    /* ABI 3.3: drena UM byte que um SPI mestre transmitiu sem bordas (ver minor 3): devolve 1 e
     * preenche o byte (ordem do fio, MSB = primeiro bit) e o par de pinos (espaco de get_pin_map)
     * por onde ele saiu; 0 com a fila vazia. Opcional -- NULL = nenhum byte assim. */
    int32_t  (*drain_spi_byte)(LsdnQemuModule* module, uint8_t* out_byte, uint32_t* out_clock_pin,
                               uint32_t* out_data_pin);
    /* ABI 3.4: índice + 1 da USART cujo TX sai agora pela linha `bit_or_line` deste módulo de GPIO
     * (função do IO_MUX ou matriz de GPIO), 0 se nenhuma (ver minor 4). Opcional -- NULL = nenhuma. */
    uint32_t (*uart_tx_on_line)(LsdnQemuModule* module, uint32_t bit_or_line);
    /* ABI 3.5: a fonte analogica que dirige a linha agora (estado LSDN_PIN_STATE_ANALOG): *out_volts atras
     * de *out_ohms (> 0). Devolve 1, ou 0 se a linha nao tem fonte analogica (vale o estado digital).
     * Opcional -- NULL = nenhuma linha analogica. */
    int32_t  (*get_pin_analog)(LsdnQemuModule* module, uint32_t bit_or_line, double* out_volts, double* out_ohms);
    /* ABI 3.7: no lugar de drain_spi_byte, ate' `cap` bytes por chamada, na ordem do fio; devolve quantos. O
     * plugin anuncia o bloco inteiro quando ele COMECA: o Core entrega cada byte aos escravos depois da ultima
     * borda de amostragem dele, e antes de qualquer outra mudanca do circuito. A resposta do MISO a um byte com
     * LSDN_SPI_WIRE_CAPTURE volta por write_register no canal privado do modulo, com o rx_seq dele.
     * Opcional -- NULL = um a um. */
    uint32_t (*drain_spi_bytes)(LsdnQemuModule* module, LsdnSpiWireByte* out, uint32_t cap);
} LsdnQemuModuleVTable;

/* get_guest_inputs (ABI 3.7): quais modulos tem dados para o guest esperando no canal privado deles, e se
 * alguma entrada do chip pode virar interrupcao agora (nesse caso todo evento do circuito e' rigido). */
#define LSDN_GUEST_PENDING_RMT_RX (1u << 0)
#define LSDN_GUEST_PENDING_I2C_SLAVE (1u << 1)
#define LSDN_GUEST_PENDING_I2S_ADC (1u << 2)
#define LSDN_GUEST_PENDING_PCNT (1u << 3)
#define LSDN_GUEST_PENDING_MCPWM (1u << 4)
#define LSDN_GUEST_PENDING_TWAI (1u << 5)
#define LSDN_GUEST_PENDING_SPI_RX (1u << 6)
#define LSDN_GUEST_PENDING_UART_RX (1u << 7)
#define LSDN_GUEST_PENDING_MASK 0xFFu        /* qualquer um deles: drain_guest_events tem o que entregar */
#define LSDN_GUEST_TIME_VARYING (1u << 29)   /* as palavras mudam so' com o tempo (um timer do MCPWM contando) */
#define LSDN_GUEST_INPUTS_STALE (1u << 30)   /* um reset esqueceu o nivel de alguma entrada: entregar todas de novo */
#define LSDN_GUEST_INTERRUPT_ARMED (1u << 31)

/* Um evento do adaptador para o modelo do chip no QEMU (drain_guest_events, ABI 3.8). */
typedef enum LsdnGuestEventKind {
    LSDN_GUEST_EVENT_REGISTER = 0, /* `value` para o registrador `address` */
    LSDN_GUEST_EVENT_UART_RX = 1,  /* a USART `address` (o indice) recebeu o byte value [7:0]; erros em [10:8]:
                                      paridade 1, quadro 2, break 4; e em [11] o nono bit de dado */
    LSDN_GUEST_EVENT_UART_RX_AT = 2 /* ABI 3.13: como UART_RX, com a hora: `address` = o instante (tempo do Core, ns) em que o
                                       guest ve o byte, `value` [15:0] = o byte e os erros, [39:32] = o indice da USART */
} LsdnGuestEventKind;

typedef struct LsdnGuestEvent {
    uint64_t address;
    uint64_t value;
    uint32_t kind; /* LsdnGuestEventKind */
    uint32_t reserved;
} LsdnGuestEvent;

/* Um quadro de UART num fio entre MCUs (ABI 3.13, drain_uart_frames/accept_uart_frame): os bits do start ao ultimo antes do
 * stop (bit 0 = o start, nivel logico), cada um bit_period_ns, a partir de start_ns (tempo do Core); depois a linha em
 * repouso por stop_ns. inverted=1: no pino, o contrario do logico. */
typedef struct LsdnUartFrame {
    uint64_t start_ns;
    uint64_t bit_period_ns;
    uint64_t stop_ns;
    uint32_t pin;
    uint16_t bits;
    uint8_t total_bits;
    uint8_t inverted;
} LsdnUartFrame;

/* get_guest_interface (ABI 3.8). */
#define LSDN_GUEST_WORDS 16
/* ABI 3.12: quantas palavras get_guest_inputs pode preencher (o snapshot do vNext-B 1.6 tem 256 bytes). As 16 primeiras como
 * antes; as outras so' chegam ao QEMU de um Core com o vNext-B 1.6. LSDN_GUEST_WORDS continua o limite das palavras empurradas
 * (LsdnGuestInterface). */
#define LSDN_GUEST_SNAPSHOT_WORDS 32
typedef struct LsdnGuestInterface {
    /* As primeiras palavras do snapshot (get_guest_inputs) que, quando mudam, vao tambem como evento ao
     * registrador pushed_word_address[i]: os niveis dos pads, para uma interrupcao por borda acontecer na
     * borda e nao na proxima leitura. */
    uint32_t pushed_word_count;
    uint32_t reserved;
    uint64_t pushed_word_address[LSDN_GUEST_WORDS];
    /* Uma escrita aqui diz que o digital do chip voltou ao reset. O modulo dono do endereco a recebe com o valor do
     * QEMU (o que mais ele quer dizer, como a entrada num sono profundo, e' do adaptador) e reinicia os seus motores;
     * o Core esquece os despertares e as transferencias em curso. UINT64_MAX = o chip nao avisa. */
    uint64_t digital_reset_address;
    /* As placas de rede que o QEMU deste chip tem (os nomes do `model=` de -nic, separados por virgula); NULL = nenhuma,
     * e o Core nao cria rede para ele. "*" = qualquer uma. */
    const char* nic_models;
    /* ABI 3.10. O pino LSDN_MODULE_RESET nao corta a energia: o Core manda ao QEMU, neste endereco, 1 quando ele desce
     * (o chip fica em reset) e 0 quando sobe (o chip recomeca), e o modelo do chip faz o reset; o aviso dele no
     * digital_reset_address leva os pads ao estado de reset. 0 = o pino desliga o chip: o Core para o emulador na
     * descida e o comeca de novo na subida. */
    uint64_t reset_pin_address;
} LsdnGuestInterface;

/* O protocolo do Core com os modulos de cada tipo: deslocamentos a partir do inicio da regiao do modulo, acima
 * dos registradores do periferico (nunca vistos pelo guest). Um modulo que nao usa um deles devolve 0.
 *
 * LSDN_MODULE_USART */
#define LSDN_USART_CORE_RX_BUSY 0xF00u      /* le: 1 com um quadro chegando e o fim dele fora de get_wakeups */
/* LSDN_MODULE_SPI */
#define LSDN_SPI_CORE_MISO_BYTE 0xF84u      /* escreve: rx_seq << 32 | a resposta a um byte de drain_spi_bytes */
/* LSDN_MODULE_I2C: o Core manda o mestre executar uma transferencia no circuito. */
#define LSDN_I2C_CORE_OP 0xF00u             /* escreve: byte [7:0], LSDN_I2C_OP_* [9:8] e os bits abaixo */
#define LSDN_I2C_CORE_RESULT_COUNT 0xF04u   /* le: quantos resultados esperam */
#define LSDN_I2C_CORE_RESULT 0xF08u         /* le e consome: byte [7:0], ACK 8, LSDN_I2C_OP_* [10:9], LSDN_I2C_RESULT_LOST */
#define LSDN_I2C_CORE_PERIOD 0xF10u         /* escreve: o periodo de SCL, em ns; [63:32] o tempo baixo dele (0: metade) */
#define LSDN_I2C_CORE_BUSY 0xF14u           /* le: 1 enquanto o mestre tem operacoes a fazer */
#define LSDN_I2C_CORE_NACK 0xF18u           /* escreve: 1 = o byte que o mestre esta' lendo leva NACK, 0 = ACK (3.9) */
/* Para o guest, nao para o modulo: o fim de uma operacao que o QEMU pediu com resposta por evento (LASEC_AT_I2C_EVENT):
 * [7:0] o byte lido, ACK 8, no circuito 9 (0: direto no dispositivo), LSDN_I2C_RESULT_LOST 11, [15:12] a marca do
 * pedido, [63:16] o clock stretching
 * de uma transferencia direta, em ns. */
#define LSDN_I2C_CORE_REPLY 0xF1Cu
#define LSDN_I2C_REPLY_WIRE (1u << 9)
#define LSDN_I2C_OP_RESTART 0u              /* START, ou START repetido */
#define LSDN_I2C_OP_WRITE 1u
#define LSDN_I2C_OP_READ 2u
#define LSDN_I2C_OP_STOP 3u
#define LSDN_I2C_OP_NACK (1u << 10)         /* READ: o mestre responde NACK */
#define LSDN_I2C_OP_ABORT (1u << 11)        /* WRITE: sem ACK, o resto da transferencia vira um STOP */
#define LSDN_I2C_OP_REPORT (1u << 12)       /* RESTART e STOP tambem dao um resultado (WRITE e READ dao sempre) */
#define LSDN_I2C_RESULT_LOST (1u << 11)     /* outro mestre ficou com o barramento: este o largou */

#define LSDN_PULL_NONE 0u
#define LSDN_PULL_UP (1u << 0)
#define LSDN_PULL_DOWN (1u << 1)

/* get_pin_states (ABI 3.2). */
#define LSDN_PIN_STATE_OUTPUT_ENABLED (1u << 0)
#define LSDN_PIN_STATE_OUTPUT_HIGH (1u << 1)
#define LSDN_PIN_STATE_PULL_UP (1u << 2)
#define LSDN_PIN_STATE_PULL_DOWN (1u << 3)
#define LSDN_PIN_STATE_ANALOG (1u << 4) /* ABI 3.5: get_pin_analog descreve a fonte; prevalece sobre a saida digital */

/* Um modulo concreto devolvido por create_modules(): estado opaco + vtable + identidade
 * (moduleKind/moduleIndex, mesma identidade ja usada em LsdnMemoryRegion/LsdnPinMapping) -- e assim
 * que o Core acha qual handle corresponde a qual faixa de endereco/pino. */
typedef struct LsdnQemuModuleHandle {
    LsdnModuleKind moduleKind;
    uint32_t moduleIndex;
    LsdnQemuModule* module;
    const LsdnQemuModuleVTable* vtable;
} LsdnQemuModuleHandle;

typedef struct LsdnMcuVTable {
    LsdnMcuAdapter*    (*create)(void* host_ctx, const LsdnMcuHostApi* host_api);
    LsdnQemuLaunchSpec (*build_launch_args)(LsdnMcuAdapter* adapter, const char* firmware_path);

    /* Declarativo — chamado uma vez no load, nao por evento. */
    uint32_t (*get_memory_regions)(LsdnMcuAdapter* adapter, LsdnMemoryRegion* out, uint32_t cap);
    uint32_t (*get_pin_map)(LsdnMcuAdapter* adapter, LsdnPinMapping* out, uint32_t cap);

    /* NOVO na major 2. Mesmo protocolo de duas chamadas que get_memory_regions/get_pin_map ja usam
     * (cap=0 so' pra contar, depois de novo com buffer do tamanho certo). Pode devolver 0 (plugin
     * só declarativo, sem nenhum periférico que decodifique registrador de verdade) -- o Core trata
     * isso exatamente como antes da major 2 (pino sempre flutuante), nao e' erro. Cada
     * LsdnQemuModuleHandle devolvido aqui passa a ser dono (`module`) pra sempre, ate' o Core chamar
     * vtable->destroy(module) -- mesma regra de ownership do resto da ABI. */
    uint32_t (*create_modules)(LsdnMcuAdapter* adapter, LsdnQemuModuleHandle* out, uint32_t cap);

    void (*destroy)(LsdnMcuAdapter* adapter);

    /* ABI 3: opcional (NULL valido em qualquer versao >= 3) -- ver comentario de
     * LSDN_MCU_ABI_VERSION_MAJOR acima. Devolve 1 e preenche *out_pin com o indice de pino fisico
     * (mesmo espaco de get_pin_map) que carrega SDA (sda!=0) ou SCL (sda==0) do barramento I2C
     * `bus` NO INSTANTE ATUAL (roteamento pode mudar em runtime via GPIO matrix); devolve 0 se nao
     * houver nenhum pino roteado assim agora. Chamado so' quando um LsdnQemuArena com
     * LSDN_QEMU_ARENA_CAP_I2C_BURST publica um pedido de burst -- nunca no caminho eletrico
     * bit-a-bit comum. */
    int32_t (*resolve_i2c_pin)(LsdnMcuAdapter* adapter, uint32_t bus, uint8_t sda, uint32_t* out_pin);

    /* ABI 3.1: opcional. `pin` no mesmo espaco de get_pin_map; observed=0 garante que nenhum outro
     * componente do no' depende das bordas desse pino (ver comentario de LSDN_MCU_ABI_VERSION_MINOR).
     * ABI 3.7: LSDN_PIN_OBSERVED_SAMPLED = so' instrumentos que o Core alimenta com o que drain_spi_bytes
     * anuncia; para o resto vale como observado.
     * O adaptador decide, frame a frame e com o roteamento atual, se pode omitir as bordas. */
    void (*set_pin_transitions_observed)(LsdnMcuAdapter* adapter, uint32_t pin, int32_t observed);

    /* ABI 3.3: opcional. Substitui o conjunto inteiro de pares (clock_pins[i], data_pins[i]) em que
     * um SPI mestre pode transmitir bytes sem bordas (ver minor 3); count=0 desliga. */
    void (*set_spi_byte_pairs)(LsdnMcuAdapter* adapter, const uint32_t* clock_pins, const uint32_t* data_pins,
                               uint32_t count);
    /* ABI 3.6: SPI pairs with their physical MISO pad (UINT32_MAX means no byte MISO response). */
    void (*set_spi_byte_pairs_miso)(LsdnMcuAdapter* adapter, const uint32_t* clock_pins, const uint32_t* data_pins,
                                    const uint32_t* miso_pins, uint32_t count);
    /* ABI 3.7: tudo o que o guest le do mundo externo sem perguntar ao Core, no formato do snapshot
     * compartilhado com o QEMU (so' o adaptador e o QEMU do chip conhecem o layout), em `now_ns`. Preenche
     * ate' `count` palavras e devolve LSDN_GUEST_*. Opcional -- NULL = o Core le os modulos um a um. */
    uint32_t (*get_guest_inputs)(LsdnMcuAdapter* adapter, uint64_t now_ns, uint64_t* out_words, uint32_t count);
    /* ABI 3.7: de cada modulo, na ordem de create_modules, o proximo despertar (atraso a partir de `now_ns`,
     * como next_wakeup_delay_ns_at) e o instante absoluto do proximo despertar que levanta interrupcao;
     * LSDN_QEMU_MODULE_NO_WAKEUP = nenhum. Devolve quantos modulos preencheu. Opcional -- NULL = um a um. */
    uint32_t (*get_wakeups)(LsdnMcuAdapter* adapter, uint64_t now_ns, uint64_t* out_delay_ns,
                            uint64_t* out_hard_due_ns, uint32_t count);
    /* ABI 3.8: o que o Core precisa saber do lado do guest, uma vez, depois de create_modules. Opcional -- NULL =
     * nenhuma palavra empurrada e nenhum aviso de reset. */
    void (*get_guest_interface)(LsdnMcuAdapter* adapter, LsdnGuestInterface* out);
    /* ABI 3.8: retira ate' `cap` eventos que os modulos tem para o guest, na ordem em que ele os deve receber;
     * devolve quantos. O que nao coube fica para a proxima chamada. Opcional -- NULL = nenhum. */
    uint32_t (*drain_guest_events)(LsdnMcuAdapter* adapter, LsdnGuestEvent* out, uint32_t cap);
    /* ABI 3.8: o que impede este arquivo de rodar neste chip, em uma frase para o usuario (feito para outro chip, sem o
     * bootloader...), ou NULL. O texto vale ate' a proxima chamada. Opcional -- NULL = o Core nao verifica. */
    const char* (*check_firmware)(LsdnMcuAdapter* adapter, const char* firmware_path);
    /* ABI 3.11: `pin` no mesmo espaco de get_pin_map; steady=1: nada ligado a ele muda de nivel -- solto, ou no terra ou num
     * trilho. O nivel so' muda pelo que o proprio chip faz com o pino. Opcional -- NULL = o adaptador nao aproveita. */
    void (*set_pin_steady)(LsdnMcuAdapter* adapter, uint32_t pin, int32_t steady);
    /* ABI 3.12: `pin` no mesmo espaco de get_pin_map; feeds_back: bit 0, o que o pino faz chega pelo circuito a outro pino
     * deste MCU; bit 1, a um pino de outro MCU (o caminho para no terra, nos trilhos e nos instrumentos que so' olham, e nao
     * atravessa MCU nenhum). 0: solto, so' instrumentos, LEDs e resistores ate' o terra ou um trilho. A escrita que so' move
     * pinos sem o bit 0 nao precisa esperar o Core (uma resposta de outro MCU passa pelo teto de get_peer_lookahead_ns); o
     * despertar quieto (get_quiet_modules) pede os dois bits em zero. Opcional -- NULL = todo pino pode voltar. */
    void (*set_pin_feeds_back)(LsdnMcuAdapter* adapter, uint32_t pin, int32_t feeds_back);
    /* ABI 3.12: de cada modulo, na ordem de create_modules, 1 se tudo o que o despertar dele pode mover sao pinos que nao
     * voltam ao firmware (set_pin_feeds_back) -- o despertar nao alcanca entrada de MCU nenhuma, nem com uma interrupcao
     * armada; 0 se pode alcancar ou o adaptador nao sabe. Devolve quantos preencheu. Opcional -- NULL = nenhum. */
    uint32_t (*get_quiet_modules)(LsdnMcuAdapter* adapter, uint8_t* out, uint32_t count);
    /* ABI 3.12: `pin` no mesmo espaco de get_pin_map; reachable=1: um pino de outro MCU chega a ele pelo circuito. Opcional --
     * NULL = o adaptador nao aproveita. */
    void (*set_pin_peer_reachable)(LsdnMcuAdapter* adapter, uint32_t pin, int32_t reachable);
    /* ABI 3.12: o menor tempo (ns) entre uma mudanca que outro MCU faz num pino alcancavel (set_pin_peer_reachable) e o firmware
     * deste a ver sem pedir -- sem ler um registrador, que sincroniza: o fim de um quadro de UART (o RX); 0 se pode ver na hora
     * (uma interrupcao de pino armada, a captura de um timer, um SPI ou I2C escravo); UINT64_MAX se nada nesses pinos chega ao
     * firmware sem ele pedir. O Core deixa este MCU andar esse tanto a frente dos outros. Opcional -- NULL = 0. */
    uint64_t (*get_peer_lookahead_ns)(LsdnMcuAdapter* adapter);
    /* ABI 3.13, a entrega do byte. linked=1: o no' do pino so' tem pinos de outros MCUs (e instrumentos que so' amostram): um
     * quadro de UART que sai por ele chega igual a eles. Opcional -- NULL = o adaptador nao entrega assim. */
    void (*set_pin_uart_link)(LsdnMcuAdapter* adapter, uint32_t pin, int32_t linked);
    /* ABI 3.13: os quadros que comecaram a sair por pinos ligados (set_pin_uart_link) desde a ultima chamada, na ordem; o Core
     * chama no instante de cada um. Devolve quantos preencheu. Opcional -- NULL = nenhum. */
    uint32_t (*drain_uart_frames)(LsdnMcuAdapter* adapter, LsdnUartFrame* out, uint32_t cap);
    /* ABI 3.13: `frame` (com `pin` deste MCU) chega ao pino ligado agora, no inicio dele. 1: o receptor o decodificou de
     * antemao, e o byte sai em drain_guest_events como LSDN_GUEST_EVENT_UART_RX_AT; o que as bordas trouxerem depois so'
     * confere. 0: nao (o pino nao e' um RX, o formato nao fecha o quadro dentro dele, o receptor ocupado) -- as bordas
     * entregam, como sempre. O Core so' chama com um QEMU que entrega na hora (transporte 1.7). Opcional -- NULL = 0. */
    int32_t (*accept_uart_frame)(LsdnMcuAdapter* adapter, const LsdnUartFrame* frame);
} LsdnMcuVTable;

/* Simbolo exportado por um plugin de adaptador de MCU — distinto de lsdn_get_vtable (dispositivos)
 * para que o PluginLoader nunca resolva o tipo errado de vtable a partir do mesmo binario. */
typedef const LsdnMcuVTable* (*LsdnGetMcuVTableFn)(uint32_t* abi_major, uint32_t* abi_minor);

#ifdef __cplusplus
}
#endif

#endif /* LASECSIMUL_MCU_ABI_H */
