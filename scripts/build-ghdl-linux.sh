#!/usr/bin/env bash
# Compila o GHDL (backend mcode) para Linux em $1, com o layout bin/ + lib/ que package-release.js empacota.
#
# O binario oficial da 6.0.0 so' existe para o Ubuntu 24.04 e exige glibc 2.38: nao abre no Ubuntu 22.04
# nem no Debian 12, que o LasecSimul atende. Esta e' a mesma versao, sem modificacoes.
#
# Pacotes (Ubuntu): build-essential git gnat zlib1g-dev
set -euo pipefail

version="v6.0.0"
deploy="$(mkdir -p "${1:?uso: build-ghdl-linux.sh <destino>}" && cd "$1" && pwd)"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

git clone -q --depth 1 --branch "$version" https://github.com/ghdl/ghdl.git "$work/src"
mkdir "$work/out"
cd "$work/out"
"$work/src/configure" --prefix="$deploy"
make -j "$(nproc)"
make install
strip "$deploy/bin/ghdl"
"$deploy/bin/ghdl" --version | head -3
