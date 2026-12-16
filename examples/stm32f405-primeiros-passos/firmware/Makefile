# O firmware do exemplo, com o STM32Cube/HAL nas versoes do STM32CubeF4 v1.29.0 (HAL v1.8.6, CMSIS v2.6.12), que o make
# baixa e confere em vendor/ (scripts/fetch-stm32cube.mjs do LasecSimul). Compila com o arm-none-eabi-gcc (no Windows, o do
# MSYS2: pacote mingw-w64-ucrt-x86_64-arm-none-eabi-gcc) e grava ../primeiros-passos.elf.
CC = arm-none-eabi-gcc
HAL = vendor/stm32f4xx-hal-driver
DEVICE = vendor/cmsis-device-f4
CFLAGS = -mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16 -O2 -g -Wall -ffunction-sections -fdata-sections -std=gnu11 \
         -DSTM32F405xx -DUSE_HAL_DRIVER -DHSE_VALUE=8000000U -Isrc -I$(HAL)/Inc -I$(DEVICE)/Include -Ivendor/cmsis-core
LDFLAGS = -T stm32f405rg.ld -Wl,--gc-sections -specs=nano.specs -specs=nosys.specs
HAL_SRC = $(addprefix $(HAL)/Src/stm32f4xx_hal, .c _cortex.c _rcc.c _rcc_ex.c _gpio.c _exti.c _dma.c _pwr.c _pwr_ex.c _flash.c \
          _flash_ex.c _uart.c _tim.c _tim_ex.c _adc.c _adc_ex.c _i2c.c _spi.c _dma_ex.c)
SRC = src/main.c src/interrupts.c $(DEVICE)/Source/Templates/system_stm32f4xx.c $(DEVICE)/Source/Templates/gcc/startup_stm32f405xx.s $(HAL_SRC)

../primeiros-passos.elf: $(HAL)/Inc/stm32f4xx_hal.h $(SRC) src/stm32f4xx_hal_conf.h stm32f405rg.ld Makefile
	$(CC) $(CFLAGS) $(SRC) $(LDFLAGS) -o $@

$(HAL)/Inc/stm32f4xx_hal.h:
	node ../../../scripts/fetch-stm32cube.mjs vendor
