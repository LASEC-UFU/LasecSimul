# Entrega de UART com instante marcado (experimento)

Continuação de `docs/85-lqemu-etapas.md`, depois da entrega do byte, parte 1.
O Core transmite ao QEMU receptor um byte e o instante virtual da amostra do stop.

- Ativação explícita: `LASECSIMUL_UART_LINK=1`; desligado por padrão.
- Adaptadores: ABI 3.13, com detecção de versão antes de acessar os novos slots.
- Transporte: 1.7, evento C2A 13 (`LASEC_AT_C2A_UART_RX_AT`). QEMUs antigos continuam pelo fio.
- `qemu-uart-rx-at.patch`: parte do QEMU recuperada do rascunho; não promovida.
  O patch é sobre `q9/src` (fase A e protótipo P5); a exportação oficial pede
  reaplicação e validação separadas, sem incorporar o protótipo P5.

O diferencial inicial falhou: as placas eram carregadas com a simulação andando
e, nas rodadas divergentes, todos os bytes estavam deslocados em 14.250 ns.
Com a partida alinhada (pausar o Core, carregar ambas, retomar), sete rodadas
intercaladas de cada modo deram linhas idênticas. A evidência está em
`../../benchmarks/results/2026-12-17-uart-timed-aligned.json`.

Reprodução no PowerShell (QEMU candidato com suas DLLs no PATH):

```powershell
node engine/benchmarks/lib/stm32-exato2-diff.mjs --qemu-arm <qemu-system-arm.exe> --rodadas 7 --saida <resultado.json>
```

O aceite completo ainda pede mudanças de formato/roteamento durante um quadro,
múltiplos emissores, reset e pressão de filas. Não há ganho de desempenho aceito
para esta parte. Os testes de `mcu_adapter_components` verificam o decodificador
sem QEMU e não substituem o diferencial.
