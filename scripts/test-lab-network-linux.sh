#!/usr/bin/env bash
# Prova a rede do LasecSimul num Linux de verdade: instala a rede (packaging/linux-network), liga um
# ESP32 com o firmware de vnext_prototype/guest_wifi e fala com ele deste computador, pelo IP e pelo nome
# .local; no fim, desinstala e confere que nao sobrou nada. Usa sudo e mexe na rede: feito para o CI.
set -euo pipefail

cd "$(dirname "${BASH_SOURCE[0]}")/.."
setup="$PWD/packaging/linux-network/lab-network.sh"
export LASECSIMUL_NETWORK_MODE=enabled
export LASECSIMUL_TEST_WIFI_FIRMWARE="$PWD/vnext_prototype/guest_wifi/.pio/build/esp32dev/merged.bin"
log="$(mktemp -d)/esp32.log"

step() { printf '\n== %s\n' "$*"; }
fail() { echo "FALHOU: $*" >&2; [ ! -f "$log" ] || tail -40 "$log" >&2; sudo journalctl --no-pager -n 30 -u lasecsimul-gateway >&2 || true; exit 1; }

step "Sem a rede instalada, o ESP32 usa a rede interna do QEMU e avisa"
timeout 120 core/build/mcu_firmware_openeth_network_test > "$log" 2>&1 || fail "ESP32 sem o gateway"
grep -aE '^(DHCP|HTTP):' "$log"
grep -aq '^DHCP: ip=10\.[0-9]*\.[0-9]*\.15' "$log" || fail "sem IP"

step "Instalar"
sudo bash "$setup" install --version teste --core core/build/lasecsimul-core
bash "$setup" status
bash "$setup" status | grep -q '"productVersion": "teste"' || fail "configuracao nao gravada"
bash "$setup" status | grep -q '"schemaVersion": 3, "infrastructureVersion": [1-9]' || fail "sem a versao da rede"

step "ESP32 ligado na rede do LasecSimul"
LASECSIMUL_TEST_HOLD_SECONDS=30 timeout 150 core/build/mcu_firmware_openeth_network_test > "$log" 2>&1 &
esp32=$!
for _ in $(seq 100); do
  grep -aq 'ESP32 ligado por mais' "$log" && break
  kill -0 $esp32 2>/dev/null || fail "o ESP32 parou"
  sleep 1
done
grep -aE '^(DHCP|DNS|HTTP):' "$log"
ip=$(grep -aoP '^DHCP: ip=\K10\.42\.[0-9]+\.15' "$log" | tail -1) || fail "IP fora da rede 10.42"

step "Computador -> ESP32 pelo IP ($ip)"
ping -c 5 -i 0.2 "$ip" || fail "ping"
curl -fsS --max-time 10 "http://$ip/" || fail "HTTP pelo IP"

step "Computador -> ESP32 pelo nome .local (Avahi)"
sudo systemctl restart avahi-daemon && sleep 2
# O Avahi recem-iniciado nao ouviu o anuncio do ESP32: so' acha o nome se o ESP32 responder a pergunta dele.
getent ahostsv4 esp32-bateria.local || fail "o nome nao foi resolvido"
getent ahostsv4 esp32-bateria.local | grep -q "^$ip " || fail "o nome aponta para outro lugar"
curl -fsS --max-time 10 http://esp32-bateria.local/ || fail "HTTP pelo nome"

wait $esp32 || fail "DHCP, DNS ou HTTP do ESP32"

step "O servico volta sozinho se o gateway cair"
sudo systemctl kill -s KILL lasecsimul-gateway
for _ in $(seq 20); do sleep 1; (exec 3<>/dev/tcp/127.0.0.1/9011) 2>/dev/null && break; done
(exec 3<>/dev/tcp/127.0.0.1/9011) 2>/dev/null || fail "o gateway nao voltou"
[ "$(sudo iptables -S FORWARD | grep -c lasecsimul0)" = 2 ] || fail "regras repetidas: $(sudo iptables -S FORWARD)"

step "Desinstalar"
sudo bash "$setup" uninstall
! ip link show lasecsimul0 2>/dev/null || fail "a interface ficou"
! sudo iptables-save | grep lasecsimul0 || fail "sobraram regras no firewall"
! systemctl cat lasecsimul-gateway 2>/dev/null || fail "o servico ficou"
[ ! -e /usr/local/lib/lasecsimul ] || fail "sobraram arquivos"
printf '\nOK: rede do laboratorio\n'
