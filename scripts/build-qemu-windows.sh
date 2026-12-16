#!/usr/bin/env bash
# Compila o QEMU do ESP32 para Windows e deixa em $1 (padrao: build/qemu/windows/dist) o executavel e
# os simbolos de depuracao (.debug, que nao vao no instalador). Nao troca o executavel versionado em
# devices/qemu-esp32/bin: isso e' com `python scripts/qemu.py test` e depois `promote`.
#
# Fonte, patches e opcoes: scripts/qemu-source.sh, os mesmos do Linux (build-qemu-linux.sh).
#
# Rode com `npm run build:qemu:windows`, ou no bash do MSYS2 com MSYSTEM=UCRT64. Pacotes (prefixo
# mingw-w64-ucrt-x86_64-): gcc ninja pkgconf glib2 pixman libgcrypt libslirp zlib python; mais git e
# diffutils.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# shellcheck source=scripts/qemu-source.sh
. "$root/scripts/qemu-source.sh"
work="${LASECSIMUL_QEMU_BUILD_DIR:-$root/build/qemu/windows}"
deploy="${1:-$work/dist}"
src="$work/src"
out="$work/out"
out_arm="$work/out-arm" # o qemu-system-arm do STM32: outro alvo do mesmo fonte (build.extra de qemu.json)
export PATH="/ucrt64/bin:/usr/bin:$PATH"

fetch_qemu_source "$root" "$src"
fresh_build_dir "$out" win32-x64
if [ ! -f "$out/build.ninja" ]; then
  # O configure precisa do distlib, que o Python do MSYS2 nao traz.
  python -m venv "$work/python"
  "$work/python/bin/python.exe" -m pip install -q distlib setuptools wheel
  (cd "$out" && configure_qemu win32-x64 "../src" "" --python="$work/python/bin/python.exe")
fi
fresh_build_dir "$out_arm" win32-x64 arm
if [ ! -f "$out_arm/build.ninja" ]; then
  [ -x "$work/python/bin/python.exe" ] || { python -m venv "$work/python" && "$work/python/bin/python.exe" -m pip install -q distlib setuptools wheel; }
  (cd "$out_arm" && configure_qemu win32-x64 "../src" arm --python="$work/python/bin/python.exe")
fi
# Limite de processos e de carga: sem ele a compilacao trava maquinas com muitos nucleos.
# esp-qtest: os testes dos modelos, que qemu.py test roda com o executavel de dist (docs/76)
ninja -C "$out" -j "${LASECSIMUL_QEMU_JOBS:-6}" -l 24 qemu-system-xtensa.exe tests/qtest/esp/esp-qtest.exe
# Uma compilacao depois da outra: as duas juntas passariam do limite.
ninja -C "$out_arm" -j "${LASECSIMUL_QEMU_JOBS:-6}" -l 24 qemu-system-arm.exe tests/qtest/stm32/stm32-qtest.exe

mkdir -p "$deploy"
exe="$deploy/qemu-system-xtensa.exe"
objcopy --only-keep-debug "$out/qemu-system-xtensa.exe" "$exe.debug"
cp "$out/qemu-system-xtensa.exe" "$exe"
strip "$exe"
objcopy --add-gnu-debuglink="$exe.debug" "$exe"

check_qemu_machines "$exe"
arm="$deploy/qemu-system-arm.exe"
objcopy --only-keep-debug "$out_arm/qemu-system-arm.exe" "$arm.debug"
cp "$out_arm/qemu-system-arm.exe" "$arm"
strip "$arm"
objcopy --add-gnu-debuglink="$arm.debug" "$arm"
check_qemu_machines "$arm"
{
  qemu_py provenance "$exe" win32-x64
  echo
  qemu_py provenance "$arm" win32-x64 --build arm
  echo "Toolchain: MSYS2 UCRT64, $(gcc --version | head -1)"
} | tr -d '\r' > "$deploy/BUILD-PROVENANCE.txt"
cat "$deploy/BUILD-PROVENANCE.txt"
