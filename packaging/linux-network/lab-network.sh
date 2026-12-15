#!/usr/bin/env bash
# A rede do LasecSimul no Linux: o papel do instalador da TAP no Windows (docs/17-modos-de-rede-esp32.md).
#
#   sudo bash lab-network.sh install [--port 9011] [--version X.Y.Z] [--core <lasecsimul-core>]
#   sudo bash lab-network.sh uninstall
#   bash lab-network.sh status
#
# `install` cria um servico do systemd que, a cada boot, levanta a interface lasecsimul0 (uma TAP do
# proprio kernel: nao ha' driver), o NAT para a internet e o gateway onde os ESP32 simulados se ligam.
# So' esta etapa pede administrador; os usuarios do computador rodam o LasecSimul sem sudo.
# O servico usa uma copia do Core em /usr/local/lib/lasecsimul, que so' o administrador altera.
set -euo pipefail

TAP=lasecsimul0
NAMESPACE=42 # a rede dos ESP32: 10.42.0.0/16, a mesma do Windows e a que o Core usa
# A versao desta rede (interface, NAT e servico), gravada em network.json: a extensao pede para instalar de novo so'
# quando precisa de uma mais nova (REQUIRED_NETWORK_INFRASTRUCTURE em extension/src/network/machineNetworkState.ts).
# 2 (2026-12-15): o gateway (no Core) com o softAP (network/SoftApNetworks).
INFRASTRUCTURE=2
SERVICE=lasecsimul-gateway
HOME_DIR=/usr/local/lib/lasecsimul
CONFIG=$HOME_DIR/network.json
UNIT=/etc/systemd/system/$SERVICE.service
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

fail() { echo "ERRO: $*" >&2; exit 1; }

need_root() { [ "$(id -u)" = 0 ] || fail "rode com sudo: sudo bash $0 $command"; }

# Cada regra do firewall, para incluir ("-I"/"-A") e tirar ("-D") sempre as mesmas. As de FORWARD sao
# necessarias porque o Docker e o ufw bloqueiam por padrao o que passa pelo computador.
firewall() {
  local add=$1 net=$2
  iptables -w -t nat "$add" POSTROUTING -s "$net" ! -o "$TAP" -j MASQUERADE
  iptables -w "$add" FORWARD -i "$TAP" -j ACCEPT
  iptables -w "$add" FORWARD -o "$TAP" -m conntrack --ctstate RELATED,ESTABLISHED -j ACCEPT
}

up() { # executado como administrador pelo servico, antes do gateway
  local namespace=$1
  down "$namespace"
  ip tuntap add dev "$TAP" mode tap
  ip address add "10.$namespace.0.1/16" dev "$TAP"
  ip link set "$TAP" up
  sysctl -qw net.ipv4.ip_forward=1
  firewall -I "10.$namespace.0.0/16"
}

down() {
  firewall -D "10.$1.0.0/16" 2>/dev/null || true
  ip link delete "$TAP" 2>/dev/null || true
}

install_service() {
  local port=9011 namespace=$NAMESPACE version=0.0.0 core=""
  while [ $# -gt 0 ]; do
    case "$1" in
      --port) port=$2 ;;
      --version) version=$2 ;;
      --core) core=$2 ;;
      *) fail "opcao desconhecida: $1" ;;
    esac
    shift 2
  done
  [[ $port =~ ^[0-9]+$ ]] && [ "$port" -ge 1 ] && [ "$port" -le 65535 ] || fail "porta invalida: $port"
  [[ $version =~ ^[0-9A-Za-z.+-]+$ ]] || fail "versao invalida: $version"
  # No pacote, o script fica em bundled/network e o Core em bundled/core/build.
  [ -n "$core" ] || core="$here/../core/build/lasecsimul-core"
  [ -f "$core" ] || fail "Core nao encontrado: $core"
  [ -d /run/systemd/system ] || fail "este computador nao usa systemd"
  for tool in ip iptables sysctl; do
    command -v "$tool" >/dev/null || fail "falta o comando '$tool' (sudo apt install iproute2 iptables procps)"
  done
  local busy
  busy=$(ip -4 route show | awk -v net="10.$namespace." -v tap="dev $TAP" 'index($1, net) == 1 && !index($0, tap) {print $1}')
  [ -z "$busy" ] || fail "a rede $busy ja' e' usada neste computador, e a do LasecSimul e' 10.$namespace.0.0/16"

  systemctl stop "$SERVICE" 2>/dev/null || true
  install -d -m 755 "$HOME_DIR"
  install -m 755 "$core" "$HOME_DIR/lasecsimul-core"
  install -m 755 "${BASH_SOURCE[0]}" "$HOME_DIR/lab-network.sh"
  cat > "$UNIT" <<EOF
[Unit]
Description=LasecSimul: rede dos ESP32 simulados
After=network.target docker.service ufw.service

[Service]
ExecStartPre=+$HOME_DIR/lab-network.sh up $namespace
ExecStart=$HOME_DIR/lasecsimul-core --network-gateway $TAP $port
ExecStopPost=+$HOME_DIR/lab-network.sh down $namespace
Restart=on-failure
RestartSec=5
DynamicUser=yes
AmbientCapabilities=CAP_NET_ADMIN
CapabilityBoundingSet=CAP_NET_ADMIN
NoNewPrivileges=yes
ProtectHome=yes
DevicePolicy=closed
DeviceAllow=/dev/net/tun rw

[Install]
WantedBy=multi-user.target
EOF
  systemctl daemon-reload
  systemctl enable -q "$SERVICE"
  systemctl start "$SERVICE"
  for _ in $(seq 50); do
    if (exec 3<>"/dev/tcp/127.0.0.1/$port") 2>/dev/null; then
      # Escrito so' com a rede funcionando: e' o que a extensao le para saber que esta' pronta.
      printf '{"schemaVersion": 3, "infrastructureVersion": %s, "gatewayPort": %s, "namespace": %s, "productVersion": "%s"}\n' \
        "$INFRASTRUCTURE" "$port" "$namespace" "$version" > "$CONFIG"
      echo "Rede do LasecSimul pronta: os ESP32 ficam em 10.$namespace.<n>.15 e este computador em 10.$namespace.0.1."
      echo "Recarregue a janela do VS Code."
      return
    fi
    sleep 0.2
  done
  systemctl --no-pager status "$SERVICE" >&2 || true
  journalctl --no-pager -n 20 -u "$SERVICE" >&2 || true
  fail "o gateway nao respondeu na porta $port"
}

uninstall_service() {
  systemctl disable -q --now "$SERVICE" 2>/dev/null || true
  rm -f "$UNIT"
  rm -rf "$HOME_DIR"
  systemctl daemon-reload
  echo "Rede do LasecSimul removida."
}

command=${1:-}
[ $# -eq 0 ] || shift
case "$command" in
  install) need_root; install_service "$@" ;;
  uninstall) need_root; uninstall_service ;;
  up | down) need_root; "$command" "$1" ;;
  status)
    systemctl is-active "$SERVICE" || true
    ip -brief address show "$TAP" 2>/dev/null || echo "interface $TAP ausente"
    cat "$CONFIG" 2>/dev/null || true
    ;;
  *) sed -n '2,12s/^# \{0,1\}//p' "${BASH_SOURCE[0]}"; exit 2 ;;
esac
