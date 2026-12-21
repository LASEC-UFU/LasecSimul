# Firmwares de medição do STM32F405 (engine/benchmarks). Usam o startup, a placa e a serial do autoteste
# (vnext_prototype/guest_stm32_selftest); hal-spi-* usa o STM32Cube que o guest_stm32_hal baixa e confere.
# Compila com o arm-none-eabi-gcc do MSYS2 (C:/SourceCode/tools/msys64/ucrt64/bin no PATH).
#   spi-m<modo>-b<divisor>-t<tela>  laços de SPI do estudo (docs/81-83): modo 1..5, divisor 0 = 42 MHz, 1 = 21, 3 = 5,25
#   acesso-a<n>                     custo de um acesso: 1 lê TIM2->CNT, 2 escreve TIM2->CCR1, 3 os dois
#   hal-spi-b<divisor>              HAL_SPI_Transmit()
#   fp, irq-<khz>k, ocioso          ponto flutuante, interrupções periódicas, CPU em WFI com o SysTick a 1 kHz
#   uart-exato-m<modo>              teste diferencial da UART (PA2-PA3): o instante em que cada byte chega, em ciclos
CC = arm-none-eabi-gcc
ROOT = ../../../..
SELF = $(ROOT)/vnext_prototype/guest_stm32_selftest
HALDIR = $(ROOT)/vnext_prototype/guest_stm32_hal
ARCH = -mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16 -O2 -g -ffunction-sections -fdata-sections
CFLAGS = $(ARCH) -std=c11 -I$(SELF)/src
LDFLAGS = -T $(SELF)/stm32f405rg.ld -nostartfiles -Wl,--gc-sections -specs=nano.specs -specs=nosys.specs
BASE = $(SELF)/src/startup.c $(SELF)/src/board.c
BUILD = build

SPI = $(foreach m,1 2 3 4 5,$(foreach b,0 1 3,spi-m$(m)-b$(b)-t1))
ALL = $(SPI) acesso-a1 acesso-a2 acesso-a3 hal-spi-b0 hal-spi-b3 fp irq-10k irq-50k irq-100k ocioso uart-exato-m1 \
      uart-exato-m2 uart-exato-m3 uart-exato-m4 uart-exato-m5 uart-exato-m6 \
      uart-exato-m7 uart-exato-m8 mmio-dbgmcu uart-paced cpu-profile ptimer-contract mixed-gpio-echo
all: $(addprefix $(BUILD)/,$(addsuffix .elf,$(ALL)))

$(BUILD)/ptimer-contract.elf: ptimer_contract.c $(BASE) Makefile
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(BASE) ptimer_contract.c $(LDFLAGS) -o $@

$(BUILD)/mixed-gpio-echo.elf: mixed_gpio_echo.c $(BASE) Makefile
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(BASE) mixed_gpio_echo.c $(LDFLAGS) -o $@

define spi_rule
$(BUILD)/spi-m$(1)-b$(2)-t1.elf: spi.c $(BASE) Makefile
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -DMODO=$(1) -DBR=$(2) -DTELA=1 $(BASE) spi.c $(LDFLAGS) -o $$@
endef
$(foreach m,1 2 3 4 5,$(foreach b,0 1 3,$(eval $(call spi_rule,$(m),$(b)))))

$(BUILD)/acesso-a%.elf: acesso.c $(BASE) Makefile
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -DMODO=$* $(BASE) acesso.c $(LDFLAGS) -o $@

$(BUILD)/uart-exato-m%.elf: uart_exato.c $(BASE) Makefile
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -DMODO=$* $(BASE) uart_exato.c $(LDFLAGS) -o $@

$(BUILD)/mmio-dbgmcu.elf: mmio_dbgmcu.c $(BASE) Makefile
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(BASE) mmio_dbgmcu.c $(LDFLAGS) -o $@

$(BUILD)/uart-paced.elf: uart_paced.c $(BASE) Makefile
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(BASE) uart_paced.c $(LDFLAGS) -o $@

$(BUILD)/cpu-profile.elf: cpu_profile.c $(BASE) Makefile
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(BASE) cpu_profile.c $(LDFLAGS) -o $@

$(BUILD)/timer-rearm.elf: timer_rearm.c $(BASE) Makefile
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(BASE) timer_rearm.c $(LDFLAGS) -o $@

$(BUILD)/irq-%k.elf: irq.c $(BASE) Makefile
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -DKHZ=$* $(BASE) irq.c $(LDFLAGS) -o $@

$(BUILD)/fp.elf $(BUILD)/ocioso.elf: $(BUILD)/%.elf: %.c $(BASE) Makefile
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(BASE) $*.c $(LDFLAGS) -lm -o $@

# O HAL: o mesmo STM32Cube conferido do guest_stm32_hal (o make dele baixa o que faltar)
HAL = $(HALDIR)/vendor/stm32f4xx-hal-driver
DEVICE = $(HALDIR)/vendor/cmsis-device-f4
HAL_CFLAGS = $(ARCH) -std=gnu11 -DSTM32F405xx -DUSE_HAL_DRIVER -DHSE_VALUE=8000000U -I$(HALDIR)/src -I$(HAL)/Inc \
             -I$(DEVICE)/Include -I$(HALDIR)/vendor/cmsis-core
HAL_SRC = $(DEVICE)/Source/Templates/system_stm32f4xx.c $(DEVICE)/Source/Templates/gcc/startup_stm32f405xx.s \
          $(addprefix $(HAL)/Src/stm32f4xx_hal, .c _cortex.c _rcc.c _rcc_ex.c _gpio.c _dma.c _pwr.c _pwr_ex.c _flash.c \
          _flash_ex.c _uart.c _spi.c)
$(HAL)/Inc/stm32f4xx_hal.h:
	$(MAKE) -C $(HALDIR) vendor/stm32f4xx-hal-driver/Inc/stm32f4xx_hal.h

$(BUILD)/hal-spi-b%.elf: hal_spi.c $(HAL)/Inc/stm32f4xx_hal.h Makefile
	mkdir -p $(BUILD)
	$(CC) $(HAL_CFLAGS) -DBR=$* hal_spi.c $(HAL_SRC) -T $(HALDIR)/stm32f405rg_cube.ld -Wl,--gc-sections -specs=nano.specs \
	    -specs=nosys.specs -o $@

clean:
	rm -rf $(BUILD)
.PHONY: all clean
