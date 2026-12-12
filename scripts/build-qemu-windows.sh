#!/usr/bin/env bash
# Compila o QEMU do ESP32 para Windows e deixa em $1 (padrao: build/qemu-windows/dist) o executavel e
# os simbolos de depuracao (.debug, que nao vao no instalador). Nao troca o executavel versionado em
# devices/qemu-esp32/bin: isso so' depois de passar em scripts/test-esp32-firmware.mjs.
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
work="${LASECSIMUL_QEMU_BUILD_DIR:-$root/build/qemu-windows}"
deploy="${1:-$work/dist}"
src="$work/src"
out="$work/out"
export PATH="/ucrt64/bin:/usr/bin:$PATH"

fetch_qemu_source "$root" "$src"
if [ ! -f "$out/build.ninja" ]; then
  # O configure precisa do distlib, que o Python do MSYS2 nao traz.
  python -m venv "$work/python"
  "$work/python/bin/python.exe" -m pip install -q distlib setuptools wheel
  mkdir -p "$out"
  (cd "$out" && configure_qemu "../src" --python="$work/python/bin/python.exe" --enable-debug-info)
fi
# Limite de processos e de carga: sem ele a compilacao trava maquinas com muitos nucleos.
ninja -C "$out" -j "${LASECSIMUL_QEMU_JOBS:-6}" -l 24 qemu-system-xtensa.exe

mkdir -p "$deploy"
exe="$deploy/qemu-system-xtensa.exe"
objcopy --only-keep-debug "$out/qemu-system-xtensa.exe" "$exe.debug"
cp "$out/qemu-system-xtensa.exe" "$exe"
strip "$exe"
objcopy --add-gnu-debuglink="$exe.debug" "$exe"

cat > "$deploy/BUILD-PROVENANCE.txt" <<EOP
QEMU repository: $FORK_URL
QEMU commit: $FORK_COMMIT
Patches: ${PATCHES[*]}
Configure: $FEATURES
Toolchain: MSYS2 UCRT64, $(gcc --version | head -1)
Executable SHA-256: $(sha256sum "$exe" | cut -d' ' -f1)
EOP
cat "$deploy/BUILD-PROVENANCE.txt"
