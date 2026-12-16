#!/usr/bin/env python3
"""A base do QEMU do LasecSimul: preparar, atualizar, exportar, testar, comparar, promover e voltar atras.

Tudo o que define a base esta' em devices/qemu-esp32/qemu.json: repositorio, tag e commit, os conjuntos de patches na
ordem, as opcoes de compilacao, as ROMs e o que cada chip usa. Passo a passo: docs/73-qemu-atualizacao.md.

  status                      mostra a base e confere patches, ROMs e o executavel com os hashes registrados
  prepare <pasta>             baixa o commit, confere a tag e aplica os patches (os scripts de compilacao usam este)
  try <tag ou commit> <pasta> o mesmo sobre outra base: conta, por conjunto, o que nao se aplicou; nao muda a definicao
  export <pasta> [--tag T]    refaz os patches a partir de um fonte alterado; com --tag, adota a base nova
  configure-args, configure-stamp <plataforma> [--build B]  as opcoes do configure (usados pelos scripts de compilacao);
                              --build: uma compilacao extra (build.extra), como o qemu-system-arm do STM32
  provenance <executavel> <plataforma> [--build B]  o texto de procedencia
  models <executavel>         so' os testes dos modelos (tests/qtest/esp e os das compilacoes extras), sem firmware
  test <executavel>           os testes de aceite: modelos, bateria do ESP32, placas, partida e depurador
  compare <executavel> [--against <outro>]  a velocidade dos dois, alternados
  promote <pasta do dist>     depois dos testes: troca o executavel versionado e registra os hashes
  rollback                    volta ao conjunto anterior inteiro (executavel, definicao, patches, ROMs e hashes)
"""
import argparse
import concurrent.futures
import datetime
import fnmatch
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HOME = ROOT / "devices" / "qemu-esp32"
DEFINITION = HOME / "qemu.json"
CERTIFICATE = ROOT / "orchestrator" / ".ai" / "QEMU_RUNTIME.json"
# O conjunto que muda junto numa promocao e volta junto num rollback.
COMPATIBLE_SET = ["devices/qemu-esp32", "orchestrator/.ai/QEMU_RUNTIME.json"]


def fail(text):
    print(f"[qemu] {text}", file=sys.stderr)
    sys.exit(1)


def load():
    return json.loads(DEFINITION.read_text(encoding="utf-8"))


def save(definition):
    DEFINITION.write_text(json.dumps(definition, ensure_ascii=False, indent=2) + "\n", encoding="utf-8", newline="\n")


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as file:
        for block in iter(lambda: file.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def git(where, *args, check=True, capture=True, **options):
    result = subprocess.run(["git", "-C", str(where), *args], text=True, encoding="utf-8", errors="replace",
                            stdout=subprocess.PIPE if capture else None, stderr=subprocess.PIPE if capture else None, **options)
    if check and result.returncode:
        fail(f"git {' '.join(args[:3])}: {(result.stderr or '').strip()}")
    return result


def patch_path(definition, entry):
    return HOME / definition["patchDirectory"] / entry["file"]


def fetch(definition, source, where):
    """O commit exato em `where`, sem nada alem dele. A tag, quando ha', tem de apontar para ele."""
    where.mkdir(parents=True, exist_ok=True)
    if not (where / ".git").exists():
        if any(where.iterdir()):
            fail(f"{where} nao esta' vazia e nao e' um fonte do QEMU")
        git(where, "init", "-q")
        git(where, "config", "core.autocrlf", "false")
    marker = where / ".git" / "lasecsimul-source"
    if not marker.exists() and git(where, "rev-parse", "-q", "--verify", "HEAD", check=False).returncode == 0:
        fail(f"{where} e' um repositorio que este comando nao criou: use outra pasta")
    marker.write_text("criado por scripts/qemu.py\n")
    repository = definition["source"]["repository"]
    wanted = source.get("commit")
    reference = f"refs/tags/{source['tag']}" if source.get("tag") else wanted
    git(where, "fetch", "-q", "--depth", "1", repository, reference, capture=False)
    commit = git(where, "rev-parse", "FETCH_HEAD^0").stdout.strip()
    if wanted and commit != wanted:
        fail(f"a tag {source.get('tag')} aponta para {commit}, e a definicao pede {wanted}: a base mudou de lugar")
    git(where, "checkout", "-q", "--force", "--detach", commit)
    git(where, "clean", "-qfdx")
    return commit


def apply(definition, where, three_way):
    """Aplica os conjuntos na ordem. Com `three_way`, deixa os marcadores de conflito e devolve o relato."""
    report = []
    for entry in definition["patches"]:
        path = patch_path(definition, entry)
        if sha256(path) != entry.get("sha256"):
            fail(f"{path.name} nao e' o patch registrado em qemu.json (rode: qemu.py export)")
        options = ["--3way"] if three_way else []
        result = git(where, "apply", "--index", "--whitespace=nowarn", *options, str(path), check=False)
        conflicts = sorted(set(re.findall(r"^U (.+)$", result.stderr or "", re.M)))
        missing = sorted(set(re.findall(r"^error: (.+?): (?:does not exist|patch does not apply|No such file)", result.stderr or "", re.M)))
        report.append((entry, result.returncode == 0, conflicts, missing, result.stderr or ""))
        if result.returncode and not three_way:
            fail(f"{path.name} nao se aplica:\n{result.stderr}")
    return report


def tree_of(where):
    git(where, "add", "-A")
    return git(where, "write-tree").stdout.strip()


def command_status(args):
    definition = load()
    source = definition["source"]
    problems = 0
    print(f"Base: {source['repository']} {source['tag']} ({source['commit']})")
    for entry in definition["patches"]:
        path = patch_path(definition, entry)
        good = path.exists() and sha256(path) == entry.get("sha256")
        problems += not good
        print(f"  {'ok ' if good else 'DIFERENTE'} {entry['file']}: {entry['title']}")
    for rom, expected in definition["roms"].items():
        path = HOME / "bin" / rom
        good = path.exists() and sha256(path) == expected
        problems += not good
        print(f"  {'ok ' if good else 'DIFERENTE'} ROM {rom}")
    for platform, runtime in definition["runtime"].items():
        path = HOME / runtime["directory"] / runtime["executable"]
        actual = sha256(path) if path.exists() else "ausente"
        good = actual == runtime["sha256"]
        problems += not good
        print(f"  {'ok ' if good else 'DIFERENTE'} {platform}: {runtime['executable']} {actual}")
        for name, expected in runtime.get("extra", {}).items():
            path = HOME / runtime["directory"] / name
            actual = sha256(path) if path.exists() else "ausente"
            problems += actual != expected
            print(f"  {'ok ' if actual == expected else 'DIFERENTE'} {platform}: {name} {actual}")
    if definition.get("previous"):
        print(f"Anterior: {definition['previous']['note']} (git {definition['previous']['gitCommit'][:12]})")
    sys.exit(1 if problems else 0)


def command_prepare(args):
    definition = load()
    where = Path(args.directory).resolve()
    if (where / ".git" / "lasecsimul-source").exists() and tree_of(where) == definition["source"]["tree"]:
        print(f"[qemu] {where} ja' e' o fonte registrado")
        return
    fetch(definition, definition["source"], where)
    apply(definition, where, three_way=False)
    tree = tree_of(where)
    if definition["source"].get("tree") and tree != definition["source"]["tree"]:
        fail(f"o fonte preparado ({tree}) nao e' o registrado ({definition['source']['tree']})")
    print(f"[qemu] {definition['source']['tag']} + {len(definition['patches'])} conjuntos de patches em {where}")


def command_try(args):
    definition = load()
    where = Path(args.directory).resolve()
    is_commit = re.fullmatch(r"[0-9a-f]{40}", args.base) is not None
    commit = fetch(definition, {"commit": args.base} if is_commit else {"tag": args.base}, where)
    # A base de agora junto: sem os arquivos dela nao ha' aplicacao em tres vias.
    git(where, "fetch", "-q", "--depth", "1", definition["source"]["repository"], definition["source"]["commit"], capture=False)
    clean = True
    print(f"Base {args.base} = {commit}")
    for entry, applied, conflicts, missing, _ in apply(definition, where, three_way=True):
        clean = clean and applied and not conflicts
        state = "aplicado" if applied and not conflicts else "COM CONFLITO" if conflicts else "NAO APLICADO"
        print(f"  {entry['file']}: {state}")
        for file in conflicts:
            print(f"      resolver: {file}")
        for file in missing:
            print(f"      o arquivo mudou de lugar ou sumiu: {file}")
        if conflicts or missing:
            print(f"      depende disto: {', '.join(entry['protects'])}")
    print("Nada foi mudado em devices/qemu-esp32. " + (
        "Compile e teste esta pasta." if clean else "Resolva na pasta, compile, teste e so' entao rode: qemu.py export <pasta> --tag <tag>."))
    sys.exit(0 if clean else 1)


def command_export(args):
    definition = load()
    where = Path(args.directory).resolve()
    source = definition["source"]
    if args.tag:
        # Sem "^{}" na linha de comando: o git do MSYS perde as chaves. A tag anotada aparece duas vezes; vale a que
        # aponta para o commit.
        lines = [line.split() for line in git(where, "ls-remote", "--tags", source["repository"]).stdout.splitlines()]
        found = {name: commit for commit, name in (line for line in lines if len(line) == 2)}
        commit = found.get(f"refs/tags/{args.tag}^{{}}") or found.get(f"refs/tags/{args.tag}")
        if not commit:
            fail(f"a tag {args.tag} nao existe em {source['repository']}")
        source.update(tag=args.tag, commit=commit)
        definition["patchDirectory"] = "patches/" + (re.search(r"\d+\.\d+\.\d+", args.tag) or [args.tag])[0]
    base = source["commit"]
    tree = tree_of(where)
    changed = git(where, "diff", "--name-only", "--no-renames", base, tree).stdout.split("\n")
    changed = [file for file in changed if file]
    owners = sorted(definition["patches"], key=lambda entry: not entry.get("claimsFirst"))
    files = {entry["file"]: [] for entry in definition["patches"]}
    for file in changed:
        owner = next((entry for entry in owners if any(fnmatch.fnmatch(file, pattern) for pattern in entry["paths"])), None)
        if not owner:
            fail(f"nenhum conjunto de patches e' dono de {file}: acrescente o caminho em qemu.json")
        files[owner["file"]].append(file)
    directory = HOME / definition["patchDirectory"]
    directory.mkdir(parents=True, exist_ok=True)
    for entry in definition["patches"]:
        if not files[entry["file"]]:
            fail(f"{entry['file']} ficou vazio: tire-o de qemu.json")
        diff = subprocess.run(["git", "-C", str(where), "diff", "--binary", "--no-renames", "--no-color", "--full-index",
                               base, tree, "--", *files[entry["file"]]], stdout=subprocess.PIPE, check=True).stdout
        header = [entry["title"], "", f"Base: {source['tag']} ({base})"]
        for label, value in (("Problema", entry["problem"]), ("Por que", entry["why"]), ("Depende de", ", ".join(entry["depends"])),
                             ("Protegido por", ", ".join(entry["protects"])), ("No upstream", entry["upstream"]), ("Sai quando", entry["retire"])):
            if value:
                header.append(f"{label}: {value}")
        text = ("\n".join(header) + "\n---\n").encode("utf-8") + diff
        path = directory / entry["file"]
        path.write_bytes(text)
        entry["sha256"] = hashlib.sha256(text).hexdigest()
        print(f"  {entry['file']}: {len(files[entry['file']])} arquivos")
    source["tree"] = tree
    save(definition)
    print(f"[qemu] exportado; fonte final {tree}")


def accepted_cflags(cflags):
    """As que o compilador desta maquina aceita. As do qemu.json desligam protecoes que o QEMU so' liga quando o
    compilador as tem: o gcc 11 (Ubuntu 22.04) nao conhece -ftrivial-auto-var-init, e com ela o configure acha que
    nem ha' compilador."""
    compiler = os.environ.get("CC") or shutil.which("cc") or shutil.which("gcc")
    if not compiler:
        return cflags
    kept = [flag for flag in cflags.split() if subprocess.run(
        [compiler, "-Werror", flag, "-x", "c", "-c", "-o", os.devnull, "-"], input="", text=True,
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0]
    return " ".join(kept)


def extra_build(definition, name):
    """A compilacao extra `name` (build.extra de qemu.json): outro alvo do mesmo fonte, num diretorio proprio."""
    found = next((entry for entry in definition["build"].get("extra", []) if entry["name"] == name), None)
    if not found:
        fail(f"qemu.json nao tem a compilacao {name}")
    return found


def configure_list(definition, platform, name=None, quote=False):
    build = definition["build"]
    extra = extra_build(definition, name) if name else None
    cflags = accepted_cflags(build["cflags"])
    cflags_option = [f"--extra-cflags='{cflags}'" if quote else f"--extra-cflags={cflags}"] if cflags else []
    return [f"--target-list={extra['target'] if extra else build['target']}", *(f"--enable-{option}" for option in build["enable"]),
            *build["options"], *(extra["options"] if extra else []), *cflags_option, *build["platforms"][platform]["options"]]


def command_configure_args(args):
    print("\n".join(configure_list(load(), args.platform, args.build)))


def command_configure_stamp(args):
    """O que obriga a compilar do zero: o fonte (com os patches) e as opcoes. Refeito o fonte, os arquivos do meson tem
    data nova, e o meson do MSYS2 nao sabe se configurar de novo sozinho."""
    definition = load()
    print(hashlib.sha256(json.dumps([definition["source"]["tree"], definition["build"], args.platform, args.build]).encode()).hexdigest())


def command_provenance(args):
    definition = load()
    source = definition["source"]
    print(f"QEMU: {source['repository']} {source['tag']}\nCommit: {source['commit']}\nSource tree with the patches: {source['tree']}")
    print("Patches:\n" + "\n".join(f"  {entry['sha256']}  {entry['file']}" for entry in definition["patches"]))
    print("Configure: " + " ".join(configure_list(definition, args.platform, args.build, quote=True)))
    print(f"Executable SHA-256: {sha256(args.executable)}")


def core_test(name):
    suffix = ".exe" if os.name == "nt" else ""
    for candidate in (ROOT / "core" / "build" / "Release" / (name + suffix), ROOT / "core" / "build" / (name + suffix)):
        if candidate.exists():
            return candidate
    fail(f"falta compilar o teste {name} do Core")


# Firmwares que esperam de jeitos diferentes: delay() com os dois nucleos, o LEDC, a serial.
LOOP_GUESTS = ("guest_dual_core", "guest_ledc_fade", "guest_uart_echo")
EXAMPLE = ROOT / "examples" / "esp32s3-primeiros-passos"


def runtime_environment(definition):
    environment = dict(os.environ)
    if os.name == "nt":
        # As DLLs do pacote, que ficam ao lado do executavel versionado: e' com elas que o candidato vai rodar.
        environment["PATH"] = f"{HOME / definition['runtime']['win32-x64']['directory']}{os.pathsep}{environment['PATH']}"
    return environment


def extra_executables(definition, executable):
    """Os executaveis das compilacoes extras, ao lado de `executable` (o mesmo dist)."""
    suffix = ".exe" if os.name == "nt" else ""
    return {entry["name"]: Path(executable).resolve().parent / (entry["executable"] + suffix) for entry in definition["build"].get("extra", [])}


def command_models(args):
    """Os testes dos modelos (tests/qtest/esp e os das compilacoes extras), cada caso num processo: uma afirmacao falsa
    encerra o processo inteiro."""
    definition = load()
    candidate = Path(args.executable).resolve()
    failed = run_models(definition, candidate, candidate.parent.parent / "out", "tests/qtest/esp/esp-qtest", "xtensa", "/esp/")
    for entry in definition["build"].get("extra", []):
        if entry.get("models"):
            failed += run_models(definition, extra_executables(definition, candidate)[entry["name"]],
                                 candidate.parent.parent / f"out-{entry['name']}", entry["models"], entry["target"].split("-")[0],
                                 f"/{Path(entry['models']).parent.name}/")
    sys.exit(1 if failed else 0)


def run_models(definition, candidate, out, suite_path, architecture, marker):
    """Uma suite de modelos com `candidate`; devolve quantos casos falharam."""
    suffix = ".exe" if os.name == "nt" else ""
    suite = out / (suite_path + suffix)
    if not suite.exists() or not candidate.exists():
        fail(f"falta {suite} ou {candidate}: saem da mesma compilacao")
    # Ao lado da compilacao o QEMU acha as ROMs; o nome tem de terminar em -system-<arquitetura>.
    copied = out / (f"aceite-system-{architecture}" + suffix)
    shutil.copyfile(candidate, copied)
    copied.chmod(0o755)
    environment = {**runtime_environment(definition), "QTEST_QEMU_BINARY": str(copied).replace("\\", "/")}
    listed = subprocess.run([str(suite), "-l"], cwd=out, env=environment, capture_output=True, text=True, stdin=subprocess.DEVNULL)
    cases = [line.lstrip("# ").strip() for line in listed.stdout.splitlines() if marker in line]
    if not cases:
        fail(f"a suite nao listou nenhum caso (saida {listed.returncode}): {listed.stdout[-400:]}{listed.stderr[-400:]}")

    def run(case):
        try:
            ran = subprocess.run([str(suite), "--tap", "-k", "-p", case], cwd=out, env=environment, capture_output=True, text=True,
                                 stdin=subprocess.DEVNULL, timeout=120)
        except subprocess.TimeoutExpired:
            return case, False, "120 s sem terminar"
        reason = next((line for line in (ran.stdout + ran.stderr).splitlines() if "ERROR:" in line or "Broken pipe" in line), "nao rodou")
        return case, f"ok 1 {case}" in ran.stdout and ran.returncode == 0, reason

    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        results = list(pool.map(run, cases))
    for case, passed, reason in results:
        if not passed:
            print(f"  FALHOU {case}: {reason[:300]}")
    failed = sum(not passed for _, passed, _ in results)
    print(f"[qemu] modelos {suite.stem}: {len(cases) - failed} de {len(cases)} casos")
    copied.unlink(missing_ok=True)
    return failed


def command_test(args):
    definition = load()
    executable = str(Path(args.executable).resolve())
    extras = extra_executables(definition, executable)
    arm = str(extras["arm"]) if "arm" in extras else None
    environment = {**runtime_environment(definition), "LASECSIMUL_TEST_QEMU_BINARY": executable,
                   **({"LASECSIMUL_TEST_QEMU_ARM": arm} if arm else {})}
    chips = list(definition["chips"])
    esp_chips = [chip for chip in chips if not definition["chips"][chip].get("executable")]
    stm32_chips = [chip for chip in chips if definition["chips"][chip].get("executable") == "qemu-system-arm"]
    board = ["node", ROOT / "scripts/test-mcu-board.mjs", "--qemu", executable, *(["--qemu-arm", arm] if arm else []), "--boards"]
    make = ["make", "-C"]
    steps = [
        ("modelos da Espressif", [sys.executable, ROOT / "scripts/qemu.py", "models", executable]),
        # Uma corrida entre threads so' aparece as vezes: cinco rodadas.
        *((f"handshake e transporte {turn}/5", [core_test("vnext_b_attachment_test")]) for turn in range(1, 6)),
        ("partida pelo Core", [core_test("mcu_controller_real_qemu_test")]),
        ("rodar de novo", [core_test("mcu_restart_stress_test")]),
        ("bateria do ESP32", ["node", ROOT / "scripts/test-esp32-firmware.mjs", "--qemu", executable]),
        ("atalhos dos lacos", ["node", ROOT / "scripts/test-loop-skip.mjs", f"--qemu={executable}", "--seconds=2",
                               *(f"-={ROOT / 'vnext_prototype' / guest / '.pio/build/esp32dev/merged.bin'}" for guest in LOOP_GUESTS)]),
        ("atalhos dos lacos no S3", ["node", ROOT / "scripts/test-loop-skip.mjs", f"--qemu={executable}", "--seconds=2",
                                     f"{EXAMPLE / 'primeiros-passos.lsproj'}={EXAMPLE / 'primeiros-passos.bin'}"]),
        # Os firmwares do STM32 saem do arm-none-eabi-gcc (o do MSYS2 no Windows); o do HAL baixa o STM32Cube conferido.
        *((f"firmware {folder}", [*make, ROOT / "vnext_prototype" / folder]) for folder in ("guest_stm32_selftest", "guest_stm32_hal")
          if stm32_chips),
        *((f"placa {chip}", [*board, chip]) for chip in (*chips, "esp32s3_otg")),
        *((f"placa {chip} pelo STM32Cube/HAL", [*board, chip, "--stm32-image", "vnext_prototype/guest_stm32_hal/build/hal.elf"])
          for chip in stm32_chips),
        *((("depurador do STM32", ["node", ROOT / "scripts/test-stm32-gdb.mjs", "--qemu-arm", arm]),) if stm32_chips else ()),
        ("dois iguais na mesma sessao", [*board, f"{esp_chips[-1]},{esp_chips[-1]}"]),
        *((f"dois {chip} na mesma sessao", [*board, f"{chip},{chip}"]) for chip in stm32_chips),
        ("todos os chips na mesma sessao", [*board, ",".join(chips)]),
    ]
    failed = []
    for name, command in steps:
        print(f"== {name}", flush=True)
        if subprocess.run([str(part) for part in command], cwd=ROOT, env=environment).returncode:
            failed.append(name)
    evidence = {"executable": sha256(executable), "extra": {path.name: sha256(path) for path in extras.values()},
                "tree": definition["source"]["tree"], "passed": not failed,
                "at": datetime.datetime.now().astimezone().isoformat(timespec="seconds"), "steps": [name for name, _ in steps], "failed": failed}
    target = Path(executable).parent / "ACCEPTANCE.json"
    target.write_text(json.dumps(evidence, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(f"{'FALHOU: ' + ', '.join(failed) if failed else 'Tudo passou'} ({target})")
    sys.exit(1 if failed else 0)


def command_compare(args):
    runtime = load()["runtime"]["win32-x64" if os.name == "nt" else "linux-x64"] if not args.against else None
    against = args.against or str(HOME / runtime["directory"] / runtime["executable"])
    command = ["node", str(ROOT / "scripts/benchmark-esp32-projects.mjs"), "--rate=0"]
    for round_number in range(args.rounds):
        for label, executable in (("candidato", args.executable), ("referencia", against)):
            print(f"== volta {round_number + 1}: {label}", flush=True)
            subprocess.run([*command, f"--qemu={Path(executable).resolve()}", *args.rest], cwd=ROOT, check=True)


def command_promote(args):
    definition = load()
    dist = Path(args.directory).resolve()
    runtime = definition["runtime"]["win32-x64"]
    candidate = dist / runtime["executable"]
    evidence_path = dist / "ACCEPTANCE.json"
    if not candidate.exists() or not evidence_path.exists():
        fail(f"{dist} precisa do {runtime['executable']} e do ACCEPTANCE.json de qemu.py test")
    digest = sha256(candidate)
    evidence = json.loads(evidence_path.read_text(encoding="utf-8"))
    if not evidence["passed"] or evidence["executable"] != digest:
        fail("os testes de aceite nao passaram, ou sao de outro executavel")
    if evidence["tree"] != definition["source"]["tree"]:
        fail("o executavel testado nao e' deste fonte: compile de novo depois do export")
    extras = {path.name: path for path in extra_executables(definition, candidate).values()}
    for name, path in extras.items():
        if not path.exists() or evidence.get("extra", {}).get(name) != sha256(path):
            fail(f"{name} falta em {dist} ou nao e' o testado")
    target = HOME / runtime["directory"] / runtime["executable"]
    previous = sha256(target)
    if previous == digest:
        fail("este executavel ja' e' o atual")
    last = git(ROOT, "log", "-1", "--format=%H", "--", str(target.relative_to(ROOT))).stdout.strip()
    if git(ROOT, "status", "--porcelain", "--", str(target.relative_to(ROOT))).stdout.strip():
        fail(f"{target.name} tem mudanca nao commitada: o rollback nao teria para onde voltar")
    note = args.previous_note or git(ROOT, "log", "-1", "--format=%s", last).stdout.strip()
    previous_extra = {name: sha256(target.parent / name) for name in extras if (target.parent / name).exists()}
    definition["previous"] = {"gitCommit": last, "sha256": previous, "extra": previous_extra, "note": note}
    runtime["sha256"] = digest
    runtime["extra"] = {name: sha256(path) for name, path in extras.items()}
    shutil.copyfile(candidate, target)
    for name, path in extras.items():
        shutil.copyfile(path, target.parent / name)
    provenance = dist / "BUILD-PROVENANCE.txt"
    if provenance.exists():
        shutil.copyfile(provenance, target.parent / "BUILD-PROVENANCE.txt")
    save(definition)
    certificate = json.loads(CERTIFICATE.read_text(encoding="utf-8"))
    source = definition["source"]
    certificate.update(source_repo=source["repository"].removesuffix(".git"), branch=source["tag"], head=source["commit"], source_dirty=False,
                       canonical_executable_sha256=digest.upper(), canonical_executable_timestamp=evidence["at"],
                       extra_executables_sha256={name: value.upper() for name, value in runtime["extra"].items()},
                       previous_executable_sha256=previous.upper(), previous_executable_rollback_copy=f"git {last}: {target.relative_to(ROOT).as_posix()}",
                       source_patch=f"devices/qemu-esp32/{definition['patchDirectory']} (devices/qemu-esp32/qemu.json)",
                       last_validated_test="scripts/qemu.py test: " + ", ".join(evidence["steps"]), last_validated_at=evidence["at"])
    CERTIFICATE.write_text(json.dumps(certificate, ensure_ascii=False, indent=2) + "\n", encoding="utf-8", newline="\n")
    print(f"[qemu] promovido {digest}; o anterior ({previous}) volta com: qemu.py rollback. Falta o commit.")


def command_rollback(args):
    previous = load().get("previous")
    if not previous:
        fail("nao ha' conjunto anterior registrado")
    dirty = git(ROOT, "status", "--porcelain", "--", *COMPATIBLE_SET).stdout.strip()
    if dirty and not args.force:
        fail(f"ha' mudancas nao commitadas no conjunto (use --force para descarta-las):\n{dirty}")
    existing = [path for path in COMPATIBLE_SET if git(ROOT, "cat-file", "-e", f"{previous['gitCommit']}:{path}", check=False).returncode == 0]
    tracked = git(ROOT, "ls-files", "--", *COMPATIBLE_SET).stdout.split("\n")
    git(ROOT, "checkout", previous["gitCommit"], "--", *existing)
    before = set(git(ROOT, "ls-tree", "-r", "--name-only", previous["gitCommit"], "--", *COMPATIBLE_SET).stdout.split("\n"))
    for path in tracked:
        if path and path not in before:
            git(ROOT, "rm", "-q", "--cached", "--", path)
            (ROOT / path).unlink(missing_ok=True)
    restored = sha256(HOME / "bin" / "qemu-system-xtensa.exe")
    if restored != previous["sha256"]:
        fail(f"o executavel restaurado ({restored}) nao e' o registrado ({previous['sha256']})")
    for name, expected in previous.get("extra", {}).items():
        if sha256(HOME / "bin" / name) != expected:
            fail(f"{name} restaurado nao e' o registrado ({expected})")
    print(f"[qemu] de volta a {previous['note']} ({restored}). Confira com os testes e faca o commit.")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True, metavar="comando")
    commands.add_parser("status").set_defaults(run=command_status)
    command = commands.add_parser("prepare"); command.add_argument("directory"); command.set_defaults(run=command_prepare)
    command = commands.add_parser("try"); command.add_argument("base"); command.add_argument("directory"); command.set_defaults(run=command_try)
    command = commands.add_parser("export"); command.add_argument("directory"); command.add_argument("--tag"); command.set_defaults(run=command_export)
    command = commands.add_parser("configure-args"); command.add_argument("platform"); command.add_argument("--build"); command.set_defaults(run=command_configure_args)
    command = commands.add_parser("configure-stamp"); command.add_argument("platform"); command.add_argument("--build"); command.set_defaults(run=command_configure_stamp)
    command = commands.add_parser("provenance"); command.add_argument("executable"); command.add_argument("platform"); command.add_argument("--build"); command.set_defaults(run=command_provenance)
    command = commands.add_parser("models"); command.add_argument("executable"); command.set_defaults(run=command_models)
    command = commands.add_parser("test"); command.add_argument("executable"); command.set_defaults(run=command_test)
    command = commands.add_parser("compare"); command.add_argument("executable"); command.add_argument("--against"); command.add_argument("--rounds", type=int, default=3)
    command.add_argument("rest", nargs="*", help="repassado a benchmark-esp32-projects.mjs"); command.set_defaults(run=command_compare)
    command = commands.add_parser("promote"); command.add_argument("directory"); command.add_argument("--previous-note"); command.set_defaults(run=command_promote)
    command = commands.add_parser("rollback"); command.add_argument("--force", action="store_true"); command.set_defaults(run=command_rollback)
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf-8", errors="replace")
    args = parser.parse_args()
    args.run(args)


if __name__ == "__main__":
    main()
