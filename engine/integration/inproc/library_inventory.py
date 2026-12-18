#!/usr/bin/env python3
"""Inventory actual linked objects and their source/include provenance.

Uses compile_commands.json instead of guessing source names from object names.
This is build evidence, not an automatic legal compatibility decision. Generated
sources, missing provenance and third-party notices still require review.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
from collections import defaultdict
import hashlib
import json
from pathlib import Path
import re
import shlex


def object_names(response, link_map):
    names = {x.replace("\\", "/") for x in shlex.split(response) if x.endswith((".obj", ".o"))}
    archive_part = link_map.split("Discarded input sections", 1)[0]
    for line in archive_part.splitlines():
        match = re.fullmatch(r"([^\s()]+\.(?:obj|o))\s*", line)
        if match:
            names.add(match[1].replace("\\", "/"))
    return names


def depfile_inputs(content):
    """First GCC make rule, including escaped spaces and Windows drive letters."""
    lines = content.replace("\\\r\n", " ").replace("\\\n", " ").splitlines()
    if not lines:
        raise ValueError("dependency file is empty")
    rule = lines[0]
    split = re.search(r":(?:\s|$)", rule)
    if not split:
        raise ValueError("dependency file has no target separator")
    body = rule[split.end():]
    tokens = re.findall(r"(?:\\[ #\\]|[^\s])+", body)
    return [re.sub(r"\\([ #\\])", r"\1", token).replace("$$", "$") for token in tokens]


def inventory(build, source, extra_sources=(), extra_depfiles=()):
    build, source = build.resolve(), source.resolve()
    linked = object_names((build / "lqemu.rsp").read_text(encoding="utf-8"),
                          (build / "lqemu.map").read_text(encoding="utf-8", errors="replace"))
    commands = json.loads((build / "compile_commands.json").read_text(encoding="utf-8"))
    translation_units = {}
    for entry in commands:
        output = entry.get("output")
        if output:
            translation_units[output.replace("\\", "/")] = (Path(entry["directory"]) / entry["file"]).resolve()
    for item in extra_sources:
        obj, path = item.split("=", 1)
        translation_units[obj.replace("\\", "/")] = Path(path).resolve()

    def label(path):
        if path.is_relative_to(source):
            return path.relative_to(source).as_posix()
        if path.is_relative_to(build):
            return "@build/" + path.relative_to(build).as_posix()
        return "@external/" + path.name

    def evidence(path):
        raw = path.read_bytes()
        head = raw[:12000].decode("utf-8", errors="replace")
        spdx = re.findall(r"SPDX-License-Identifier:\s*([^\r\n*]+)", head)
        return {"sha256": hashlib.sha256(raw).hexdigest(), "spdx": sorted(set(s.strip() for s in spdx)),
                "historical_contributions_clause": bool(re.search(r"Contributions\s+after\s+2012-01-13", head, re.I))}

    sources = {}
    unresolved = []
    newer_than_object = set()
    for obj in sorted(linked):
        path = translation_units.get(obj)
        if path is None or not path.is_file():
            unresolved.append(obj)
            continue
        name = label(path)
        if name not in sources:
            sources[name] = {**evidence(path), "objects": []}
        sources[name]["objects"].append(obj)
        object_file = build / obj
        if object_file.exists() and path.stat().st_mtime_ns > object_file.stat().st_mtime_ns:
            newer_than_object.add(name)
    includes = defaultdict(set)
    include_cache = {}
    object_times = {}
    def add_include(active, raw):
        if raw not in include_cache:
            path = (build / raw).resolve()
            include_cache[raw] = (path, path.stat().st_mtime_ns) if path.is_file() and path.is_relative_to(source) else None
        cached = include_cache[raw]
        if cached:
            path, modified = cached
            if path == translation_units.get(active):
                return
            includes[path].add(active)
            if active not in object_times:
                object_file = build / active
                object_times[active] = object_file.stat().st_mtime_ns if object_file.exists() else None
            if object_times[active] is not None and modified > object_times[active]:
                newer_than_object.add(label(path))

    active = None
    for line in (build / "deps.txt").read_text(encoding="utf-8", errors="replace").splitlines():
        if line and not line[0].isspace():
            active = line.split(": #deps", 1)[0].replace("\\", "/")
        elif active in linked and line.strip():
            add_include(active, line.strip())
    extra_with_deps = set()
    for item in extra_depfiles:
        obj, path = item.split("=", 1)
        obj = obj.replace("\\", "/")
        if obj not in linked:
            raise ValueError(f"dependency file names an unlinked object: {obj}")
        for raw in depfile_inputs(Path(path).read_text(encoding="utf-8")):
            add_include(obj, raw)
        extra_with_deps.add(obj)
    headers = {label(path): {**evidence(path), "object_count": len(objects)} for path, objects in sorted(includes.items())}
    return {"scope": "linked object and include provenance; not a distribution approval",
            "linked_objects": len(linked), "source_files": len(sources), "include_files": len(headers),
            "inputs_newer_than_object": sorted(newer_than_object),
            "extra_objects_without_depfiles": sorted(item.split("=", 1)[0].replace("\\", "/") for item in extra_sources
                                                     if item.split("=", 1)[0].replace("\\", "/") not in extra_with_deps),
            "unresolved_objects": unresolved, "sources": sources, "includes": headers}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("source", type=Path)
    parser.add_argument("--extra-source", action="append", default=[])
    parser.add_argument("--extra-depfile", action="append", default=[])
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    result = inventory(args.build, args.source, args.extra_source, args.extra_depfile)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(f"{result['linked_objects']} objects; {result['source_files']} sources; "
          f"{result['include_files']} includes; {len(result['unresolved_objects'])} unresolved objects")
