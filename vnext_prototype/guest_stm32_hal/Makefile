# O firmware do STM32F405 escrito com o STM32Cube/HAL (docs/79): as mesmas verificacoes de fora do autoteste, pelas funcoes
# do HAL. O make baixa antes o STM32Cube (scripts/fetch-stm32cube.mjs: o HAL v1.8.6 e o CMSIS v2.6.12, os do STM32CubeF4
# v1.29.0, conferidos) para vendor/.
# Compila com o arm-none-eabi-gcc do MSYS2, como o autoteste.
CC = arm-none-eabi-gcc
OBJCOPY = arm-none-eabi-objcopy
HAL = vendor/stm32f4xx-hal-driver
DEVICE = vendor/cmsis-device-f4
CFLAGS = -mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16 -O2 -g -Wall -ffunction-sections -fdata-sections -std=gnu11 \
         -DSTM32F405xx -DUSE_HAL_DRIVER -DHSE_VALUE=8000000U -Isrc -I$(HAL)/Inc -I$(DEVICE)/Include -Ivendor/cmsis-core
LDFLAGS = -T stm32f405rg_cube.ld -Wl,--gc-sections -specs=nano.specs -specs=nosys.specs
BUILD = build
HAL_SRC = $(addprefix $(HAL)/Src/stm32f4xx_hal, .c _cortex.c _rcc.c _rcc_ex.c _gpio.c _exti.c _dma.c _dma_ex.c _pwr.c _pwr_ex.c \
          _flash.c _flash_ex.c _uart.c _tim.c _tim_ex.c _adc.c _adc_ex.c _spi.c _i2c.c)
SRC = src/main.c src/interrupts.c $(DEVICE)/Source/Templates/system_stm32f4xx.c $(DEVICE)/Source/Templates/gcc/startup_stm32f405xx.s $(HAL_SRC)

all: $(BUILD)/hal.elf

$(HAL)/Inc/stm32f4xx_hal.h:
	node ../../scripts/fetch-stm32cube.mjs vendor

$(BUILD)/hal.elf: $(HAL)/Inc/stm32f4xx_hal.h $(SRC) src/stm32f4xx_hal_conf.h stm32f405rg_cube.ld Makefile
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(SRC) $(LDFLAGS) -o $@

clean:
	rm -rf $(BUILD)
