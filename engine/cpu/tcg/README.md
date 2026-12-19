# Primitiva de execução TCG

`prepared_run.c` implementa uma fatia limitada de execução real do TCG. É uma
peça interna do adaptador em construção, não o backend completo `LqCpuEngine`.
Nenhuma entrada `tcg-arm` foi registrada como se criação, mapeamento,
interrupções, depuração, estado e destruição já estivessem implementados.

O chamador executa `icount_prepare_for_run`, chama `lq_tcg_run_prepared` na
thread dona fora do BQL e termina com `icount_process_data`, inclusive para
orçamento zero. A primitiva conserva o limite preparado pelo scheduler e
aplica o menor entre esse limite e o pedido. Não pode ser chamada durante
uma execução já ativa; replay e contadores inconsistentes são recusados.
Uma recusa não modifica CPU nem resultado. Zero não chama o executor.

O resultado preserva a exceção bruta devolvida pelo TCG. `slots` mede unidades
consumidas do decrementador icount, mesmo quando parte da contagem foi
publicada durante MMIO. O cálculo usa o restante dos contadores, não presume
que `icount_budget` ficou constante durante a execução. Essas unidades podem
incluir avanço intencional por otimização de espera; não são automaticamente
instruções aposentadas nem ciclos físicos. A conversão para os contadores e
motivos de parada da API pública ainda precisa ser implementada.

O teste liga um executável de componente com os objetos do perfil STM32
existente. Substitui somente o `main`, acrescenta a primitiva e intercepta a
chamada de fatia com `--wrap=tcg_cpu_exec`. A chamada real continua executando
instruções Thumb traduzidas pelo TCG na thread dona. Não substitui o EXE/DLL
aceito nem instala a primitiva na composição de produção.

```powershell
python engine/integration/qemu-static/test_tcg_prepared_run.py <build-qemu> --clock legacy --acceptance <aceite.json> --output <legado.json>
python engine/integration/qemu-static/test_tcg_prepared_run.py <build-qemu> --clock rational --acceptance <aceite.json> --output <racional.json>
```

Ambos os modos passaram com o produtor aceito em
`2026-12-19-host-audio-full.json`: 94 verificações e 201.383 unidades por
execução. Dez fatias de zero até 70.001 conferem PC/registrador com oráculos C
e Python. Há passagem real pelo limite de 65.535, pedido de saída pendente,
contextos inválidos, limite preparado de três diante de pedido `UINT64_MAX`,
leitura/escrita MMIO com publicação de contagem no meio da fatia e WFI.
Não comprova IRQ/wakeup, pedido de outra thread durante a execução, os
timestamps `LqCpuHost`, precisão física de ciclos ou a API pública completa.
