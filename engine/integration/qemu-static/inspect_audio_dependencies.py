#!/usr/bin/env python3
"""Record object-level callers of the linked QEMU host-audio implementation.

This is dependency evidence, not proof that a service can be removed or that
the resulting MCU timing/audio behavior is correct.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def inspect(inventory, build, nm):
    data = json.loads(inventory.read_text(encoding="utf-8"))
    owners = {}
    for source, entry in data["sources"].items():
        for obj in entry["objects"]:
            if obj in owners and owners[obj] != source:
                raise ValueError("ambiguous object owner: " + obj)
            owners[obj] = source
    audio_objects = {obj for obj, source in owners.items()
                     if source.startswith(("audio/", "hw/audio/"))}
    if not audio_objects:
        raise ValueError("inventory contains no host-audio objects")
    symbols = {}
    objects = sorted(owners)
    for start in range(0, len(objects), 64):
        batch = objects[start:start + 64]
        result = subprocess.run([str(nm), "-A", "-g", *batch], cwd=build,
                                check=True, capture_output=True, text=True)
        for line in result.stdout.splitlines():
            match = re.fullmatch(r"(.+):(?:[0-9a-fA-F]+)?\s+([A-Za-z?])\s+(\S+)", line)
            if not match:
                raise ValueError("unrecognized nm output: " + line)
            obj, kind, name = match.groups()
            if obj not in owners:
                raise ValueError("unexpected nm object: " + obj)
            symbols.setdefault(obj, []).append((kind, name))
    definitions = {}
    for obj in sorted(audio_objects):
        for kind, name in symbols.get(obj, []):
            if kind.upper() != "U" and not name.startswith(".refptr."):
                definitions.setdefault(name, []).append(obj)
    edges = []
    for obj in objects:
        if obj in audio_objects:
            continue
        for kind, name in symbols.get(obj, []):
            if kind.upper() == "U" and name in definitions:
                edges.append({"callerSource": owners[obj], "callerObject": obj,
                              "symbol": name,
                              "providerSources": sorted({owners[p] for p in definitions[name]})})
    artifacts = {name: sha(build / name) for name in
                 ("qemu-system-arm.exe", "lqemu-arm.dll")}
    return {
        "scope": "static global-symbol dependency inspection; no exclusion or runtime acceptance",
        "inventorySha256": sha(inventory), "inspectorSha256": sha(Path(__file__)),
        "nmSha256": sha(nm), "artifacts": artifacts,
        "inspectedObjects": len(objects),
        "unresolvedInventoryObjects": data["unresolved_objects"],
        "objectHashesSha256": hashlib.sha256(json.dumps(
            {obj: sha(build / obj) for obj in objects}, sort_keys=True,
            separators=(",", ":")).encode()).hexdigest(),
        "audioSources": sorted({owners[obj] for obj in audio_objects}),
        "audioObjects": {obj: sha(build / obj) for obj in sorted(audio_objects)},
        "externalCallers": sorted(edges, key=lambda edge: (edge["callerSource"], edge["symbol"])),
        "limitations": ["Undefined references do not prove a runtime path is reachable.",
                        "Local symbols, dynamic lookup and indirect calls are not a complete call graph.",
                        "MCU I2S/DMA, Core audio and 1x-3x timing require separate functional acceptance."],
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--inventory", type=Path, required=True)
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--nm", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    report = inspect(args.inventory.resolve(), args.build.resolve(), args.nm.resolve())
    args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({"audioSources": len(report["audioSources"]),
                      "externalReferences": len(report["externalCallers"]),
                      "inspectedObjects": report["inspectedObjects"]}))
