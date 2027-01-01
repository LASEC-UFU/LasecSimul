# Atualizacao de status da auditoria — 01/01/2027

Este adendo atualiza somente os gates com evidencia posterior ao diagnostico de
22/12/2026 em [AUDITORIA_ARQUITETURAL_LQEMU.md](AUDITORIA_ARQUITETURAL_LQEMU.md).
Ele nao aprova a auditoria integral nem converte resultados experimentais em
suporte de produto.

## A01 — entrada Windows `wmain`

**Estado observado: corrigido no alvo MinGW verificado.** O CMake atual aplica
`-municode` a `cpu_checked_dll_client`, `cpu_service_dll_client` e
`cpu_checked_lifecycle_probe` quando `MINGW` esta ativo. Em 01/01/2027 foi
configurado um build novo, fora dos diretorios de build anteriores, com GCC
16.2.0 e Ninja, e o alvo `cpu_checked_dll_client` compilou e linkou:

```text
cmake -S engine -B %TEMP%\lqemu-a01-clean-20270101 -G Ninja
  -DCMAKE_C_COMPILER=C:/SourceCode/tools/msys64/ucrt64/bin/gcc.exe
cmake --build %TEMP%\lqemu-a01-clean-20270101
  --target cpu_checked_dll_client --parallel 2
```

Resultado: configuracao concluida e `cpu_checked_dll_client.exe` criado sem
referencia pendente a `WinMain`. Isso fecha a falha de entrada Unicode para
esse alvo nesta toolchain. Ainda faltam os outros clientes Windows, builds
limpos de todas as variantes e o pacote completo em ambiente independente de
scratchpad; portanto R02 e A05 continuam abertos.

## Estado das demais decisoes

- R00 continua sem parecer independente registrado. A implementacao existente
  e evidencia de progresso, nao substituto para a revisao critica proposta.
- R01 continua parcial: servico Core, sessoes e ensaios de instancias existem,
  mas restart/unload nativo e recuperacao geral de falha nao estao aprovados.
- R03 a R10 continuam parciais conforme a matriz por chip e os documentos de
  execucao. Nao inferir aceite de F411 completo, ESP32 completo, placas AVR,
  SAM3X, FPGA/CLP, fidelidade fisica ou velocidade global a partir de uma fatia.
- A02, A03, A04, A05, A06, A07 e A08 permanecem gates abertos ate evidencia
  especifica provar cada criterio descrito na auditoria principal.

## Proxima sequencia de trabalho

1. Obter revisao independente R00 e registrar divergencias com evidencia.
2. Fechar R01 lifecycle/restart/falha parcial antes de ampliar claims de backend.
3. Fechar R02 com receita e dependencias reconstruiveis, todos os clientes,
   notices e ambiente limpo; A01 sozinho nao basta.
4. Avancar a fatia vertical F411 e consolidar contrato temporal compartilhado,
   mantendo gates distintos para LX6/LX7, AVR, SAM3X e extensoes FPGA/CLP.
5. Executar os gates de fidelidade, desempenho, soak, RSS e distribuicao da
   auditoria; publicar suporte por perfil e capacidade efetivamente testados.
