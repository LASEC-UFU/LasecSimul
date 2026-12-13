#!/usr/bin/env bash
# Compila o QEMU do ESP32 para Linux e o coloca em devices/qemu-esp32/bin (ou em $1), pronto para
# empacotar: o executavel e, em lib/, as bibliotecas que a distribuicao do usuario pode nao ter.
#
# Fonte, patches e opcoes: scripts/qemu-source.sh, os mesmos do Windows (build-qemu-windows.sh).
#
# Pacotes (Ubuntu): build-essential git ninja-build pkg-config python3-venv patchelf flex bison
#                   libglib2.0-dev libpixman-1-dev libgcrypt20-dev libslirp-dev zlib1g-dev
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# shellcheck source=scripts/qemu-source.sh
. "$root/scripts/qemu-source.sh"
deploy="${1:-$root/devices/qemu-esp32/bin}"
work="${LASECSIMUL_QEMU_BUILD_DIR:-$root/build/qemu-linux}"
src="$work/src"
out="$work/out"

fetch_qemu_source "$root" "$src"
if [ ! -f "$out/build.ninja" ]; then
  mkdir -p "$out"
  (cd "$out" && configure_qemu "$src" --enable-pie --disable-debug-info)
fi
ninja -C "$out" -j "${LASECSIMUL_QEMU_JOBS:-$(nproc)}" qemu-system-xtensa

mkdir -p "$deploy/lib"
rm -f "$deploy"/lib/*.so*
install -m 755 "$out/qemu-system-xtensa" "$deploy/qemu-system-xtensa"
strip "$deploy/qemu-system-xtensa"

# glibc e libgcc ficam com o sistema do usuario; o resto vai junto, achado por $ORIGIN.
ldd "$out/qemu-system-xtensa" | awk '$3 ~ /^\// {print $3}' |
  grep -vE '/(libc|libm|libdl|librt|libpthread|libresolv|libutil|libgcc_s|ld-linux[^/]*)\.so' |
  while read -r library; do
    install -m 644 "$(readlink -f "$library")" "$deploy/lib/$(basename "$library")"
    patchelf --set-rpath '$ORIGIN' "$deploy/lib/$(basename "$library")"
  done
patchelf --set-rpath '$ORIGIN/lib' "$deploy/qemu-system-xtensa"

if ldd "$deploy/qemu-system-xtensa" | grep -q 'not found'; then
  ldd "$deploy/qemu-system-xtensa" >&2
  echo "QEMU compilado, mas falta biblioteca." >&2
  exit 1
fi
"$deploy/qemu-system-xtensa" --version | head -1
"$deploy/qemu-system-xtensa" -machine help | grep -E '^esp32-simul ' >/dev/null ||
  { echo "O QEMU compilado nao conhece a maquina esp32-simul." >&2; exit 1; }

cat > "$deploy/BUILD-PROVENANCE-LINUX.txt" <<EOF
QEMU commit: $FORK_COMMIT
Patches: ${PATCHES[*]}
Configure: $FEATURES
Host: $(. /etc/os-release && echo "$PRETTY_NAME"), glibc $(ldd --version | head -1 | awk '{print $NF}')
Executable SHA-256: $(sha256sum "$deploy/qemu-system-xtensa" | cut -d' ' -f1)
EOF
cat "$deploy/BUILD-PROVENANCE-LINUX.txt"
