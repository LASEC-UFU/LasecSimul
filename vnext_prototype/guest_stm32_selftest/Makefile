# Autoteste do STM32F405 (docs/79): firmware sem biblioteca do fabricante, para depender só do chip.
# Compila com o arm-none-eabi-gcc do MSYS2 (pacote mingw-w64-ucrt-x86_64-arm-none-eabi-gcc).
CC = arm-none-eabi-gcc
OBJCOPY = arm-none-eabi-objcopy
CFLAGS = -mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16 -O2 -g -Wall -Wextra -ffunction-sections -fdata-sections -std=c11
LDFLAGS = -T stm32f405rg.ld -nostartfiles -Wl,--gc-sections -specs=nano.specs -specs=nosys.specs
BUILD = build
SRC = src/startup.c src/board.c src/main.c src/core.c src/timers.c src/spi.c src/i2c.c src/adc.c

all: $(BUILD)/selftest.elf $(BUILD)/selftest.bin

$(BUILD)/selftest.elf: $(SRC) src/stm32f405.h src/selftest.h stm32f405rg.ld Makefile
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(SRC) $(LDFLAGS) -o $@

$(BUILD)/selftest.bin: $(BUILD)/selftest.elf
	$(OBJCOPY) -O binary $< $@

# As cargas da medicao de desempenho: build/bench-<carga>.elf (src/bench.c)
BENCHES = ocioso gpio uart pwm adc spi i2c
BENCH_SRC = src/startup.c src/board.c src/i2c.c src/bench.c
bench: $(foreach b,$(BENCHES),$(BUILD)/bench-$(b).elf)

bench_start_ocioso = (void)0
bench_start_gpio = gpio()
bench_start_uart = uart()
bench_start_pwm = pwm()
bench_start_adc = adc()
bench_start_spi = spi()
bench_start_i2c = i2c()

$(BUILD)/bench-%.elf: $(BENCH_SRC) src/stm32f405.h src/selftest.h stm32f405rg.ld Makefile
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -Wno-unused-function '-DBENCH_NAME="$*"' '-DBENCH_START()=$(bench_start_$*)' $(BENCH_SRC) $(LDFLAGS) -o $@

clean:
	rm -rf $(BUILD)
