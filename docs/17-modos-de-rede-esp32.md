# Modos de rede da ESP32

Valem para o ESP32 e para o ESP32-S3, com o mesmo firmware e as mesmas configurações.

A rede da ESP32 tem duas dimensões independentes:

- **modo** (`LASECSIMUL_NETWORK_MODE`): `disabled` (padrão), `lab-bridge`, `lab-router` ou
  `isolated` — decide o backend/host (sem rede, TAP/LAN, TAP roteada ou SLIRP/NAT).
- **frontend** (`LASECSIMUL_NETWORK_FRONTEND`): qual NIC emulada o firmware enxerga.
  - `wifi` (padrão): modelo `esp32_wifi` transparente (ver
    [`47-plano-wifi-transparente-esp32-qemu.md`](47-plano-wifi-transparente-esp32-qemu.md)). Um
    firmware Arduino comum com `#include <WiFi.h>` e `WiFi.begin(ssid, senha)` alcança a rede sem
    OpenETH, sem `sdkconfig` especial e sem `WiFiCompat.h`. SSID/senha são ignorados (o simulador
    não modela segurança Wi-Fi) e a saída passa pela pilha lwIP normal do firmware.
  - `openeth`: rollback temporário para o MAC Ethernet legado; exige firmware compilado com
    `CONFIG_ETH_USE_OPENETH=y` e inicialização via `esp_eth`/`esp_netif`.

`disabled` é o padrão do **modo**: não cria NIC, socket ou thread de rede e serve a firmwares
comuns (como Blink). Para habilitar rede, selecione `lab-bridge`, `lab-router` ou `isolated`; o
frontend `wifi` é usado automaticamente salvo se `LASECSIMUL_NETWORK_FRONTEND=openeth`.

## `disabled` (padrão)

O QEMU inicia sem `-nic`; OpenETH e os backends de rede não são realizados. Uma falha de TAP,
bridge ou gateway não pode afetar CPU, GPIO, timers ou o boot nesse modo.

## `lab-bridge`

Fluxo:

```text
ESP-IDF/lwIP -> OpenETH emulada -> socket TCP local -> gateway central
              -> uma TAP -> bridge do host -> LAN física
```

O DHCP, gateway, DNS, ARP, mDNS e tráfego broadcast são os da rede real. Assim, cada ESP32 obtém
um IP dinâmico do mesmo servidor DHCP dos computadores e aparece como outro dispositivo Ethernet.
Servidores HTTP/MQTT dentro da ESP32 são acessados diretamente por esse IP; não há port forwarding
ou NAT neste modo. mDNS funciona se a rede física permitir multicast IPv4/IPv6 entre os clientes.

No Windows existe apenas uma interface `LasecSimul TAP`, aberta pelo processo central
`LasecSimul.NetworkGateway.exe`. Todos os QEMUs conectam a `127.0.0.1:9011` usando o protocolo de
quadros do backend socket do QEMU (comprimento big-endian de 32 bits seguido do quadro Ethernet).
O gateway aprende endereços MAC, encaminha tráfego local entre ESP32 e envia/recebe tráfego externo
pela TAP. Assim a exclusividade do driver TAP não limita a quantidade de QEMUs.

Configure um namespace exclusivo para cada aluno dentro do mesmo domínio de broadcast. Ele não fixa
o IP: compõe parte de um MAC local exclusivo. O DHCP do laboratório continua decidindo o IP.
Para dezenas de instâncias, reserve endereços suficientes no pool DHCP e confirme que a política do
switch aceita vários MACs por porta do thin client (port-security/NAC pode bloquear esse cenário).

Configuração do VS Code:

```json
{
  "lasecsimul.network.mode": "lab-bridge",
  "lasecsimul.network.namespace": 42,
  "lasecsimul.network.gatewayPort": 9011
}
```

## `lab-router` no Linux

Mesmo contrato do Windows, sem driver: a TAP é do próprio kernel. O comando
`LasecSimul: Install Routed Network (lab-router)` abre um terminal e roda, com `sudo`,
`bundled/network/lab-network.sh install` (fonte em `packaging/linux-network/`), que cria:

- a interface `lasecsimul0`, com o computador em `10.<namespace>.0.1/16` (namespace 42 se não houver
  outro configurado);
- NAT e liberação no `iptables` para os ESP32 saírem para a internet, mesmo com Docker ou ufw;
- o serviço `lasecsimul-gateway` do systemd, que sobe no boot e roda o gateway do Core
  (`lasecsimul-core --network-gateway`, `core/src/network/LabGateway.cpp`) sem ser root, só com a
  permissão de rede (`CAP_NET_ADMIN`).

O gateway responde o DHCP (`10.<namespace>.<slot>.15`, com os servidores DNS do computador) e troca
quadros entre os QEMUs e a TAP. O nome `.local` é resolvido pelo Avahi, que escuta na interface. Depois
da instalação, os usuários do computador não precisam de `sudo`.

```sh
bash lab-network.sh status
sudo bash lab-network.sh uninstall
```

Requer systemd, `iproute2` e `iptables`. `scripts/test-lab-network-linux.sh` prova o modo inteiro no CI
com um ESP32 real no QEMU. `lab-bridge` não existe no Linux.

Nos dois sistemas, cada placa ligada tem um endereço só dela. Ela pede `10.<namespace>.<slot>.15`, em que o slot é o número do
componente no circuito; se outra placa já o tem (dois alunos com a mesma aula aberta no servidor pedem o mesmo), recebe o
próximo slot livre e fica com ele até a simulação parar. O IP certo é o que o programa imprime. Até a v0.0.128 as duas
recebiam o mesmo IP, e o ping do computador respondia ora por uma, ora por outra.

Nos dois sistemas, se o gateway não responder quando a simulação começa, o ESP32 usa a rede `isolated`
e o log do QEMU registra `lab gateway unavailable`. Nessa rede o computador não alcança o ESP32 (ping, HTTP e
`.local` falham), por isso a extensão avisa quando o gateway continua parado um minuto depois de abrir e oferece
reparar a instalação.

No Windows o gateway é uma tarefa agendada do SYSTEM, criada por XML (`GatewayTaskXml` em
`packaging/windows-bootstrapper/Program.cs`): sem limite de tempo, roda na bateria, prioridade normal e uma partida a
cada minuto, que não faz nada enquanto ele roda e o traz de volta se ele parar. Até a v0.0.128 a tarefa saía do
`schtasks /SC ONSTART`, com os padrões do Windows: era encerrada depois de 72 h e nunca religava, o que parecia um
defeito do ping para o ESP32. `LasecSimul.Setup.exe --machine-status` aponta a tarefa antiga, e a reparação a troca.

## `isolated`

Fluxo:

```text
ESP-IDF/lwIP -> OpenETH emulada -> libslirp do QEMU -> sockets/NAT do host
```

Não requer TAP nem administrador. Cada ESP32 recebe normalmente
`10.<namespace>.<instance>.15`, gateway `.2` e DNS `.3`. As redes são privadas por processo: a ESP32
acessa internet, mas não participa do broadcast da LAN. Descoberta mDNS para outros computadores e
entrada direta em servidores da ESP32 não funcionam sem mecanismos adicionais.

```json
{
  "lasecsimul.network.mode": "isolated",
  "lasecsimul.network.namespace": 42
}
```

## Requisitos do firmware

Com o frontend padrão `wifi`, **nenhum requisito especial**: um firmware Arduino comum com
`#include <WiFi.h>` e `WiFi.begin(...)` funciona sem `CONFIG_ETH_USE_OPENETH`. A pilha lwIP, DHCP,
DNS, TCP, UDP, TLS, HTTP, MQTT e mDNS permanecem dentro do firmware; o modelo `esp32_wifi` converte
os quadros 802.11 do driver em Ethernet para o backend do QEMU. Ver
[`../examples/esp32-wifi-transparent/`](../examples/esp32-wifi-transparent/).

### A lista do `WiFi.scanNetworks()`

A busca acha a rede do simulador, chamada `LasecSimul`, e, depois do `WiFi.begin()`, também a rede com o nome que o
firmware pediu, no canal em que entrou. Quem procura a rede antes de conectar, como o `WiFiMulti`, precisa achar o nome
que conhece: ponha os nomes em `lasecsimul.network.wifiNetworks` (por exemplo `["LabRede", "Casa"]`), e a busca passa a
mostrar essas redes no lugar da `LasecSimul`. A senha continua ignorada. Só a busca ativa, a padrão do Arduino e do ESP-IDF,
acha redes; a passiva não acha nenhuma.

Com o frontend de rollback `openeth`, os modos transportam Ethernet (não o rádio Wi-Fi): o firmware
deve ser compilado com `CONFIG_ETH_USE_OPENETH=y` e inicializar `esp_eth`/`esp_netif`. Nesse caso
`WiFi.begin()`/`esp_wifi` não selecionam a OpenETH.

Para `examples/esp32-openeth-internet`, além de `lasecsimul.network.mode=isolated`, defina
`LASECSIMUL_NETWORK_FRONTEND=openeth` no ambiente do processo Core. O frontend `wifi` padrão não
corresponde ao driver OpenETH e causou `LoadStorePIFAddrError` em `esp_eth_mac_new_openeth()`. O teste
`core/test/core/mcu/McuFirmwareOpenEthNetworkTest.cpp` valida o caminho OpenETH com flash completa de
4 MiB e lê os resultados DHCP/DNS/HTTP da UART0.

## Instalação e limites operacionais

O fork oficial usado pelo Core fica exclusivamente em
`C:\SourceCode\qemu_lasecSimul`. No Windows, compile, prepare as DLLs (inclusive `libslirp-0.dll`)
e implante o executável vendorizado com:

```powershell
npm run build:qemu:windows
```

O script recusa um build cujo `SRC_PATH` aponte para outra árvore, exige `--enable-slirp`, exige
que todas as alterações rastreadas do QEMU estejam preservadas no Git e grava
`devices/qemu-esp32/bin/BUILD-PROVENANCE.txt` com o commit e o SHA-256 implantados.

- O instalador baixa no build o TAP-Windows6 9.27.0 oficial, valida SHA-256 e embute somente
  INF/CAT/SYS, licença GPLv2 e o código-fonte correspondente. Na instalação, uma etapa UAC instala
  o driver, cria `LasecSimul TAP`, cria a Windows Network Bridge e registra o gateway para iniciar
  como SYSTEM no boot. O simulador e os alunos não precisam elevar privilégios depois disso.
- Em instalações posteriores, cada aluno recebe sua cópia completa da extensão/Core/QEMU no perfil,
  mas o instalador detecta e reutiliza a infraestrutura global. Desinstalar a extensão no VS Code
  não remove TAP, bridge ou gateway; esses componentes possuem uma entrada administrativa própria
  no Painel de Controle.
- Quando houver mais de uma interface Ethernet física ativa, o instalador pede ao administrador
  qual delas deve integrar a bridge. Também aceita `--bridge-interface "Ethernet"`.
- O provisionamento automático exige DHCP habilitado na interface física. Em uma interface com IPv4
  estático, o Windows pode retirar o IP e a rota da placa sem transferi-los corretamente para
  `BridgeMP`; por isso o instalador v0.0.14 recusa a operação **antes de alterar a rede** e orienta o
  uso de `isolated` ou a configuração manual da bridge.
- Depois de criar uma bridge em DHCP, o instalador aguarda um IPv4 não-APIPA e uma rota padrão. Se
  eles não voltarem em 60 segundos, a bridge criada é desfeita automaticamente para preservar a
  conectividade do host.
- Wi-Fi físico costuma rejeitar bridge Ethernet transparente de múltiplos MACs; prefira a interface
  Ethernet cabeada do thin client.
- O switch físico precisa aceitar vários MACs na porta do thin client e o DHCP precisa ter endereços
  suficientes. Port-security/NAC ou isolamento de clientes pode bloquear DHCP, mDNS ou comunicação.
- Se o gateway central ou a bridge não estiver disponível, selecione temporariamente `isolated`.
