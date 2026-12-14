/* ESP32 (o classico): ver EspChip.hpp. */
#pragma once

constexpr const char* kQemuMachine = "esp32-simul";
constexpr const char* kRomDirectory = "esp32"; // em devices/qemu-esp32/bin/<...>/rom/bin
constexpr uint16_t kImageChipId = 0;             // o chip no cabecalho de um firmware (EspFirmware.hpp)
constexpr const char* kNicModels = "esp32_wifi,open_eth";

constexpr uint64_t kUartBase[3] = {0x3FF40000, 0x3FF50000, 0x3FF6E000};
constexpr bool kUartClockInConf0 = true;  // UART_CONF0.TICK_REF_ALWAYS_ON (bit 27): APB_CLK ou REF_TICK
constexpr uint64_t kGpioStart = 0x3FF44000;
constexpr uint64_t kIoMuxStart = 0x3FF49000;
constexpr uint64_t kAdcStart = 0x3FF48800;
constexpr uint64_t kLedcStart = 0x3FF59000;
constexpr uint64_t kRmtStart = 0x3FF56000;
constexpr uint64_t kPcntStart = 0x3FF57000;
constexpr uint64_t kI2cBase[2] = {0x3FF53000, 0x3FF67000};
constexpr uint64_t kSpiBase[2] = {0x3FF64000, 0x3FF65000}; // SPI2 (HSPI), SPI3 (VSPI)
constexpr uint64_t kI2sBase[2] = {0x3FF4F000, 0x3FF6D000}; // I2S0, I2S1 (DR_REG_I2S_BASE, DR_REG_I2S1_BASE)
constexpr uint64_t kMcpwm0Start = 0x3FF5E000;
constexpr uint64_t kMcpwm1Start = 0x3FF6C000;
constexpr uint64_t kTwaiStart = 0x3FF6B000;
constexpr uint64_t kRtcIoStart = 0x3FF48400;
constexpr uint64_t kDportPeripRstEn = 0x3FF000C4; // DPORT_PERIP_RST_EN
// Enderecos que nao sao do chip: recados do QEMU sobre o SoC (hw/xtensa/esp32.c).
constexpr uint64_t kSocHold = 0x3FF48FE0;         // a retencao dos pads (kHoldRtcBit)
constexpr uint64_t kSocSleepClock = 0x3FF48FF4;   // bit 0: o relogio do digital parou; bit 1: o RTC8M continua
constexpr uint64_t kSocApbHz = 0x3FF48FF8;        // APB_CLK em Hz, a cada troca do clock
constexpr uint64_t kSocDigitalReset = 0x3FF48FFC;
constexpr uint64_t kAdcStreamGuestAddress = 0x3FF4F0F0; // as amostras do ADC com DMA: o I2S0 no modo ADC (esp32_i2s_vnext_adc)

// Pads e registradores do GPIO (TRM): GPIO_OUT, GPIO_ENABLE e GPIO_IN sao iguais nos dois chips.
constexpr uint32_t kGpioCount = 40;
constexpr uint64_t kGpioExists = (1ull << kGpioCount) - 1u;
constexpr uint32_t kGpioOutputCount = 34; // GPIO34-39 so' tem entrada
// A retencao dos pads (gpio_hold_en, rtc_gpio_hold_en): o bit de cada GPIO no registrador dos pads de RTC e no dos pads
// digitais (0xFF: nenhum), como GPIO_HOLD_MASK e rtc_io_desc do ESP-IDF (iguais no 4.4 e no 5.3). O QEMU manda os
// registradores a kSocHold (RTC, digitais, DIG_ISO).
// No ESP32 os pads de RTC estao em RTC_CNTL_HOLD_FORCE, e DIG_PAD_HOLD fica no RTC_IO (kRtcIoDigPadHold).
constexpr std::array<uint8_t, kGpioCount> kHoldRtcBit = {
    9, 0xFF, 10, 0xFF, 8, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 13, 12, 14, 11, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 2, 3, 15, 0xFF, 0xFF, 0xFF, 0xFF, 16, 17, 0, 1, 4, 5, 6, 7};
constexpr std::array<uint8_t, kGpioCount> kHoldDigBit = {
    0xFF, 1, 0xFF, 0, 0xFF, 8, 2, 3, 4, 5, 6, 7, 0xFF, 0xFF, 0xFF, 0xFF, 9, 10, 11, 12,
    0xFF, 14, 15, 16, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
constexpr uint64_t kRtcIoDigPadHold = 0x74;
constexpr uint64_t kGpioPinBase = 0x88, kGpioInSelBase = 0x130, kGpioOutSelBase = 0x530;
constexpr uint32_t kGpioInSelHigh = 0x38, kGpioInSelLow = 0x30; // IN_SEL: o sinal em 1 ou em 0 constante
constexpr uint32_t kGpioOutSelMask = 0xFF; // os sinais de saida que existem; 256 (so' o GPIO) da' em 0

// Pinos de get_pin_map: GPIO0-39, o UART0 do modulo DevKitC e o reset. O U0RXD e' o proprio pad do GPIO3.
constexpr bool kHasUart0Pins = true;
constexpr uint32_t kUart0RxPad = 3;

constexpr uint32_t kIoMuxGpioFunc = 2; // a funcao do IO_MUX que liga o pad 'a GPIO matrix
constexpr uint32_t kIoMuxFuncs = 6;
// F2 e' a GPIO matrix em todo pad. F0 e' GPIOn direto, sem a matriz, menos nos pads da flash (SD_DATA2/3), do JTAG
// (12-15) e do UART0 (1 e 3).
constexpr bool ioMuxIsGpio(uint32_t gpio, uint32_t func) {
    if (func == kIoMuxGpioFunc) return true;
    return func == 0 && gpio != 9 && gpio != 10 && !(gpio >= 12 && gpio <= 15) && gpio != 1 && gpio != 3;
}
constexpr std::array<IoMuxFunction, 14> kIoMuxFunctions = {{
    {1, 0, {SignalKind::UartTx, 0}}, {3, 0, {SignalKind::UartRx, 0}},
    {5, 1, spiCs(1, 0)}, {9, 4, {SignalKind::UartRx, 1}}, {10, 4, {SignalKind::UartTx, 1}},
    // HSPI e VSPI estao em F1 (ESP-IDF io_mux_reg.h: FUNC_MTDI_HSPIQ, FUNC_MTCK_HSPID, FUNC_MTMS_HSPICLK,
    // FUNC_MTDO_HSPICS0); F0 nos pads 12 a 15 e' o JTAG.
    {12, 1, {SignalKind::SpiMiso, 0}}, {13, 1, {SignalKind::SpiMosi, 0}}, {14, 1, {SignalKind::SpiClk, 0}},
    {15, 1, spiCs(0, 0)},
    {16, 4, {SignalKind::UartRx, 2}}, {17, 4, {SignalKind::UartTx, 2}},
    {18, 1, {SignalKind::SpiClk, 1}}, {19, 1, {SignalKind::SpiMiso, 1}}, {23, 1, {SignalKind::SpiMosi, 1}},
}};

// IO_MUX_x_REG -> GPIO.
constexpr int ioMuxPinOf(uint64_t offset) {
    constexpr std::array<uint8_t, 36> kPins = {36, 37, 38, 39, 34, 35, 32, 33, 25, 26, 27, 14, 12, 13, 15, 2, 0, 4,
                                               16, 17, 9, 10, 11, 6, 7, 8, 5, 18, 19, 20, 21, 22, 3, 1, 23, 24};
    return offset >= 4 && offset % 4 == 0 && offset / 4 - 1 < kPins.size() ? kPins[offset / 4 - 1] : -1;
}

constexpr std::array kMatrixInputRanges = {
    MatrixRange{8, 1, {SignalKind::SpiClk, 0}}, MatrixRange{9, 1, {SignalKind::SpiMiso, 0}},
    MatrixRange{10, 1, {SignalKind::SpiMosi, 0}}, MatrixRange{11, 1, spiCs(0, 0)},
    MatrixRange{14, 1, {SignalKind::UartRx, 0}}, MatrixRange{17, 1, {SignalKind::UartRx, 1}},
    MatrixRange{198, 1, {SignalKind::UartRx, 2}},
    MatrixRange{29, 1, {SignalKind::I2cScl, 0}}, MatrixRange{30, 1, {SignalKind::I2cSda, 0}},
    MatrixRange{95, 1, {SignalKind::I2cScl, 1}}, MatrixRange{96, 1, {SignalKind::I2cSda, 1}},
    MatrixRange{63, 1, {SignalKind::SpiClk, 1}}, MatrixRange{64, 1, {SignalKind::SpiMiso, 1}},
    MatrixRange{65, 1, {SignalKind::SpiMosi, 1}}, MatrixRange{68, 1, spiCs(1, 0)},
    MatrixRange{94, 1, {SignalKind::TwaiRx, 0}},
    // PCNT: unidades 0-4 nos sinais 39-58, 5-7 nos 71-82, quatro por unidade (sinal 0, sinal 1, controle 0,
    // controle 1) -- a mesma ordem de PcntUnit::inputs.
    MatrixRange{39, 20, {SignalKind::PcntInput, 0}}, MatrixRange{71, 12, {SignalKind::PcntInput, 20}},
    // MCPWM: PWM0 SYNC0-2/F0-2 em 31-36 e CAP0-2 em 109-111; PWM1 SYNC0-2/F0-2 em 103-108 e CAP0-2 em 112-114.
    MatrixRange{31, 6, {SignalKind::McpwmIn, 0}}, MatrixRange{109, 3, {SignalKind::McpwmIn, 6}},
    MatrixRange{103, 6, {SignalKind::McpwmIn, 9}}, MatrixRange{112, 3, {SignalKind::McpwmIn, 15}},
    MatrixRange{83, 8, {SignalKind::RmtIn, 0}},
};

constexpr std::array kMatrixOutputRanges = {
    MatrixRange{8, 1, {SignalKind::SpiClk, 0}}, MatrixRange{9, 1, {SignalKind::SpiMiso, 0}},
    MatrixRange{10, 1, {SignalKind::SpiMosi, 0}}, MatrixRange{11, 1, spiCs(0, 0)}, MatrixRange{61, 2, spiCs(0, 1)},
    MatrixRange{14, 1, {SignalKind::UartTx, 0}}, MatrixRange{17, 1, {SignalKind::UartTx, 1}},
    MatrixRange{198, 1, {SignalKind::UartTx, 2}},
    MatrixRange{29, 1, {SignalKind::I2cScl, 0}}, MatrixRange{30, 1, {SignalKind::I2cSda, 0}},
    MatrixRange{95, 1, {SignalKind::I2cScl, 1}}, MatrixRange{96, 1, {SignalKind::I2cSda, 1}},
    MatrixRange{63, 1, {SignalKind::SpiClk, 1}}, MatrixRange{64, 1, {SignalKind::SpiMiso, 1}},
    MatrixRange{65, 1, {SignalKind::SpiMosi, 1}}, MatrixRange{68, 3, spiCs(1, 0)},
    MatrixRange{71, 16, {SignalKind::Ledc, 0}},  // LEDC_HS_SIG_OUT0-7, LEDC_LS_SIG_OUT0-7
    MatrixRange{87, 8, {SignalKind::Rmt, 0}},
    MatrixRange{32, 6, {SignalKind::McpwmOut, 0}}, MatrixRange{108, 6, {SignalKind::McpwmOut, 6}},
    MatrixRange{123, 1, {SignalKind::TwaiTx, 0}}, MatrixRange{124, 1, {SignalKind::TwaiBusOff, 0}},
    // I2S (i2s_periph_signal do ESP-IDF): BCK e WS de TX (I2SnO) e de RX mestre (I2SnI), o dado no DATA_OUT23
    MatrixRange{23, 1, {SignalKind::I2sBck, 0}}, MatrixRange{24, 1, {SignalKind::I2sBck, 2}},
    MatrixRange{25, 1, {SignalKind::I2sWs, 0}}, MatrixRange{26, 1, {SignalKind::I2sWs, 2}},
    MatrixRange{27, 1, {SignalKind::I2sBck, 1}}, MatrixRange{28, 1, {SignalKind::I2sWs, 1}},
    MatrixRange{164, 1, {SignalKind::I2sBck, 3}}, MatrixRange{165, 1, {SignalKind::I2sWs, 3}},
    MatrixRange{163, 1, {SignalKind::I2sData, 0}}, MatrixRange{189, 1, {SignalKind::I2sData, 1}},
};

// TWAI BUS_TIMING_0: BRP [5:0] e SJW [7:6]; o bit 4 do INT_ENA (BRP_DIV) dobra o divisor.
constexpr uint32_t kTwaiBrpBits = 6, kTwaiSjwShift = 6;
constexpr bool kTwaiBrpDiv = true;

constexpr uint32_t kRtcDataShift = 14; // RTC_GPIO_OUT/ENABLE: o bit do GPIO de RTC 0
// o pull dos pads de RTC e' sempre o do RTC_IO, mesmo no digital (errata "GPIO pull-up and pull-down resistors
// for pads with both GPIO and RTC_GPIO functionality can only be controlled via RTC_GPIO registers").
constexpr bool kRtcPullsAlways = true;
constexpr std::array<RtcPadDesc, 18> kRtcPads = {{
    {4, 10, 0x94, 19, 27, 28}, {0, 11, 0x98, 19, 27, 28}, {2, 12, 0x9C, 19, 27, 28}, {15, 13, 0xA0, 19, 27, 28},
    {13, 14, 0xA4, 19, 27, 28}, {12, 15, 0xA8, 19, 27, 28}, {14, 16, 0xAC, 19, 27, 28}, {27, 17, 0xB0, 19, 27, 28},
    {25, 6, 0x84, 17, 27, 28}, {26, 7, 0x88, 17, 27, 28}, {33, 8, 0x8C, 18, 27, 28}, {32, 9, 0x8C, 17, 22, 23},
    {36, 0, 0x7C, 27, 0xFF, 0xFF}, {37, 1, 0x7C, 26, 0xFF, 0xFF}, {38, 2, 0x7C, 25, 0xFF, 0xFF}, {39, 3, 0x7C, 24, 0xFF, 0xFF},
    {34, 4, 0x80, 29, 0xFF, 0xFF}, {35, 5, 0x80, 28, 0xFF, 0xFF},
}};

// Os registradores de pad do RTC_IO que nao saem do reset em 0 (rtc_io_reg.h): os pinos de boot com os seus pulls.
constexpr std::array<RegisterReset, 14> kRtcIoReset = {{
    {0x84, 0x80000000}, {0x88, 0x80000000}, {0x8C, 0x84100010}, {0x90, 0x66000000}, // PAD_DAC1/2, XTAL_32K_PAD, TOUCH_CFG
    {0x94, 0x52000000}, {0x98, 0x4A000000}, {0x9C, 0x52000000}, {0xA0, 0x4A000000}, {0xA4, 0x52000000}, // TOUCH_PAD0-9
    {0xA8, 0x52000000}, {0xAC, 0x4A000000}, {0xB0, 0x42000000}, {0xB4, 0x02000000}, {0xB8, 0x02000000},
}};

// ADCn_CHc -> GPIO, o ADC1 antes do ADC2: a ordem dos pads no snapshot que o QEMU le.
constexpr uint32_t kAdc1Channels = 8;
constexpr std::array<uint8_t, 18> kAdcPads = {36, 37, 38, 39, 32, 33, 34, 35, 4, 0, 2, 15, 13, 12, 14, 27, 25, 26};

// Sensor de toque: o GPIO de cada canal do SENS.
constexpr std::array<uint8_t, 10> kTouchChannelGpio = {4, 0, 2, 15, 13, 12, 14, 27, 32, 33};
constexpr uint32_t kPcntUnits = 8;
constexpr bool kHasUsbSerial = false; // o ESP32 nao tem USB
constexpr uint64_t kUsbSerialStart = 0;
constexpr std::array<uint8_t, 2> kDacGpio = {25, 26};
