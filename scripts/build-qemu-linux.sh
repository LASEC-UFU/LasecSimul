#!/usr/bin/env bash
# Compila o QEMU do ESP32 para Linux e o coloca em devices/qemu-esp32/bin (ou em $1), pronto para
# empacotar: o executavel e, em lib/, as bibliotecas que a distribuicao do usuario pode nao ter.
#
# Fonte: o mesmo commit do fork que gerou o QEMU do Windows mais os patches listados em PATCHES, que
# acrescentam o lado Linux e o que ainda nao foi para o fork. As ROMs (bin/esp32) sao as mesmas nos dois sistemas.
#
# Pacotes (Ubuntu): build-essential git ninja-build pkg-config python3-venv patchelf flex bison
#                   libglib2.0-dev libpixman-1-dev libgcrypt20-dev libslirp-dev zlib1g-dev
set -euo pipefail

FORK_URL="${LASECSIMUL_QEMU_FORK_URL:-https://github.com/josuemoraisgh/qemu_lasecSimul.git}"
FORK_COMMIT="7f92a55cd8061e66f61695842cb9c9243d34f4e4"
PATCHES=(0031-vnext-b-linux-host.patch 0032-esp32-wifi-multicast-receive.patch
         0033-esp32-timer-vcpu-clock-skew.patch)

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
deploy="${1:-$root/devices/qemu-esp32/bin}"
work="${LASECSIMUL_QEMU_BUILD_DIR:-$root/build/qemu-linux}"
src="$work/src"
out="$work/out"

if [ ! -d "$src/.git" ]; then
  mkdir -p "$src"
  git -C "$src" init -q
  git -C "$src" remote add origin "$FORK_URL"
fi
git -C "$src" fetch -q --depth 1 origin "$FORK_COMMIT"
git -C "$src" checkout -q --force FETCH_HEAD
git -C "$src" clean -qfd
for patch in "${PATCHES[@]}"; do
  git -C "$src" apply --whitespace=nowarn "$root/devices/qemu-esp32/patches/$patch"
done
# O fork versiona a pasta de compilacao do Windows: aqui ela so' atrapalha.
rm -rf "$src/build-ucrt64"
chmod +x "$src/configure"

if [ ! -f "$out/build.ninja" ]; then
  mkdir -p "$out"
  # Tudo desligado, menos o emulador, a rede de usuario (slirp) e o gcrypt que a flash do ESP32 usa.
  disable="$("$src/configure" --help | sed -nE 's/^  ([a-z][a-z0-9-]*) .*/--disable-\1/p' | tail -n +2 | tr '\n' ' ')"
  # shellcheck disable=SC2086
  (cd "$out" && "$src/configure" --target-list=xtensa-softmmu $disable \
      --enable-tcg --enable-system --enable-gcrypt --enable-slirp --enable-pie \
      --disable-werror --disable-debug-info)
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
Configure: xtensa-softmmu, gcrypt, slirp
Host: $(. /etc/os-release && echo "$PRETTY_NAME"), glibc $(ldd --version | head -1 | awk '{print $NF}')
Executable SHA-256: $(sha256sum "$deploy/qemu-system-xtensa" | cut -d' ' -f1)
EOF
cat "$deploy/BUILD-PROVENANCE-LINUX.txt"
