# O adaptador de um chip da familia ESP32: este fonte com o chip.hpp da pasta que inclui este arquivo (ver
# src/EspChip.hpp).
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(adapter SHARED ${CMAKE_CURRENT_LIST_DIR}/src/EspAdapter.cpp)
if(WIN32)
  target_compile_definitions(adapter PRIVATE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
  )
endif()
if(MSVC)
  # O VSIX precisa ser autocontido: /MT evita depender do VC++ Redistributable da máquina-alvo.
  # A ABI é C e não transfere ownership de alocações do CRT através da fronteira Core<->adapter.
  set_property(TARGET adapter PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
target_include_directories(adapter PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}/../../core/include
  ${CMAKE_CURRENT_SOURCE_DIR} # chip.hpp
)

set_target_properties(adapter PROPERTIES CXX_VISIBILITY_PRESET hidden)

# dladdr() (resolveOwnModuleDirectory em EspAdapter.cpp -- acha o romDir do QEMU relativo ao
# proprio .so, nunca ao CWD do processo do Core) exige linkar libdl explicitamente em glibc.
if(NOT WIN32)
  target_link_libraries(adapter PRIVATE ${CMAKE_DL_LIBS})
endif()

# <filesystem> (resolveDefaultRomDir) faz este alvo passar a depender de libstdc++/libgcc em tempo
# de execucao no MinGW (libstdc++-6.dll/libgcc_s_seh-1.dll, confirmado via `objdump -p adapter.dll`)
# -- essas DLLs nao estao ao lado do executavel do Core (nem no pacote instalado, nem no ctest local
# deste repo), entao LoadLibrary falhava silenciosamente (bug real encontrado rodando os testes
# depois desta mudanca: esp32_adapter/mcu_component/mcu_controller_real_qemu quebraram). Estatico
# resolve isso sem precisar redistribuir mais DLLs.
if(MINGW)
  target_link_options(adapter PRIVATE -static -static-libgcc -static-libstdc++)
endif()

# lasecsimul-cli build copia o artefato gerado para build/<plataforma>/adapter.{dll,so,dylib}
# conforme .lsdevice (ver .spec/archive/legacy-v2/lasecsimul-native-devices.spec, secao 18).
