# Aceite estrito de entradas STM32 (R11)

Data: 01/01/2027. Escopo: contrato `AcceptedInputs` no adaptador checked
STM32F411/F405 e publicação no `InputDomain` do Scheduler. Este resultado não
mede throughput nem promove execução em lote.

## Regra implementada

`CheckedStm32GpioAdapter::acceptedInputsStableUntil(at)` só declara a entrada
estável quando há captura de entradas habilitada. O prazo vem de
`checkedPeripheralDeadline(at)`, que recusa GPIO/captura sujos, transação RCC
aberta, modelo parado ou datas internas vencidas. O `CheckedPeripheralGuard`
invalida o produtor de `AcceptedInputs` antes de mudar GPIO ou estado interno;
assim, a promessa é revogada antes da mutação. `McuComponentChecked` combina
esse limite com o dos periféricos antes de publicar a janela comum.

## Reprodução

No checkout Windows/MSVC:

```powershell
python engine/tools/compile_chip.py engine/chips/stm32f411ce-hal-dma.xml --output core/build/chips/checked-peripheral-inputs-test.lqchip
cmake --build core/build --target checked_peripheral_inputs_test --config Release -j 6
core/build/Release/checked_peripheral_inputs_test.exe core/build/chips/checked-peripheral-inputs-test.lqchip - raw
```

Resultado observado: `Peripheral raw passed: cases=30 deadlineNs=10000
futureTimeAccepted=0`. O teste também verifica cobertura `AcceptedInputs` no
caso limpo e ausência de cobertura após cada mutação que exige recusa. Os 30
casos preservaram o estado e recusaram a operação durante a reserva.

O modo `runtime` não foi validado nesta revisão. Com o descritor composto
STM32F405 usado na tentativa, o DLL disponível devolveu `-135` diretamente em
`CheckedCpuSession::start()`, antes de qualquer mapeamento de RAM ou reset; a
falha não veio das asserções do contrato. O fixture agora relata separadamente
start, cada mapeamento e reset para localizar futuras recusas. A execução raw
usa o adaptador STM32 real e o Scheduler/Core real, mas não substitui a
integração com CPU nativa. É necessário reconstruir/diagnosticar o bootstrap do
provedor ARM com seu descritor de campanha original.

## Limites

O resultado abrange apenas o contrato de entradas/periféricos STM32 deste
fixture. Não prova executor futuro sem checkpoint, equivalência de traces em
fatores, IRQ100k a 3x, outros adaptadores, FPGA/CLP, áudio/gráficos ou suporte
completo da placa. Os demais produtores continuam sem promessa de estabilidade
até adotarem uma guarda de revogação equivalente.
