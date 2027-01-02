cmake_minimum_required(VERSION 3.20)
project(LasecSimulCore VERSION 0.1.0 LANGUAGES C CXX)

# Populated by the immutable checked campaign runner. One dependency graph
# lets MSBuild share common objects and compile independent tests in parallel.
set(LASECSIMUL_CHECKED_CAMPAIGN_TARGETS "" CACHE STRING "Checked campaign test targets")

set_source_files_properties(
    src/app/CoreApplication.cpp
    PROPERTIES COMPILE_DEFINITIONS LASECSIMUL_CORE_VERSION="${PROJECT_VERSION}"
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(WIN32)
    # GCC does not implement MSVC's #pragma comment(lib, ...). All Windows
    # targets may use Core socket/multimedia units through shared objects.
    link_libraries(ws2_32 winmm)
endif()

if(MSVC)
    add_compile_options(/EHsc)
    # Restrito à unidade grande: aplicar globalmente forçaria recompilação/crescimento de todos
    # os objetos do projeto sem necessidade.
    set_source_files_properties(
        src/session/SimulationSession.cpp
        src/app/CoreApplication.cpp
        PROPERTIES COMPILE_OPTIONS /bigobj
    )
endif()

# GIT_SHALLOW TRUE em todas as dependências via FetchContent: GIT_TAG já fixa um commit exato, então
# o histórico completo do repositório nunca é necessário -- só o objeto da tag. Sem isso, o primeiro
# configure clona o repositório inteiro (anos de histórico do Eigen/nlohmann-json), o que pode demorar
# muito mais do que o checkout do conteúdo em si, especialmente em rede lenta ou disco sincronizado
# (ex: pasta dentro de um cliente de sync de nuvem). Ver agent-01-estrutura-repositorio.md, risco
# "CMake dependente de path absoluto" (este item é o equivalente para tempo de configure).
#
# Mesmo com GIT_SHALLOW, buildar com -B dentro de uma pasta sincronizada por nuvem (Google Drive,
# OneDrive, Dropbox) ainda pode falhar: o gerador Ninja Multi-Config entra em loop de "manifest
# still dirty after 100 tries" e o FetchContent pode dar erro de acesso negado/recurso ocupado ao
# popular milhares de arquivos novos (ex: árvore de teste do Eigen) enquanto o cliente de sync está
# indexando-os. Contorno verificado: apontar -B para um caminho fora da pasta sincronizada (o
# código-fonte em -S pode continuar lá) e usar o gerador Visual Studio (preset "windows-msvc" em
# CMakePresets.json) em vez de Ninja nesse cenário. Ver docs/mvp-limitacoes.md.
#
# Eigen: header-only, MPL2, sem GUI -- usado só pelo MnaSolver/CircuitGroup (LU densa com
# pivoteamento). Ver .spec/archive/legacy-v2/lasecsimul.spec, RNF05 e secao 7.1.
include(FetchContent)
FetchContent_Declare(
    eigen
    GIT_REPOSITORY https://gitlab.com/libeigen/eigen.git
    GIT_TAG 3.4.0
    GIT_SHALLOW TRUE
)
set(EIGEN_BUILD_DOC OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(eigen)

# nlohmann/json: header-only, MIT -- usado pelo IpcServer para parse/serialização JSON.
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE
)
set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
set(JSON_Install OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(nlohmann_json)

# Biblioteca de blocos equivalente ao Simulink (docs/66): avaliador de parametros e kernels.
# Tudo que liga o SignalEngine liga tambem esta lista (o engine resolve kernels por id).
set(SIGNAL_LIBRARY_SOURCES
    src/simulation/library/ParamExpr.cpp
    src/simulation/library/KernelRegistry.cpp
    src/simulation/library/kernels/SourceKernels.cpp
    src/simulation/library/kernels/MathKernels.cpp
    src/simulation/library/kernels/ContinuousKernels.cpp
    src/simulation/library/kernels/DiscreteKernels.cpp
    src/simulation/library/kernels/DiscontinuityKernels.cpp
    src/simulation/library/kernels/RoutingKernels.cpp
    src/simulation/library/kernels/UserDefinedKernels.cpp
    src/simulation/library/kernels/PidKernels.cpp
    src/simulation/library/kernels/LogicKernels.cpp
    src/simulation/library/kernels/LookupKernels.cpp
    src/simulation/library/kernels/AttributeKernels.cpp
)

# Componente `sl.*` (LibraryBlock) + builders + especificacao embutida (docs/66 §3). Ligado em
# tudo que liga a sessao (CORE_SOURCES e lasecsimul_test_common).
include(cmake/EmbedBlockLibrary.cmake)
lasecsimul_embed_block_library("${CMAKE_CURRENT_SOURCE_DIR}/../project/schema/block-library" "${CMAKE_CURRENT_BINARY_DIR}/generated/BlockLibrarySpecData.cpp")
set(BLOCK_LIBRARY_SOURCES
    src/components/blocks/BlockLibrary.cpp
    src/components/blocks/LibraryBlock.cpp
    src/components/blocks/builders/BuilderRegistry.cpp
    src/components/blocks/builders/SourceBuilders.cpp
    src/components/blocks/builders/MathBuilders.cpp
    src/components/blocks/builders/ContinuousBuilders.cpp
    src/components/blocks/builders/DiscreteBuilders.cpp
    src/components/blocks/builders/DiscontinuityBuilders.cpp
    src/components/blocks/builders/RoutingBuilders.cpp
    src/components/blocks/builders/SinkBuilders.cpp
    src/components/blocks/builders/UserDefinedBuilders.cpp
    src/components/blocks/builders/PidBuilders.cpp
    src/components/blocks/builders/LogicBuilders.cpp
    src/components/blocks/builders/LookupBuilders.cpp
    src/components/blocks/builders/AttributeBuilders.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/generated/BlockLibrarySpecData.cpp
)

set(CORE_SOURCES
    src/main.cpp
    src/app/CoreApplication.cpp
    src/resources/ResourceGovernor.cpp
    src/resources/SharedHostCapacity.cpp
    src/python/PythonRuntime.cpp
    src/registry/SubcircuitRegistry.cpp
    src/ipc/NotificationQueue.cpp
    src/ipc/IpcServer.cpp
    src/plugins/PluginModule.cpp
    src/plugins/PluginLoader.cpp
    src/plugins/PluginRuntime.cpp
    src/plugins/NativeDeviceProxy.cpp
    src/plugins/NativeMcuAdapterProxy.cpp
    src/plugins/CrashGuard.cpp
    src/mcu/qemu/FirmwareWatcher.cpp
    src/mcu/qemu/QemuArenaBridge.cpp
    src/mcu/qemu/QemuProcessManager.cpp
    src/mcu/qemu/QemuIcountCalibrator.cpp
    src/mcu/qemu/VnextBAttachment.cpp
    src/mcu/qemu/VnextBWaitDispatcher.cpp
    src/mcu/qemu/HostEvent.cpp
    src/mcu/qemu/VnextBArbiter.cpp
    src/mcu/McuController.cpp
    src/mcu/McuComponent.cpp
    src/plc/PlcRuntime.cpp
    src/plc/PlcCompiler.cpp
    src/plc/PlcCompileCli.cpp
    src/plc/PlcInterfaceParser.cpp
    src/plc/PlcDriverCodegen.cpp
    src/protocols/IndustrialProtocols.cpp
    src/protocols/HartEngine.cpp
    src/protocols/HartReferenceCatalog.cpp
    src/protocols/HartCommandProgram.cpp
    src/protocols/HartCommandJson.cpp
    src/protocols/HartCommandClassification.cpp
    src/protocols/HartTypeCodec.cpp
    src/protocols/HartTransport.cpp
    src/protocols/HartLcd.cpp
    src/protocols/HartCommunicationComponent.cpp
    src/protocols/HartPhysicalLayer.cpp
    src/protocols/HartModemComponent.cpp
    src/protocols/HostSerialPort.cpp
    src/protocols/VirtualSerialPort.cpp
    src/protocols/HostUdpSocket.cpp
    src/fpga/FpgaComponent.cpp
    src/fpga/FpgaPortMapper.cpp
    src/fpga/GhdlBackend.cpp
    src/fpga/GhdlProcessManager.cpp
    src/fpga/GhdlArenaBridge.cpp
    src/simulation/Scheduler.cpp
    src/simulation/SignalEngine.cpp
    ${SIGNAL_LIBRARY_SOURCES}
    src/simulation/ProcessSubcircuitCompiler.cpp
    src/simulation/SimulationPlan.cpp
    src/session/SimulationSession.cpp
    ${BLOCK_LIBRARY_SOURCES}
    src/session/PauseExpression.cpp
    src/trace/CausalTrace.cpp
)

add_executable(lasecsimul-core ${CORE_SOURCES})
add_library(lqemu_checked_host STATIC src/mcu/lqemu/CheckedCpuSession.cpp src/mcu/lqemu/CheckedCpuService.cpp
    src/mcu/MonitorByteQueue.cpp
    src/mcu/lqemu/CheckedCpuScheduler.cpp src/mcu/lqemu/McuComponentChecked.cpp
    src/mcu/lqemu/SessionChecked.cpp src/mcu/lqemu/CheckedFirmwareLoader.cpp src/app/CheckedMcuGroupIpc.cpp
    src/mcu/lqemu/CheckedMemoryBus.cpp
    src/mcu/lqemu/CheckedEsp32InterruptAdapter.cpp ../engine/ip/src/esp_irq.c ../engine/ip/src/esp_gpio.c
    src/mcu/lqemu/CheckedAvrGpioAdapter.cpp ../engine/cpu/avr/gpio.c ../engine/cpu/avr/timer0.c ../engine/cpu/avr/timer1.c ../engine/cpu/avr/timer2.c ../engine/cpu/avr/timer4.c ../engine/cpu/avr/adc.c ../engine/cpu/avr/usart.c ../engine/cpu/avr/usb.c
    src/mcu/lqemu/CheckedSam3xAdapter.cpp ../engine/ip/src/sam_pio.c ../engine/ip/src/sam_pmc.c ../engine/ip/src/sam_uotghs.c ../engine/ip/src/sam_adc.c ../engine/ip/src/sam_uart.c
    src/mcu/lqemu/CheckedMcuFactory.cpp
    src/mcu/lqemu/CheckedStm32GpioAdapter.cpp ../engine/ip/src/st_gpio.c ../engine/ip/src/st_exti.c ../engine/ip/src/st_rcc.c ../engine/ip/src/st_rcc_clock.c
    ../engine/ip/src/st_timer.c ../engine/ip/src/st_timer_link.c ../engine/periph/src/tick_clock.c
    ../engine/ip/src/st_usart.c ../engine/ip/src/st_clock_control.c ../engine/ip/src/st_dma.c ../engine/signal/src/uart.c
    ../engine/core/src/time.c ../engine/core/src/memory.c ../engine/core/src/chip_memory.c
    ../engine/chips/src/chip.c ../engine/chips/src/chip_cpu.c)
target_include_directories(lqemu_checked_host PUBLIC include src ../engine/cpu/include ../engine/core/include ../engine/chips/include)
target_include_directories(lqemu_checked_host PRIVATE ../engine/ip/include ../engine/periph/include ../engine/signal/include ../engine/cpu/avr)
target_link_libraries(lqemu_checked_host PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_link_libraries(lasecsimul-core PRIVATE lqemu_checked_host)
# The common IPC dispatcher can select this backend. Common test objects are
# embedded with TARGET_OBJECTS, so their archive dependency belongs here too.
link_libraries(lqemu_checked_host)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(lasecsimul-core PRIVATE src/network/LabGateway.cpp src/network/SoftApNetworks.cpp)
endif()
target_include_directories(lasecsimul-core PRIVATE include src)
target_link_libraries(lasecsimul-core PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)

if(WIN32)
    target_compile_definitions(lasecsimul-core PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_link_libraries(lasecsimul-core PRIVATE dl)
endif()

# ── Testes ──────────────────────────────────────────────────────────────────────
enable_testing()

if(WIN32)
    add_library(checked_scheduler_runtime STATIC src/simulation/Scheduler.cpp)
    target_include_directories(checked_scheduler_runtime PUBLIC include src)
    add_executable(checked_cpu_scheduler_test
        test/core/mcu/CheckedCpuSchedulerTest.cpp)
    target_include_directories(checked_cpu_scheduler_test PRIVATE include src)
    target_link_libraries(checked_cpu_scheduler_test PRIVATE lqemu_checked_host checked_scheduler_runtime)
    add_executable(checked_cpu_driver_test test/core/mcu/CheckedCpuDriverTest.cpp)
    target_include_directories(checked_cpu_driver_test PRIVATE include src)
    target_link_libraries(checked_cpu_driver_test PRIVATE lqemu_checked_host checked_scheduler_runtime)
    add_executable(checked_cpu_service_test test/core/mcu/CheckedCpuServiceTest.cpp)
    target_include_directories(checked_cpu_service_test PRIVATE include src)
    target_link_libraries(checked_cpu_service_test PRIVATE lqemu_checked_host)
    add_executable(checked_cpu_service_scheduler_test test/core/mcu/CheckedCpuServiceSchedulerTest.cpp)
    target_include_directories(checked_cpu_service_scheduler_test PRIVATE include src)
    target_link_libraries(checked_cpu_service_scheduler_test PRIVATE lqemu_checked_host checked_scheduler_runtime)
    add_executable(checked_cpu_service_idle_test test/core/mcu/CheckedCpuServiceIdleTest.cpp)
    target_include_directories(checked_cpu_service_idle_test PRIVATE include src)
    target_link_libraries(checked_cpu_service_idle_test PRIVATE lqemu_checked_host checked_scheduler_runtime)
    if(MINGW)
        target_link_options(checked_cpu_service_test PRIVATE -municode)
        target_link_options(checked_cpu_service_scheduler_test PRIVATE -municode)
        target_link_options(checked_cpu_service_idle_test PRIVATE -municode)
    endif()
    add_executable(checked_cpu_frequency_test test/core/mcu/CheckedCpuFrequencyTest.cpp)
    target_include_directories(checked_cpu_frequency_test PRIVATE include src)
    target_link_libraries(checked_cpu_frequency_test PRIVATE lqemu_checked_host checked_scheduler_runtime)
    add_executable(checked_cpu_continuous_test test/core/mcu/CheckedCpuContinuousTest.cpp)
    target_include_directories(checked_cpu_continuous_test PRIVATE include src)
    target_link_libraries(checked_cpu_continuous_test PRIVATE lqemu_checked_host checked_scheduler_runtime Eigen3::Eigen)
    add_executable(checked_firmware_loader_test test/core/mcu/CheckedFirmwareLoaderTest.cpp)
    target_link_libraries(checked_firmware_loader_test PRIVATE lqemu_checked_host nlohmann_json::nlohmann_json)
    add_executable(checked_st_gpio_ip_test ../engine/tests/st_gpio_test.c)
    target_include_directories(checked_st_gpio_ip_test PRIVATE ../engine/ip/include)
    target_link_libraries(checked_st_gpio_ip_test PRIVATE lqemu_checked_host)
    add_executable(checked_st_exti_ip_test ../engine/tests/st_exti_test.c)
    target_include_directories(checked_st_exti_ip_test PRIVATE ../engine/ip/include)
    target_link_libraries(checked_st_exti_ip_test PRIVATE lqemu_checked_host)
    add_executable(checked_st_rcc_ip_test ../engine/tests/st_rcc_test.c)
    target_include_directories(checked_st_rcc_ip_test PRIVATE ../engine/ip/include)
    target_link_libraries(checked_st_rcc_ip_test PRIVATE lqemu_checked_host)
    add_executable(checked_st_rcc_clock_ip_test ../engine/tests/st_rcc_clock_test.c)
    target_include_directories(checked_st_rcc_clock_ip_test PRIVATE ../engine/ip/include)
    target_link_libraries(checked_st_rcc_clock_ip_test PRIVATE lqemu_checked_host)
    add_executable(checked_st_rcc_limits_ip_test ../engine/tests/st_rcc_limits_test.c)
    target_include_directories(checked_st_rcc_limits_ip_test PRIVATE ../engine/ip/include)
    target_link_libraries(checked_st_rcc_limits_ip_test PRIVATE lqemu_checked_host)
    add_executable(checked_st_clock_control_ip_test ../engine/tests/st_clock_control_test.c)
    target_include_directories(checked_st_clock_control_ip_test PRIVATE ../engine/ip/include)
    target_link_libraries(checked_st_clock_control_ip_test PRIVATE lqemu_checked_host)
    add_executable(checked_st_timer_ip_test ../engine/tests/st_timer_test.c)
    target_include_directories(checked_st_timer_ip_test PRIVATE ../engine/ip/include ../engine/periph/include)
    target_link_libraries(checked_st_timer_ip_test PRIVATE lqemu_checked_host)
    add_executable(checked_st_timer_link_ip_test ../engine/tests/st_timer_link_test.c)
    target_include_directories(checked_st_timer_link_ip_test PRIVATE ../engine/ip/include ../engine/periph/include)
    target_link_libraries(checked_st_timer_link_ip_test PRIVATE lqemu_checked_host)
    add_executable(checked_st_usart_ip_test ../engine/tests/st_usart_test.c)
    add_executable(checked_st_dma_ip_test ../engine/tests/st_dma_test.c)
    target_include_directories(checked_st_dma_ip_test PRIVATE ../engine/ip/include ../engine/periph/include)
    target_link_libraries(checked_st_dma_ip_test PRIVATE lqemu_checked_host)
    add_executable(checked_st_dma_peripheral_ip_test ../engine/tests/st_dma_peripheral_test.c)
    target_include_directories(checked_st_dma_peripheral_ip_test PRIVATE ../engine/ip/include ../engine/periph/include)
    target_link_libraries(checked_st_dma_peripheral_ip_test PRIVATE lqemu_checked_host)
    add_executable(checked_st_dma_burst_ip_test ../engine/tests/st_dma_burst_test.c)
    target_include_directories(checked_st_dma_burst_ip_test PRIVATE ../engine/ip/include ../engine/periph/include)
    target_link_libraries(checked_st_dma_burst_ip_test PRIVATE lqemu_checked_host)
    target_include_directories(checked_st_usart_ip_test PRIVATE ../engine/ip/include ../engine/periph/include)
    target_link_libraries(checked_st_usart_ip_test PRIVATE lqemu_checked_host)
    add_executable(checked_st_timer_etr_ip_test ../engine/tests/st_timer_etr_test.c)
    target_include_directories(checked_st_timer_etr_ip_test PRIVATE ../engine/ip/include ../engine/periph/include)
    target_link_libraries(checked_st_timer_etr_ip_test PRIVATE lqemu_checked_host)
    add_executable(checked_st_timer_slave_ip_test ../engine/tests/st_timer_slave_test.c)
    target_include_directories(checked_st_timer_slave_ip_test PRIVATE ../engine/ip/include ../engine/periph/include)
    target_link_libraries(checked_st_timer_slave_ip_test PRIVATE lqemu_checked_host)
    add_executable(checked_st_timer_center_ip_test ../engine/tests/st_timer_center_test.c)
    target_include_directories(checked_st_timer_center_ip_test PRIVATE ../engine/ip/include ../engine/periph/include)
    target_link_libraries(checked_st_timer_center_ip_test PRIVATE lqemu_checked_host)
    add_executable(checked_st_timer_capture_ip_test ../engine/tests/st_timer_capture_test.c)
    target_include_directories(checked_st_timer_capture_ip_test PRIVATE ../engine/ip/include ../engine/periph/include)
    target_link_libraries(checked_st_timer_capture_ip_test PRIVATE lqemu_checked_host)
    add_executable(checked_st_timer_pwm_ip_test ../engine/tests/st_timer_pwm_test.c)
    target_include_directories(checked_st_timer_pwm_ip_test PRIVATE ../engine/ip/include ../engine/periph/include)
    target_link_libraries(checked_st_timer_pwm_ip_test PRIVATE lqemu_checked_host)
    add_executable(checked_tick_clock_test ../engine/tests/tick_clock_test.c)
    target_include_directories(checked_tick_clock_test PRIVATE ../engine/periph/include)
    target_link_libraries(checked_tick_clock_test PRIVATE lqemu_checked_host)
    # Requires an experimental provider DLL and an owned-machine descriptor;
    # the campaign supplies both, rather than depending on local paths in CTest.
endif()

add_executable(pause_expression_test test/pause_expression_test.cpp src/session/PauseExpression.cpp)
target_include_directories(pause_expression_test PRIVATE include src)
add_test(NAME pause_expression COMMAND pause_expression_test)
add_executable(monitor_byte_queue_test test/core/mcu/MonitorByteQueueTest.cpp src/mcu/MonitorByteQueue.cpp)
target_include_directories(monitor_byte_queue_test PRIVATE include)
add_test(NAME monitor_byte_queue COMMAND monitor_byte_queue_test)

add_executable(logic_analyzer_vector_test test/logic_analyzer_vector_test.cpp src/simulation/Scheduler.cpp)
target_include_directories(logic_analyzer_vector_test PRIVATE include src)
target_link_libraries(logic_analyzer_vector_test PRIVATE nlohmann_json::nlohmann_json)
add_test(NAME logic_analyzer_vector COMMAND logic_analyzer_vector_test)

add_executable(resource_governor_test
    test/core/resources/ResourceGovernorTest.cpp
    src/resources/ResourceGovernor.cpp
)
target_include_directories(resource_governor_test PRIVATE include src)
add_test(NAME resource_governor COMMAND resource_governor_test)

add_executable(shared_host_capacity_test
    test/core/resources/SharedHostCapacityTest.cpp
    src/resources/SharedHostCapacity.cpp
    src/resources/ResourceGovernor.cpp
)
target_include_directories(shared_host_capacity_test PRIVATE include src)
add_test(NAME shared_host_capacity COMMAND shared_host_capacity_test)

add_executable(resource_worker_pool_test
    test/core/resources/ResourceWorkerPoolTest.cpp
    src/resources/ResourceGovernor.cpp
)
target_include_directories(resource_worker_pool_test PRIVATE include src)
target_link_libraries(resource_worker_pool_test PRIVATE Eigen3::Eigen)
add_test(NAME resource_worker_pool COMMAND resource_worker_pool_test)

set(TEST_COMMON_SOURCE_FILES
    src/app/CoreApplication.cpp
    src/resources/ResourceGovernor.cpp
    src/resources/SharedHostCapacity.cpp
    src/python/PythonRuntime.cpp
    src/registry/SubcircuitRegistry.cpp
    src/ipc/NotificationQueue.cpp
    src/ipc/IpcServer.cpp
    src/plugins/PluginModule.cpp
    src/plugins/PluginLoader.cpp
    src/plugins/PluginRuntime.cpp
    src/plugins/NativeDeviceProxy.cpp
    src/plugins/NativeMcuAdapterProxy.cpp
    src/plugins/CrashGuard.cpp
    src/mcu/qemu/FirmwareWatcher.cpp
    src/mcu/qemu/QemuArenaBridge.cpp
    src/mcu/qemu/QemuProcessManager.cpp
    src/mcu/qemu/QemuIcountCalibrator.cpp
    src/mcu/qemu/VnextBAttachment.cpp
    src/mcu/qemu/VnextBWaitDispatcher.cpp
    src/mcu/qemu/HostEvent.cpp
    src/mcu/qemu/VnextBArbiter.cpp
    src/mcu/McuController.cpp
    src/mcu/McuComponent.cpp
    src/plc/PlcRuntime.cpp
    src/protocols/HartEngine.cpp
    src/protocols/HartReferenceCatalog.cpp
    src/protocols/HartCommandProgram.cpp
    src/protocols/HartCommandJson.cpp
    src/protocols/HartCommandClassification.cpp
    src/protocols/HartTypeCodec.cpp
    src/protocols/HartTransport.cpp
    src/protocols/HartLcd.cpp
    src/protocols/HartCommunicationComponent.cpp
    src/protocols/HartPhysicalLayer.cpp
    src/protocols/HartModemComponent.cpp
    src/protocols/HostSerialPort.cpp
    src/protocols/VirtualSerialPort.cpp
    src/protocols/HostUdpSocket.cpp
    src/protocols/IndustrialProtocols.cpp
    src/fpga/FpgaComponent.cpp
    src/fpga/FpgaPortMapper.cpp
    src/fpga/GhdlBackend.cpp
    src/fpga/GhdlProcessManager.cpp
    src/fpga/GhdlArenaBridge.cpp
    src/simulation/Scheduler.cpp
    src/simulation/SignalEngine.cpp
    ${SIGNAL_LIBRARY_SOURCES}
    src/simulation/ProcessSubcircuitCompiler.cpp
    src/simulation/SimulationPlan.cpp
    src/session/SimulationSession.cpp
    ${BLOCK_LIBRARY_SOURCES}
    src/session/PauseExpression.cpp
    src/trace/CausalTrace.cpp
)

# A maioria dos executaveis de teste usa exatamente as mesmas fontes do Core. Compila-las em
# cada alvo multiplicava o trabalho de um build limpo por dezenas de vezes (especialmente caro
# no runner Windows do GitHub). A object library preserva executaveis de teste independentes,
# mas gera esse conjunto comum uma unica vez.
add_library(lasecsimul_test_common OBJECT ${TEST_COMMON_SOURCE_FILES})
target_include_directories(lasecsimul_test_common PRIVATE include src)
target_link_libraries(lasecsimul_test_common PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(WIN32)
    target_compile_definitions(lasecsimul_test_common PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
set(TEST_COMMON_SOURCES $<TARGET_OBJECTS:lasecsimul_test_common>)
if(WIN32)
    add_executable(checked_xtensa_interrupt_test test/core/mcu/CheckedXtensaInterruptTest.cpp ${TEST_COMMON_SOURCES})
    add_executable(checked_sam3x_pio_clock_test test/core/mcu/CheckedSam3xPioClockTest.cpp ${TEST_COMMON_SOURCES})
    add_executable(checked_sam3x_sdk_startup_test test/core/mcu/CheckedSam3xSdkStartupTest.cpp ${TEST_COMMON_SOURCES})
    add_executable(checked_sam3x_ipc_test test/core/mcu/CheckedSam3xIpcTest.cpp ${TEST_COMMON_SOURCES})
    add_executable(checked_sam3x_arduino_boundary_test test/core/mcu/CheckedSam3xArduinoBoundaryTest.cpp ${TEST_COMMON_SOURCES})
    add_executable(checked_sam3x_usb_profile_test test/core/mcu/CheckedSam3xUsbProfileTest.cpp ${TEST_COMMON_SOURCES})
    add_executable(checked_sam3x_arduino_test test/core/mcu/CheckedSam3xArduinoTest.cpp ${TEST_COMMON_SOURCES})
    target_link_libraries(checked_sam3x_arduino_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_sam3x_adc_profile_test test/core/mcu/CheckedSam3xAdcProfileTest.cpp ${TEST_COMMON_SOURCES})
    target_link_libraries(checked_sam3x_adc_profile_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_sam3x_arduino_adc_corpus_test test/core/mcu/CheckedSam3xArduinoAdcCorpusTest.cpp ${TEST_COMMON_SOURCES})
    target_link_libraries(checked_sam3x_arduino_adc_corpus_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_sam3x_uart_profile_test test/core/mcu/CheckedSam3xUartProfileTest.cpp ${TEST_COMMON_SOURCES})
    target_link_libraries(checked_sam3x_uart_profile_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_sam3x_arduino_uart_test test/core/mcu/CheckedSam3xArduinoUartTest.cpp ${TEST_COMMON_SOURCES})
    target_link_libraries(checked_sam3x_arduino_uart_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_monitor_storage_test test/core/mcu/CheckedMonitorStorageTest.cpp ${TEST_COMMON_SOURCES})
    target_link_libraries(checked_monitor_storage_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_test(NAME checked_monitor_storage COMMAND checked_monitor_storage_test)
    target_link_libraries(checked_sam3x_usb_profile_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    target_link_libraries(checked_sam3x_arduino_boundary_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    target_link_libraries(checked_sam3x_ipc_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    target_link_libraries(checked_sam3x_sdk_startup_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    if(MINGW)
        target_link_options(checked_sam3x_sdk_startup_test PRIVATE -municode)
    endif()
    target_link_libraries(checked_sam3x_pio_clock_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    if(MINGW)
        target_link_options(checked_sam3x_pio_clock_test PRIVATE -municode)
    endif()
    add_executable(checked_xtensa_gpio_test test/core/mcu/CheckedXtensaGpioTest.cpp ${TEST_COMMON_SOURCES})
    target_link_libraries(checked_xtensa_gpio_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    if(MINGW)
        target_link_options(checked_xtensa_gpio_test PRIVATE -municode)
    endif()
    target_link_libraries(checked_xtensa_interrupt_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    if(MINGW)
        target_link_options(checked_xtensa_interrupt_test PRIVATE -municode)
    endif()
    add_executable(checked_xtensa_dual_mcu_test test/core/mcu/CheckedXtensaDualMcuTest.cpp ${TEST_COMMON_SOURCES})
    target_link_libraries(checked_xtensa_dual_mcu_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    if(MINGW)
        target_link_options(checked_xtensa_dual_mcu_test PRIVATE -municode)
    endif()
    add_executable(checked_xtensa_service_mcu_test test/core/mcu/CheckedXtensaServiceMcuTest.cpp ${TEST_COMMON_SOURCES})
    target_link_libraries(checked_xtensa_service_mcu_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    if(MINGW)
        target_link_options(checked_xtensa_service_mcu_test PRIVATE -municode)
    endif()
    add_executable(checked_xtensa_mcu_test test/core/mcu/CheckedXtensaMcuTest.cpp ${TEST_COMMON_SOURCES})
    target_link_libraries(checked_xtensa_mcu_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    if(MINGW)
        target_link_options(checked_xtensa_mcu_test PRIVATE -municode)
    endif()
    add_executable(checked_xtensa_refusal_test test/core/mcu/CheckedXtensaRefusalTest.cpp ${TEST_COMMON_SOURCES})
    target_link_libraries(checked_xtensa_refusal_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    if(MINGW)
        target_link_options(checked_xtensa_refusal_test PRIVATE -municode)
    endif()
    add_executable(checked_mcu_session_test test/core/mcu/CheckedMcuSessionTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_mcu_session_test PRIVATE include src)
    target_link_libraries(checked_mcu_session_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_mcu_group_test test/core/mcu/CheckedMcuGroupTest.cpp ${TEST_COMMON_SOURCES})
    add_executable(checked_f411_test test/core/mcu/CheckedF411Test.cpp ${TEST_COMMON_SOURCES})
    add_executable(checked_f411_hal_test test/core/mcu/CheckedF411HalTest.cpp ${TEST_COMMON_SOURCES})
    foreach(f411_kind IN ITEMS io dma)
        if(f411_kind STREQUAL "io")
            set(f411_test_source test/core/mcu/CheckedF411HalIoTest.cpp)
        else()
            set(f411_test_source test/core/mcu/CheckedF411HalDmaTest.cpp)
        endif()
        add_executable(checked_f411_hal_${f411_kind}_test ${f411_test_source} ${TEST_COMMON_SOURCES})
        target_include_directories(checked_f411_hal_${f411_kind}_test PRIVATE include src)
        target_link_libraries(checked_f411_hal_${f411_kind}_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
        if(MINGW)
            target_link_options(checked_f411_hal_${f411_kind}_test PRIVATE -municode)
        endif()
    endforeach()
    target_include_directories(checked_f411_hal_test PRIVATE include src)
    target_link_libraries(checked_f411_hal_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    if(MINGW)
        target_link_options(checked_f411_hal_test PRIVATE -municode)
    endif()
    target_include_directories(checked_f411_test PRIVATE include src)
    target_link_libraries(checked_f411_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    if(MINGW)
        target_link_options(checked_f411_test PRIVATE -municode)
    endif()
    target_include_directories(checked_mcu_group_test PRIVATE include src)
    target_link_libraries(checked_mcu_group_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    if(MINGW)
        target_link_options(checked_mcu_group_test PRIVATE -municode)
        target_link_options(checked_mcu_session_test PRIVATE -municode)
    endif()
    add_executable(checked_firmware_ipc_test test/core/mcu/CheckedFirmwareIpcTest.cpp ${TEST_COMMON_SOURCES})
    if(MINGW)
        target_link_options(checked_firmware_ipc_test PRIVATE -municode)
    endif()
    target_include_directories(checked_firmware_ipc_test PRIVATE include src)
    target_link_libraries(checked_firmware_ipc_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_stm32_gpio_test test/core/mcu/CheckedStm32GpioTest.cpp ${TEST_COMMON_SOURCES})
    add_executable(checked_avr_gpio_test test/core/mcu/CheckedAvrGpioTest.cpp ${TEST_COMMON_SOURCES})
    add_executable(checked_avr_timer_test test/core/mcu/CheckedAvrTimerTest.cpp ${TEST_COMMON_SOURCES})
    add_executable(checked_avr_timer1_test test/core/mcu/CheckedAvrTimer1Test.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_avr_timer1_test PRIVATE include src)
    target_link_libraries(checked_avr_timer1_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_avr_timer1_contract_test test/core/mcu/CheckedAvrTimer1ContractTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_avr_timer1_contract_test PRIVATE include src)
    target_link_libraries(checked_avr_timer1_contract_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_avr_timer3_contract_test test/core/mcu/CheckedAvrTimer3ContractTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_avr_timer3_contract_test PRIVATE include src)
    target_link_libraries(checked_avr_timer3_contract_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_avr_timer2_contract_test test/core/mcu/CheckedAvrTimer2ContractTest.cpp ${TEST_COMMON_SOURCES})
    add_executable(checked_avr_timer4_contract_test test/core/mcu/CheckedAvrTimer4ContractTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_avr_timer4_contract_test PRIVATE include src)
    target_link_libraries(checked_avr_timer4_contract_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_avr_timer4_test test/core/mcu/CheckedAvrTimer4Test.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_avr_timer4_test PRIVATE include src)
    target_link_libraries(checked_avr_timer4_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    target_include_directories(checked_avr_timer2_contract_test PRIVATE include src)
    target_link_libraries(checked_avr_timer2_contract_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_avr_adc_contract_test test/core/mcu/CheckedAvrAdcContractTest.cpp ${TEST_COMMON_SOURCES})
    add_executable(checked_avr_usart_contract_test test/core/mcu/CheckedAvrUsartContractTest.cpp ${TEST_COMMON_SOURCES})
    add_executable(checked_avr_usb_contract_test test/core/mcu/CheckedAvrUsbContractTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_avr_usb_contract_test PRIVATE include src)
    target_link_libraries(checked_avr_usb_contract_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    target_include_directories(checked_avr_usart_contract_test PRIVATE include src)
    target_link_libraries(checked_avr_usart_contract_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_avr_usart_test test/core/mcu/CheckedAvrUsartTest.cpp ${TEST_COMMON_SOURCES})
    add_executable(checked_avr_usart_arduino_test test/core/mcu/CheckedAvrUsartArduinoTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_avr_usart_arduino_test PRIVATE include src)
    target_link_libraries(checked_avr_usart_arduino_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    target_include_directories(checked_avr_usart_test PRIVATE include src)
    target_link_libraries(checked_avr_usart_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    target_include_directories(checked_avr_adc_contract_test PRIVATE include src)
    target_link_libraries(checked_avr_adc_contract_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_avr_adc_test test/core/mcu/CheckedAvrAdcTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_avr_adc_test PRIVATE include src)
    target_link_libraries(checked_avr_adc_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_avr_adc32u4_contract_test test/core/mcu/CheckedAvrAdc32u4ContractTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_avr_adc32u4_contract_test PRIVATE include src)
    target_link_libraries(checked_avr_adc32u4_contract_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_avr_adc32u4_test test/core/mcu/CheckedAvrAdc32u4Test.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_avr_adc32u4_test PRIVATE include src)
    target_link_libraries(checked_avr_adc32u4_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_avr_adc_arduino_test test/core/mcu/CheckedAvrAdcArduinoTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_avr_adc_arduino_test PRIVATE include src)
    target_link_libraries(checked_avr_adc_arduino_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_avr_clock_c_test test/core/mcu/CheckedAvrClockCTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_avr_clock_c_test PRIVATE include src)
    target_link_libraries(checked_avr_clock_c_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_avr_logic_c_test test/core/mcu/CheckedAvrLogicCTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_avr_logic_c_test PRIVATE include src)
    target_link_libraries(checked_avr_logic_c_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_avr_arduino_digital_test test/core/mcu/CheckedAvrArduinoDigitalTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_avr_arduino_digital_test PRIVATE include src)
    target_link_libraries(checked_avr_arduino_digital_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(audio_capture_test test/core/session/AudioCaptureTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(audio_capture_test PRIVATE include src)
    target_link_libraries(audio_capture_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    target_include_directories(checked_avr_timer_test PRIVATE include src)
    target_link_libraries(checked_avr_timer_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_avr_ipc_test test/core/mcu/CheckedAvrIpcTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_avr_ipc_test PRIVATE include src)
    target_link_libraries(checked_avr_ipc_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    target_include_directories(checked_avr_gpio_test PRIVATE include src)
    target_link_libraries(checked_avr_gpio_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    target_include_directories(checked_stm32_gpio_test PRIVATE include src)
    target_link_libraries(checked_stm32_gpio_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_stm32_exti_test test/core/mcu/CheckedStm32ExtiTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_stm32_exti_test PRIVATE include src)
    target_link_libraries(checked_stm32_exti_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_stm32_rcc_test test/core/mcu/CheckedStm32RccTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_stm32_rcc_test PRIVATE include src)
    target_link_libraries(checked_stm32_rcc_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_stm32_hal_dma_test test/core/mcu/CheckedStm32HalDmaTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_stm32_hal_dma_test PRIVATE include src)
    target_link_libraries(checked_stm32_hal_dma_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_stm32_hal_io_test test/core/mcu/CheckedStm32HalIoTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_stm32_hal_io_test PRIVATE include src)
    target_link_libraries(checked_stm32_hal_io_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_stm32_hal_test test/core/mcu/CheckedStm32HalTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_stm32_hal_test PRIVATE include src)
    target_link_libraries(checked_stm32_hal_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    if(MINGW)
        foreach(stm32_hal_target IN ITEMS checked_stm32_hal_test checked_stm32_hal_io_test checked_stm32_hal_dma_test)
            target_link_options(${stm32_hal_target} PRIVATE -municode)
        endforeach()
    endif()
    add_executable(checked_stm32_clock_test test/core/mcu/CheckedStm32ClockTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_stm32_clock_test PRIVATE include src)
    target_link_libraries(checked_stm32_clock_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_stm32_timer_test test/core/mcu/CheckedStm32TimerTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_stm32_timer_test PRIVATE include src)
    target_link_libraries(checked_stm32_timer_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_stm32_link_test test/core/mcu/CheckedStm32LinkTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_stm32_link_test PRIVATE include src)
    target_link_libraries(checked_stm32_link_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_stm32_usart_test test/core/mcu/CheckedStm32UsartTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_stm32_usart_test PRIVATE include src)
    target_link_libraries(checked_stm32_usart_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_stm32_usart_pair_test test/core/mcu/CheckedStm32UsartPairTest.cpp ${TEST_COMMON_SOURCES})
    add_executable(checked_stm32_dma_test test/core/mcu/CheckedStm32DmaTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_stm32_dma_test PRIVATE include src)
    target_link_libraries(checked_stm32_dma_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_stm32_usart_dma_test test/core/mcu/CheckedStm32UsartDmaTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_stm32_usart_dma_test PRIVATE include src ../engine/chips/include)
    target_link_libraries(checked_stm32_usart_dma_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    target_include_directories(checked_stm32_usart_pair_test PRIVATE include src)
    target_link_libraries(checked_stm32_usart_pair_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_memory_bus_test test/core/mcu/CheckedMemoryBusTest.cpp)
    target_include_directories(checked_memory_bus_test PRIVATE include src ../engine/core/include ../engine/cpu/include)
    target_link_libraries(checked_memory_bus_test PRIVATE lqemu_checked_host)
    add_executable(checked_memory_inputs_test test/core/mcu/CheckedMemoryInputsTest.cpp)
    target_include_directories(checked_memory_inputs_test PRIVATE include src ../engine/core/include ../engine/cpu/include)
    target_link_libraries(checked_memory_inputs_test PRIVATE lqemu_checked_host)
    add_executable(checked_memory_storage_test test/core/mcu/CheckedMemoryStorageTest.cpp)
    target_include_directories(checked_memory_storage_test PRIVATE include src)
    add_executable(checked_memory_guard_test test/core/mcu/CheckedMemoryGuardTest.cpp src/simulation/Scheduler.cpp)
    target_include_directories(checked_memory_guard_test PRIVATE include src ../engine/core/include ../engine/cpu/include)
    target_link_libraries(checked_memory_guard_test PRIVATE lqemu_checked_host)
    add_executable(checked_peripheral_memory_test test/core/mcu/CheckedPeripheralMemoryTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_peripheral_memory_test PRIVATE include src ../engine/core/include ../engine/cpu/include)
    target_link_libraries(checked_peripheral_memory_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_peripheral_inputs_test test/core/mcu/CheckedPeripheralInputsTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_peripheral_inputs_test PRIVATE include src ../engine/core/include ../engine/cpu/include)
    target_link_libraries(checked_peripheral_inputs_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    if(MINGW)
        target_link_options(checked_peripheral_inputs_test PRIVATE -municode)
    endif()
    add_executable(checked_stm32_etr_test test/core/mcu/CheckedStm32EtrTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_stm32_etr_test PRIVATE include src)
    target_link_libraries(checked_stm32_etr_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_stm32_slave_test test/core/mcu/CheckedStm32SlaveTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_stm32_slave_test PRIVATE include src)
    target_link_libraries(checked_stm32_slave_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_stm32_center_test test/core/mcu/CheckedStm32CenterTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_stm32_center_test PRIVATE include src)
    target_link_libraries(checked_stm32_center_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_stm32_capture_test test/core/mcu/CheckedStm32CaptureTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_stm32_capture_test PRIVATE include src)
    target_link_libraries(checked_stm32_capture_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
    add_executable(checked_stm32_pwm_test test/core/mcu/CheckedStm32PwmTest.cpp ${TEST_COMMON_SOURCES})
    target_include_directories(checked_stm32_pwm_test PRIVATE include src)
    target_link_libraries(checked_stm32_pwm_test PRIVATE lqemu_checked_host Eigen3::Eigen nlohmann_json::nlohmann_json)
endif()

add_executable(resource_queues_test
    test/core/resources/ResourceQueuesTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(resource_queues_test PRIVATE include src)
target_link_libraries(resource_queues_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(resource_queues_test PRIVATE dl)
endif()
add_test(NAME resource_queues COMMAND resource_queues_test)

add_executable(simulation_plan_test
    test/core/simulation/SimulationPlanTest.cpp
    src/simulation/SignalEngine.cpp
    ${SIGNAL_LIBRARY_SOURCES}
    src/simulation/SimulationPlan.cpp
)
target_include_directories(simulation_plan_test PRIVATE include src)
target_link_libraries(simulation_plan_test PRIVATE Eigen3::Eigen)
add_test(NAME simulation_plan COMMAND simulation_plan_test)

add_executable(accepted_step_participant_test test/core/simulation/AcceptedStepParticipantTest.cpp)
target_include_directories(accepted_step_participant_test PRIVATE src)
add_test(NAME accepted_step_participant COMMAND accepted_step_participant_test)

add_executable(signal_engine_test
    test/core/simulation/SignalEngineTest.cpp
    src/simulation/SignalEngine.cpp
    ${SIGNAL_LIBRARY_SOURCES}
)
target_include_directories(signal_engine_test PRIVATE include src)
add_test(NAME signal_engine COMMAND signal_engine_test)

add_executable(param_expr_test test/core/simulation/ParamExprTest.cpp ${SIGNAL_LIBRARY_SOURCES})
target_include_directories(param_expr_test PRIVATE include src)
target_link_libraries(param_expr_test PRIVATE nlohmann_json::nlohmann_json)
target_compile_definitions(param_expr_test PRIVATE PARAM_EXPR_VECTORS="${CMAKE_CURRENT_SOURCE_DIR}/../test/fixtures/block-library/param-expr-vectors.json")
add_test(NAME param_expr COMMAND param_expr_test)

add_executable(kernel_engine_test test/core/simulation/KernelEngineTest.cpp src/simulation/SignalEngine.cpp ${SIGNAL_LIBRARY_SOURCES})
target_include_directories(kernel_engine_test PRIVATE include src)
add_test(NAME kernel_engine COMMAND kernel_engine_test)

add_executable(signal_dynamics_test
    test/core/simulation/SignalDynamicsTest.cpp
    src/simulation/SignalEngine.cpp
    ${SIGNAL_LIBRARY_SOURCES}
)
target_include_directories(signal_dynamics_test PRIVATE include src)
add_test(NAME signal_dynamics COMMAND signal_dynamics_test)

add_executable(signal_recorder_test
    test/core/simulation/SignalRecorderTest.cpp
    src/simulation/SignalEngine.cpp
    ${SIGNAL_LIBRARY_SOURCES}
)
target_include_directories(signal_recorder_test PRIVATE include src)
add_test(NAME signal_recorder COMMAND signal_recorder_test)

add_executable(instrument_history_filter_test test/core/app/InstrumentHistoryFilterTest.cpp)
target_include_directories(instrument_history_filter_test PRIVATE include src)
add_test(NAME instrument_history_filter COMMAND instrument_history_filter_test)
add_executable(ipc_response_encoding_test test/core/ipc/ResponseEncodingTest.cpp)
target_include_directories(ipc_response_encoding_test PRIVATE include src)
target_link_libraries(ipc_response_encoding_test PRIVATE nlohmann_json::nlohmann_json)
add_test(NAME ipc_response_encoding COMMAND ipc_response_encoding_test)
add_executable(audio_out_test test/core/components/AudioOutTest.cpp src/simulation/Scheduler.cpp)
target_include_directories(audio_out_test PRIVATE include src)
add_test(NAME audio_out COMMAND audio_out_test)

# A captura de áudio consome o relógio virtual compartilhado da sessão. Rode a
# mesma carga em todos os fatores de produto para proteger timestamps e amostras
# quando o pacing de parede muda globalmente.
if(TARGET audio_capture_test)
    foreach(audio_rate_case IN ITEMS "1.00;1.0" "1.50;1.5" "2.00;2.0" "2.50;2.5" "3.00;3.0" "Livre;0")
        list(GET audio_rate_case 0 audio_rate_label)
        list(GET audio_rate_case 1 audio_rate_value)
        string(REPLACE "." "_" audio_rate_test_suffix "${audio_rate_label}")
        add_test(NAME "audio_capture_speed_${audio_rate_test_suffix}"
            COMMAND audio_capture_test "${audio_rate_value}" 44100 0)
        set_tests_properties("audio_capture_speed_${audio_rate_test_suffix}" PROPERTIES TIMEOUT 30)
    endforeach()
endif()

find_package(Python3 COMPONENTS Interpreter QUIET)
add_executable(python_runtime_test
    test/core/python/PythonRuntimeTest.cpp
    src/python/PythonRuntime.cpp
    src/resources/ResourceGovernor.cpp
)
target_include_directories(python_runtime_test PRIVATE include src)
target_link_libraries(python_runtime_test PRIVATE nlohmann_json::nlohmann_json)
if(Python3_Interpreter_FOUND)
    target_compile_definitions(python_runtime_test PRIVATE
        LASECSIMUL_TEST_PYTHON_EXECUTABLE="${Python3_EXECUTABLE}"
    )
endif()
add_test(NAME python_runtime COMMAND python_runtime_test)
set_tests_properties(python_runtime PROPERTIES TIMEOUT 30 SKIP_REGULAR_EXPRESSION "PULADO:")

add_executable(python_session_test
    test/core/python/PythonSessionTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(python_session_test PRIVATE include src)
target_link_libraries(python_session_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(python_session_test PRIVATE dl)
endif()
add_test(NAME python_session COMMAND python_session_test)

add_executable(python_program_block_test test/core/python/PythonProgramBlockTest.cpp)
target_include_directories(python_program_block_test PRIVATE include src)
target_link_libraries(python_program_block_test PRIVATE nlohmann_json::nlohmann_json)
add_test(NAME python_program_block COMMAND python_program_block_test)

add_executable(python_program_execution_test
    test/core/python/PythonProgramExecutionTest.cpp
    src/python/PythonRuntime.cpp
    src/resources/ResourceGovernor.cpp
)
target_include_directories(python_program_execution_test PRIVATE include src)
target_link_libraries(python_program_execution_test PRIVATE nlohmann_json::nlohmann_json)
if(Python3_Interpreter_FOUND)
    target_compile_definitions(python_program_execution_test PRIVATE
        LASECSIMUL_TEST_PYTHON_EXECUTABLE="${Python3_EXECUTABLE}"
    )
endif()
add_test(NAME python_program_execution COMMAND python_program_execution_test)

add_executable(python_program_numpy_test
    test/core/python/PythonProgramNumpyTest.cpp
    src/python/PythonRuntime.cpp
    src/resources/ResourceGovernor.cpp
)
target_include_directories(python_program_numpy_test PRIVATE include src)
target_link_libraries(python_program_numpy_test PRIVATE nlohmann_json::nlohmann_json)
if(Python3_Interpreter_FOUND)
    target_compile_definitions(python_program_numpy_test PRIVATE
        LASECSIMUL_TEST_PYTHON_EXECUTABLE="${Python3_EXECUTABLE}"
    )
endif()
add_test(NAME python_program_numpy COMMAND python_program_numpy_test)
set_tests_properties(python_program_numpy PROPERTIES TIMEOUT 30 LABELS "external-python" SKIP_REGULAR_EXPRESSION "PULADO:")

add_executable(python_program_session_integration_test
    test/core/python/PythonProgramSessionIntegrationTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(python_program_session_integration_test PRIVATE include src)
target_link_libraries(python_program_session_integration_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(Python3_Interpreter_FOUND)
    target_compile_definitions(python_program_session_integration_test PRIVATE
        LASECSIMUL_TEST_PYTHON_EXECUTABLE="${Python3_EXECUTABLE}"
    )
endif()
if(NOT WIN32)
    target_link_libraries(python_program_session_integration_test PRIVATE dl)
endif()
add_test(NAME python_program_session_integration COMMAND python_program_session_integration_test)

add_executable(python_program_benchmark
    test/core/python/PythonProgramBenchmark.cpp
    src/python/PythonRuntime.cpp
    src/resources/ResourceGovernor.cpp
)
target_include_directories(python_program_benchmark PRIVATE include src)
target_link_libraries(python_program_benchmark PRIVATE nlohmann_json::nlohmann_json)
if(Python3_Interpreter_FOUND)
    target_compile_definitions(python_program_benchmark PRIVATE
        LASECSIMUL_TEST_PYTHON_EXECUTABLE="${Python3_EXECUTABLE}"
    )
endif()
if(NOT WIN32)
    target_link_libraries(python_program_benchmark PRIVATE dl)
endif()

add_executable(python_program_session_benchmark
    test/core/python/PythonProgramSessionBenchmark.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(python_program_session_benchmark PRIVATE include src)
target_link_libraries(python_program_session_benchmark PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(Python3_Interpreter_FOUND)
    target_compile_definitions(python_program_session_benchmark PRIVATE
        LASECSIMUL_TEST_PYTHON_EXECUTABLE="${Python3_EXECUTABLE}"
    )
endif()
if(NOT WIN32)
    target_link_libraries(python_program_session_benchmark PRIVATE dl)
endif()

# F9.2 (PLC IEC 61131-3): contrato de scan do PlcScanSession contra o fixture `hello` (ST->C++ ja
# compilado pelo STruCpp vendorizado e commitado como snapshot -- ver
# core/test/core/plc/fixtures/hello.generated.{cpp,hpp} -- nao chama strucpp.exe em tempo de teste,
# so linka contra codigo C++ ja gerado; nenhuma dependencia externa em tempo de execucao, por isso
# hermetic e nao external-* como os workers Python/GHDL). Runtime da STruCpp vendorizada
# (core/src/plc/runtime/include/) precisa do proprio diretorio de include.
#
# O STruC++ gera C++17, e o LasecSimul compila os programas do CLP com -std=c++17 (PlcCompiler). Os
# cabeçalhos do runtime 0.6.3 fazem `#include <concepts>` DENTRO de `namespace strucpp` quando o
# padrão é C++20, o que no GCC/Clang declara a biblioteca padrão inteira no namespace errado
# (milhares de erros). O MSVC escapa só porque mantém __cplusplus em 199711. Por isso todo arquivo
# que inclui esse runtime compila em C++17 aqui, como em produção, e o vendor fica intocado.
set(LASECSIMUL_STRUCPP_RUNTIME_SOURCES
    test/core/plc/PlcScanSessionTest.cpp
    test/core/plc/fixtures/hello.generated.cpp
    test/core/plc/fixtures/sandbox_probe_worker.cpp
    src/plc/PlcScanSession.cpp
    src/plc/PlcWorkerDriverHello.cpp
)
set_source_files_properties(${LASECSIMUL_STRUCPP_RUNTIME_SOURCES} PROPERTIES
    COMPILE_OPTIONS "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-std=c++17>")
add_executable(plc_scan_session_test
    test/core/plc/PlcScanSessionTest.cpp
    test/core/plc/fixtures/hello.generated.cpp
    src/plc/PlcScanSession.cpp
)
target_include_directories(plc_scan_session_test PRIVATE include src src/plc/runtime/include)
add_test(NAME plc_scan_session COMMAND plc_scan_session_test)

# F9.3: PlcCompiler orquestra strucpp.exe (binario vendorizado, ver scripts/build-strucpp.js) +
# um compilador C++ real de ponta a ponta -- depende de ambos existirem no ambiente de teste, por
# isso "external-plc" (paralelo a external-ghdl/external-qemu/external-python), nao hermetic. Pula
# (nao falha) se o binario vendorizado nao tiver sido baixado ainda -- mesmo padrao de
# SKIP_REGULAR_EXPRESSION "PULADO:" ja usado pelos outros testes external-*.
if(WIN32)
    set(LASECSIMUL_STRUCPP_TEST_BINARY "${CMAKE_CURRENT_SOURCE_DIR}/../plc/strucpp/build/win32-x64/strucpp/strucpp.exe")
elseif(APPLE)
    set(LASECSIMUL_STRUCPP_TEST_BINARY "${CMAKE_CURRENT_SOURCE_DIR}/../plc/strucpp/build/darwin-x64/strucpp/strucpp")
else()
    set(LASECSIMUL_STRUCPP_TEST_BINARY "${CMAKE_CURRENT_SOURCE_DIR}/../plc/strucpp/build/linux-x64/strucpp/strucpp")
endif()

add_executable(plc_compiler_test
    test/core/plc/PlcCompilerTest.cpp
    src/plc/PlcCompiler.cpp
    src/plc/PlcInterfaceParser.cpp
    src/plc/PlcDriverCodegen.cpp
    src/plc/PlcScanSession.cpp
    src/plc/PlcRuntime.cpp
    src/trace/CausalTrace.cpp
)
target_include_directories(plc_compiler_test PRIVATE include src src/plc/runtime/include)
target_compile_definitions(plc_compiler_test PRIVATE
    LASECSIMUL_TEST_STRUCPP_BINARY="${LASECSIMUL_STRUCPP_TEST_BINARY}"
    LASECSIMUL_TEST_PLC_RUNTIME_INCLUDE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/src/plc/runtime/include"
    LASECSIMUL_TEST_PLC_SRC_DIR="${CMAKE_CURRENT_SOURCE_DIR}/src/plc"
    LASECSIMUL_TEST_PLC_FIXTURE_ST="${CMAKE_CURRENT_SOURCE_DIR}/test/core/plc/fixtures/hello.st"
)
add_test(NAME plc_compiler COMMAND plc_compiler_test)
set_tests_properties(plc_compiler PROPERTIES TIMEOUT 90 SKIP_REGULAR_EXPRESSION "PULADO:")

# Driver standalone (processo real, stdin/stdout) pro fixture `hello` -- prova que o mesmo
# PlcScanSession funciona como processo isolado de verdade, nao so linkado direto no teste acima.
# Hand-wired pra este PROGRAM especifico nesta rodada; F9.3 (PlcCompiler) gera este arquivo por
# projeto. Sem add_test aqui -- spawnar/falar o protocolo via pipe real e responsabilidade do
# PlcRuntime (F9.4), que ja vai precisar dessa infraestrutura de qualquer forma; nao duplicar agora.
add_executable(plc_worker_driver_hello
    src/plc/PlcWorkerDriverHello.cpp
    test/core/plc/fixtures/hello.generated.cpp
    src/plc/PlcScanSession.cpp
)
target_include_directories(plc_worker_driver_hello PRIVATE include src src/plc/runtime/include test/core/plc)

# Probe used by the SharedHost sandbox test. The fixture records whether an external file and a
# listening loopback TCP endpoint remain reachable from the worker process.
if(WIN32 AND DEFINED ENV{USERPROFILE})
    file(TO_CMAKE_PATH "$ENV{USERPROFILE}" PLC_SANDBOX_USER_PROFILE)
    set(PLC_SANDBOX_SENTINEL_PATH "${PLC_SANDBOX_USER_PROFILE}/lasecsimul-plc-sandbox-probe-9d1c7.txt")
else()
    set(PLC_SANDBOX_SENTINEL_PATH "${CMAKE_CURRENT_BINARY_DIR}/plc-sandbox-sentinel.txt")
endif()
add_executable(plc_sandbox_probe_worker
    test/core/plc/fixtures/sandbox_probe_worker.cpp
    test/core/plc/fixtures/hello.generated.cpp
    src/plc/PlcScanSession.cpp
)
target_include_directories(plc_sandbox_probe_worker PRIVATE include src src/plc src/plc/runtime/include test/core/plc)
target_compile_definitions(plc_sandbox_probe_worker PRIVATE
    LASECSIMUL_TEST_PLC_SANDBOX_SENTINEL="${PLC_SANDBOX_SENTINEL_PATH}"
)
if(WIN32)
    target_link_libraries(plc_sandbox_probe_worker PRIVATE ws2_32)
endif()

# F9.4: worker de teste "mal-comportado" (protocolo/versao errados, requestId errado, resposta
# truncada/malformada, crash pos-handshake, trava indefinidamente) -- nao ha construcao ST que
# produza esses modos de forma deterministica e nao-racy, entao e escrito a mao (ver
# fixtures/misbehaving_worker.cpp). So usado por plc_runtime_test, sem add_test proprio.
add_executable(plc_misbehaving_worker
    test/core/plc/fixtures/misbehaving_worker.cpp
)

# F9.4: PlcRuntime gerencia um worker isolado por instancia (spawn/HELLO/SCAN/GET/SET/FORCE/
# UNFORCE/RESET/SHUTDOWN, lifecycle e fault handling) -- roda contra o driver real `hello`
# (plc_worker_driver_hello, ja compilado acima, mesmo binario que F9.2 prova como processo
# standalone) e contra `plc_misbehaving_worker` pra exercitar os caminhos de falha. Nenhum dos
# dois depende do binario STruCpp vendorizado nem de um compilador C++ externo -- por isso
# hermetic, ao contrario de plc_compiler/plc_runtime_hang (abaixo).
add_executable(plc_runtime_test
    test/core/plc/PlcRuntimeTest.cpp
    src/plc/PlcRuntime.cpp
    src/trace/CausalTrace.cpp
)
target_include_directories(plc_runtime_test PRIVATE include src)
add_dependencies(plc_runtime_test plc_worker_driver_hello plc_misbehaving_worker plc_sandbox_probe_worker)
target_compile_definitions(plc_runtime_test PRIVATE
    LASECSIMUL_TEST_PLC_WORKER_HELLO_BINARY="$<TARGET_FILE:plc_worker_driver_hello>"
    LASECSIMUL_TEST_PLC_MISBEHAVING_WORKER_BINARY="$<TARGET_FILE:plc_misbehaving_worker>"
    LASECSIMUL_TEST_PLC_SANDBOX_PROBE_BINARY="$<TARGET_FILE:plc_sandbox_probe_worker>"
    LASECSIMUL_TEST_PLC_SANDBOX_SENTINEL="${PLC_SANDBOX_SENTINEL_PATH}"
)
if(WIN32)
    target_link_libraries(plc_runtime_test PRIVATE ws2_32)
endif()
add_test(NAME plc_runtime COMMAND plc_runtime_test)
set_tests_properties(plc_runtime PROPERTIES TIMEOUT 60 SKIP_REGULAR_EXPRESSION "PULADO:")

# F9.4 (complemento): a mesma garantia de timeout-sem-derrubar-o-Core, mas contra um PROGRAM ST de
# verdade preso em WHILE TRUE (fixtures/hang.st) em vez do double escrito a mao -- depende do
# binario STruCpp vendorizado + toolchain C++ real, por isso external-plc (pula, nao falha, se
# ausente), mesmo padrao de plc_compiler.
add_executable(plc_runtime_hang_test
    test/core/plc/PlcRuntimeHangTest.cpp
    src/plc/PlcCompiler.cpp
    src/plc/PlcInterfaceParser.cpp
    src/plc/PlcDriverCodegen.cpp
    src/plc/PlcScanSession.cpp
    src/plc/PlcRuntime.cpp
    src/trace/CausalTrace.cpp
)
target_include_directories(plc_runtime_hang_test PRIVATE include src src/plc/runtime/include)
target_compile_definitions(plc_runtime_hang_test PRIVATE
    LASECSIMUL_TEST_STRUCPP_BINARY="${LASECSIMUL_STRUCPP_TEST_BINARY}"
    LASECSIMUL_TEST_PLC_RUNTIME_INCLUDE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/src/plc/runtime/include"
    LASECSIMUL_TEST_PLC_SRC_DIR="${CMAKE_CURRENT_SOURCE_DIR}/src/plc"
    LASECSIMUL_TEST_PLC_HANG_FIXTURE_ST="${CMAKE_CURRENT_SOURCE_DIR}/test/core/plc/fixtures/hang.st"
)
add_test(NAME plc_runtime_hang COMMAND plc_runtime_hang_test)
set_tests_properties(plc_runtime_hang PROPERTIES TIMEOUT 60 SKIP_REGULAR_EXPRESSION "PULADO:")

# F9.5: integracao ponta a ponta PlcComponent/PlcPlan/SimulationSession/Scheduler -- Scheduler
# event(T) -> InputLatch -> PlcRuntime::scan(T) -> OutputCommit -> propagacao normal via Signal
# Engine, pausa, fault isolation, orphan de binding, multiplas instancias. Usa ${TEST_COMMON_SOURCES}
# (SimulationSession.cpp completo) + os mesmos workers reais/double de F9.4 -- hermetic, sem
# dependencia do binario STruCpp vendorizado.
add_executable(plc_session_integration_test
    test/core/plc/PlcSessionIntegrationTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(plc_session_integration_test PRIVATE include src)
target_link_libraries(plc_session_integration_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(plc_session_integration_test PRIVATE dl)
endif()
add_dependencies(plc_session_integration_test plc_worker_driver_hello plc_misbehaving_worker)
target_compile_definitions(plc_session_integration_test PRIVATE
    LASECSIMUL_TEST_PLC_WORKER_HELLO_BINARY="$<TARGET_FILE:plc_worker_driver_hello>"
    LASECSIMUL_TEST_PLC_MISBEHAVING_WORKER_BINARY="$<TARGET_FILE:plc_misbehaving_worker>"
)
add_test(NAME plc_session_integration COMMAND plc_session_integration_test)
set_tests_properties(plc_session_integration PROPERTIES
    TIMEOUT 60
    SKIP_REGULAR_EXPRESSION "PULADO:"
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}/.."
)

add_executable(industrial_protocols_test
    test/core/protocols/IndustrialProtocolsTest.cpp
    src/protocols/IndustrialProtocols.cpp
    src/simulation/Scheduler.cpp
)
target_include_directories(industrial_protocols_test PRIVATE include src)
add_test(NAME industrial_protocols COMMAND industrial_protocols_test)

add_executable(hart_engine_test
    test/core/protocols/HartEngineTest.cpp
    src/protocols/HartEngine.cpp
    src/protocols/HartReferenceCatalog.cpp
    src/protocols/HartCommandProgram.cpp
    src/protocols/HartCommandJson.cpp
    src/protocols/HartCommandClassification.cpp
    src/protocols/HartTypeCodec.cpp
    src/protocols/HartTransport.cpp
    src/protocols/HartLcd.cpp
    src/protocols/HartCommunicationComponent.cpp
    src/protocols/HartPhysicalLayer.cpp
    src/protocols/HartModemComponent.cpp
    src/protocols/HostSerialPort.cpp
    src/protocols/VirtualSerialPort.cpp
    src/protocols/HostUdpSocket.cpp
    src/simulation/SignalEngine.cpp
    ${SIGNAL_LIBRARY_SOURCES}
    src/simulation/Scheduler.cpp
)
target_include_directories(hart_engine_test PRIVATE include src)
target_link_libraries(hart_engine_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
add_test(NAME hart_engine COMMAND hart_engine_test)

# Porta serial virtual sem driver (pseudoterminais), a versao Linux/macOS do par com0com.
if(NOT WIN32)
    add_executable(virtual_serial_port_test
        test/core/protocols/VirtualSerialPortTest.cpp
        src/protocols/HostSerialPort.cpp
        src/protocols/VirtualSerialPort.cpp
    )
    target_include_directories(virtual_serial_port_test PRIVATE include src)
    add_test(NAME virtual_serial_port COMMAND virtual_serial_port_test)
    set_tests_properties(virtual_serial_port PROPERTIES TIMEOUT 60)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Gateway do modo de rede lab-router no Linux (no Windows: packaging/windows-network-gateway).
    add_executable(lab_gateway_test test/core/network/LabGatewayTest.cpp src/network/LabGateway.cpp src/network/SoftApNetworks.cpp)
    target_include_directories(lab_gateway_test PRIVATE include src)
    add_test(NAME lab_gateway COMMAND lab_gateway_test)
    set_tests_properties(lab_gateway PROPERTIES TIMEOUT 60)
endif()

# softAP do gateway do Linux (network/SoftApNetworks): so' decide o que vai para onde, sem sockets; roda em todo sistema.
add_executable(softap_networks_test test/core/network/SoftApNetworksTest.cpp src/network/SoftApNetworks.cpp)
target_include_directories(softap_networks_test PRIVATE include src)
add_test(NAME softap_networks COMMAND softap_networks_test)
set_tests_properties(softap_networks PROPERTIES TIMEOUT 60)

# LD301 reference audit: identity/state/command tests plus a replay of the
# real HART capture (ld301/, copied as a fixture) through the physical-frame
# transport. See docs/ld301-audit.md.
add_executable(hart_ld301_test
    test/core/protocols/HartLd301Test.cpp
    src/protocols/HartEngine.cpp
    src/protocols/HartReferenceCatalog.cpp
    src/protocols/HartCommandProgram.cpp
    src/protocols/HartCommandJson.cpp
    src/protocols/HartCommandClassification.cpp
    src/protocols/HartTypeCodec.cpp
    src/protocols/HartTransport.cpp
    src/protocols/HartLcd.cpp
    src/protocols/HartCommunicationComponent.cpp
    src/protocols/HartPhysicalLayer.cpp
    src/protocols/HartModemComponent.cpp
    src/protocols/HostSerialPort.cpp
    src/protocols/VirtualSerialPort.cpp
    src/protocols/HostUdpSocket.cpp
    src/simulation/SignalEngine.cpp
    ${SIGNAL_LIBRARY_SOURCES}
    src/simulation/Scheduler.cpp
)
target_include_directories(hart_ld301_test PRIVATE include src)
target_link_libraries(hart_ld301_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(hart_ld301_test PRIVATE
    LASECSIMUL_TEST_LD301_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_capture.txt"
    LASECSIMUL_TEST_LD301_CMD129_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_cmd129_flange.txt"
    LASECSIMUL_TEST_LD301_CMD129_DIAPHRAGM_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_cmd129_diaphragm.txt"
    LASECSIMUL_TEST_LD301_CMD129_FILL_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_cmd129_fillfluid.txt"
    LASECSIMUL_TEST_LD301_CMD129_SEAL_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_cmd129_seal.txt"
    LASECSIMUL_TEST_LD301_CMD165_DISPLAY_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_cmd165_display_first.txt"
    LASECSIMUL_TEST_LD301_CMD165_OUTPUT_PERCENT_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_cmd165_display_output_percent.txt"
    LASECSIMUL_TEST_LD301_CMD165_PRESSURE_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_cmd165_display_pressure.txt"
    LASECSIMUL_TEST_LD301_CMD165_PV_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_cmd165_display_pv.txt"
    LASECSIMUL_TEST_LD301_CMD165_NONE_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_cmd165_display_none.txt"
    LASECSIMUL_TEST_LD301_TABLE_Y2_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_table_y2.txt"
    LASECSIMUL_TEST_LD301_TABLE_POINTS5_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_table_points5.txt"
    LASECSIMUL_TEST_LD301_CHARACTERIZATION_ON_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_characterization_on.txt"
    LASECSIMUL_TEST_LD301_CHARACTERIZATION_OFF_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_characterization_off.txt"
    LASECSIMUL_TEST_LD301_FUNCTION_SQRT_READBACK_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_function_sqrt_readback.txt"
    LASECSIMUL_TEST_LD301_FUNCTION_SQRT_WRITE_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_function_sqrt_write.txt"
    LASECSIMUL_TEST_LD301_SQRT_BUMPLESS_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_sqrt_bumpless_write.txt"
    LASECSIMUL_TEST_LD301_USER_UNIT_OFF_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_user_unit_off.txt"
    LASECSIMUL_TEST_LD301_USER_UNIT_ON_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_user_unit_on.txt"
    LASECSIMUL_TEST_LD301_TOTALIZATION_MAXFLOW_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_totalization_maxflow99.txt"
    LASECSIMUL_TEST_LD301_TOTALIZATION_FACTOR_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_totalization_factor2.txt"
    LASECSIMUL_TEST_LD301_TOTALIZATION_MODE_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_totalization_mode_on.txt"
    LASECSIMUL_TEST_LD301_TOTALIZATION_MODE_OFF_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/ld301_totalization_mode_off.txt"
    LASECSIMUL_TEST_LD301_SUBCIRCUIT="${CMAKE_CURRENT_SOURCE_DIR}/../subcircuits/hart_smar_ld301.lssubcircuit")
add_test(NAME hart_ld301 COMMAND hart_ld301_test)

# TT301 reference audit: the subcircuit subcircuits/hart_smar_tt301 (standard
# HART device + TT301 data) against the real capture in trm/tt301 (fixture).
# See docs/tt301-audit.md.
add_executable(hart_tt301_test
    test/core/protocols/HartTt301Test.cpp
    src/protocols/HartEngine.cpp
    src/protocols/HartReferenceCatalog.cpp
    src/protocols/HartCommandProgram.cpp
    src/protocols/HartCommandJson.cpp
    src/protocols/HartCommandClassification.cpp
    src/protocols/HartTypeCodec.cpp
    src/protocols/HartTransport.cpp
    src/protocols/HartLcd.cpp
    src/protocols/HartCommunicationComponent.cpp
    src/protocols/HartPhysicalLayer.cpp
    src/protocols/HartModemComponent.cpp
    src/protocols/HostSerialPort.cpp
    src/protocols/VirtualSerialPort.cpp
    src/protocols/HostUdpSocket.cpp
    src/simulation/SignalEngine.cpp
    ${SIGNAL_LIBRARY_SOURCES}
    src/simulation/Scheduler.cpp
)
target_include_directories(hart_tt301_test PRIVATE include src)
target_link_libraries(hart_tt301_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(hart_tt301_test PRIVATE
    LASECSIMUL_TEST_TT301_CAPTURE="${CMAKE_CURRENT_SOURCE_DIR}/test/core/protocols/fixtures/tt301_capture.txt"
    LASECSIMUL_TEST_TT301_SUBCIRCUIT="${CMAKE_CURRENT_SOURCE_DIR}/../subcircuits/hart_smar_tt301.lssubcircuit")
add_test(NAME hart_tt301 COMMAND hart_tt301_test)

# Camada fisica HART (Bell 202 FSK): transmissor, receptor e recorte de quadros.
add_executable(hart_physical_layer_test
    test/core/protocols/HartPhysicalLayerTest.cpp
    src/protocols/HartPhysicalLayer.cpp
)
target_include_directories(hart_physical_layer_test PRIVATE include src)
add_test(NAME hart_physical_layer COMMAND hart_physical_layer_test)

# Serves the HART device of the LD301 subcircuit on a Windows COM port
# (PACTware or scripts/ld301_serial_check.py on the other end of com0com).
if(WIN32)
    add_executable(hart_ld301_serial_bridge
        tools/hart_ld301_serial_bridge.cpp
        ${TEST_COMMON_SOURCES}
    )
    target_include_directories(hart_ld301_serial_bridge PRIVATE include src)
    target_link_libraries(hart_ld301_serial_bridge PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
    target_compile_definitions(hart_ld301_serial_bridge PRIVATE
        LASECSIMUL_LD301_SUBCIRCUIT="${CMAKE_CURRENT_SOURCE_DIR}/../subcircuits/hart_smar_ld301.lssubcircuit")
endif()

set_tests_properties(python_session PROPERTIES TIMEOUT 30 SKIP_REGULAR_EXPRESSION "PULADO:")
if(Python3_Interpreter_FOUND)
    set_tests_properties(python_session PROPERTIES ENVIRONMENT "LASECSIMUL_PYTHON=${Python3_EXECUTABLE}")
endif()

add_executable(signal_bridge_test
    test/core/simulation/SignalBridgeTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(signal_bridge_test PRIVATE include src)
target_link_libraries(signal_bridge_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(signal_bridge_test PRIVATE dl)
endif()
add_test(NAME signal_bridge COMMAND signal_bridge_test)

add_executable(process_subcircuit_test
    test/core/simulation/ProcessSubcircuitTest.cpp
    src/simulation/SignalEngine.cpp
    ${SIGNAL_LIBRARY_SOURCES}
    src/simulation/ProcessSubcircuitCompiler.cpp
    src/registry/SubcircuitRegistry.cpp
)
target_include_directories(process_subcircuit_test PRIVATE include src)
target_link_libraries(process_subcircuit_test PRIVATE nlohmann_json::nlohmann_json)
target_compile_definitions(process_subcircuit_test PRIVATE PROCESS_LIBRARY_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../subcircuits")
add_test(NAME process_subcircuit COMMAND process_subcircuit_test)

add_executable(simulation_plan_session_test
    test/core/simulation/SimulationPlanSessionTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(simulation_plan_session_test PRIVATE include src)
target_link_libraries(simulation_plan_session_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(simulation_plan_session_test PRIVATE dl)
endif()
add_test(NAME simulation_plan_session COMMAND simulation_plan_session_test)

add_executable(session_execution_identity_test
    test/core/session/SessionExecutionIdentityTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(session_execution_identity_test PRIVATE include src)
target_link_libraries(session_execution_identity_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(session_execution_identity_test PRIVATE dl)
endif()
add_test(NAME session_execution_identity COMMAND session_execution_identity_test)

add_executable(causal_trace_test
    test/core/simulation/CausalTraceTest.cpp
    src/trace/CausalTrace.cpp
)
target_include_directories(causal_trace_test PRIVATE include)
add_test(NAME causal_trace_off COMMAND causal_trace_test off)
add_test(NAME causal_trace_counters COMMAND causal_trace_test counters)
add_test(NAME causal_trace_detailed COMMAND causal_trace_test detailed)

add_executable(dense_hot_path_test
    test/core/simulation/DenseHotPathTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(dense_hot_path_test PRIVATE include src)
target_link_libraries(dense_hot_path_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(dense_hot_path_test PRIVATE dl)
endif()
add_test(NAME dense_hot_path COMMAND dense_hot_path_test)

# Teste de divisor de tensão (existente)
add_executable(voltage_divider_test
    test/voltage_divider_test.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(voltage_divider_test PRIVATE include src)
target_link_libraries(voltage_divider_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(voltage_divider_test PRIVATE dl)
endif()
add_test(NAME voltage_divider COMMAND voltage_divider_test)

# Reaproveitamento de CircuitGroup entre rebuilds de topologia (.spec seção 25.5)
add_executable(circuit_group_reuse_test
    test/circuit_group_reuse_test.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(circuit_group_reuse_test PRIVATE include src)
target_link_libraries(circuit_group_reuse_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(circuit_group_reuse_test PRIVATE dl)
endif()
add_test(NAME circuit_group_reuse COMMAND circuit_group_reuse_test)

# Pinos eletricamente independentes (MCU, analisador lógico): um grupo por rede, mesma solução
add_executable(independent_pins_test
    test/independent_pins_test.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(independent_pins_test PRIVATE include src)
target_link_libraries(independent_pins_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(independent_pins_test PRIVATE dl)
endif()
add_test(NAME independent_pins COMMAND independent_pins_test)
# O mesmo teste com o terra de volta à matriz (1e9 S): as duas formas têm de dar a mesma solução.
add_test(NAME independent_pins_ground_in_matrix COMMAND independent_pins_test)
set_tests_properties(independent_pins_ground_in_matrix PROPERTIES ENVIRONMENT "LASECSIMUL_GROUND_REFERENCE=0")

# Primeiro componente não linear real (Épico H do roadmap de pendências)
add_executable(diode_test
    test/diode_test.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(diode_test PRIVATE include src)
target_link_libraries(diode_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(diode_test PRIVATE dl)
endif()
add_test(NAME diode COMMAND diode_test)

# Ruptura reversa (zener) e LED reaproveitando a mesma classe Diode (Convergência não-linear real)
add_executable(zener_led_test
    test/zener_led_test.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(zener_led_test PRIVATE include src)
target_link_libraries(zener_led_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(zener_led_test PRIVATE dl)
endif()
add_test(NAME zener_led COMMAND zener_led_test)

# Regressão dos 11 componentes eletricamente inertes achados na auditoria "pente fino" 2026-07-08
add_executable(inert_components_fix_test
    test/inert_components_fix_test.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(inert_components_fix_test PRIVATE include src)
target_link_libraries(inert_components_fix_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(inert_components_fix_test PRIVATE dl)
endif()
add_test(NAME inert_components_fix COMMAND inert_components_fix_test)

# "Pause at state change" do Probe -- achado de auditoria de UI 2026-07-09
add_executable(probe_pause_on_change_test
    test/probe_pause_on_change_test.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(probe_pause_on_change_test PRIVATE include src)
target_link_libraries(probe_pause_on_change_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(probe_pause_on_change_test PRIVATE dl)
endif()
add_test(NAME probe_pause_on_change COMMAND probe_pause_on_change_test)

# Subcircuitos (Épico F do roadmap de pendências)
add_executable(subcircuit_test
    test/subcircuit_test.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(subcircuit_test PRIVATE include src)
target_link_libraries(subcircuit_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(subcircuit_test PRIVATE dl)
endif()
add_test(NAME subcircuit COMMAND subcircuit_test)

# Fronteira de `.lssubcircuit` pro dominio Signal Graph (item 6/16g do gate de materializacao de
# portas Signal Graph, HART Device Engine v2 FEAT-013) -- generico, via `connectors.signal_tunnel`
# + `SubcircuitExpansionResult::exposedSignalPins`, SEPARADO da fronteira eletrica existente
# (`connectors.tunnel`/`exposedPins`, ver subcircuit_test.cpp acima).
add_executable(signal_graph_subcircuit_boundary_test
    test/core/session/SignalGraphSubcircuitBoundaryTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(signal_graph_subcircuit_boundary_test PRIVATE include src)
target_link_libraries(signal_graph_subcircuit_boundary_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(signal_graph_subcircuit_boundary_test PRIVATE dl)
endif()
add_test(NAME signal_graph_subcircuit_boundary COMMAND signal_graph_subcircuit_boundary_test)

# Blocos `control.*` (biblioteca Ctrl/TDPS) no caminho de execucao REAL: `addSubcircuitInstance`
# sobre os manifestos de `subcircuits/`, nao `ProcessSubcircuitCompiler` isolado.
add_executable(control_block_subcircuit_test
    test/core/session/ControlBlockSubcircuitTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(control_block_subcircuit_test PRIVATE include src)
target_link_libraries(control_block_subcircuit_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(control_block_subcircuit_test PRIVATE SUBCIRCUIT_LIBRARY_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../subcircuits")
if(NOT WIN32)
    target_link_libraries(control_block_subcircuit_test PRIVATE dl)
endif()
add_test(NAME control_block_subcircuit COMMAND control_block_subcircuit_test)

# Blocos `sl.*` (biblioteca equivalente ao Simulink, docs/66) pela API real da sessao.
add_executable(library_block_session_test
    test/core/session/LibraryBlockSessionTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(library_block_session_test PRIVATE include src)
target_link_libraries(library_block_session_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(library_block_session_test PRIVATE PORT_VECTORS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../test/fixtures/block-library")
if(NOT WIN32)
    target_link_libraries(library_block_session_test PRIVATE dl)
endif()
add_test(NAME library_block_session COMMAND library_block_session_test)

# Biblioteca de blocos equivalente ao Simulink (docs/66), um teste por familia (dono unico).
# Continuous e Discrete (exceto PID).
add_executable(library_continuous_discrete_test
    test/core/library/ContinuousDiscreteBlocksTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(library_continuous_discrete_test PRIVATE include src test/core)
target_link_libraries(library_continuous_discrete_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(library_continuous_discrete_test PRIVATE dl)
endif()
add_test(NAME library_continuous_discrete COMMAND library_continuous_discrete_test)
# PID Controller, PID Controller (2DOF) e variantes discretas.
add_executable(library_pid_test
    test/core/library/PidBlocksTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(library_pid_test PRIVATE include src test/core)
target_link_libraries(library_pid_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(library_pid_test PRIVATE dl)
endif()
add_test(NAME library_pid COMMAND library_pid_test)
# Discontinuities, Logic and Bit Operations, Lookup Tables.
add_executable(library_discontinuity_logic_lookup_test
    test/core/library/DiscontinuityLogicLookupBlocksTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(library_discontinuity_logic_lookup_test PRIVATE include src test/core)
target_link_libraries(library_discontinuity_logic_lookup_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(library_discontinuity_logic_lookup_test PRIVATE dl)
endif()
add_test(NAME library_discontinuity_logic_lookup COMMAND library_discontinuity_logic_lookup_test)
# Sources, Sinks e Math Operations.
add_executable(library_sources_math_test
    test/core/library/SourcesMathBlocksTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(library_sources_math_test PRIVATE include src test/core)
target_link_libraries(library_sources_math_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(library_sources_math_test PRIVATE dl)
endif()
add_test(NAME library_sources_math COMMAND library_sources_math_test)
# Signal Routing e Signal Attributes.
add_executable(library_routing_attributes_test
    test/core/library/RoutingAttributesBlocksTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(library_routing_attributes_test PRIVATE include src test/core)
target_link_libraries(library_routing_attributes_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(library_routing_attributes_test PRIVATE dl)
endif()
add_test(NAME library_routing_attributes COMMAND library_routing_attributes_test)

# Túnel de domínio duplo (connectors.tunnel serve elétrico E Signal Graph pela mesma instância).
add_executable(dual_domain_tunnel_test
    test/core/session/DualDomainTunnelTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(dual_domain_tunnel_test PRIVATE include src)
target_link_libraries(dual_domain_tunnel_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(dual_domain_tunnel_test PRIVATE dl)
endif()
add_test(NAME dual_domain_tunnel COMMAND dual_domain_tunnel_test)

# Conversores MNA<->Signal (bridges.*): já existiam completos no Core, nunca alcançáveis por fio
# comum nem visíveis na paleta -- mesmo padrão do bug do TDPS.
add_executable(electrical_signal_bridge_live_test
    test/core/session/ElectricalSignalBridgeLiveTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(electrical_signal_bridge_live_test PRIVATE include src)
target_link_libraries(electrical_signal_bridge_live_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(electrical_signal_bridge_live_test PRIVATE dl)
endif()
add_test(NAME electrical_signal_bridge_live COMMAND electrical_signal_bridge_live_test)

# ADC/DAC (logic.adc/logic.dac): barramento digital de 8 bits literal (1 pino analógico + 8 pinos
# digitais independentes), réplica do encapsulamento/fiação do ADC/DAC real do SimulIDE.
add_executable(adc_dac_bus_test
    test/core/session/AdcDacBusTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(adc_dac_bus_test PRIVATE include src)
target_link_libraries(adc_dac_bus_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(adc_dac_bus_test PRIVATE dl)
endif()
add_test(NAME adc_dac_bus COMMAND adc_dac_bus_test)

# HART pelo fio do 4-20 mA, ponta a ponta numa SimulationSession: fonte, resistor, modem HART em
# serie e o LD301; o pedido e a resposta so existem como FSK no circuito.
add_executable(hart_wire_loop_test
    test/core/protocols/HartWireLoopTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(hart_wire_loop_test PRIVATE include src)
target_link_libraries(hart_wire_loop_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(hart_wire_loop_test PRIVATE
    LASECSIMUL_TEST_LD301_SUBCIRCUIT="${CMAKE_CURRENT_SOURCE_DIR}/../subcircuits/hart_smar_ld301.lssubcircuit")
if(NOT WIN32)
    target_link_libraries(hart_wire_loop_test PRIVATE dl)
endif()
add_test(NAME hart_wire_loop COMMAND hart_wire_loop_test)

# Componentes "Fontes"/"Medidores" portados do SimulIDE
add_executable(simulide_sources_meters_test
    test/simulide_sources_meters_test.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(simulide_sources_meters_test PRIVATE include src)
target_link_libraries(simulide_sources_meters_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(simulide_sources_meters_test PRIVATE dl)
endif()
add_test(NAME simulide_sources_meters COMMAND simulide_sources_meters_test)

# Voltímetro built-in: alta impedância, leitura V(+)−V(−), getState() = 1 double
add_executable(voltmeter_test
    test/voltmeter_test.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(voltmeter_test PRIVATE include src)
target_link_libraries(voltmeter_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(voltmeter_test PRIVATE dl)
endif()
add_test(NAME voltmeter COMMAND voltmeter_test)

# Teste de remoção de componente (mvp-limitacoes.md: remoção de instância no Core)
add_executable(component_removal_test
    test/component_removal_test.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(component_removal_test PRIVATE include src)
target_link_libraries(component_removal_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(component_removal_test PRIVATE dl)
endif()
add_test(NAME component_removal COMMAND component_removal_test)

# Testes do Agente 05: Netlist e UnionFind
add_executable(netlist_test ../test/core/simulation/NetlistTest.cpp)
target_include_directories(netlist_test PRIVATE include src)
target_link_libraries(netlist_test PRIVATE Eigen3::Eigen)
add_test(NAME netlist COMMAND netlist_test)

add_executable(union_find_test ../test/core/simulation/UnionFindTest.cpp)
target_include_directories(union_find_test PRIVATE include src)
add_test(NAME union_find COMMAND union_find_test)

# Testes do Agente 06: Scheduler e SparseSet
add_executable(scheduler_test ../test/core/simulation/SchedulerTest.cpp src/simulation/Scheduler.cpp)
add_executable(scheduler_owner_retention_test test/core/simulation/SchedulerOwnerRetentionTest.cpp src/simulation/Scheduler.cpp)
target_include_directories(scheduler_owner_retention_test PRIVATE include src)
add_test(NAME scheduler_owner_retention COMMAND scheduler_owner_retention_test)
add_executable(scheduler_access_interrupt_test test/core/simulation/SchedulerAccessInterruptTest.cpp src/simulation/Scheduler.cpp)
target_include_directories(scheduler_access_interrupt_test PRIVATE include src)
add_test(NAME scheduler_access_interrupt COMMAND scheduler_access_interrupt_test)
set_tests_properties(scheduler_access_interrupt PROPERTIES TIMEOUT 30)
add_executable(scheduler_accepted_commit_test test/core/simulation/SchedulerAcceptedCommitTest.cpp src/simulation/Scheduler.cpp)
target_include_directories(scheduler_accepted_commit_test PRIVATE include src)
add_test(NAME scheduler_accepted_commit COMMAND scheduler_accepted_commit_test)
set_tests_properties(scheduler_accepted_commit PROPERTIES TIMEOUT 30)
add_executable(scheduler_input_domain_test test/core/simulation/SchedulerInputDomainTest.cpp src/simulation/Scheduler.cpp)
target_include_directories(scheduler_input_domain_test PRIVATE include src)
add_test(NAME scheduler_input_domain COMMAND scheduler_input_domain_test)
set_tests_properties(scheduler_input_domain PROPERTIES TIMEOUT 30)
add_executable(scheduler_borrowed_access_test test/core/simulation/SchedulerBorrowedAccessTest.cpp src/simulation/Scheduler.cpp)
target_include_directories(scheduler_borrowed_access_test PRIVATE include src)
add_test(NAME scheduler_borrowed_access COMMAND scheduler_borrowed_access_test)
set_tests_properties(scheduler_borrowed_access PROPERTIES TIMEOUT 30)
add_executable(command_queue_input_test test/core/simulation/CommandQueueInputTest.cpp src/simulation/Scheduler.cpp)
target_include_directories(command_queue_input_test PRIVATE include src)
add_test(NAME command_queue_input COMMAND command_queue_input_test)
set_tests_properties(command_queue_input PROPERTIES TIMEOUT 30)
add_executable(scheduler_prepared_inputs_test test/core/simulation/SchedulerPreparedInputsTest.cpp src/simulation/Scheduler.cpp)
  add_executable(scheduler_before_event_test test/core/simulation/SchedulerBeforeEventTest.cpp src/simulation/Scheduler.cpp)
  target_include_directories(scheduler_before_event_test PRIVATE include src)
  add_test(NAME scheduler_before_event COMMAND scheduler_before_event_test)
  set_tests_properties(scheduler_before_event PROPERTIES TIMEOUT 30)
target_include_directories(scheduler_prepared_inputs_test PRIVATE include src)
add_test(NAME scheduler_prepared_inputs COMMAND scheduler_prepared_inputs_test)
set_tests_properties(scheduler_prepared_inputs PROPERTIES TIMEOUT 30)
add_executable(clock_restart_test test/core/simulation/ClockRestartTest.cpp src/simulation/Scheduler.cpp)
target_include_directories(clock_restart_test PRIVATE include src)
add_test(NAME clock_restart COMMAND clock_restart_test)
target_include_directories(scheduler_test PRIVATE include src)
add_test(NAME scheduler COMMAND scheduler_test)

add_executable(sparse_set_test ../test/core/simulation/SparseSetTest.cpp)
target_include_directories(sparse_set_test PRIVATE include src)
add_test(NAME sparse_set COMMAND sparse_set_test)

# Plugins reais usados pelos testes: o artefato que build-devices.js/build-mcu-adapters.js geram nesta plataforma.
if(WIN32)
    set(EXAMPLE_BLINKER_ARTIFACT "${CMAKE_CURRENT_SOURCE_DIR}/../devices/example-blinker/build/win-x64/device.dll")
elseif(APPLE)
    set(EXAMPLE_BLINKER_ARTIFACT "${CMAKE_CURRENT_SOURCE_DIR}/../devices/example-blinker/build/macos-universal/device.dylib")
else()
    set(EXAMPLE_BLINKER_ARTIFACT "${CMAKE_CURRENT_SOURCE_DIR}/../devices/example-blinker/build/linux-x64/device.so")
endif()
if(WIN32)
    set(ESP32_ADAPTER_ARTIFACT "${CMAKE_CURRENT_SOURCE_DIR}/../mcu-adapters/espressif-esp32/build/win-x64/adapter.dll")
elseif(APPLE)
    set(ESP32_ADAPTER_ARTIFACT "${CMAKE_CURRENT_SOURCE_DIR}/../mcu-adapters/espressif-esp32/build/macos-universal/adapter.dylib")
else()
    set(ESP32_ADAPTER_ARTIFACT "${CMAKE_CURRENT_SOURCE_DIR}/../mcu-adapters/espressif-esp32/build/linux-x64/adapter.so")
endif()
# O mesmo caminho para os outros chips da familia (mcu-adapters/espressif-*).
string(REPLACE "espressif-esp32/" "espressif-esp32s3/" ESP32S3_ADAPTER_ARTIFACT "${ESP32_ADAPTER_ARTIFACT}")

# Teste de bootstrap do Core (agente 04)
add_executable(core_bootstrap_test
    test/core/CoreBootstrapTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(core_bootstrap_test PRIVATE include src)
target_link_libraries(core_bootstrap_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(core_bootstrap_test PRIVATE
    DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/test/fixtures/bootstrap-test-library.json"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
    REAL_MCU_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../mcu-adapters/library.json"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
)
if(NOT WIN32)
    target_link_libraries(core_bootstrap_test PRIVATE dl pthread)
else()
    target_compile_definitions(core_bootstrap_test PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
add_test(NAME core_bootstrap COMMAND core_bootstrap_test)
add_test(NAME series_flow_ipc COMMAND core_bootstrap_test --lossless-series)
set_tests_properties(series_flow_ipc PROPERTIES TIMEOUT 60 LABELS "hermetic")

# Testes do Agente 07: MNA, grupos e cache de stamps
add_executable(circuit_group_test
    test/core/simulation/CircuitGroupTest.cpp
)
target_include_directories(circuit_group_test PRIVATE include src)
target_link_libraries(circuit_group_test PRIVATE Eigen3::Eigen)
add_test(NAME circuit_group COMMAND circuit_group_test)
add_executable(circuit_gauge_equivalence_test
    test/core/simulation/CircuitGaugeEquivalenceTest.cpp
)
target_include_directories(circuit_gauge_equivalence_test PRIVATE include src)
target_link_libraries(circuit_gauge_equivalence_test PRIVATE Eigen3::Eigen)
add_test(NAME circuit_gauge_equivalence COMMAND circuit_gauge_equivalence_test)
add_executable(opamp_group_conditioning_test
    test/core/simulation/OpAmpGroupConditioningTest.cpp
)
target_include_directories(opamp_group_conditioning_test PRIVATE include src)
target_link_libraries(opamp_group_conditioning_test PRIVATE Eigen3::Eigen)
add_test(NAME opamp_group_conditioning COMMAND opamp_group_conditioning_test)

# Passo 1 do plano FPGA/VHDL (.claude/plans/golden-puzzling-quasar.md): LogicValue isolado.
add_executable(logic_value_test
    test/core/fpga/LogicValueTest.cpp
)
target_include_directories(logic_value_test PRIVATE include src)
add_test(NAME logic_value COMMAND logic_value_test)

# Passo 2 do plano FPGA/VHDL: GhdlArenaBridge sintetico (sem GHDL real).
add_executable(ghdl_arena_bridge_test
    test/core/fpga/GhdlArenaBridgeTest.cpp
    src/fpga/GhdlArenaBridge.cpp
)
target_include_directories(ghdl_arena_bridge_test PRIVATE include src)
add_test(NAME ghdl_arena_bridge COMMAND ghdl_arena_bridge_test)

# Passo 3 do plano FPGA/VHDL: GhdlProcessManager (fake self-spawn, sem GHDL real).
add_executable(ghdl_process_manager_test
    test/core/fpga/GhdlProcessManagerTest.cpp
    src/fpga/GhdlProcessManager.cpp
)
target_include_directories(ghdl_process_manager_test PRIVATE include src)
add_test(NAME ghdl_process_manager COMMAND ghdl_process_manager_test)

# Passo 4 do plano FPGA/VHDL: ponta a ponta contra GHDL real + modulo VPI real (auto-pula se
# `ghdl` nao estiver no PATH ou `npm run build:fpga-vpi` nao tiver rodado -- mesma convencao de
# McuControllerRealQemuTest).
add_executable(ghdl_lockstep_real_ghdl_test
    test/core/fpga/GhdlLockstepRealGhdlTest.cpp
    src/fpga/GhdlProcessManager.cpp
    src/fpga/GhdlArenaBridge.cpp
)
target_include_directories(ghdl_lockstep_real_ghdl_test PRIVATE include src)
add_test(NAME ghdl_lockstep_real_ghdl COMMAND ghdl_lockstep_real_ghdl_test)

# Passo 5 do plano FPGA/VHDL: FpgaPortMapper isolado.
add_executable(fpga_port_mapper_test
    test/core/fpga/FpgaPortMapperTest.cpp
    src/fpga/FpgaPortMapper.cpp
)
target_include_directories(fpga_port_mapper_test PRIVATE include src)
add_test(NAME fpga_port_mapper COMMAND fpga_port_mapper_test)

# Passo 5 do plano FPGA/VHDL: GhdlBackend (compile+cache+run) contra GHDL real -- auto-pula se
# `ghdl` nao estiver no PATH ou `npm run build:fpga-vpi` nao tiver rodado.
add_executable(ghdl_backend_real_ghdl_test
    test/core/fpga/GhdlBackendRealGhdlTest.cpp
    src/fpga/GhdlBackend.cpp
    src/fpga/GhdlProcessManager.cpp
    src/fpga/GhdlArenaBridge.cpp
    src/fpga/FpgaPortMapper.cpp
)
target_include_directories(ghdl_backend_real_ghdl_test PRIVATE include src)
add_test(NAME ghdl_backend_real_ghdl COMMAND ghdl_backend_real_ghdl_test)

# Passo 5 do plano FPGA/VHDL: FpgaComponent + SimulationSession/Scheduler reais + GHDL real --
# Casos A (combinacional) e B (sequencial/clock real) do plano. Auto-pula como os demais.
add_executable(fpga_component_real_ghdl_test
    test/core/fpga/FpgaComponentRealGhdlTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(fpga_component_real_ghdl_test PRIVATE include src)
add_dependencies(fpga_component_real_ghdl_test plc_worker_driver_hello)
target_compile_definitions(fpga_component_real_ghdl_test PRIVATE
    LASECSIMUL_TEST_PLC_WORKER_HELLO_BINARY="$<TARGET_FILE:plc_worker_driver_hello>"
)
target_link_libraries(fpga_component_real_ghdl_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(fpga_component_real_ghdl_test PRIVATE dl)
endif()
add_test(NAME fpga_component_real_ghdl COMMAND fpga_component_real_ghdl_test)

add_executable(mna_solver_test
    test/core/simulation/MnaSolverTest.cpp
    src/resources/ResourceGovernor.cpp
)
target_include_directories(mna_solver_test PRIVATE include src)
target_link_libraries(mna_solver_test PRIVATE Eigen3::Eigen)
add_test(NAME mna_solver COMMAND mna_solver_test)

# SHA-256 autocontido (achado de auditoria arquitetural 2026-07-09: verifyChecksum() de
# PluginLoader era um stub sempre-true; contra vetores oficiais NIST antes de confiar nele).
add_executable(sha256_test test/sha256_test.cpp)
target_include_directories(sha256_test PRIVATE include src)
add_test(NAME sha256 COMMAND sha256_test)

# Teste dos passivos built-in (Agente 08)
add_executable(passive_components_test
    ../test/core/components/PassiveComponentsTest.cpp
)
target_include_directories(passive_components_test PRIVATE include src)
target_link_libraries(passive_components_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
add_test(NAME passive_components COMMAND passive_components_test)

add_executable(transient_rc_test
    test/transient_rc_test.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(transient_rc_test PRIVATE include src)
target_link_libraries(transient_rc_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(transient_rc_test PRIVATE dl)
endif()
add_test(NAME transient_rc COMMAND transient_rc_test)
add_executable(transient_rlc_test test/transient_rlc_test.cpp ${TEST_COMMON_SOURCES})
target_include_directories(transient_rlc_test PRIVATE include src)
target_link_libraries(transient_rlc_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(transient_rlc_test PRIVATE dl)
endif()
add_test(NAME transient_rlc COMMAND transient_rlc_test)

add_executable(solver_benchmark benchmark/solver_benchmark.cpp src/resources/ResourceGovernor.cpp)
target_include_directories(solver_benchmark PRIVATE include src)
target_link_libraries(solver_benchmark PRIVATE Eigen3::Eigen)
add_executable(transient_benchmark benchmark/transient_benchmark.cpp ${TEST_COMMON_SOURCES})
target_include_directories(transient_benchmark PRIVATE include src)
target_link_libraries(transient_benchmark PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(transient_benchmark PRIVATE dl)
endif()
add_executable(simulation_performance_benchmark benchmark/simulation_performance_benchmark.cpp ${TEST_COMMON_SOURCES})
target_include_directories(simulation_performance_benchmark PRIVATE include src)
target_link_libraries(simulation_performance_benchmark PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(simulation_performance_benchmark PRIVATE dl)
endif()
add_test(NAME simulation_performance_smoke
         COMMAND simulation_performance_benchmark --sim-ns 10000000 --scale 1 --digital-hz 10000
                 $<$<CONFIG:Release>:--require-realtime>)
# Debug valida o pipeline e os contadores, mas instrumentacao/sem otimizacao nao e um gate de
# tempo real reproduzivel. O limiar >=1x pertence ao build Release usado por baseline/CI de perf.
add_executable(signal_engine_benchmark benchmark/signal_engine_benchmark.cpp src/simulation/SignalEngine.cpp ${SIGNAL_LIBRARY_SOURCES})
target_include_directories(signal_engine_benchmark PRIVATE include src)

# PropertyDefinition/validatePropertyValue/propertyOrDefault (auditoria arquitetural 2026-07-09,
# Fase 1.4/2.1) -- Probe e Resistor migrados como demonstração; prova que get/set casam por ID, não
# por índice (fecha D1/D2), e que construção a partir de ComponentParams agora valida (fecha D4).
add_executable(property_definition_test
    test/property_definition_test.cpp
    src/simulation/Scheduler.cpp
)
target_include_directories(property_definition_test PRIVATE include src)
target_link_libraries(property_definition_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
add_test(NAME property_definition COMMAND property_definition_test)

# Pino dinâmico (rows/columns de switches.keypad/outputs.led_matrix/led_bar, canais de
# active.analog_mux) -- resolveDynamicPins puro, SimulidePassiveState com ComponentPinSpec, e
# integração ponta a ponta via SimulationSession::addComponent/setProperty + Netlist real.
add_executable(dynamic_pins_test
    ../test/core/components/DynamicPinsTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(dynamic_pins_test PRIVATE include src)
target_link_libraries(dynamic_pins_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(dynamic_pins_test PRIVATE dl)
endif()
add_test(NAME dynamic_pins COMMAND dynamic_pins_test)

# Teste dos componentes de lógica built-in (catálogo: logic.button)
add_executable(logic_components_test
    ../test/core/components/LogicComponentsTest.cpp
)
target_include_directories(logic_components_test PRIVATE include src)
target_link_libraries(logic_components_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
add_test(NAME logic_components COMMAND logic_components_test)

# Testes de plugins nativos (Agente 13)
add_executable(plugin_loader_test
    test/core/plugins/PluginLoaderTest.cpp
    src/plugins/PluginModule.cpp
    src/plugins/PluginLoader.cpp
)
target_include_directories(plugin_loader_test PRIVATE include src)
target_link_libraries(plugin_loader_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(plugin_loader_test PRIVATE dl)
endif()
add_test(NAME plugin_loader COMMAND plugin_loader_test)

# Build an independent MCU plugin fixture and load it through the production C ABI.
add_library(third_party_mcu_adapter_fixture SHARED test/fixtures/third-party-mcu/adapter.cpp)
target_include_directories(third_party_mcu_adapter_fixture PRIVATE include)
set_target_properties(third_party_mcu_adapter_fixture PROPERTIES PREFIX "")
add_executable(third_party_mcu_abi_compatibility_test
    test/core/ThirdPartyMcuAbiCompatibilityTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(third_party_mcu_abi_compatibility_test PRIVATE include src)
target_link_libraries(third_party_mcu_abi_compatibility_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(third_party_mcu_abi_compatibility_test PRIVATE
    THIRD_PARTY_MCU_ADAPTER_PATH="$<TARGET_FILE:third_party_mcu_adapter_fixture>"
)
add_dependencies(third_party_mcu_abi_compatibility_test third_party_mcu_adapter_fixture)
if(NOT WIN32)
    target_link_libraries(third_party_mcu_abi_compatibility_test PRIVATE dl pthread)
endif()
add_test(NAME third_party_mcu_abi_compatibility COMMAND third_party_mcu_abi_compatibility_test)

# Carrega o DLL/SO REAL de devices/example-blinker (não vtable sintética) -- requer
# 'npm run build:devices' antes; o teste pula (exit 0) se o artefato ainda não existir.
add_executable(plugin_loader_real_dll_test
    ../test/core/plugins/PluginLoaderRealDllTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(plugin_loader_real_dll_test PRIVATE include src)
target_link_libraries(plugin_loader_real_dll_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(plugin_loader_real_dll_test PRIVATE
    EXAMPLE_BLINKER_DLL_PATH="${EXAMPLE_BLINKER_ARTIFACT}"
)
if(NOT WIN32)
    target_link_libraries(plugin_loader_real_dll_test PRIVATE dl)
endif()
add_test(NAME plugin_loader_real_dll COMMAND plugin_loader_real_dll_test)

# verifyChecksum real (SHA-256) contra os binários REAIS de example-blinker/espressif-esp32 e
# contra devices/library.json + mcu-adapters/library.json de produção -- achado de auditoria
# arquitetural 2026-07-09: nenhum teste existente chamava GlobalPluginCache::loadLibrary() nem
# passava um hash esperado pra loadDevicePlugin/loadMcuPlugin, então essa cobertura não existia.
add_executable(plugin_checksum_test
    test/core/plugins/PluginChecksumTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(plugin_checksum_test PRIVATE include src)
target_link_libraries(plugin_checksum_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(plugin_checksum_test PRIVATE
    EXAMPLE_BLINKER_DLL_PATH="${EXAMPLE_BLINKER_ARTIFACT}"
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
    REAL_MCU_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../mcu-adapters/library.json"
)
if(NOT WIN32)
    target_link_libraries(plugin_checksum_test PRIVATE dl)
endif()
add_test(NAME plugin_checksum COMMAND plugin_checksum_test)

# Unicidade global de device ID (plano "single source of truth per device ID"): o mesmo typeId
# declarado por 2 arquivos .lsdevice DIFERENTES deve fazer GlobalPluginCache::loadLibrary lancar,
# nomeando as duas definicoes -- recarregar o MESMO arquivo (idempotente) continua funcionando.
add_executable(plugin_duplicate_device_id_test
    test/core/plugins/PluginDuplicateDeviceIdTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(plugin_duplicate_device_id_test PRIVATE include src)
target_link_libraries(plugin_duplicate_device_id_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(plugin_duplicate_device_id_test PRIVATE
    EXAMPLE_BLINKER_DLL_PATH="${EXAMPLE_BLINKER_ARTIFACT}"
)
if(NOT WIN32)
    target_link_libraries(plugin_duplicate_device_id_test PRIVATE dl)
endif()
add_test(NAME plugin_duplicate_device_id COMMAND plugin_duplicate_device_id_test)

add_executable(plugin_runtime_test
    test/core/plugins/PluginRuntimeTest.cpp
    src/plugins/PluginModule.cpp
    src/plugins/PluginLoader.cpp
    src/plugins/PluginRuntime.cpp
    src/plugins/NativeDeviceProxy.cpp
    src/plugins/NativeMcuAdapterProxy.cpp
    src/plugins/CrashGuard.cpp
    src/simulation/Scheduler.cpp
    src/trace/CausalTrace.cpp
)
target_include_directories(plugin_runtime_test PRIVATE include src)
target_link_libraries(plugin_runtime_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(plugin_runtime_test PRIVATE dl)
endif()
add_test(NAME plugin_runtime COMMAND plugin_runtime_test)
set_tests_properties(plugin_runtime PROPERTIES TIMEOUT 10)

# Resiliência de MCU a crash de plugin (auditoria arquitetural 2026-07-09, Fase 3): prova, com
# vtable sintética que desreferencia ponteiro nulo de propósito, que NativeMcuAdapterProxy/
# QemuModuleProxy agora contêm o crash (CrashGuard/PluginWatchdog) em vez de derrubar o Core --
# mesma proteção que NativeDeviceProxy já tinha, ausente pro lado MCU até esta correção.
add_executable(mcu_crash_resilience_test
    test/core/plugins/McuCrashResilienceTest.cpp
    src/plugins/PluginModule.cpp
    src/plugins/PluginLoader.cpp
    src/plugins/PluginRuntime.cpp
    src/plugins/NativeDeviceProxy.cpp
    src/plugins/NativeMcuAdapterProxy.cpp
    src/plugins/CrashGuard.cpp
    src/simulation/Scheduler.cpp
)
target_include_directories(mcu_crash_resilience_test PRIVATE include src)
target_link_libraries(mcu_crash_resilience_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(mcu_crash_resilience_test PRIVATE dl)
endif()
add_test(NAME mcu_crash_resilience COMMAND mcu_crash_resilience_test)

if(WIN32)
    add_executable(crash_guard_windows_test test/core/plugins/CrashGuardWindowsTest.cpp src/plugins/CrashGuard.cpp)
    target_include_directories(crash_guard_windows_test PRIVATE include src)
    add_test(NAME crash_guard_windows COMMAND crash_guard_windows_test)
    set_tests_properties(crash_guard_windows PROPERTIES TIMEOUT 20)
endif()

# Testes da ponte QEMU generica (Agente 11)
add_executable(qemu_process_manager_test
    test/core/mcu/QemuProcessManagerTest.cpp
    test/core/mcu/QemuProcessManagerInstrumented.cpp
)
target_include_directories(qemu_process_manager_test PRIVATE include src)
if(WIN32)
    target_compile_definitions(qemu_process_manager_test PRIVATE _CRT_SECURE_NO_WARNINGS)
    add_library(inproc_lifecycle_fake MODULE EXCLUDE_FROM_ALL test/core/mcu/InprocLifecycleFake.cpp)
    set_target_properties(inproc_lifecycle_fake PROPERTIES PREFIX "" OUTPUT_NAME "lqemu-probe"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/inproc-test")
    add_dependencies(qemu_process_manager_test inproc_lifecycle_fake)
    target_compile_definitions(qemu_process_manager_test PRIVATE
        INPROC_LIFECYCLE_FAKE_DIR="$<TARGET_FILE_DIR:inproc_lifecycle_fake>")
    add_library(inproc_quiescent_fake MODULE EXCLUDE_FROM_ALL test/core/mcu/InprocLifecycleFake.cpp)
    set_target_properties(inproc_quiescent_fake PROPERTIES PREFIX "" OUTPUT_NAME "lqemu-probe"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/inproc-quiescent-test")
    target_compile_definitions(inproc_quiescent_fake PRIVATE INPROC_QUIESCENT_PROTOCOL_TEST)
    add_dependencies(qemu_process_manager_test inproc_quiescent_fake)
    target_compile_definitions(qemu_process_manager_test PRIVATE
        INPROC_QUIESCENT_FAKE_DIR="$<TARGET_FILE_DIR:inproc_quiescent_fake>")
endif()
add_test(NAME qemu_process_manager COMMAND qemu_process_manager_test)
if(MSVC)
    target_compile_options(qemu_process_manager_test PRIVATE /UNDEBUG)
else()
    target_compile_options(qemu_process_manager_test PRIVATE -UNDEBUG)
endif()

add_executable(mcu_debug_launch_test
    test/core/mcu/McuDebugLaunchTest.cpp
    src/mcu/McuController.cpp
    src/mcu/qemu/QemuProcessManager.cpp
    src/mcu/qemu/QemuArenaBridge.cpp
    src/mcu/qemu/QemuIcountCalibrator.cpp
    src/mcu/qemu/VnextBAttachment.cpp
    src/mcu/qemu/VnextBWaitDispatcher.cpp
    src/mcu/qemu/HostEvent.cpp
    src/mcu/qemu/VnextBArbiter.cpp
)
target_include_directories(mcu_debug_launch_test PRIVATE include src)
target_link_libraries(mcu_debug_launch_test PRIVATE nlohmann_json::nlohmann_json)
add_test(NAME mcu_debug_launch COMMAND mcu_debug_launch_test)

add_executable(mcu_network_launch_test
    test/core/mcu/McuNetworkLaunchTest.cpp
    src/mcu/McuController.cpp
    src/mcu/qemu/QemuProcessManager.cpp
    src/mcu/qemu/QemuArenaBridge.cpp
    src/mcu/qemu/QemuIcountCalibrator.cpp
    src/mcu/qemu/VnextBAttachment.cpp
    src/mcu/qemu/VnextBWaitDispatcher.cpp
    src/mcu/qemu/HostEvent.cpp
    src/mcu/qemu/VnextBArbiter.cpp
)
target_include_directories(mcu_network_launch_test PRIVATE include src)
target_link_libraries(mcu_network_launch_test PRIVATE nlohmann_json::nlohmann_json)
add_test(NAME mcu_network_launch COMMAND mcu_network_launch_test)

add_executable(qemu_arena_bridge_test
    test/core/mcu/QemuArenaBridgeTest.cpp
    src/mcu/qemu/QemuArenaBridge.cpp
)
target_include_directories(qemu_arena_bridge_test PRIVATE include src)
add_test(NAME qemu_arena_bridge COMMAND qemu_arena_bridge_test)

add_executable(firmware_watcher_test
    test/core/mcu/FirmwareWatcherTest.cpp
    src/mcu/qemu/FirmwareWatcher.cpp
)
target_include_directories(firmware_watcher_test PRIVATE include src)
add_test(NAME firmware_watcher COMMAND firmware_watcher_test)

# Teste do adapter ESP32 -- agora via plugin DLL/SO real (mcu_abi.h major 2+), não mais built-in
# (ver mcu-adapters/espressif-esp32/). Carrega o binário real através do PluginLoader de produção,
# mesmo padrão de plugin_loader_real_dll_test para devices.

add_executable(esp32_adapter_test
    test/core/mcu/Esp32AdapterTest.cpp
    src/plugins/PluginModule.cpp
    src/plugins/PluginLoader.cpp
    src/plugins/PluginRuntime.cpp
    src/plugins/NativeDeviceProxy.cpp
    src/plugins/NativeMcuAdapterProxy.cpp
    src/plugins/CrashGuard.cpp
    src/simulation/Scheduler.cpp
)
target_include_directories(esp32_adapter_test PRIVATE include src)
target_link_libraries(esp32_adapter_test PRIVATE nlohmann_json::nlohmann_json)
target_compile_definitions(esp32_adapter_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
)
if(NOT WIN32)
    target_link_libraries(esp32_adapter_test PRIVATE dl)
endif()
add_test(NAME esp32_adapter COMMAND esp32_adapter_test)

# O contrato comum dos adaptadores da familia ESP, com a DLL de cada chip.
add_executable(esp_family_adapter_test
    test/core/mcu/EspFamilyAdapterTest.cpp
    src/plugins/PluginModule.cpp
    src/plugins/PluginLoader.cpp
    src/plugins/PluginRuntime.cpp
    src/plugins/NativeDeviceProxy.cpp
    src/plugins/NativeMcuAdapterProxy.cpp
    src/plugins/CrashGuard.cpp
    src/simulation/Scheduler.cpp
)
target_include_directories(esp_family_adapter_test PRIVATE include src)
target_link_libraries(esp_family_adapter_test PRIVATE nlohmann_json::nlohmann_json)
target_compile_definitions(esp_family_adapter_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    ESP32S3_ADAPTER_DLL_PATH="${ESP32S3_ADAPTER_ARTIFACT}"
)
if(NOT WIN32)
    target_link_libraries(esp_family_adapter_test PRIVATE dl)
endif()
add_test(NAME esp_family_adapter COMMAND esp_family_adapter_test)

# Componentes comuns e o motor C11 de tempo/sinal UART, sem QEMU.
add_executable(mcu_adapter_components_test test/core/mcu/AdapterComponentsTest.cpp)
target_sources(mcu_adapter_components_test PRIVATE ../engine/core/src/time.c ../engine/signal/src/uart.c)
target_include_directories(mcu_adapter_components_test PRIVATE include ../engine/core/include ../engine/signal/include)
add_test(NAME mcu_adapter_components COMMAND mcu_adapter_components_test)

# Subcircuitos REAIS da ESP32 (não sintéticos) -- prova que os .lssubcircuit reais carregam e
# expandem corretamente contra o plugin ESP32 de verdade (ver mcu-adapters/espressif-esp32/,
# subcircuits/esp32_devkitc_v4.lssubcircuit e subcircuits/esp32_wroom32.lssubcircuit).
add_executable(esp32_devkitc_subcircuit_test
    test/esp32_devkitc_subcircuit_test.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(esp32_devkitc_subcircuit_test PRIVATE include src)
target_link_libraries(esp32_devkitc_subcircuit_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(esp32_devkitc_subcircuit_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    LSSUB_MANIFEST_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../subcircuits/esp32_devkitc_v4.lssubcircuit"
    WROOM32_LSSUB_MANIFEST_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../subcircuits/esp32_wroom32.lssubcircuit"
)
if(NOT WIN32)
    target_link_libraries(esp32_devkitc_subcircuit_test PRIVATE dl)
endif()
add_test(NAME esp32_devkitc_subcircuit COMMAND esp32_devkitc_subcircuit_test)

add_executable(bus_test test/bus_test.cpp ${TEST_COMMON_SOURCES})
target_include_directories(bus_test PRIVATE include src)
target_link_libraries(bus_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(bus_test PRIVATE dl)
endif()
add_test(NAME bus COMMAND bus_test)

add_executable(command_queue_session_test test/command_queue_session_test.cpp ${TEST_COMMON_SOURCES})
target_include_directories(command_queue_session_test PRIVATE include src)
target_link_libraries(command_queue_session_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(command_queue_session_test PRIVATE dl)
endif()
add_test(NAME command_queue_session COMMAND command_queue_session_test)

# NAND/NOR/NOT/XNOR via propriedade "inverted" no plugin real (achado de auditoria 2026-07-08) --
# mesmo padrão real-DLL de esp32_devkitc_subcircuit_test, pra devices/simulide-logic/.
if(WIN32)
    set(SIMULIDE_LOGIC_ARTIFACT "${CMAKE_CURRENT_SOURCE_DIR}/../devices/simulide-logic/build/win-x64/device.dll")
elseif(APPLE)
    set(SIMULIDE_LOGIC_ARTIFACT "${CMAKE_CURRENT_SOURCE_DIR}/../devices/simulide-logic/build/macos-universal/device.dylib")
else()
    set(SIMULIDE_LOGIC_ARTIFACT "${CMAKE_CURRENT_SOURCE_DIR}/../devices/simulide-logic/build/linux-x64/device.so")
endif()
add_executable(logic_gate_plugin_test
    test/logic_gate_plugin_test.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(logic_gate_plugin_test PRIVATE include src)
target_link_libraries(logic_gate_plugin_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(logic_gate_plugin_test PRIVATE
    SIMULIDE_LOGIC_DLL_PATH="${SIMULIDE_LOGIC_ARTIFACT}"
)
if(NOT WIN32)
    target_link_libraries(logic_gate_plugin_test PRIVATE dl)
endif()
add_test(NAME logic_gate_plugin COMMAND logic_gate_plugin_test)

# Familia aritmetica/plexers adicionada a devices/simulide-logic pra fechar a lacuna frente ao
# Logisim Evolution (varredura 2026-08-18) -- mesmo padrão real-DLL acima.
add_executable(logic_family_extension_test
    test/logic_family_extension_test.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(logic_family_extension_test PRIVATE include src)
target_link_libraries(logic_family_extension_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(logic_family_extension_test PRIVATE
    SIMULIDE_LOGIC_DLL_PATH="${SIMULIDE_LOGIC_ARTIFACT}"
)
if(NOT WIN32)
    target_link_libraries(logic_family_extension_test PRIVATE dl)
endif()
add_test(NAME logic_family_extension COMMAND logic_family_extension_test)

# Orquestrador McuController contra o binário REAL do fork qemu-simulide (não fake) -- pula se o
# binário não existir no caminho esperado (sibling do repositório, ver docs/mvp-limitacoes.md).
# Adapter ESP32 agora vem do plugin real (mesmo binário de esp32_adapter_test acima), não built-in.
add_executable(mcu_controller_real_qemu_test
    test/core/mcu/McuControllerRealQemuTest.cpp
    src/mcu/McuController.cpp
    src/mcu/McuComponent.cpp
    src/mcu/qemu/QemuProcessManager.cpp
    src/mcu/qemu/QemuArenaBridge.cpp
    src/mcu/qemu/QemuIcountCalibrator.cpp
    src/mcu/qemu/VnextBAttachment.cpp
    src/mcu/qemu/VnextBWaitDispatcher.cpp
    src/mcu/qemu/HostEvent.cpp
    src/mcu/qemu/VnextBArbiter.cpp
    src/plugins/PluginModule.cpp
    src/plugins/PluginLoader.cpp
    src/plugins/PluginRuntime.cpp
    src/plugins/NativeDeviceProxy.cpp
    src/plugins/NativeMcuAdapterProxy.cpp
    src/plugins/CrashGuard.cpp
    src/simulation/Scheduler.cpp
    src/trace/CausalTrace.cpp
)
target_include_directories(mcu_controller_real_qemu_test PRIVATE include src)
target_link_libraries(mcu_controller_real_qemu_test PRIVATE nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_controller_real_qemu_test PRIVATE
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
)
if(WIN32)
    target_compile_definitions(mcu_controller_real_qemu_test PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_link_libraries(mcu_controller_real_qemu_test PRIVATE dl)
endif()
add_test(NAME mcu_controller_real_qemu COMMAND mcu_controller_real_qemu_test)

# Calibração do -icount shift (achado 2026-07-22, ver QemuIcountCalibrator.hpp) contra o binário
# QEMU real -- mesmo binário/adapter/skip-se-ausente de mcu_controller_real_qemu_test acima.
add_executable(qemu_icount_calibrator_test
    test/core/mcu/QemuIcountCalibratorTest.cpp
    src/mcu/qemu/QemuIcountCalibrator.cpp
    src/mcu/qemu/QemuProcessManager.cpp
    src/mcu/qemu/QemuArenaBridge.cpp
    src/plugins/PluginModule.cpp
    src/plugins/PluginLoader.cpp
    src/plugins/PluginRuntime.cpp
    src/plugins/NativeDeviceProxy.cpp
    src/plugins/NativeMcuAdapterProxy.cpp
    src/plugins/CrashGuard.cpp
    src/simulation/Scheduler.cpp
)
target_include_directories(qemu_icount_calibrator_test PRIVATE include src)
target_link_libraries(qemu_icount_calibrator_test PRIVATE nlohmann_json::nlohmann_json)
target_compile_definitions(qemu_icount_calibrator_test PRIVATE
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
)
if(WIN32)
    target_compile_definitions(qemu_icount_calibrator_test PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_link_libraries(qemu_icount_calibrator_test PRIVATE dl)
endif()
add_test(NAME qemu_icount_calibrator COMMAND qemu_icount_calibrator_test)

# Estresse de longa duração da fila Core<->QEMU (achado 2026-07-22, ver QemuQueueStressTest.cpp) --
# mesmo binário/adapter reais acima, roda por dezenas de segundos em vez de frações de segundo.
add_executable(qemu_queue_stress_test
    test/core/mcu/QemuQueueStressTest.cpp
    src/mcu/McuController.cpp
    src/mcu/qemu/QemuProcessManager.cpp
    src/mcu/qemu/QemuArenaBridge.cpp
    src/mcu/qemu/QemuIcountCalibrator.cpp
    src/mcu/qemu/VnextBAttachment.cpp
    src/mcu/qemu/VnextBWaitDispatcher.cpp
    src/mcu/qemu/HostEvent.cpp
    src/mcu/qemu/VnextBArbiter.cpp
    src/plugins/PluginModule.cpp
    src/plugins/PluginLoader.cpp
    src/plugins/PluginRuntime.cpp
    src/plugins/NativeDeviceProxy.cpp
    src/plugins/NativeMcuAdapterProxy.cpp
    src/plugins/CrashGuard.cpp
    src/simulation/Scheduler.cpp
)
target_include_directories(qemu_queue_stress_test PRIVATE include src)
target_link_libraries(qemu_queue_stress_test PRIVATE nlohmann_json::nlohmann_json)
target_compile_definitions(qemu_queue_stress_test PRIVATE
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
)
if(WIN32)
    target_compile_definitions(qemu_queue_stress_test PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_link_libraries(qemu_queue_stress_test PRIVATE dl)
endif()
add_test(NAME qemu_queue_stress COMMAND qemu_queue_stress_test)

# Rollback explícito do transporte: o mesmo binário novo deve continuar aceitando o mapping v3
# puro enquanto a v4 negociada amadurece.
add_test(NAME qemu_arena_v3_smoke COMMAND qemu_queue_stress_test)
set_tests_properties(qemu_arena_v3_smoke PROPERTIES
    ENVIRONMENT
        "LASECSIMUL_QEMU_ARENA_VERSION=3;LASECSIMUL_STRESS_SECONDS=5"
    TIMEOUT 30
)

# Fix de correctness da fila cheia (achado 2026-08-28, ver simuliface.c waitForSynch()/
# publishQueueEntry()): ao contrário do estresse acima (drena agressivamente), este teste NÃO
# drena a arena de propósito, forçando o backstop de process-health (host elapsed time, 3s) a
# disparar de verdade -- confirma que a falha propaga como desligamento controlado (QEMU se
# auto-termina) em vez de continuar rodando sobre fila corrompida ou travar o host indefinidamente.
add_executable(qemu_queue_full_timeout_test
    test/core/mcu/QemuQueueFullTimeoutTest.cpp
    src/mcu/McuController.cpp
    src/mcu/qemu/QemuProcessManager.cpp
    src/mcu/qemu/QemuArenaBridge.cpp
    src/mcu/qemu/QemuIcountCalibrator.cpp
    src/mcu/qemu/VnextBAttachment.cpp
    src/mcu/qemu/VnextBWaitDispatcher.cpp
    src/mcu/qemu/HostEvent.cpp
    src/mcu/qemu/VnextBArbiter.cpp
    src/plugins/PluginModule.cpp
    src/plugins/PluginLoader.cpp
    src/plugins/PluginRuntime.cpp
    src/plugins/NativeDeviceProxy.cpp
    src/plugins/NativeMcuAdapterProxy.cpp
    src/plugins/CrashGuard.cpp
    src/simulation/Scheduler.cpp
)
target_include_directories(qemu_queue_full_timeout_test PRIVATE include src)
target_link_libraries(qemu_queue_full_timeout_test PRIVATE nlohmann_json::nlohmann_json)
target_compile_definitions(qemu_queue_full_timeout_test PRIVATE
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
)
if(WIN32)
    target_compile_definitions(qemu_queue_full_timeout_test PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_link_libraries(qemu_queue_full_timeout_test PRIVATE dl)
endif()
add_test(NAME qemu_queue_full_timeout COMMAND qemu_queue_full_timeout_test)
set_tests_properties(qemu_queue_full_timeout PROPERTIES TIMEOUT 40)

add_executable(vnext_b_attachment_test
    test/core/mcu/VnextBAttachmentTest.cpp
    src/mcu/qemu/VnextBAttachment.cpp
    src/mcu/qemu/VnextBWaitDispatcher.cpp
    src/mcu/qemu/HostEvent.cpp
    src/mcu/qemu/VnextBArbiter.cpp
    src/mcu/qemu/QemuProcessManager.cpp
)
target_include_directories(vnext_b_attachment_test PRIVATE include src)
if(WIN32)
    target_compile_definitions(vnext_b_attachment_test PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_link_libraries(vnext_b_attachment_test PRIVATE dl)
endif()
add_test(NAME vnext_b_attachment COMMAND vnext_b_attachment_test)
set_tests_properties(vnext_b_attachment PROPERTIES LABELS "vnext-p1" TIMEOUT 30)

# PLAN_MTTCG_VNEXT_B_CAUSALITY.md section 9.2/9.3: pure temporal-merge arbiter, no QEMU/IO
# dependency at all -- fast enough to run on every build, not just real-QEMU regression passes.
add_executable(vnext_b_arbiter_test
    test/core/mcu/VnextBArbiterTest.cpp
    src/mcu/qemu/VnextBArbiter.cpp
)
target_include_directories(vnext_b_arbiter_test PRIVATE include src)
add_test(NAME vnext_b_arbiter COMMAND vnext_b_arbiter_test)
set_tests_properties(vnext_b_arbiter PROPERTIES LABELS "vnext-arbiter" TIMEOUT 10)

# E147-E (EVIDENCE.md, 2026-09-10): isolated RED/contract tests for the wait-dispatcher's
# handle-index off-by-one -- real Windows Events, no QEMU/electrical circuit dependency, fast
# enough to run on every build.
add_executable(vnext_b_wait_dispatcher_test
    test/core/mcu/VnextBWaitDispatcherTest.cpp
    src/mcu/qemu/VnextBWaitDispatcher.cpp
    src/mcu/qemu/HostEvent.cpp
)
target_include_directories(vnext_b_wait_dispatcher_test PRIVATE include src)
add_test(NAME vnext_b_wait_dispatcher COMMAND vnext_b_wait_dispatcher_test)
set_tests_properties(vnext_b_wait_dispatcher PROPERTIES LABELS "vnext-dispatcher" TIMEOUT 30)

# Estresse do CICLO Stop->Run repetido (achado 2026-07-22, relato ao vivo: às vezes o MCU não
# inicializa, às vezes roda perfeitamente, às vezes roda e trava no meio -- nenhum teste real
# existente cobria REINICIAR várias vezes, só uma sessão única). Mesmo binário/adapter reais acima.
add_executable(mcu_restart_stress_test
    test/core/mcu/McuRestartStressTest.cpp
    src/mcu/McuController.cpp
    src/mcu/qemu/QemuProcessManager.cpp
    src/mcu/qemu/QemuArenaBridge.cpp
    src/mcu/qemu/QemuIcountCalibrator.cpp
    src/mcu/qemu/VnextBAttachment.cpp
    src/mcu/qemu/VnextBWaitDispatcher.cpp
    src/mcu/qemu/HostEvent.cpp
    src/mcu/qemu/VnextBArbiter.cpp
    src/plugins/PluginModule.cpp
    src/plugins/PluginLoader.cpp
    src/plugins/PluginRuntime.cpp
    src/plugins/NativeDeviceProxy.cpp
    src/plugins/NativeMcuAdapterProxy.cpp
    src/plugins/CrashGuard.cpp
    src/simulation/Scheduler.cpp
)
target_include_directories(mcu_restart_stress_test PRIVATE include src)
target_link_libraries(mcu_restart_stress_test PRIVATE nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_restart_stress_test PRIVATE
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
)
if(WIN32)
    target_compile_definitions(mcu_restart_stress_test PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_link_libraries(mcu_restart_stress_test PRIVATE dl)
endif()
add_test(NAME mcu_restart_stress COMMAND mcu_restart_stress_test)

# Combina os dois ângulos que os testes acima cobrem separadamente: QEMU real reiniciado
# repetidamente (mcu_restart_stress, sem Scheduler) + Scheduler/SimulationSession reais reiniciados
# repetidamente (mcu_component_live_poll_thread, com arena sintética) -- a combinação mais próxima
# do que Stop/Run pela UI real faz a cada clique.
add_executable(session_restart_stress_test
    test/core/mcu/SessionRestartStressTest.cpp
    src/mcu/McuController.cpp
    src/mcu/McuComponent.cpp
    src/mcu/qemu/QemuProcessManager.cpp
    src/mcu/qemu/QemuArenaBridge.cpp
    src/mcu/qemu/QemuIcountCalibrator.cpp
    src/mcu/qemu/VnextBAttachment.cpp
    src/mcu/qemu/VnextBWaitDispatcher.cpp
    src/mcu/qemu/HostEvent.cpp
    src/mcu/qemu/VnextBArbiter.cpp
    src/fpga/FpgaComponent.cpp
    src/fpga/FpgaPortMapper.cpp
    src/fpga/GhdlBackend.cpp
    src/fpga/GhdlProcessManager.cpp
    src/fpga/GhdlArenaBridge.cpp
    src/simulation/Scheduler.cpp
    src/simulation/SignalEngine.cpp
    ${SIGNAL_LIBRARY_SOURCES}
    src/simulation/SimulationPlan.cpp
    src/session/SimulationSession.cpp
    ${BLOCK_LIBRARY_SOURCES}
    src/resources/ResourceGovernor.cpp
    src/python/PythonRuntime.cpp
    src/plc/PlcRuntime.cpp
    src/protocols/HartEngine.cpp
    src/protocols/HartReferenceCatalog.cpp
    src/protocols/HartCommandProgram.cpp
    src/protocols/HartCommandJson.cpp
    src/protocols/HartCommandClassification.cpp
    src/protocols/HartTypeCodec.cpp
    src/protocols/HartTransport.cpp
    src/protocols/HartLcd.cpp
    src/protocols/HartCommunicationComponent.cpp
    src/protocols/HartPhysicalLayer.cpp
    src/protocols/HartModemComponent.cpp
    src/protocols/HostSerialPort.cpp
    src/protocols/VirtualSerialPort.cpp
    src/protocols/HostUdpSocket.cpp
    src/session/PauseExpression.cpp
    src/plugins/PluginModule.cpp
    src/plugins/PluginLoader.cpp
    src/plugins/PluginRuntime.cpp
    src/plugins/NativeDeviceProxy.cpp
    src/plugins/NativeMcuAdapterProxy.cpp
    src/plugins/CrashGuard.cpp
    src/trace/CausalTrace.cpp
)
target_include_directories(session_restart_stress_test PRIVATE include src)
target_link_libraries(session_restart_stress_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(session_restart_stress_test PRIVATE
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(WIN32)
    target_compile_definitions(session_restart_stress_test PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_link_libraries(session_restart_stress_test PRIVATE dl)
endif()
add_test(NAME session_restart_stress COMMAND session_restart_stress_test)

# Reusable real VNEXT-B production scale harness. The topology is selected at runtime so the
# same executable covers 1/4/8/16 active sessions and the 16-session idle campaign.
add_executable(vnext_b_production_scale_test
    test/core/mcu/VnextBProductionScaleTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(vnext_b_production_scale_test PRIVATE include src)
target_link_libraries(vnext_b_production_scale_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(vnext_b_production_scale_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(vnext_b_production_scale_test PRIVATE dl)
endif()
add_test(NAME vnext_b_production_scale COMMAND vnext_b_production_scale_test)

# E130 (EVIDENCE.md, 2026-09-05), Fase 6: deterministic RED/GREEN tests for the drain/cutoff gate
# (src/mcu/qemu/DrainCutoffGate.hpp) against synthetic counters -- header-only, no QEMU/Core
# session dependencies needed, unlike vnext_b_production_scale_test above.
add_executable(drain_cutoff_gate_test test/core/mcu/DrainCutoffGateTest.cpp)
target_include_directories(drain_cutoff_gate_test PRIVATE include src)
add_test(NAME drain_cutoff_gate COMMAND drain_cutoff_gate_test)
set_tests_properties(vnext_b_production_scale PROPERTIES TIMEOUT 300)

# Mesmo binário/adapter reais acima, mas com 2 McuController/processos QEMU simultâneos -- lacuna de
# escala real encontrada na revisão arquitetural de 2026-07-20 (docs/33-plano-revisao-arquitetural-core.md),
# pré-requisito antes de PERF-12 (thread dedicada por MCU nesse mesmo documento).
add_executable(mcu_multiple_controllers_real_qemu_test
    test/core/mcu/McuMultipleControllersRealQemuTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_multiple_controllers_real_qemu_test PRIVATE include src)
target_link_libraries(mcu_multiple_controllers_real_qemu_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_multiple_controllers_real_qemu_test PRIVATE
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
)
if(WIN32)
    target_compile_definitions(mcu_multiple_controllers_real_qemu_test PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_link_libraries(mcu_multiple_controllers_real_qemu_test PRIVATE dl)
endif()
add_test(NAME mcu_multiple_controllers_real_qemu COMMAND mcu_multiple_controllers_real_qemu_test)

# Optional end-to-end long-running regression. CI without a firmware image skips it.
add_executable(mcu_blink_long_run_test
    test/core/mcu/McuBlinkLongRunTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_blink_long_run_test PRIVATE include src)
target_link_libraries(mcu_blink_long_run_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_blink_long_run_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
)
if(WIN32)
    target_compile_definitions(mcu_blink_long_run_test PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_link_libraries(mcu_blink_long_run_test PRIVATE dl)
endif()
add_test(NAME mcu_blink_long_run COMMAND mcu_blink_long_run_test)
set_tests_properties(mcu_blink_long_run PROPERTIES TIMEOUT 30)

# McuComponent: ponte registrador<->pino, testada com arena sintética (sem QEMU real/firmware).
add_executable(mcu_component_test
    test/core/mcu/McuComponentTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_component_test PRIVATE include src)
target_link_libraries(mcu_component_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_component_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
)
if(NOT WIN32)
    target_link_libraries(mcu_component_test PRIVATE dl)
endif()
add_test(NAME mcu_component COMMAND mcu_component_test)

# Monitor de UART fora da banda (mcu_abi.h minor 6) que alimenta "Abrir monitor serial UARTx" sem
# fio nenhum -- ver doc-comment de McuUsartMonitorTest.cpp. Síncrono, sem IOMUX/GPIO roteado de
# propósito (o monitor tapeia o frame antes do pino, diferente de mcu_uart_to_lasecplot abaixo).
add_executable(mcu_usart_monitor_test
    test/core/mcu/McuUsartMonitorTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_usart_monitor_test PRIVATE include src)
target_link_libraries(mcu_usart_monitor_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_usart_monitor_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
)
if(NOT WIN32)
    target_link_libraries(mcu_usart_monitor_test PRIVATE dl)
endif()
add_test(NAME mcu_usart_monitor COMMAND mcu_usart_monitor_test)

# Achado ao vivo 2026-07-22: dados chegam embaralhados no LasecPlot, sempre com o MESMO padrão de
# lixo (determinístico, independente do PERF-12) -- lacuna real: nenhum teste existente decodifica
# UART0 TX de um MCU real com um peripherals.lasecplot REAL do outro lado (test-uart-devices.js usa
# dois periféricos genéricos via writeUart() direto, sem passar pelo bit-banging elétrico de TX do
# MCU). Síncrono de propósito -- elimina qualquer variável de PERF-12/concorrência.
add_executable(mcu_uart_to_lasecplot_test
    test/core/mcu/McuUartToLasecPlotTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_uart_to_lasecplot_test PRIVATE include src)
target_link_libraries(mcu_uart_to_lasecplot_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_uart_to_lasecplot_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_uart_to_lasecplot_test PRIVATE dl)
endif()
add_test(NAME mcu_uart_to_lasecplot COMMAND mcu_uart_to_lasecplot_test)

# Rajada de UART até o peripherals.lasecplot real com firmware ESP32 real
# (LASECSIMUL_TEST_LASECPLOT_FIRMWARE, merged.bin de vnext_prototype/guest_lasecplot_burst): vários
# Serial.print() seguidos a cada 1 ms, bytes colados sem intervalo ocioso, padrão que
# mcu_uart_to_lasecplot (um byte por vez) não exercita. Sem o firmware o teste é pulado.
add_executable(mcu_firmware_lasecplot_test
    test/core/mcu/McuFirmwareLasecPlotTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_firmware_lasecplot_test PRIVATE include src)
target_link_libraries(mcu_firmware_lasecplot_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_firmware_lasecplot_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(WIN32)
    target_compile_definitions(mcu_firmware_lasecplot_test PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_link_libraries(mcu_firmware_lasecplot_test PRIVATE dl)
endif()
add_test(NAME mcu_firmware_lasecplot COMMAND mcu_firmware_lasecplot_test)
set_tests_properties(mcu_firmware_lasecplot PROPERTIES TIMEOUT 90)

# Firmware ESP-IDF OpenETH de teste: comprova UART guest, DHCP e saída DNS/HTTP sobre QEMU/SLIRP.
# O SDK não é requisito do build padrão; quando a imagem flash local é fornecida, este teste externo
# deve verificar tráfego guest real em vez de apenas provar que o processo QEMU iniciou.
add_executable(mcu_firmware_openeth_network_test
    test/core/mcu/McuFirmwareOpenEthNetworkTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_firmware_openeth_network_test PRIVATE include src)
target_link_libraries(mcu_firmware_openeth_network_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_firmware_openeth_network_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    ESP32S3_ADAPTER_DLL_PATH="${ESP32S3_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
)
if(WIN32)
    target_compile_definitions(mcu_firmware_openeth_network_test PRIVATE _CRT_SECURE_NO_WARNINGS)
elseif(NOT WIN32)
    target_link_libraries(mcu_firmware_openeth_network_test PRIVATE dl)
endif()
add_test(NAME mcu_firmware_openeth_network COMMAND mcu_firmware_openeth_network_test)
set_tests_properties(mcu_firmware_openeth_network PROPERTIES TIMEOUT 110)

# UART RX no VNEXT_B com firmware de eco real (LASECSIMUL_TEST_UART_ECHO_FIRMWARE): os bytes do pino RX
# e da caixa de envio do monitor chegam ao FIFO de RX do QEMU. Sem o firmware o teste é pulado.
add_executable(mcu_uart_rx_vnext_b_test
    test/core/mcu/McuUartRxVnextBTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_uart_rx_vnext_b_test PRIVATE include src)
target_link_libraries(mcu_uart_rx_vnext_b_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_uart_rx_vnext_b_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_uart_rx_vnext_b_test PRIVATE dl)
endif()
add_test(NAME mcu_uart_rx_vnext_b COMMAND mcu_uart_rx_vnext_b_test)
set_tests_properties(mcu_uart_rx_vnext_b PROPERTIES TIMEOUT 120)

# Debug MCU (QEMU parado com -S e comandado pelo GDB): o tempo simulado segue o chip. Usa o firmware de
# mcu_uart_rx_vnext_b e fala o protocolo remoto do GDB sem precisar dele instalado.
add_executable(mcu_debugger_test
    test/core/mcu/McuDebuggerTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_debugger_test PRIVATE include src)
target_link_libraries(mcu_debugger_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_debugger_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
)
if(WIN32)
    target_link_libraries(mcu_debugger_test PRIVATE ws2_32)
else()
    target_link_libraries(mcu_debugger_test PRIVATE dl)
endif()
add_test(NAME mcu_debugger COMMAND mcu_debugger_test)
set_tests_properties(mcu_debugger PROPERTIES TIMEOUT 120)

# Fade do LEDC por hardware com firmware real (LASECSIMUL_TEST_LEDC_FADE_FIRMWARE): duração, duty
# lido de volta e a interrupção DUTY_CHNG_END que ledc_fade_start(WAIT_DONE) espera.
add_executable(mcu_ledc_fade_test
    test/core/mcu/McuLedcFadeTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_ledc_fade_test PRIVATE include src)
target_link_libraries(mcu_ledc_fade_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_ledc_fade_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_ledc_fade_test PRIVATE dl)
endif()
add_test(NAME mcu_ledc_fade COMMAND mcu_ledc_fade_test)
set_tests_properties(mcu_ledc_fade PROPERTIES TIMEOUT 120)

add_executable(mcu_dual_core_timing_test
    test/core/mcu/McuDualCoreTimingTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_dual_core_timing_test PRIVATE include src)
target_link_libraries(mcu_dual_core_timing_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_dual_core_timing_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_dual_core_timing_test PRIVATE dl)
endif()
add_test(NAME mcu_dual_core_timing COMMAND mcu_dual_core_timing_test)
set_tests_properties(mcu_dual_core_timing PROPERTIES TIMEOUT 120)

add_executable(mcu_spi_byte_test
    test/core/mcu/McuSpiByteTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_spi_byte_test PRIVATE include src)
target_link_libraries(mcu_spi_byte_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_spi_byte_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_spi_byte_test PRIVATE dl)
endif()
add_test(NAME mcu_spi_byte COMMAND mcu_spi_byte_test)
set_tests_properties(mcu_spi_byte PROPERTIES TIMEOUT 120)

# SPI lendo o circuito (MISO) com firmware real (LASECSIMUL_TEST_SPI_MISO_FIRMWARE, merged.bin de
# vnext_prototype/guest_spi_miso): um registrador de deslocamento no VSPI devolve o byte anterior.
add_executable(mcu_spi_miso_test
    test/core/mcu/McuSpiMisoTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_spi_miso_test PRIVATE include src)
target_link_libraries(mcu_spi_miso_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_spi_miso_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_spi_miso_test PRIVATE dl)
endif()
add_test(NAME mcu_spi_miso COMMAND mcu_spi_miso_test)
set_tests_properties(mcu_spi_miso PROPERTIES TIMEOUT 120)

# ADC com firmware real (LASECSIMUL_TEST_ADC_FIRMWARE, merged.bin de vnext_prototype/guest_adc): as
# leituras em cada atenuação e largura batem com um ESP32 típico (caracterização do ESP-IDF).
add_executable(mcu_adc_test
    test/core/mcu/McuAdcTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_adc_test PRIVATE include src)
target_link_libraries(mcu_adc_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_adc_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_adc_test PRIVATE dl)
endif()
add_test(NAME mcu_adc COMMAND mcu_adc_test)
set_tests_properties(mcu_adc PROPERTIES TIMEOUT 120)

# RMT com firmware real (LASECSIMUL_TEST_RMT_FIRMWARE, merged.bin de vnext_prototype/guest_rmt): três
# WS2812 decodificam as cores e a portadora de 38 kHz chega a um pino de entrada.
add_executable(mcu_rmt_test
    test/core/mcu/McuRmtTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_rmt_test PRIVATE include src)
target_link_libraries(mcu_rmt_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_rmt_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_rmt_test PRIVATE dl)
endif()
add_test(NAME mcu_rmt COMMAND mcu_rmt_test)
set_tests_properties(mcu_rmt PROPERTIES TIMEOUT 120)

# PCNT com firmware real (LASECSIMUL_TEST_PCNT_FIRMWARE, merged.bin de vnext_prototype/guest_pcnt): conta
# 1 kHz do LEDC nos dois sentidos, com limiar e limite alto.
add_executable(mcu_pcnt_test
    test/core/mcu/McuPcntTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_pcnt_test PRIVATE include src)
target_link_libraries(mcu_pcnt_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_pcnt_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_pcnt_test PRIVATE dl)
endif()
add_test(NAME mcu_pcnt COMMAND mcu_pcnt_test)
set_tests_properties(mcu_pcnt PROPERTIES TIMEOUT 120)

# MCPWM com firmware real (LASECSIMUL_TEST_MCPWM_FIRMWARE, merged.bin de vnext_prototype/guest_mcpwm): PWM
# complementar com dead time medido pela captura do próprio MCPWM.
add_executable(mcu_mcpwm_test
    test/core/mcu/McuMcpwmTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_mcpwm_test PRIVATE include src)
target_link_libraries(mcu_mcpwm_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_mcpwm_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_mcpwm_test PRIVATE dl)
endif()
add_test(NAME mcu_mcpwm COMMAND mcu_mcpwm_test)
set_tests_properties(mcu_mcpwm PROPERTIES TIMEOUT 120)

# TWAI (CAN) com firmware real (LASECSIMUL_TEST_TWAI_FIRMWARE, merged.bin de vnext_prototype/guest_twai): o
# quadro no fio decodificado pela captura do MCPWM e o TEC parado em 128 sem ACK.
add_executable(mcu_twai_test
    test/core/mcu/McuTwaiTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_twai_test PRIVATE include src)
target_link_libraries(mcu_twai_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_twai_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_twai_test PRIVATE dl)
endif()
add_test(NAME mcu_twai COMMAND mcu_twai_test)
set_tests_properties(mcu_twai PROPERTIES TIMEOUT 120)

# Dois ESP32 no mesmo barramento CAN (LASECSIMUL_TEST_TWAI_NODE_FIRMWARE, merged.bin de
# vnext_prototype/guest_twai_node): ACK do receptor, respostas e arbitragem.
add_executable(mcu_twai_bus_test
    test/core/mcu/McuTwaiBusTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_twai_bus_test PRIVATE include src)
target_link_libraries(mcu_twai_bus_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_twai_bus_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_twai_bus_test PRIVATE dl)
endif()
add_test(NAME mcu_twai_bus COMMAND mcu_twai_bus_test)
set_tests_properties(mcu_twai_bus PROPERTIES TIMEOUT 240)

# SPI alem do MODE0 (LASECSIMUL_TEST_SPI_MODES_FIRMWARE, merged.bin de vnext_prototype/guest_spi_modes): os
# quatro modos, 9 bits, fases de comando/endereco/dummy, interrupcao de fim de transacao e DMA.
add_executable(mcu_spi_modes_test
    test/core/mcu/McuSpiModesTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_spi_modes_test PRIVATE include src)
target_link_libraries(mcu_spi_modes_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_spi_modes_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_spi_modes_test PRIVATE dl)
endif()
add_test(NAME mcu_spi_modes COMMAND mcu_spi_modes_test)
set_tests_properties(mcu_spi_modes PROPERTIES TIMEOUT 120)

# Reset de software (LASECSIMUL_TEST_SOC_RESET_FIRMWARE, merged.bin de vnext_prototype/guest_soc_reset): o
# esp_restart() reinicia tambem os perifericos que o Core modela.
add_executable(mcu_soc_reset_test
    test/core/mcu/McuSocResetTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_soc_reset_test PRIVATE include src)
target_link_libraries(mcu_soc_reset_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_soc_reset_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_soc_reset_test PRIVATE dl)
endif()
add_test(NAME mcu_soc_reset COMMAND mcu_soc_reset_test)
set_tests_properties(mcu_soc_reset PROPERTIES TIMEOUT 120)

# Deep sleep (LASECSIMUL_TEST_DEEP_SLEEP_FIRMWARE, merged.bin de vnext_prototype/guest_deep_sleep): acorda pelo
# timer de RTC, pelo ext0 e pelo ext1, com a memoria de RTC preservada.
add_executable(mcu_deep_sleep_test
    test/core/mcu/McuDeepSleepTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_deep_sleep_test PRIVATE include src)
target_link_libraries(mcu_deep_sleep_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_deep_sleep_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_deep_sleep_test PRIVATE dl)
endif()
add_test(NAME mcu_deep_sleep COMMAND mcu_deep_sleep_test)
set_tests_properties(mcu_deep_sleep PROPERTIES TIMEOUT 120)

# Light sleep (LASECSIMUL_TEST_LIGHT_SLEEP_FIRMWARE, merged.bin de vnext_prototype/guest_light_sleep): acorda
# pelo timer, pelo ext0 e pelo GPIO; o CCOUNT e o TIMG nao contam o sono.
add_executable(mcu_light_sleep_test
    test/core/mcu/McuLightSleepTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_light_sleep_test PRIVATE include src)
target_link_libraries(mcu_light_sleep_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_light_sleep_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_light_sleep_test PRIVATE dl)
endif()
add_test(NAME mcu_light_sleep COMMAND mcu_light_sleep_test)
set_tests_properties(mcu_light_sleep PROPERTIES TIMEOUT 120)

# Light sleep clock domains: APB LEDC, RTC8M LEDC and the PCNT filter/counting clock.
add_executable(mcu_light_sleep_periph_test
    test/core/mcu/McuLightSleepPeriphTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_light_sleep_periph_test PRIVATE include src)
target_link_libraries(mcu_light_sleep_periph_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_light_sleep_periph_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_light_sleep_periph_test PRIVATE dl)
endif()
add_test(NAME mcu_light_sleep_periph COMMAND mcu_light_sleep_periph_test)
set_tests_properties(mcu_light_sleep_periph PROPERTIES TIMEOUT 120)

# Sensor de toque (LASECSIMUL_TEST_TOUCH_FIRMWARE, merged.bin de vnext_prototype/guest_touch): a contagem
# cai com a capacitancia que o circuito poe no pad; a interrupcao do toque.
add_executable(mcu_touch_test
    test/core/mcu/McuTouchTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_touch_test PRIVATE include src)
target_link_libraries(mcu_touch_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_touch_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_touch_test PRIVATE dl)
endif()
add_test(NAME mcu_touch COMMAND mcu_touch_test)
set_tests_properties(mcu_touch PROPERTIES TIMEOUT 120)

# DAC (LASECSIMUL_TEST_DAC_FIRMWARE, merged.bin de vnext_prototype/guest_dac): a tensao do DAC no pad, com e
# sem carga, lida pelo ADC.
add_executable(mcu_dac_test
    test/core/mcu/McuDacTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_dac_test PRIVATE include src)
target_link_libraries(mcu_dac_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_dac_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_dac_test PRIVATE dl)
endif()
add_test(NAME mcu_dac COMMAND mcu_dac_test)
set_tests_properties(mcu_dac PROPERTIES TIMEOUT 120)

# DAC cosine generator (LASECSIMUL_TEST_DAC_CW_FIRMWARE, guest_dac_cw): RTC_FAST frequency,
# scale, DC offset and phase on both channels, sampled through ADC1.
add_executable(mcu_dac_cw_test
    test/core/mcu/McuDacCwTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_dac_cw_test PRIVATE include src)
target_link_libraries(mcu_dac_cw_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_dac_cw_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_dac_cw_test PRIVATE dl)
endif()
add_test(NAME mcu_dac_cw COMMAND mcu_dac_cw_test)
set_tests_properties(mcu_dac_cw PROPERTIES TIMEOUT 120)

# Formato do quadro da UART (LASECSIMUL_TEST_UART_FORMAT_FIRMWARE, merged.bin de vnext_prototype/guest_uart_format):
# paridade, 5..8 bits, 1/1,5/2 stops, inversao e os erros de recepcao, UART2 -> UART1.
add_executable(mcu_uart_format_test
    test/core/mcu/McuUartFormatTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_uart_format_test PRIVATE include src)
target_link_libraries(mcu_uart_format_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_uart_format_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_uart_format_test PRIVATE dl)
endif()
add_test(NAME mcu_uart_format COMMAND mcu_uart_format_test)
set_tests_properties(mcu_uart_format PROPERTIES TIMEOUT 120)

# I2S (LASECSIMUL_TEST_I2S_FIRMWARE, merged.bin de vnext_prototype/guest_i2s): a DMA no tempo da taxa de
# amostragem e o nivel do DIN.
add_executable(mcu_i2s_test
    test/core/mcu/McuI2sTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_i2s_test PRIVATE include src)
target_link_libraries(mcu_i2s_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_i2s_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_i2s_test PRIVATE dl)
endif()
add_test(NAME mcu_i2s COMMAND mcu_i2s_test)
set_tests_properties(mcu_i2s PROPERTIES TIMEOUT 120)

# DAC pelo I2S0 (LASECSIMUL_TEST_I2S_DAC_FIRMWARE, merged.bin de vnext_prototype/guest_i2s_dac).
add_executable(mcu_i2s_dac_test
    test/core/mcu/McuI2sDacTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_i2s_dac_test PRIVATE include src)
target_link_libraries(mcu_i2s_dac_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_i2s_dac_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_i2s_dac_test PRIVATE dl)
endif()
add_test(NAME mcu_i2s_dac COMMAND mcu_i2s_dac_test)
set_tests_properties(mcu_i2s_dac PROPERTIES TIMEOUT 120)

# ADC pelo I2S0 (LASECSIMUL_TEST_I2S_ADC_FIRMWARE, merged.bin de vnext_prototype/guest_i2s_adc).
add_executable(mcu_i2s_adc_test
    test/core/mcu/McuI2sAdcTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_i2s_adc_test PRIVATE include src)
target_link_libraries(mcu_i2s_adc_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_i2s_adc_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_i2s_adc_test PRIVATE dl)
endif()
add_test(NAME mcu_i2s_adc COMMAND mcu_i2s_adc_test)
set_tests_properties(mcu_i2s_adc PROPERTIES TIMEOUT 120)

# I2C escravo entre dois ESP32 (LASECSIMUL_TEST_I2C_SLAVE_FIRMWARE, merged.bin de vnext_prototype/guest_i2c_slave).
add_executable(mcu_i2c_slave_test
    test/core/mcu/McuI2cSlaveTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_i2c_slave_test PRIVATE include src)
target_link_libraries(mcu_i2c_slave_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_i2c_slave_test PRIVATE
    ESP32S3_ADAPTER_DLL_PATH="${ESP32S3_ADAPTER_ARTIFACT}"
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_i2c_slave_test PRIVATE dl)
endif()
add_test(NAME mcu_i2c_slave COMMAND mcu_i2c_slave_test)
set_tests_properties(mcu_i2c_slave PROPERTIES TIMEOUT 200)

# Frequencia da CPU (LASECSIMUL_TEST_CPU_FREQ_FIRMWARE, merged.bin de vnext_prototype/guest_cpu_freq).
add_executable(mcu_cpu_freq_test
    test/core/mcu/McuCpuFreqTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_cpu_freq_test PRIVATE include src)
target_link_libraries(mcu_cpu_freq_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_cpu_freq_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_cpu_freq_test PRIVATE dl)
endif()
add_test(NAME mcu_cpu_freq COMMAND mcu_cpu_freq_test)
set_tests_properties(mcu_cpu_freq PROPERTIES TIMEOUT 120)

# Receptor do RMT (LASECSIMUL_TEST_RMT_RX_FIRMWARE, merged.bin de vnext_prototype/guest_rmt_rx).
add_executable(mcu_rmt_rx_test
    test/core/mcu/McuRmtRxTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_rmt_rx_test PRIVATE include src)
target_link_libraries(mcu_rmt_rx_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_rmt_rx_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(mcu_rmt_rx_test PRIVATE dl)
endif()
add_test(NAME mcu_rmt_rx COMMAND mcu_rmt_rx_test)
set_tests_properties(mcu_rmt_rx PROPERTIES TIMEOUT 120)

# Espera da CPU1 pelo cache da flash com firmware real (LASECSIMUL_TEST_CACHE_WAIT_FIRMWARE, merged.bin
# de vnext_prototype/guest_cache_wait_e2e): seis cenários observados pelo próprio firmware. Sem o
# firmware o teste é pulado.
add_executable(cache_wait_e2e_real_qemu_test
    test/core/mcu/CacheWaitE2ERealQemuTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(cache_wait_e2e_real_qemu_test PRIVATE include src)
target_link_libraries(cache_wait_e2e_real_qemu_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(cache_wait_e2e_real_qemu_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    REAL_DEVICES_LIBRARY_JSON_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/library.json"
)
if(NOT WIN32)
    target_link_libraries(cache_wait_e2e_real_qemu_test PRIVATE dl)
endif()
add_test(NAME cache_wait_e2e_real_qemu COMMAND cache_wait_e2e_real_qemu_test)
set_tests_properties(cache_wait_e2e_real_qemu PROPERTIES TIMEOUT 90)

# PERF-12: mesma ponte registrador<->pino, mas com Scheduler::start() ligado de verdade -- único
# teste que exercita McuComponent::runBackgroundPollLoop() (McuComponentTest.cpp é só síncrono;
# McuBlinkLongRunTest.cpp exige LASECSIMUL_TEST_FIRMWARE, normalmente ausente em CI).
add_executable(mcu_component_live_poll_thread_test
    test/core/mcu/McuComponentLivePollThreadTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_component_live_poll_thread_test PRIVATE include src)
target_link_libraries(mcu_component_live_poll_thread_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_component_live_poll_thread_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
)
if(NOT WIN32)
    target_link_libraries(mcu_component_live_poll_thread_test PRIVATE dl)
endif()
add_test(NAME mcu_component_live_poll_thread COMMAND mcu_component_live_poll_thread_test)
# A rajada de estresse concorrente dentro do teste roda ~4s; um deadlock real (a classe de bug que
# este teste existe para pegar) travaria o processo indefinidamente -- limite explícito para que
# isso apareça como falha de TIMEOUT do CTest em vez de travar o resto da suíte para sempre.
set_tests_properties(mcu_component_live_poll_thread PROPERTIES TIMEOUT 60)

# Sincronização de ritmo (2026-07-23, ver .claude/plans/humble-waddling-parnas.md):
# Scheduler::AdvanceLimitFn + SimulationSession::computeSlowestMcuPositionNs() -- o solver elétrico
# nunca corre mais que uma folga fixa à frente da posição confirmada do MCU mais lento. Usa uma
# thread de teste publicando heartbeats numa taxa controlada em vez de QEMU real -- determinístico,
# sem flakiness dependente da vazão de instrução do host.
add_executable(mcu_coupling_test
    test/core/session/McuCouplingTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_coupling_test PRIVATE include src)
target_link_libraries(mcu_coupling_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_coupling_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
)
if(NOT WIN32)
    target_link_libraries(mcu_coupling_test PRIVATE dl)
endif()
add_test(NAME mcu_coupling COMMAND mcu_coupling_test)
set_tests_properties(mcu_coupling PROPERTIES TIMEOUT 60)

add_executable(mcu_scheduler_pacing_sync_test
    test/core/mcu/McuSchedulerPacingSyncTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_scheduler_pacing_sync_test PRIVATE include src)
target_link_libraries(mcu_scheduler_pacing_sync_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_scheduler_pacing_sync_test PRIVATE
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
)
if(NOT WIN32)
    target_link_libraries(mcu_scheduler_pacing_sync_test PRIVATE dl)
endif()
add_test(NAME mcu_scheduler_pacing_sync COMMAND mcu_scheduler_pacing_sync_test)
# ~2s de aquecimento + ~9s de amostragem entre os dois testes -- generoso mas não deveria travar.
set_tests_properties(mcu_scheduler_pacing_sync PROPERTIES TIMEOUT 60)

# Achado 2026-07-23 (usuário reporta ao vivo, com firmware real fazendo analogRead()+UART: "o MCU
# subiu e depois caiu pra 0%" no meio de uma única execução, sem Stop/Run nenhum no meio) -- nenhum
# teste existente cobre QEMU real + Scheduler real + a sincronização de ritmo nova numa sessão
# ÚNICA e LONGA (os outros ou usam arena sintética, ou fazem muitos ciclos curtos de Stop->Run).
add_executable(mcu_scheduler_pacing_sync_real_qemu_test
    test/core/mcu/McuSchedulerPacingSyncRealQemuTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_scheduler_pacing_sync_real_qemu_test PRIVATE include src)
target_link_libraries(mcu_scheduler_pacing_sync_real_qemu_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
target_compile_definitions(mcu_scheduler_pacing_sync_real_qemu_test PRIVATE
    QEMU_REAL_BINARY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../devices/qemu-esp32/bin/qemu-system-xtensa${CMAKE_EXECUTABLE_SUFFIX}"
    ESP32_ADAPTER_DLL_PATH="${ESP32_ADAPTER_ARTIFACT}"
)
if(NOT WIN32)
    target_link_libraries(mcu_scheduler_pacing_sync_real_qemu_test PRIVATE dl)
endif()
add_test(NAME mcu_scheduler_pacing_sync_real_qemu COMMAND mcu_scheduler_pacing_sync_real_qemu_test)
# 90s de janela de estresse + boot -- generoso mas não deveria travar (esse é exatamente o
# comportamento que este teste existe para pegar, ver seu doc-comment de topo).
set_tests_properties(mcu_scheduler_pacing_sync_real_qemu PROPERTIES TIMEOUT 150)

# Detecção de borda digital + despacho de ComponentEvent{kPinChangeEventTag} (substitui
# I2cBusModule/SpiBusModule -- removidos por nunca terem sido ligados a um SimulationSession real;
# ver .spec/archive/legacy-v2/lasecsimul-native-devices.spec, seção 8, e SimulationSession::settleStep() passo 3b).
add_executable(pin_change_dispatch_test
    test/core/session/PinChangeDispatchTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(pin_change_dispatch_test PRIVATE include src)
target_link_libraries(pin_change_dispatch_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(pin_change_dispatch_test PRIVATE dl)
endif()
add_test(NAME pin_change_dispatch COMMAND pin_change_dispatch_test)

# postStep() era pura virtual mas nenhum SimulationSession real a despachava (ver
# IComponentModel.hpp::isDynamic() e SimulationSession::advanceDynamicComponentsUnlocked) --
# deixava rolagem de hardware SSD1306/animacao de servo mortas em silencio.
add_executable(dynamic_component_dispatch_test
    test/core/session/DynamicComponentDispatchTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(dynamic_component_dispatch_test PRIVATE include src)
target_link_libraries(dynamic_component_dispatch_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(dynamic_component_dispatch_test PRIVATE dl)
endif()
add_test(NAME dynamic_component_dispatch COMMAND dynamic_component_dispatch_test)

# Fast path de transferencia I2C (docs/39-i2c-mttcg-throughput-ceiling-2026-08-26.md secao 9):
# prova que SimulationSession::resolveI2cTransferUnlocked resolve a topologia (pino -> no' ->
# componentes conectados) corretamente, incluindo os dois fallbacks de seguranca (componente
# desconhecido no no', barramento sem roteamento do adaptador).
add_executable(i2c_fast_path_dispatch_test
    test/core/session/I2cFastPathDispatchTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(i2c_fast_path_dispatch_test PRIVATE include src)
target_link_libraries(i2c_fast_path_dispatch_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(i2c_fast_path_dispatch_test PRIVATE dl)
endif()
add_test(NAME i2c_fast_path_dispatch COMMAND i2c_fast_path_dispatch_test)

# mcu_abi.h 3.1: quais pinos de MCU têm observadores das bordas no nó elétrico (túnel e RX de
# LasecPlot servido pelo tap não contam; qualquer outro componente conta).
add_executable(mcu_pin_transition_observers_test
    test/core/session/McuPinTransitionObserversTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(mcu_pin_transition_observers_test PRIVATE include src)
target_link_libraries(mcu_pin_transition_observers_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(mcu_pin_transition_observers_test PRIVATE dl)
endif()
add_test(NAME mcu_pin_transition_observers COMMAND mcu_pin_transition_observers_test)

# Fechamento do gate de materializacao de portas Signal Graph (HART Device Engine v2, FEAT-013):
# prova que connectWire()/disconnectWire() roteiam para o dominio Signal Graph quando os dois
# endpoints resolvem via IComponentModel::signalPorts(), usando componentes fake GENERICOS (nao
# HART) -- ver .spec/features/hart-device-engine.md, Anexo F.
add_executable(signal_graph_wiring_test
    test/core/session/SignalGraphWiringTest.cpp
    ${TEST_COMMON_SOURCES}
)
target_include_directories(signal_graph_wiring_test PRIVATE include src)
target_link_libraries(signal_graph_wiring_test PRIVATE Eigen3::Eigen nlohmann_json::nlohmann_json)
if(NOT WIN32)
    target_link_libraries(signal_graph_wiring_test PRIVATE dl)
endif()
add_test(NAME signal_graph_wiring COMMAND signal_graph_wiring_test)

# Watchdog de plugins nativos (Épico D do roadmap de pendências)
add_executable(plugin_watchdog_test test/core/plugins/PluginWatchdogTest.cpp src/plugins/CrashGuard.cpp)
target_include_directories(plugin_watchdog_test PRIVATE include src)
if(NOT WIN32)
    target_link_libraries(plugin_watchdog_test PRIVATE pthread)
endif()
add_test(NAME plugin_watchdog COMMAND plugin_watchdog_test)

# Classificacao canonica da suite para o baseline reproduzivel (ROADMAP-001/F1).
# Mantenha todos os testes em exatamente um grupo: o runner descobre os nomes via CTest e usa
# estes labels, sem duplicar listas de testes em JavaScript ou no workflow de CI.
set(LASECSIMUL_HERMETIC_TESTS
    audio_out
    audio_capture_speed_1_00 audio_capture_speed_1_50 audio_capture_speed_2_00
    audio_capture_speed_2_50 audio_capture_speed_3_00 audio_capture_speed_Livre
    ipc_response_encoding
    pause_expression logic_analyzer_vector resource_governor resource_worker_pool resource_queues shared_host_capacity simulation_plan accepted_step_participant signal_engine param_expr kernel_engine library_block_session library_continuous_discrete library_pid library_discontinuity_logic_lookup library_sources_math library_routing_attributes signal_dynamics signal_recorder instrument_history_filter signal_bridge signal_graph_wiring signal_graph_subcircuit_boundary process_subcircuit simulation_plan_session dense_hot_path voltage_divider circuit_group_reuse independent_pins independent_pins_ground_in_matrix diode zener_led
    inert_components_fix probe_pause_on_change subcircuit simulide_sources_meters voltmeter
    component_removal netlist union_find scheduler scheduler_owner_retention scheduler_access_interrupt scheduler_accepted_commit scheduler_input_domain scheduler_borrowed_access command_queue_input scheduler_prepared_inputs scheduler_before_event clock_restart sparse_set circuit_group circuit_gauge_equivalence opamp_group_conditioning logic_value
    softap_networks
    session_execution_identity causal_trace_off causal_trace_counters causal_trace_detailed vnext_b_arbiter vnext_b_wait_dispatcher drain_cutoff_gate dynamic_component_dispatch i2c_fast_path_dispatch mcu_pin_transition_observers hart_engine hart_ld301 hart_tt301 hart_physical_layer hart_wire_loop
    ghdl_arena_bridge ghdl_process_manager fpga_port_mapper mna_solver sha256 passive_components
    transient_rc transient_rlc simulation_performance_smoke property_definition dynamic_pins
    logic_components plugin_loader third_party_mcu_abi_compatibility plugin_loader_real_dll plugin_checksum plugin_duplicate_device_id
    plugin_runtime mcu_crash_resilience qemu_process_manager mcu_debug_launch mcu_network_launch qemu_arena_bridge
    firmware_watcher esp32_adapter esp_family_adapter mcu_adapter_components esp32_devkitc_subcircuit bus command_queue_session logic_gate_plugin
    logic_family_extension mcu_usart_monitor series_flow_ipc monitor_byte_queue checked_monitor_storage
    mcu_component_live_poll_thread mcu_coupling mcu_scheduler_pacing_sync pin_change_dispatch plugin_watchdog
    plc_scan_session plc_runtime plc_session_integration industrial_protocols
    control_block_subcircuit dual_domain_tunnel electrical_signal_bridge_live adc_dac_bus python_program_block
)
if(WIN32)
    list(APPEND LASECSIMUL_HERMETIC_TESTS crash_guard_windows)
endif()
if(NOT WIN32)
    list(APPEND LASECSIMUL_HERMETIC_TESTS virtual_serial_port)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    list(APPEND LASECSIMUL_HERMETIC_TESTS lab_gateway)
endif()
set(LASECSIMUL_EXTERNAL_GHDL_TESTS
    ghdl_lockstep_real_ghdl ghdl_backend_real_ghdl fpga_component_real_ghdl
)
# These executables start the bundled QEMU binary; they cannot be hermetic even when most
# assertions in the executable exercise Core or adapter behavior without an external device.
set(LASECSIMUL_EXTERNAL_QEMU_TESTS
    core_bootstrap mcu_component mcu_uart_to_lasecplot
    mcu_controller_real_qemu qemu_icount_calibrator qemu_queue_stress
    qemu_arena_v3_smoke mcu_restart_stress session_restart_stress
    mcu_multiple_controllers_real_qemu mcu_blink_long_run mcu_firmware_lasecplot mcu_firmware_openeth_network
    mcu_scheduler_pacing_sync_real_qemu
    qemu_queue_full_timeout vnext_b_attachment vnext_b_production_scale cache_wait_e2e_real_qemu
    mcu_uart_rx_vnext_b mcu_debugger mcu_ledc_fade mcu_dual_core_timing mcu_spi_byte mcu_spi_miso mcu_adc mcu_rmt mcu_pcnt mcu_mcpwm mcu_twai mcu_twai_bus mcu_spi_modes mcu_soc_reset mcu_deep_sleep mcu_light_sleep mcu_light_sleep_periph mcu_touch mcu_dac mcu_dac_cw mcu_uart_format mcu_i2s mcu_i2s_dac mcu_i2s_adc mcu_i2c_slave mcu_cpu_freq mcu_rmt_rx
)
set(LASECSIMUL_EXTERNAL_PYTHON_TESTS
    python_runtime python_session python_program_execution python_program_numpy python_program_session_integration
)
set(LASECSIMUL_EXTERNAL_PLC_TESTS
    plc_compiler plc_runtime_hang
)
set_tests_properties(${LASECSIMUL_HERMETIC_TESTS} PROPERTIES
    LABELS "hermetic"
    SKIP_REGULAR_EXPRESSION "PULADO:"
)
set_tests_properties(${LASECSIMUL_EXTERNAL_GHDL_TESTS} PROPERTIES
    LABELS "external-ghdl"
    SKIP_REGULAR_EXPRESSION "PULADO:"
)
set_tests_properties(${LASECSIMUL_EXTERNAL_QEMU_TESTS} PROPERTIES
    LABELS "external-qemu"
    SKIP_REGULAR_EXPRESSION "PULADO:"
)
set_tests_properties(${LASECSIMUL_EXTERNAL_PYTHON_TESTS} PROPERTIES
    LABELS "external-python"
    SKIP_REGULAR_EXPRESSION "PULADO:"
)
set_tests_properties(${LASECSIMUL_EXTERNAL_PLC_TESTS} PROPERTIES
    LABELS "external-plc"
    SKIP_REGULAR_EXPRESSION "PULADO:"
)

# O baseline (scripts/baseline-core.js) exige exatamente um grupo por teste, mas só descobria um
# teste esquecido na execução noturna, depois do merge (mcu_network_launch ficou sem grupo de
# 2026-09-18 a 2026-09-29). A mesma regra vale aqui, em todo configure.
get_property(_lasecsimul_registered_tests DIRECTORY PROPERTY TESTS)
set(_lasecsimul_classified
    ${LASECSIMUL_HERMETIC_TESTS} ${LASECSIMUL_EXTERNAL_GHDL_TESTS} ${LASECSIMUL_EXTERNAL_QEMU_TESTS}
    ${LASECSIMUL_EXTERNAL_PYTHON_TESTS} ${LASECSIMUL_EXTERNAL_PLC_TESTS})
set(_lasecsimul_classification_errors "")
foreach(_lasecsimul_test IN LISTS _lasecsimul_registered_tests)
    set(_lasecsimul_matches ${_lasecsimul_classified})
    list(FILTER _lasecsimul_matches INCLUDE REGEX "^${_lasecsimul_test}$")
    list(LENGTH _lasecsimul_matches _lasecsimul_match_count)
    if(NOT _lasecsimul_match_count EQUAL 1)
        string(APPEND _lasecsimul_classification_errors
               "\n  ${_lasecsimul_test}: listado em ${_lasecsimul_match_count} grupo(s)")
    endif()
endforeach()
if(_lasecsimul_classification_errors)
    message(FATAL_ERROR
        "Todo teste precisa estar em exatamente um de LASECSIMUL_HERMETIC_TESTS / "
        "LASECSIMUL_EXTERNAL_{GHDL,QEMU,PYTHON,PLC}_TESTS:${_lasecsimul_classification_errors}")
endif()

# O baseline noturno roda em Release, onde o CMake define NDEBUG: um teste que verifica com
# assert() passava sem checar nada (mcu_debug_launch falhava em Debug desde 2026-09-09 e passava
# no baseline). Todo teste que usa assert() precisa reativá-lo com #undef NDEBUG antes de
# <assert.h>.
file(GLOB_RECURSE _lasecsimul_test_sources
     "${CMAKE_CURRENT_SOURCE_DIR}/test/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/test/*.hpp"
     "${CMAKE_CURRENT_SOURCE_DIR}/../test/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/../test/*.hpp")
set(_lasecsimul_assert_errors "")
foreach(_lasecsimul_source IN LISTS _lasecsimul_test_sources)
    file(STRINGS "${_lasecsimul_source}" _lasecsimul_assert_uses REGEX "(^|[^_A-Za-z0-9])assert\\(")
    # Menção em comentário (ex.: cabeçalho que descreve o teste) não é uso.
    list(FILTER _lasecsimul_assert_uses EXCLUDE REGEX "^[ \t]*(//|/\\*|\\*)")
    if(_lasecsimul_assert_uses)
        file(STRINGS "${_lasecsimul_source}" _lasecsimul_undef REGEX "^#undef NDEBUG")
        if(NOT _lasecsimul_undef)
            string(APPEND _lasecsimul_assert_errors "\n  ${_lasecsimul_source}")
        endif()
    endif()
endforeach()
if(_lasecsimul_assert_errors)
    message(FATAL_ERROR
        "Teste usa assert() sem '#undef NDEBUG' antes de <assert.h>; em Release ele não "
        "verificaria nada:${_lasecsimul_assert_errors}")
endif()

if(LASECSIMUL_CHECKED_CAMPAIGN_TARGETS)
    foreach(_checked_target IN LISTS LASECSIMUL_CHECKED_CAMPAIGN_TARGETS)
        if(NOT TARGET ${_checked_target})
            message(FATAL_ERROR "Unknown checked campaign target: ${_checked_target}")
        endif()
    endforeach()
    add_custom_target(checked_mcu_campaign DEPENDS ${LASECSIMUL_CHECKED_CAMPAIGN_TARGETS})
endif()
