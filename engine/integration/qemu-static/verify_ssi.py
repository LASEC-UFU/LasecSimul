#!/usr/bin/env python3
"""Verify owned SSI facade and synchronous signal rules in the MCU profile.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
from verify_notify import verify
ROOT = Path(__file__).resolve().parents[3]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("inventory", "source", "dll", "exe", "differential", "spi-firmware", "contracts", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    try:
        manifest = json.loads((args.source / ".lqemu-static-ssi.json").read_text(encoding="utf-8"))
        if manifest.get("reference_contract_only", True): raise ValueError("SSI source is the test-only reference, not the replacement")
        contracts = json.loads(args.contracts.read_text(encoding="utf-8"))
        if not contracts["passed"] or contracts["runs"]["candidate"]["checks"] < 21: raise ValueError("actual SSI QOM contracts did not pass")
        if contracts["runs"]["candidate"]["exe_sha256"] != hashlib.sha256(args.exe.read_bytes()).hexdigest(): raise ValueError("SSI contracts tested another executable")
        for name, digest in contracts["sources"].items():
            if hashlib.sha256((ROOT / name).read_bytes()).hexdigest() != digest: raise ValueError(f"stale SSI contracts: {name}")
        result = verify(args.inventory, args.source, args.dll, args.differential,
                        manifest_name=".lqemu-static-ssi.json",
                        entries=(("sources", "hw/ssi/ssi.c"), ("includes", "include/lqemu/spi.h"), ("includes", "hw/ssi/lqemu-ssi-selftest.inc")),
                        scope="SSI facade/synchronous frame and CS rules only; not complete signal engine, migration or distribution approval")
        spi = json.loads(args.spi_firmware.read_text(encoding="utf-8"))
        if not spi["passed"] or spi["binaries"]["b"]["dllSha256"] != result["dll_sha256"]: raise ValueError("SPI firmware evidence failed or tested another DLL")
        cases = {"spi-m3-b3-t1.elf", "spi-m4-b3-t1.elf", "hal-spi-b3.elf"}
        if len(spi["runs"]) != 6 or {(r["firmware"], r["version"]) for r in spi["runs"]} != {(f, v) for f in cases for v in ("a", "b")}:
            raise ValueError("SPI firmware coverage incomplete")
        for case in cases:
            rows = [r for r in spi["runs"] if r["firmware"] == case]
            if any(not r["same"] or r["startupNs"] != 0 or not r["fiberConfirmed"] or len(r["lines"]) != 3 for r in rows) or rows[0]["lines"] != rows[1]["lines"]:
                raise ValueError("SPI firmware lines or execution evidence differ")
            image = spi["firmware"][case]
            if hashlib.sha256(Path(image["image"]).read_bytes()).hexdigest() != image["sha256"]: raise ValueError("SPI firmware changed since testing")
        result["contracts_sha256"] = hashlib.sha256(args.contracts.read_bytes()).hexdigest()
        result["spi_firmware_sha256"] = hashlib.sha256(args.spi_firmware.read_bytes()).hexdigest()
    except (ValueError, KeyError, OSError) as error:
        parser.exit(1, f"SSI acceptance rejected: {error}\n")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(f"SSI replacement verified: {result['differential_runs']} runs")
