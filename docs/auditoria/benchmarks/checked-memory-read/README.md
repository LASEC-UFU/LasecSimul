# Checked memory read microbenchmark

This compares the previous `lq_memory_translate()` followed by
`lq_memory_read()` sequence with the current `CheckedMemoryBus::read()` path.
Both use the same 16 KiB direct RAM map, address order and data. Thirty-one pairs
alternate execution order; each run performs four million 32-bit reads. A
checksum check runs before timing.

Build with MSVC Release and run:

```powershell
cmake -S docs/auditoria/benchmarks/checked-memory-read `
  -B core/build/checked-memory-read-bench `
  -G "Visual Studio 17 2022" -A x64 `
  -DLASEC_ROOT=C:/SourceCode/LasecSimul
cmake --build core/build/checked-memory-read-bench --config Release
core/build/checked-memory-read-bench/Release/checked_memory_read_bench.exe
```

Two recorded runs gave median paired ratios of 1.61628x and 1.65611x. Individual
pair ratios ranged from 1.04x to 2.63x, showing substantial host variance; these
numbers support only the isolated read-loop hypothesis. They do not measure the
full DMA campaign, IRQ100k, or other platforms.
