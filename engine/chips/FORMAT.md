# Compiled chip images, versions 1, 2 and 3

`compile_chip.py` resolves XML inheritance and validates the complete device.
The runtime C reader needs only an immutable binary image. All words are unsigned
32-bit little-endian values; no native C structs or host pointers are serialized.

The compiler retains version 2 by default for existing integrations. `--format 1`
emits the earlier layout only when all register side-effect masks are zero.
`--format 3` adds explicit CPU interrupt-priority metadata; the reader accepts
all three. XML schema version remains 1: the extra attributes are optional.

The 32-byte header contains an eight-byte magic `LQCHIP1\0`, `LQCHIP2\0` or
`LQCHIP3\0`, matching its version, then version, total
byte length, section count (10), string-table offset, string-table byte length,
and the chip name's string offset. The directory has ten 16-byte records:
section number, stride, byte offset, record count. Sections are contiguous in
the order below. The last section is followed immediately by the string table.
String offsets are relative to that table; zero is the empty string. References
are zero-based row indices; `0xffffffff` means absent.

| Section | Fields in each record |
|---|---|
| 1 CPU (v1/v2: 4 words) | model string, architecture string, reset Hz, external IRQ count |
| 1 CPU (v3: 5 words) | the same four words, then implemented interrupt-priority bits |
| 2 memory | name string, base, size, permissions, kind, alias target |
| 3 clock | name string, parent clock, reset Hz, multiplier, divisor |
| 4 peripheral | name string, IP string, version string, base, size, clock |
| 5 IRQ | peripheral, external IRQ number, signal name string |
| 6 DMA | peripheral, request string, controller peripheral, stream, channel |
| 7 pin | pad name string, AF, peripheral, signal string |
| 8 register (v1: 7 words) | peripheral, name string, offset, width in bits, reset, permissions, writable mask |
| 8 register (v2/v3: 10 words) | the same seven words, then W1C mask, W1S mask, read-clear mask |
| 9 parameter | peripheral, name string, integer value |
| 10 source | path string, license note string, SHA256 string |

Permissions use CPU API bits: read=1, write=2, execute=4. Memory kinds are RAM=1,
ROM=2, flash=3, alias=4. Each physical pad has a pin record with AF and peripheral
both absent and an empty signal. Further records describe its routes. AF 255 is
reserved for analog/reset routes rather than an alternate-function selection.

XML register attributes `w1c`, `w1s`, and `read-clear` default to zero. W1C and
W1S masks cannot overlap and must be subsets of the writable mask. They require
write access; read-clear requires read access. Every mask must fit the register
width. The binary reader rechecks these rules independently of the compiler.
The register bank passes these masks to the MCU memory engine: byte/halfword
accesses affect only their selected bit lanes. Format-1 banks use zero side-effect
masks. Reset restores the declared reset value without applying write semantics.

CPU XML `priority-bits` is optional, in 0..8. Zero means unspecified, not a
hardware default. Formats 1/2 cannot encode it and retain their four-word CPU
record; consumers needing explicit topology must request v3 and reject missing
metadata. `lq_chip_cpu_config()` validates the complete image, copies bounded
model/architecture strings and numeric values into owned storage, and preserves
output on refusal. It reports zero priority bits for older formats.

The ARM descriptors use the owned CPU API model names `cortex-m4f` and
`cortex-m3`, not QOM types. The experimental ARM bootstrap maps only the
explicit pairs `cortex-m4f`/`armv7em` and `cortex-m3`/`armv7m` to their native
implementations and validates native limits before any graph mutation.
Other profiles cannot name arbitrary native classes. This
constructs the CPU/core-device graph; it does not implement described MCU
peripherals, public engine lifecycle or a complete chip by itself.

`sam3x8e-core.xml` is a finite CPU/storage bootstrap profile with flash boot
preselected and a fixed nominal 4 MHz clock. Its SRAM window uses the
contiguous addresses 0x20070000 and 0x20080000. SRAM mirrors, ROM/GPNVM,
PMC/PIO/PDC and Arduino Due board support are separate gates. M3 snapshots
are explicitly refused until their model-specific format is accepted.

An override replaces an entire named inherited item. `remove="true"` removes an
inherited item; dangling references fail validation. Peripheral children describe
wiring and data, never code. Shared IRQ numbers are permitted. Address ranges
cannot overlap; aliases map distinct addresses onto the same backing region.

The current F405 descriptor snapshots the supported reference machine and the
adapter's package routing. It is not yet a complete manufacturer's register
inventory: its register section currently contains only the four DBGMCU
registers. Full SVD import and ownership checks remain pending. The standalone
register-bank loader instantiates generic masks/reset/permissions from those
records. The experimental TCG bridge embeds the compiled F405 image and creates
DBGMCU through this loader; other devices retain their existing initialization.
Producing this metadata does not instantiate other peripheral behavior or
replace the QEMU CPU/memory infrastructure.

Format 3 also permits CPU/storage profiles with no peripheral records. A clock
and memory remain mandatory; formats 1/2 retain their peripheral requirement.
The experimental AVR profiles use byte-addressed Flash at zero and the AVR ELF
data-space tag 0x800000 (SRAM at 0x800100), so Harvard spaces remain distinct in
the Core map. Their 16 MHz clock is an explicit experimental choice, not a fuse
reset guarantee. Metadata and file loading do not register an AVR runtime.
