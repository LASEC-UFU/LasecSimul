# shellcheck shell=bash
# O fonte e as opcoes do QEMU, iguais no Windows e no Linux: vem de devices/qemu-esp32/qemu.json, por
# scripts/qemu.py (que tambem atualiza a base, testa, promove e volta atras; docs/73-qemu-atualizacao.md).
# Incluido por build-qemu-linux.sh e build-qemu-windows.sh.

qemu_py() { python3 "$root/scripts/qemu.py" "$@"; }

# fetch_qemu_source <raiz do LasecSimul> <pasta do fonte>: o commit registrado, com os patches.
fetch_qemu_source() {
  local root="$1" src="$2"
  qemu_py prepare "$src"
  chmod +x "$src/configure"
}

# fresh_build_dir <pasta> <plataforma>: deixa a pasta vazia quando o fonte ou as opcoes mudaram desde que foi
# configurada; sem mudanca o ninja continua de onde parou.
fresh_build_dir() {
  local out="$1" platform="$2" stamp
  stamp="$(qemu_py configure-stamp "$platform" | tr -d '\r')"
  if [ -f "$out/build.ninja" ] && [ "$(cat "$out/lasecsimul-configure" 2>/dev/null)" = "$stamp" ]; then return; fi
  rm -rf "$out"
  mkdir -p "$out"
  echo "$stamp" > "$out/lasecsimul-configure"
}

# configure_qemu <plataforma> <pasta do fonte> [opcoes do sistema]: configura na pasta atual. Desliga tudo o que a
# definicao nao liga.
configure_qemu() {
  local platform="$1" src="$2" disable args
  shift 2
  disable="$("$src/configure" --help | sed -nE 's/^  ([a-z][a-z0-9-]*) .*/--disable-\1/p' | tail -n +2 | tr '\n' ' ')"
  mapfile -t args < <(qemu_py configure-args "$platform" | tr -d '\r')
  # shellcheck disable=SC2086
  "$src/configure" $disable "${args[@]}" "$@"
}

# check_qemu_machines <executavel>: tem a maquina de cada chip?
check_qemu_machines() {
  local executable="$1" machines machine
  machines="$("$executable" -machine help | tr -d '\r' | awk '{print $1}')"
  for machine in $(python3 -c 'import json, sys; print(*(chip["machine"] for chip in json.load(open(sys.argv[1], encoding="utf-8"))["chips"].values()))' "$root/devices/qemu-esp32/qemu.json"); do
    grep -qx "$machine" <<<"$machines" || { echo "O QEMU compilado nao conhece a maquina $machine." >&2; return 1; }
  done
}
