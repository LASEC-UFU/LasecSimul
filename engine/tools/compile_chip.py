#!/usr/bin/env python3
"""Compile LQEMU chip XML to a deterministic, little-endian table image.

No XML parser or Python is needed by the MCU at runtime. The C reader and this
compiler share the format documented in chips/FORMAT.md. No third-party code.
SPDX-License-Identifier: GPL-3.0-or-later
"""
from __future__ import annotations

import argparse
from copy import deepcopy
import hashlib
import json
from pathlib import Path
import struct
import xml.etree.ElementTree as ET

MAGIC = b"LQCHIP2\0"
VERSION = 2
# Section number, words per record. References are zero-based; NONE is absent.
TABLES = {"cpu": (1, 4), "memory": (2, 6), "clock": (3, 5),
          "peripheral": (4, 6), "irq": (5, 3), "dma": (6, 5),
          "pin": (7, 4), "register": (8, 10), "parameter": (9, 3), "source": (10, 3)}
NONE = 0xFFFFFFFF
ACCESS = {"r": 1, "rw": 3, "rx": 5, "rwx": 7, "w": 2}
KINDS = {"ram": 1, "rom": 2, "flash": 3, "alias": 4}


class DescriptorError(ValueError):
    pass


def require(ok, message):
    if not ok:
        raise DescriptorError(message)


def number(value, label, minimum=0, maximum=NONE):
    try:
        result = int(value, 0)
    except (ValueError, TypeError):
        raise DescriptorError(f"{label}: invalid integer {value!r}") from None
    require(minimum <= result <= maximum, f"{label}: integer out of range")
    return result


def attributes(element, required=(), optional=()):
    require(not set(required) - element.attrib.keys(), f"{element.tag}: missing {set(required) - element.attrib.keys()}")
    require(not element.attrib.keys() - set(required) - set(optional), f"{element.tag}: unknown attribute")
    require(not (element.text or "").strip(), f"{element.tag}: text is not allowed")
    for value in element.attrib.values():
        require(value and "\0" not in value and len(value.encode("utf-8")) <= 4096, f"{element.tag}: invalid string")


def read_xml(path: Path):
    raw = path.read_bytes()
    require(len(raw) <= 8 * 1024 * 1024, f"{path}: XML too large")
    require(b"<!DOCTYPE" not in raw.upper() and b"<!ENTITY" not in raw.upper(), "DTD/entities are not supported")
    try:
        return ET.fromstring(raw)
    except ET.ParseError as error:
        raise DescriptorError(f"{path}: {error}") from error


def resolve_xml(path: Path, root: Path | None = None, stack=()):
    path = path.resolve()
    root = root or path.parent
    require(path.is_relative_to(root), "inheritance leaves the descriptor directory")
    require(path not in stack and len(stack) < 32, "inheritance cycle or excessive depth")
    node = read_xml(path)
    require(node.tag == "chip", "expected chip root")
    attributes(node, ("version", "name"), ("extends",))
    require(node.get("version") == "1", "unsupported XML version")
    merged = ET.Element("chip", {"version": "1", "name": node.get("name")})
    if node.get("extends"):
        merged = resolve_xml(path.parent / node.get("extends"), root, (*stack, path))
        merged.set("name", node.get("name"))
    allowed = {"cpu", "memories", "clocks", "peripherals", "pins", "sources"}
    seen = set()
    keys = {"memories": ("memory", "name"), "clocks": ("clock", "name"),
            "peripherals": ("peripheral", "name"), "pins": ("pin", "name"), "sources": ("source", "path")}
    for group in node:
        require(group.tag in allowed and group.tag not in seen, f"unknown/duplicate group: {group.tag}")
        seen.add(group.tag)
        existing = merged.find(group.tag)
        if group.tag == "cpu":
            if existing is not None:
                merged.remove(existing)
            merged.append(deepcopy(group))
            continue
        attributes(group)
        if existing is None:
            existing = ET.SubElement(merged, group.tag)
        child_tag, key = keys[group.tag]
        local_keys = set()
        for item in group:
            require(item.tag == child_tag and item.get(key), f"{group.tag}: expected named {child_tag}")
            identity = item.get(key)
            require(identity not in local_keys, f"duplicate {child_tag}: {identity}")
            local_keys.add(identity)
            old = next((x for x in existing if x.get(key) == identity), None)
            if old is not None:
                existing.remove(old)
            if item.get("remove") == "true":
                attributes(item, (key, "remove"))
                require(old is not None and not len(item), f"cannot remove missing {identity}")
            else:
                existing.append(deepcopy(item))
    return merged


def compile_descriptor(path: Path, format_version=VERSION):
    require(format_version in (1, 2, 3), "unsupported binary format")
    chip = resolve_xml(path)
    strings = bytearray(b"\0")
    string_ids = {"": 0}

    def string(value):
        if value not in string_ids:
            string_ids[value] = len(strings)
            strings.extend(value.encode("utf-8") + b"\0")
        return string_ids[value]

    rows = {name: [] for name in TABLES}
    cpu = chip.find("cpu")
    require(cpu is not None, "missing CPU")
    attributes(cpu, ("model", "architecture", "reset-hz", "irq-lines"), ("priority-bits",))
    require(not len(cpu), "cpu cannot contain children")
    irqs = number(cpu.get("irq-lines"), "irq-lines", 1, 65536)
    rows["cpu"].append((string(cpu.get("model")), string(cpu.get("architecture")),
                        number(cpu.get("reset-hz"), "CPU frequency", 1), irqs,
                        number(cpu.get("priority-bits", "0"), "priority bits", 0, 8)))

    def items(group):
        found = chip.find(group)
        return list(found) if found is not None else []

    clocks = sorted(items("clocks"), key=lambda x: x.get("name"))
    memories = sorted(items("memories"), key=lambda x: x.get("name"))
    peripherals = sorted(items("peripherals"), key=lambda x: x.get("name"))
    ci = {x.get("name"): i for i, x in enumerate(clocks)}
    mi = {x.get("name"): i for i, x in enumerate(memories)}
    pi = {x.get("name"): i for i, x in enumerate(peripherals)}

    def reference(table, value, label):
        require(value in table, f"{label}: unknown reference {value}")
        return table[value]

    for clock in clocks:
        attributes(clock, ("name", "reset-hz"), ("parent", "multiply", "divide"))
        require(not len(clock), "clock cannot contain children")
        parent = reference(ci, clock.get("parent"), "clock") if clock.get("parent") else NONE
        rows["clock"].append((string(clock.get("name")), parent, number(clock.get("reset-hz"), "clock Hz", 1),
                              number(clock.get("multiply", "1"), "multiplier", 1), number(clock.get("divide", "1"), "divider", 1)))
    for i in range(len(clocks)):
        seen = set()
        while i != NONE:
            require(i not in seen, "clock cycle")
            seen.add(i)
            i = rows["clock"][i][1]
    ranges = []
    for memory in memories:
        attributes(memory, ("name", "kind", "base", "size", "access"), ("alias-of",))
        require(not len(memory), "memory cannot contain children")
        require(memory.get("kind") in KINDS and memory.get("access") in ACCESS, "invalid memory kind/access")
        base, size = number(memory.get("base"), "memory base"), number(memory.get("size"), "memory size", 1)
        require(base + size <= 1 << 32, "memory exceeds address space")
        alias = reference(mi, memory.get("alias-of"), "memory") if memory.get("alias-of") else NONE
        require((alias != NONE) == (memory.get("kind") == "alias"), "alias requires alias-of")
        rows["memory"].append((string(memory.get("name")), base, size, ACCESS[memory.get("access")], KINDS[memory.get("kind")], alias))
        ranges.append((base, base + size, memory.get("name")))
    for i, memory in enumerate(rows["memory"]):
        if memory[5] != NONE:
            target = rows["memory"][memory[5]]
            require(target[4] != KINDS["alias"] and target[2] >= memory[2] and target[3] == memory[3], "invalid alias target/size/access")
    for i, peripheral in enumerate(peripherals):
        attributes(peripheral, ("name", "ip", "version", "base", "size", "clock"))
        base, size = number(peripheral.get("base"), "peripheral base"), number(peripheral.get("size"), "peripheral size", 1)
        require(base + size <= 1 << 32, "peripheral exceeds address space")
        rows["peripheral"].append((string(peripheral.get("name")), string(peripheral.get("ip")), string(peripheral.get("version")),
                                   base, size, reference(ci, peripheral.get("clock"), "peripheral clock")))
        ranges.append((base, base + size, peripheral.get("name")))
        names = set()
        for child in peripheral:
            tag = child.tag
            key = (tag, child.get("name", child.get("request", "")), child.get("controller", ""), child.get("stream", ""), child.get("channel", ""))
            require(key not in names, f"duplicate {tag} in {peripheral.get('name')}")
            names.add(key)
            require(not len(child), f"{tag} cannot contain children")
            if tag == "irq":
                attributes(child, ("name", "line"))
                rows[tag].append((i, number(child.get("line"), "IRQ", 0, irqs - 1), string(child.get("name"))))
            elif tag == "dma":
                attributes(child, ("request", "controller", "stream", "channel"))
                rows[tag].append((i, string(child.get("request")), reference(pi, child.get("controller"), "DMA controller"),
                                  number(child.get("stream"), "DMA stream", 0, 255), number(child.get("channel"), "DMA channel", 0, 255)))
            elif tag == "parameter":
                attributes(child, ("name", "value"))
                rows[tag].append((i, string(child.get("name")), number(child.get("value"), "parameter")))
            elif tag == "register":
                attributes(child, ("name", "offset", "width", "reset", "access"), ("write-mask", "w1c", "w1s", "read-clear"))
                width = number(child.get("width"), "register width")
                require(width in (8, 16, 32) and child.get("access") in ACCESS, "invalid register width/access")
                offset = number(child.get("offset"), "register offset")
                require(offset % (width // 8) == 0 and offset + width // 8 <= size, "register alignment/range")
                reset = number(child.get("reset"), "register reset", 0, (1 << width) - 1)
                mask = number(child.get("write-mask", hex((1 << width) - 1)), "write mask", 0, (1 << width) - 1)
                w1c, w1s, rc = (number(child.get(name, "0"), name, 0, (1 << width) - 1) for name in ("w1c", "w1s", "read-clear"))
                require(not (w1c & w1s) and not ((w1c | w1s) & ~mask), "invalid W1C/W1S masks")
                require(not (w1c | w1s) or ACCESS[child.get("access")] & 2, "write side effects on read-only register")
                require(not rc or ACCESS[child.get("access")] & 1, "read-clear on write-only register")
                require(format_version >= 2 or not (w1c | w1s | rc), "side effects require binary format 2")
                require(not any(r[0] == i and r[2] < offset + width // 8 and offset < r[2] + r[3] // 8 for r in rows[tag]), "overlapping registers")
                rows[tag].append((i, string(child.get("name")), offset, width, reset, ACCESS[child.get("access")], mask, w1c, w1s, rc))
            else:
                raise DescriptorError(f"unknown peripheral child: {tag}")
    for left, right in zip(sorted(ranges), sorted(ranges)[1:]):
        require(left[1] <= right[0], f"address overlap: {left[2]}, {right[2]}")
    for pin in sorted(items("pins"), key=lambda x: x.get("name")):
        attributes(pin, ("name",))
        rows["pin"].append((string(pin.get("name")), NONE, NONE, 0))
        routes = set()
        for route in pin:
            require(route.tag == "route", "pin: expected route")
            attributes(route, ("peripheral", "signal", "af"))
            require(not len(route), "route cannot contain children")
            row = (string(pin.get("name")), number(route.get("af"), "AF", 0, 255),
                   reference(pi, route.get("peripheral"), "pin peripheral"), string(route.get("signal")))
            require(row not in routes, "duplicate pin route")
            routes.add(row)
            rows["pin"].append(row)
    for source in sorted(items("sources"), key=lambda x: x.get("path")):
        attributes(source, ("path", "license", "sha256"))
        require(not len(source), "source cannot contain children")
        sha = source.get("sha256")
        require(len(sha) == 64 and all(c in "0123456789abcdef" for c in sha), "invalid source SHA256")
        rows["source"].append(tuple(string(source.get(k)) for k in ("path", "license", "sha256")))
    require(rows["clock"] and rows["memory"] and (rows["peripheral"] or format_version == 3), "empty chip")
    chip_name = string(chip.get("name"))
    offset = 32 + len(TABLES) * 16
    directory, payload = bytearray(), bytearray()
    for name, (kind, words) in TABLES.items():
        if name == "cpu" and format_version == 3: words = 5
        if name == "register" and format_version == 1: words = 7
        directory.extend(struct.pack("<4I", kind, words * 4, offset, len(rows[name])))
        data = b"".join(struct.pack(f"<{words}I", *row[:words]) for row in rows[name])
        payload.extend(data)
        offset += len(data)
    header = struct.pack("<8s6I", f"LQCHIP{format_version}\0".encode(), format_version, offset + len(strings), len(TABLES), offset, len(strings), chip_name)
    return bytes(header + directory + payload + strings), rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("descriptor", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--summary", type=Path)
    parser.add_argument("--format", type=int, choices=(1, 2, 3), default=VERSION)
    args = parser.parse_args()
    try:
        image, rows = compile_descriptor(args.descriptor, args.format)
    except (DescriptorError, OSError) as error:
        parser.exit(1, f"descriptor: {error}\n")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(image)
    if args.summary:
        args.summary.write_text(json.dumps({"format": args.format, "sha256": hashlib.sha256(image).hexdigest(),
                                           "bytes": len(image), "records": {key: len(value) for key, value in rows.items()}}, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
