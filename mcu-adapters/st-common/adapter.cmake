# O adaptador de um chip STM32: este fonte com o chip.hpp da pasta que inclui este arquivo (ver src/Stm32Chip.hpp).
include(${CMAKE_CURRENT_LIST_DIR}/../common/adapter.cmake)
lasecsimul_mcu_adapter(${CMAKE_CURRENT_LIST_DIR}/src/Stm32Adapter.cpp)
