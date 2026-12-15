# O plugin de um adaptador de MCU: lasecsimul_mcu_adapter(<fonte>...) cria o alvo `adapter`. Comum a todos os fabricantes;
# a tabela do chip e' o chip.hpp da pasta que inclui este arquivo.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(LASECSIMUL_CORE_INCLUDE ${CMAKE_CURRENT_LIST_DIR}/../../core/include)

function(lasecsimul_mcu_adapter)
  add_library(adapter SHARED ${ARGN})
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
    ${LASECSIMUL_CORE_INCLUDE}
    ${CMAKE_CURRENT_SOURCE_DIR} # chip.hpp
  )
  set_target_properties(adapter PROPERTIES CXX_VISIBILITY_PRESET hidden)

  # dladdr(), com que um adaptador acha os seus arquivos a partir do proprio .so, exige libdl em glibc.
  if(NOT WIN32)
    target_link_libraries(adapter PRIVATE ${CMAKE_DL_LIBS})
  endif()

  # <filesystem> faz este alvo depender de libstdc++/libgcc em tempo de execucao no MinGW, e essas DLLs nao estao ao lado
  # do executavel do Core: LoadLibrary falhava em silencio. Estatico resolve sem redistribuir mais DLLs.
  if(MINGW)
    target_link_options(adapter PRIVATE -static -static-libgcc -static-libstdc++)
  endif()
endfunction()

# scripts/build-mcu-adapters.js copia o artefato para build/<plataforma>/adapter.{dll,so,dylib}, como o .lsdevice pede.
