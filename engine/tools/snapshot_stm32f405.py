#!/usr/bin/env python3
"""Snapshot the existing STM32 machine's wiring into XML (not an SVD importer).

The QEMU source must have the repository's 12-stm32f405 patch applied. This
copies configuration facts, not peripheral implementation code. Verify diffs
when the reference machine changes. SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
from pathlib import Path
import re
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[2]


def snapshot(qemu: Path):
    header = (ROOT / "mcu-adapters/st-stm32f405/chip.hpp").read_text(encoding="utf-8")
    soc = (qemu / "hw/arm/stm32f405_soc.c").read_text(encoding="utf-8")
    constants = (qemu / "include/hw/arm/stm32f405_soc.h").read_text(encoding="utf-8")
    root = ET.Element("chip", version="1", name="stm32f405rg", extends="stm32f4.xml")
    memories = ET.SubElement(root, "memories")
    for name, kind, base, size, access, alias in (
        ("flash", "flash", 0x08000000, 1024 * 1024, "rx", None),
        ("boot", "alias", 0, 1024 * 1024, "rx", "flash"),
        ("sram", "ram", 0x20000000, 128 * 1024, "rwx", None),
        ("ccm", "ram", 0x10000000, 64 * 1024, "rw", None),
        ("system", "rom", 0x1fff0000, 32 * 1024, "rx", None),
        ("options", "rom", 0x1fffc000, 4096, "r", None),
    ):
        item = ET.SubElement(memories, "memory", name=name, kind=kind, base=hex(base), size=hex(size), access=access)
        if alias:
            item.set("alias-of", alias)
    # Refuse to silently snapshot a reference with a different memory layout.
    for define, expected in (("FLASH_SIZE", "1024 * 1024"), ("SRAM_SIZE", "128 * 1024"), ("CCM_SIZE", "64 * 1024")):
        if not re.search(rf"#define\s+{define}\s+\({re.escape(expected)}\)", constants):
            raise ValueError(f"review changed {define} before generating XML")
    peripherals = ET.SubElement(root, "peripherals")
    by_name = {}

    def peripheral(name, ip, base, clock, size=0x400, version="v1"):
        node = ET.SubElement(peripherals, "peripheral", name=name, ip=ip, version=version, base=hex(base), size=hex(size), clock=clock)
        by_name[name] = node
        return node

    def array(name, text):
        found = re.search(rf"{name}\s*[^=]*=\s*\{{(.*?)\}};", text, re.S)
        if not found:
            raise ValueError(f"cannot find array {name}")
        return found.group(1)

    debug = peripheral("DBGMCU", "st-dbgmcu", 0xe0042000, "AHB", version="f4")
    for name, offset, reset, mask in (("IDCODE", "0", "0x10076413", "0"),
                                      ("CR", "4", "0", "0xe7"),
                                      ("APB1_FZ", "8", "0", "0x06e01dff"),
                                      ("APB2_FZ", "12", "0", "0x00070003")):
        ET.SubElement(debug, "register", {"name": name, "offset": offset, "width": "32", "reset": reset,
                                        "access": "rw", "write-mask": mask})
    for port in range(9):
        gpio = peripheral(f"GPIO{chr(65 + port)}", "st-gpio", 0x40020000 + 0x400 * port, "AHB")
        for name, value in (("port", port), ("moder-reset", (0xa8000000, 0x280)[port] if port < 2 else 0),
                            ("pupdr-reset", (0x64000000, 0x100)[port] if port < 2 else 0)):
            ET.SubElement(gpio, "parameter", name=name, value=hex(value))
    names = {}
    for prefix, block, irqs, ip in (("USART", "kUsarts", "usart_irq", "st-usart"),
                                   ("SPI", "kSpis", "spi_irq", "st-spi"),
                                   ("I2C", "kI2cs", "i2c_irq", "st-i2c")):
        addresses = re.findall(r"\{\s*(0x[0-9A-Fa-f]+),\s*Bus::(Apb[12])\s*\}", array(block, header))
        irq_values = [int(n) for n in re.findall(r"\b\d+\b", array(irqs, soc))]
        for i, (addr, bus) in enumerate(addresses):
            name = f"UART{i + 1}" if prefix == "USART" and i in (3, 4) else f"{prefix}{i + 1}"
            names[(prefix, i)] = name
            node = peripheral(name, ip, int(addr, 16), bus.upper())
            values = irq_values[i * 2:i * 2 + 2] if prefix == "I2C" else [irq_values[i]]
            for kind, irq in zip(("event", "error"), values):
                ET.SubElement(node, "irq", name=kind, line=str(irq))
    timer_entries = re.findall(r"\{\s*STM32_TIMER_(\w+),\s*(0x[0-9A-Fa-f]+),\s*STM32_RCC_(APB[12])\((\d+)\),\s*\{([^}]+)\}\s*\}", array("timers", soc))
    if len(timer_entries) != 14:
        raise ValueError("reference must contain all 14 timers")
    for i, (kind, addr, bus, gate, interrupts) in enumerate(timer_entries):
        node = peripheral(f"TIM{i + 1}", "st-timer", int(addr, 16), bus)
        ET.SubElement(node, "parameter", name="counter-bits", value="32" if kind == "GENERAL32" else "16")
        ET.SubElement(node, "parameter", name="channels", value=str({"BASIC": 0, "ONE_CHANNEL": 1, "TWO_CHANNEL": 2}.get(kind, 4)))
        ET.SubElement(node, "parameter", name="advanced", value="1" if kind == "ADVANCED" else "0")
        ET.SubElement(node, "parameter", name="clock-gate", value=gate)
        for name, irq in zip(("update", "capture", "break", "trigger"), re.findall(r"\d+", interrupts)):
            ET.SubElement(node, "irq", name=name, line=irq)
    dma_irqs = re.findall(r"\{([^}]+)\}", array("dma_irq", soc))
    for i, group in enumerate(dma_irqs):
        node = peripheral(f"DMA{i + 1}", "st-dma", 0x40026000 + i * 0x400, "AHB", version="f4")
        for stream, irq in enumerate(re.findall(r"\d+", group)):
            ET.SubElement(node, "irq", name=f"stream{stream}", line=irq)
    for i in range(3):
        node = peripheral(f"ADC{i + 1}", "st-adc", 0x40012000 + i * 0x100, "APB2", size=0x100, version="f4")
        ET.SubElement(node, "irq", name="event", line="18")
    peripheral("ADC_COMMON", "st-adc-common", 0x40012300, "APB2", size=0x100, version="f4")
    # Preserve every stream/channel alternative of every request in the reference.
    for family, number, line, spots in re.findall(r"\{\s*FROM_(\w+),\s*(\d+),\s*(\w+),\s*\{([^}]+)\}\s*\}", array("dma_requests", soc)):
        n = int(number)
        owner = names.get(("USART", n - 1), f"USART{n}") if family == "USART" else f"{family.replace('TIMER', 'TIM')}{n}"
        request = line.rsplit("_DMA_", 1)[-1].lower() if "_DMA_" in line else "sample"
        for spot in re.findall(r"0x[0-9a-fA-F]+", spots):
            value = int(spot, 16)
            ET.SubElement(by_name[owner], "dma", request=request, controller=f"DMA{value >> 8}", stream=str((value >> 4) & 15), channel=str(value & 15))
    pins = ET.SubElement(root, "pins")
    pads = {f"P{port}{bit}": ET.SubElement(pins, "pin", name=f"P{port}{bit}") for port in "ABC" for bit in range(16)}
    for name in ("PD2", "PH0", "PH1", "NRST"):
        pads[name] = ET.SubElement(pins, "pin", name=name)
    routes = re.findall(r"\{pinLine\('([A-I])',\s*(\d+)\),\s*(\d+),\s*SignalKind::(\w+),\s*(timChannel\(\d+,\s*\d+\)|\d+)\}", header)
    if not routes:
        raise ValueError("no alternate functions found")
    for port, bit, af, kind, index in routes:
        pad = pads[f"P{port}{bit}"]
        if kind.startswith("Tim"):
            if index.startswith("timChannel"):
                timer, channel = re.findall(r"\d+", index)
                signal = f"ch{channel}" + ("n" if kind == "TimChN" else "")
            else:
                timer, signal = str(int(index) + 1), kind[3:].lower()
            owner = f"TIM{timer}"
        else:
            prefix = next(p for p in ("Usart", "Spi", "I2c") if kind.startswith(p))
            owner, signal = names[(prefix.upper(), int(index))], kind[len(prefix):].lower()
        ET.SubElement(pad, "route", peripheral=owner, signal=signal, af=af)
    for channel, (port, bit) in enumerate([("A", i) for i in range(8)] + [("B", i) for i in range(2)] + [("C", i) for i in range(6)]):
        for adc in range(1, 4):
            ET.SubElement(pads[f"P{port}{bit}"], "route", peripheral=f"ADC{adc}", signal=f"in{channel}", af="255")
    ET.SubElement(pads["NRST"], "route", peripheral="RCC", signal="nrst", af="255")
    sources = ET.SubElement(root, "sources")
    for path, license_text in ((ROOT / "mcu-adapters/st-stm32f405/chip.hpp", "GPL-3.0-or-later"),
                               (ROOT / "devices/qemu-esp32/patches/9.2.2/12-stm32f405.patch", "see per-file headers")):
        ET.SubElement(sources, "source", path=path.relative_to(ROOT).as_posix(), license=license_text,
                      sha256=hashlib.sha256(path.read_bytes()).hexdigest())
    ET.indent(root, space="  ")
    return ET.tostring(root, encoding="utf-8", xml_declaration=True) + b"\n"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu-source", type=Path, default=ROOT / "build/qemu/windows/src")
    parser.add_argument("--output", type=Path, default=ROOT / "engine/chips/stm32f405.xml")
    args = parser.parse_args()
    args.output.write_bytes(snapshot(args.qemu_source))
