# O pisca do teste do depurador: sem otimizacao, para cada linha do main.c ser um passo.
CC = arm-none-eabi-gcc
COMMON = ../guest_stm32_selftest
CFLAGS = -mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16 -O0 -g3 -Wall -Wextra -std=c11
LDFLAGS = -T $(COMMON)/stm32f405rg.ld -nostartfiles -Wl,--gc-sections -specs=nano.specs -specs=nosys.specs
SRC = src/main.c src/blink.c $(COMMON)/src/startup.c

build/blink.elf: $(SRC) src/blink.h $(COMMON)/src/stm32f405.h $(COMMON)/stm32f405rg.ld Makefile
	mkdir -p build
	$(CC) $(CFLAGS) $(SRC) $(LDFLAGS) -o $@

clean:
	rm -rf build
