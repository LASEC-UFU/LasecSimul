# R12 - fonte exata de posicao do MCU checked

## Mudanca

O `CheckedCpuScheduler` publica sua posicao exata em um `atomic<uint64_t>`.
O `McuComponent` agora mantem uma referencia compartilhada para esse mesmo
contador e le a posicao diretamente em `latestVirtualTimeNs()`. Isso retira
do caminho de cada avanco a invocacao de `std::function` e a escrita atomica
duplicada no cache do componente. Ao parar, o runtime copia a posicao final
para o cache e solta a referencia compartilhada. Origem e valor continuam
absolutos/relativos como antes.

O alcance sao os backends checked de MCU que usam `CheckedCpuScheduler`,
incluindo o driver exclusivo e o caminho de servico/coorte. Nenhum contrato de
tempo, MMIO, IRQ, memoria ou estado de circuito foi relaxado. A evidencia
abaixo cobre o fixture ARM; os executaveis de servico Xtensa e dual-core foram
compilados, mas nao executados nesta campanha. FPGA, PLC, audio e graficos nao
usam essa fonte de posicao.

## Verificacao

Build MSVC Release dos alvos:

```powershell
cmake --build build/global-position --config Release --target checked_mcu_session_test checked_xtensa_service_mcu_test checked_xtensa_dual_mcu_test -j 8
```

O build terminou com exit code 0. `build-release.log` preserva a saida.
O CMake nao registra estes fixtures no CTest porque recebem provider,
descritor e parametros externos; os testes ARM foram iniciados diretamente.

Com provider e descritor em caminhos absolutos, os casos foram:

```powershell
checked_mcu_session_test.exe <lqemu-cpu-arm.dll> <stm32f411ce.lqchip> 1.0 16000000 0
checked_mcu_session_test.exe <lqemu-cpu-arm.dll> <stm32f411ce.lqchip> 1.0 16000000 123456789
checked_mcu_session_test.exe <lqemu-cpu-arm.dll> <stm32f411ce.lqchip> 3.0 16000000 0
checked_mcu_session_test.exe <lqemu-cpu-arm.dll> <stm32f411ce.lqchip> 3.0 16000000 123456789
checked_mcu_session_test.exe <lqemu-cpu-arm.dll> <stm32f411ce.lqchip> 0.0 16000000 0
```

Todos terminaram com exit code 0. Em 1,00x e 3,00x, os resultados preservaram
os instantes de escrita, leitura, eco e o valor final de `clockNs()` nos dois
origins. Livre usa o valor zero do Scheduler e passou com origem zero. As
saidas estao nos arquivos `arm-*.log`; a saida do runtime nativo em stderr
esta nos arquivos `*.stderr` correspondentes.

## SHA-256 das entradas e executaveis

```text
1bfd9b84568344ec81802af50acc596e63f0e36709c0719913593d77377f8172  lqemu-cpu-arm.dll
4cf2edcdc87858ad90b46b2bf90c4c7fe3b29d1932022c7c1528caeda461e350  stm32f411ce.lqchip
29557fd1decbd39b7fe9ece752b058409622e94f87aac2a11eb935812d49543c  checked_mcu_session_test.exe
1d6c069691182f482d1f0ee8a0ae29cabebba542eb1d73c87c8ac0be13bdc6b63  checked_xtensa_service_mcu_test.exe
f8f7a4b9c1b0c8fba86805dcce6a10d9c93e422b4e5480f5913b8400861a204c  checked_xtensa_dual_mcu_test.exe
```

## Limite

Nao houve campanha A/B de IRQ100k nem de outra carga de produto. A mudanca
remove operacoes do caminho quente por construcao, mas ainda nao se atribui
ganho numerico de throughput. O aceite global e a meta de 3x continuam abertos.
