# shellcheck shell=bash
# Fonte e opcoes do QEMU do ESP32, iguais no Windows e no Linux. Incluido por build-qemu-linux.sh e
# build-qemu-windows.sh: mudar o commit, um patch ou uma opcao aqui muda os dois executaveis.
# As ROMs (devices/qemu-esp32/bin/esp32) tambem sao as mesmas nos dois sistemas.

FORK_URL="${LASECSIMUL_QEMU_FORK_URL:-https://github.com/josuemoraisgh/qemu_lasecSimul.git}"
FORK_COMMIT="7f92a55cd8061e66f61695842cb9c9243d34f4e4"
PATCHES=(0031-vnext-b-linux-host.patch 0032-esp32-wifi-multicast-receive.patch
         0033-esp32-timer-vcpu-clock-skew.patch 0034-vnext-b-lockstep-with-debugger.patch
         0035-esp32-spi-write-runs.patch 0036-esp32-emulation-speed.patch
         0037-idle-guest-loops.patch 0038-vnext-b-debugger-stop-state.patch
         0039-vnext-b-unworked-writes.patch)
FEATURES="xtensa-softmmu, gcrypt, slirp, stack-protector, avx2"

# fetch_qemu_source <raiz do LasecSimul> <pasta do fonte>: baixa o commit do fork e aplica os patches.
fetch_qemu_source() {
  local root="$1" src="$2" patch
  if [ ! -d "$src/.git" ]; then
    mkdir -p "$src"
    git -C "$src" init -q
    git -C "$src" config core.autocrlf false
    git -C "$src" remote add origin "$FORK_URL"
  fi
  git -C "$src" fetch -q --depth 1 origin "$FORK_COMMIT"
  git -C "$src" checkout -q --force FETCH_HEAD
  git -C "$src" clean -qfd
  for patch in "${PATCHES[@]}"; do
    git -C "$src" apply --whitespace=nowarn --ignore-whitespace "$root/devices/qemu-esp32/patches/$patch"
  done
  # O fork versiona uma pasta de compilacao antiga do Windows: aqui ela so' atrapalha.
  rm -rf "$src/build-ucrt64"
  chmod +x "$src/configure"
}

# configure_qemu <pasta do fonte> [opcoes do sistema]: configura na pasta atual. Desliga tudo, menos o
# emulador, a rede de usuario (slirp), o gcrypt que a flash do ESP32 usa, a protecao de pilha e o AVX2.
configure_qemu() {
  local src="$1" disable
  shift
  disable="$("$src/configure" --help | sed -nE 's/^  ([a-z][a-z0-9-]*) .*/--disable-\1/p' | tail -n +2 | tr '\n' ' ')"
  # shellcheck disable=SC2086
  "$src/configure" --target-list=xtensa-softmmu $disable \
    --enable-tcg --enable-system --enable-gcrypt --enable-slirp --enable-stack-protector --enable-avx2 \
    --disable-werror --disable-qom-cast-debug "$@"
}
