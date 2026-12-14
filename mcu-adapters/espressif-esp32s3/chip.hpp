/* ESP32-S3: ver EspChip.hpp. Enderecos e sinais do ESP-IDF (soc/esp32s3: reg_base.h, gpio_sig_map.h, io_mux_reg.h,
 * rtc_io_reg.h) e do TRM. */
#pragma once

constexpr const char* kQemuMachine = "esp32s3-simul";
constexpr const char* kRomDirectory = "esp32s3"; // em devices/qemu-esp32/bin/<...>/rom/bin
constexpr uint16_t kImageChipId = 9;             // o chip no cabecalho de um firmware (EspFirmware.hpp)
constexpr const char* kNicModels = "esp32_wifi,open_eth"; // o Wi-Fi (hw/misc/esp32_wifi.c) e a Ethernet da Espressif

constexpr uint64_t kUartBase[3] = {0x60000000, 0x60010000, 0x6002E000};
constexpr bool kUartClockInConf0 = false; // UART_CLK_CONF, que o QEMU resolve; o bit 27 de CONF0 e' outro
constexpr uint64_t kGpioStart = 0x60004000;
constexpr uint64_t kIoMuxStart = 0x60009000;
constexpr uint64_t kAdcStart = 0x60008800;
constexpr uint64_t kLedcStart = 0x60019000;
constexpr uint64_t kRmtStart = 0x60016000;
constexpr uint64_t kPcntStart = 0x60017000;
constexpr uint64_t kI2cBase[2] = {0x60013000, 0x60027000};
constexpr uint64_t kSpiBase[2] = {0x60024000, 0x60025000}; // SPI2 (FSPI), SPI3
constexpr uint64_t kI2sBase[2] = {0x6000F000, 0x6002D000}; // I2S0, I2S1 (DR_REG_I2S_BASE, DR_REG_I2S1_BASE)
constexpr uint64_t kMcpwm0Start = 0x6001E000;
constexpr uint64_t kMcpwm1Start = 0x6002C000;
constexpr uint64_t kTwaiStart = 0x6002B000;
constexpr uint64_t kRtcIoStart = 0x60008400;
constexpr uint64_t kDportPeripRstEn = 0x600C0020; // SYSTEM_PERIP_RST_EN0, com o UART2 no bit 23 (esp32s3_pads.c)
// Enderecos que nao sao do chip: recados do QEMU sobre o SoC (hw/xtensa/esp32s3_pads.c).
constexpr uint64_t kSocHold = 0x60008FE0; // a retencao dos pads (kHoldRtcBit)
constexpr uint64_t kSocSleepClock = 0x60008FF4;
constexpr uint64_t kSocApbHz = 0x60008FF8;
constexpr uint64_t kSocDigitalReset = 0x60008FFC;
constexpr uint64_t kAdcStreamGuestAddress = 0x60040F00; // as amostras do ADC com DMA: o APB_SARADC (esp_saradc_dig.c)
// O USB Serial/JTAG: o CDC sai num endereco do QEMU no fim do bloco dele (hw/char/esp_usb_serial_jtag.c), a USART 3.
constexpr bool kHasUsbSerial = true;
constexpr uint64_t kUsbSerialStart = 0x60038F00;

constexpr uint32_t kGpioCount = 49;
constexpr uint64_t kGpioExists = ((1ull << kGpioCount) - 1u) & ~(0xFull << 22); // GPIO22-25 nao existem
constexpr uint32_t kGpioOutputCount = kGpioCount;
// A retencao dos pads (gpio_hold_en, rtc_gpio_hold_en): o bit de cada GPIO no registrador dos pads de RTC e no dos pads
// digitais (0xFF: nenhum), como GPIO_HOLD_MASK e rtc_io_desc do ESP-IDF (iguais no 4.4 e no 5.3). O QEMU manda os
// registradores a kSocHold (RTC, digitais, DIG_ISO).
// No S3: RTC_CNTL_PAD_HOLD, o bit do pad de RTC (GPIO0-21); RTC_CNTL_DIG_PAD_HOLD, GPIO - 21 (GPIO26-48).
constexpr std::array<uint8_t, kGpioCount> kHoldRtcBit = [] {
    std::array<uint8_t, kGpioCount> bits{};
    for (uint32_t gpio = 0; gpio < kGpioCount; ++gpio) bits[gpio] = gpio <= 21 ? static_cast<uint8_t>(gpio) : 0xFF;
    return bits;
}();
constexpr std::array<uint8_t, kGpioCount> kHoldDigBit = [] {
    std::array<uint8_t, kGpioCount> bits{};
    for (uint32_t gpio = 0; gpio < kGpioCount; ++gpio) bits[gpio] = gpio >= 22 ? static_cast<uint8_t>(gpio - 21) : 0xFF;
    return bits;
}();
constexpr uint64_t kRtcIoDigPadHold = 0; // no RTC_CNTL, com os outros
constexpr uint64_t kGpioPinBase = 0x74, kGpioInSelBase = 0x154, kGpioOutSelBase = 0x554;
constexpr uint32_t kGpioInSelHigh = 0x38, kGpioInSelLow = 0x3C;
constexpr uint32_t kGpioOutSelMask = 0x1FF; // 256: so' o GPIO

// O UART0 sai pelos proprios GPIO43 (U0TXD) e GPIO44 (U0RXD).
constexpr bool kHasUart0Pins = false;
constexpr uint32_t kUart0RxPad = 44;

constexpr uint32_t kIoMuxGpioFunc = 1;
constexpr uint32_t kIoMuxFuncs = 5;
// F1 e' a GPIO matrix em todo pad. F0 tambem e' GPIOn, menos nos pads da flash e da PSRAM (26-32), do JTAG
// (39-42) e do UART0 (43 e 44).
constexpr bool ioMuxIsGpio(uint32_t gpio, uint32_t func) {
    if (func == kIoMuxGpioFunc) return true;
    return func == 0 && !(gpio >= 26 && gpio <= 32) && !(gpio >= 39 && gpio <= 44);
}
constexpr std::array<IoMuxFunction, 12> kIoMuxFunctions = {{
    {43, 0, {SignalKind::UartTx, 0}}, {44, 0, {SignalKind::UartRx, 0}},
    {17, 2, {SignalKind::UartTx, 1}}, {18, 2, {SignalKind::UartRx, 1}},
    // FSPI (SPI2) direto no IO_MUX, em dois grupos de pads: FSPICS0, FSPID, FSPICLK e FSPIQ
    {10, 4, spiCs(0, 0)}, {11, 4, {SignalKind::SpiMosi, 0}}, {12, 4, {SignalKind::SpiClk, 0}},
    {13, 4, {SignalKind::SpiMiso, 0}},
    {34, 2, spiCs(0, 0)}, {35, 2, {SignalKind::SpiMosi, 0}}, {36, 2, {SignalKind::SpiClk, 0}},
    {37, 2, {SignalKind::SpiMiso, 0}},
}};

constexpr int ioMuxPinOf(uint64_t offset) {
    return offset >= 4 && offset % 4 == 0 && offset / 4 - 1 < kGpioCount ? static_cast<int>(offset / 4 - 1) : -1;
}

constexpr std::array kMatrixInputRanges = {
    MatrixRange{12, 1, {SignalKind::UartRx, 0}}, MatrixRange{15, 1, {SignalKind::UartRx, 1}},
    MatrixRange{18, 1, {SignalKind::UartRx, 2}},
    MatrixRange{33, 16, {SignalKind::PcntInput, 0}}, // PCNT_SIG_CH0/1_INn e PCNT_CTRL_CH0/1_INn, unidades 0-3
    MatrixRange{66, 1, {SignalKind::SpiClk, 1}}, MatrixRange{67, 1, {SignalKind::SpiMiso, 1}},
    MatrixRange{68, 1, {SignalKind::SpiMosi, 1}}, MatrixRange{71, 1, spiCs(1, 0)},
    MatrixRange{81, 4, {SignalKind::RmtIn, 4}}, // RMT_SIG_IN0-3: os canais 4-7, que so' recebem
    MatrixRange{89, 1, {SignalKind::I2cScl, 0}}, MatrixRange{90, 1, {SignalKind::I2cSda, 0}},
    MatrixRange{91, 1, {SignalKind::I2cScl, 1}}, MatrixRange{92, 1, {SignalKind::I2cSda, 1}},
    MatrixRange{101, 1, {SignalKind::SpiClk, 0}}, MatrixRange{102, 1, {SignalKind::SpiMiso, 0}},
    MatrixRange{103, 1, {SignalKind::SpiMosi, 0}}, MatrixRange{110, 1, spiCs(0, 0)},
    MatrixRange{116, 1, {SignalKind::TwaiRx, 0}},
    MatrixRange{160, 9, {SignalKind::McpwmIn, 0}}, MatrixRange{169, 9, {SignalKind::McpwmIn, 9}},
};

constexpr std::array kMatrixOutputRanges = {
    MatrixRange{12, 1, {SignalKind::UartTx, 0}}, MatrixRange{15, 1, {SignalKind::UartTx, 1}},
    MatrixRange{18, 1, {SignalKind::UartTx, 2}},
    MatrixRange{66, 1, {SignalKind::SpiClk, 1}}, MatrixRange{67, 1, {SignalKind::SpiMiso, 1}},
    MatrixRange{68, 1, {SignalKind::SpiMosi, 1}}, MatrixRange{71, 2, spiCs(1, 0)}, MatrixRange{127, 1, spiCs(1, 2)},
    MatrixRange{73, 8, {SignalKind::Ledc, 8}}, // LEDC_LS_SIG_OUT0-7: a metade de baixa velocidade do motor
    MatrixRange{81, 4, {SignalKind::Rmt, 0}},
    MatrixRange{89, 1, {SignalKind::I2cScl, 0}}, MatrixRange{90, 1, {SignalKind::I2cSda, 0}},
    MatrixRange{91, 1, {SignalKind::I2cScl, 1}}, MatrixRange{92, 1, {SignalKind::I2cSda, 1}},
    MatrixRange{101, 1, {SignalKind::SpiClk, 0}}, MatrixRange{102, 1, {SignalKind::SpiMiso, 0}},
    MatrixRange{103, 1, {SignalKind::SpiMosi, 0}}, MatrixRange{110, 6, spiCs(0, 0)},
    MatrixRange{116, 1, {SignalKind::TwaiTx, 0}}, MatrixRange{117, 1, {SignalKind::TwaiBusOff, 0}},
    MatrixRange{160, 12, {SignalKind::McpwmOut, 0}},
    // I2S (i2s_periph_signal do ESP-IDF): BCK e WS de TX (I2SnO) e de RX mestre (I2SnI), o dado no SD
    MatrixRange{22, 1, {SignalKind::I2sBck, 0}}, MatrixRange{24, 1, {SignalKind::I2sWs, 0}},
    MatrixRange{25, 1, {SignalKind::I2sData, 0}}, MatrixRange{26, 1, {SignalKind::I2sBck, 1}},
    MatrixRange{27, 1, {SignalKind::I2sWs, 1}}, MatrixRange{28, 1, {SignalKind::I2sBck, 2}},
    MatrixRange{29, 1, {SignalKind::I2sWs, 2}}, MatrixRange{30, 1, {SignalKind::I2sData, 1}},
    MatrixRange{31, 1, {SignalKind::I2sBck, 3}}, MatrixRange{32, 1, {SignalKind::I2sWs, 3}},
};

// TWAI BUS_TIMING_0: BRP [12:0] e SJW [15:14].
constexpr uint32_t kTwaiBrpBits = 13, kTwaiSjwShift = 14;
constexpr bool kTwaiBrpDiv = false;

constexpr uint32_t kRtcDataShift = 10;
// o pad no digital usa o pull do IO_MUX (SOC_GPIO_SUPPORT_RTC_INDEPENDENT).
constexpr bool kRtcPullsAlways = false;
// GPIO0-21, um registrador cada, em ordem.
constexpr std::array<RtcPadDesc, 22> kRtcPads = [] {
    std::array<RtcPadDesc, 22> pads{};
    for (uint8_t i = 0; i < pads.size(); ++i) pads[i] = {i, i, static_cast<uint8_t>(0x84 + 4 * i), 19, 27, 28};
    return pads;
}();

// Os registradores de pad do RTC_IO saem do reset so' com DRV = 2 (hw/misc/esp32s3_rtcio_sens.c, no QEMU).
constexpr std::array<RegisterReset, 22> kRtcIoReset = [] {
    std::array<RegisterReset, 22> regs{};
    for (uint32_t i = 0; i < regs.size(); ++i) regs[i] = {0x84 + 4 * i, 2u << 29};
    return regs;
}();

constexpr uint32_t kAdc1Channels = 10;
constexpr std::array<uint8_t, 20> kAdcPads = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20};

// TOUCH1-14 nos GPIO1-14 (o canal 0 e' o interno, de reducao de ruido; hw/misc/esp_touch_v2.c). O chip nao tem DAC.
constexpr std::array<uint8_t, 14> kTouchChannelGpio = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14};
constexpr uint32_t kPcntUnits = 4;
constexpr std::array<uint8_t, 2> kDacGpio = {17, 18};
