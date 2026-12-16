#!/usr/bin/env bash
# Compila o QEMU do ESP32 e o do STM32 (qemu-system-arm) para Linux e os coloca em devices/qemu-esp32/bin (ou em $1), pronto para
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
work="${LASECSIMUL_QEMU_BUILD_DIR:-$root/build/qemu/linux}"
src="$work/src"
out="$work/out"
out_arm="$work/out-arm" # o qemu-system-arm do STM32: outro alvo do mesmo fonte (build.extra de qemu.json)

fetch_qemu_source "$root" "$src"
fresh_build_dir "$out" linux-x64
if [ ! -f "$out/build.ninja" ]; then
  (cd "$out" && configure_qemu linux-x64 "$src" "")
fi
fresh_build_dir "$out_arm" linux-x64 arm
if [ ! -f "$out_arm/build.ninja" ]; then
  (cd "$out_arm" && configure_qemu linux-x64 "$src" arm)
fi
ninja -C "$out" -j "${LASECSIMUL_QEMU_JOBS:-$(nproc)}" qemu-system-xtensa
ninja -C "$out_arm" -j "${LASECSIMUL_QEMU_JOBS:-$(nproc)}" qemu-system-arm

mkdir -p "$deploy/lib"
rm -f "$deploy"/lib/*.so*
for name in qemu-system-xtensa qemu-system-arm; do
  from="$out/$name"
  [ "$name" = qemu-system-arm ] && from="$out_arm/$name"
  install -m 755 "$from" "$deploy/$name"
  strip "$deploy/$name"
  # glibc e libgcc ficam com o sistema do usuario; o resto vai junto, achado por $ORIGIN.
  ldd "$from" | awk '$3 ~ /^\// {print $3}' |
    grep -vE '/(libc|libm|libdl|librt|libpthread|libresolv|libutil|libgcc_s|ld-linux[^/]*)\.so' |
    while read -r library; do
      install -m 644 "$(readlink -f "$library")" "$deploy/lib/$(basename "$library")"
      patchelf --set-rpath '$ORIGIN' "$deploy/lib/$(basename "$library")"
    done
  patchelf --set-rpath '$ORIGIN/lib' "$deploy/$name"
  if ldd "$deploy/$name" | grep -q 'not found'; then
    ldd "$deploy/$name" >&2
    echo "QEMU compilado, mas falta biblioteca." >&2
    exit 1
  fi
  "$deploy/$name" --version | head -1
  check_qemu_machines "$deploy/$name"
done

{
  qemu_py provenance "$deploy/qemu-system-xtensa" linux-x64
  echo
  qemu_py provenance "$deploy/qemu-system-arm" linux-x64 --build arm
  echo "Host: $(. /etc/os-release && echo "$PRETTY_NAME"), glibc $(ldd --version | head -1 | awk '{print $NF}')"
} > "$deploy/BUILD-PROVENANCE-LINUX.txt"
cat "$deploy/BUILD-PROVENANCE-LINUX.txt"
