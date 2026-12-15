# A rede do ESP32

Vale para o ESP32 e para o ESP32-S3, com o mesmo firmware.

Desde a v0.0.130 há **uma rede só**, sem modos a escolher. Até a v0.0.129 havia `isolated`, `disabled`, `lab-router`
e `lab-bridge` (configuração `lasecsimul.network.mode`); essas configurações, e também `lasecsimul.network.namespace` e
`lasecsimul.network.gatewayPort`, não existem mais e são ignoradas se ainda estiverem no settings.json.

```text
firmware (lwIP, WiFi.begin) -> Wi-Fi emulado do QEMU -> socket 127.0.0.1:9011 -> gateway do LasecSimul
    gateway: switch entre as placas, DHCP, e
      - 10.42.0.0/16 (este computador, outras placas) -> placa LasecSimul TAP (10.42.0.1) ou a outra placa
      - o resto (internet, a LAN)                       -> tradução do próprio gateway: conexões deste computador
```

O que o aluno tem, sem configurar nada:

- o ESP32 recebe `10.42.<n>.15` por DHCP, e este computador é `10.42.0.1`;
- internet: DNS, HTTP, HTTPS, MQTT, NTP, ping. A tradução é do próprio gateway (`UserNat.cs`), não do Windows: não
  depende do WinNAT, que só admite uma rede NAT por computador e costuma já ser do Docker, do WSL ou do Hyper-V;
- este computador alcança cada ESP32 pelo IP e pelo nome `.local` (ping, HTTP, o navegador);
- os ESP32 de um computador se enxergam, inclusive os de alunos diferentes no mesmo servidor (thin-client): é uma
  rede só, como a de um laboratório de verdade. **Dois ESP32 com o mesmo nome `.local` entram em conflito**, como
  entrariam numa rede real: cada aluno escolhe um nome seu (`MDNS.begin("bancada7")`).

Cada placa ligada tem um endereço só dela. Ela pede `10.42.<slot>.15`, em que o slot é o número do componente no
circuito; se outra placa já o tem (dois alunos com a mesma aula aberta no servidor pedem o mesmo), recebe o próximo
slot livre e fica com ele até a simulação parar. O IP certo é o que o programa imprime.

Uma placa em `WiFi.softAP()` tem, além disso, uma rede só dela (192.168.4.x), em que entram as placas da mesma simulação, e o
computador a alcança em `10.42.<slot>.1`: o log da placa diz o endereço (docs/74, "Ponto de acesso").

## Instalar

A rede é do computador, uma para todos os usuários, e precisa de administrador **uma vez**:

- **Windows**: o `lasecsimul-X.Y.Z-win32-x64-setup.exe` pergunta se instala a rede; ou a extensão oferece ao abrir
  (baixa o setup.exe da release da própria versão, confere o SHA-256 e o roda com `--provision-network`, pedindo o
  UAC). Quem não é administrador recebe só o aviso para pedir a um. O comando *LasecSimul: Install or Repair the
  LasecSimul Network* repete a oferta a qualquer momento.
- **Linux**: a extensão abre um terminal e roda, com `sudo`, `bundled/network/lab-network.sh install` (fonte em
  `packaging/linux-network/`).

**A extensão só pede para instalar de novo quando a rede muda.** O `network.json` (`C:\ProgramData\LasecSimul` no
Windows, `/usr/local/lib/lasecsimul` no Linux) registra a versão da rede instalada (`infrastructureVersion`), que
independe da versão do LasecSimul; a extensão pergunta só se a dela (`REQUIRED_NETWORK_INFRASTRUCTURE`,
`extension/src/network/machineNetworkState.ts`) for mais nova. "Não perguntar novamente" vale até a rede mudar de novo.
Quem muda o gateway, a TAP ou o serviço de um jeito que uma instalação antiga não atenda aumenta a versão nos três
lugares (o teste `machineNetworkState.test.ts` confere que são iguais):

| Rede | Desde | O que mudou |
|---|---|---|
| 1 | v0.0.130 | A rede única: tradução para a internet no próprio gateway; sem WinNAT, sem encaminhamento IP, sem bridge, sem modos |

`LasecSimul.Setup.exe --machine-status` confere a instalação inteira (TAP, endereço, tarefa, registro, gateway
respondendo) sem mudar nada.

### O que o instalador do Windows faz

- instala o driver TAP-Windows6 9.27.0 (baixado no build do instalador, com o SHA-256 conferido; vão junto a licença
  GPLv2 e o código-fonte);
- cria a placa `LasecSimul TAP` com `10.42.0.1/16`, rede privada, e libera o mDNS (UDP 5353) nela no firewall;
- copia `LasecSimul.NetworkGateway.exe` para `C:\Program Files\LasecSimul` e cria a tarefa `LasecSimul Network
  Gateway`, do SYSTEM;
- registra a desinstalação no Painel de Controle (*LasecSimul — Componentes da Máquina*).

A tarefa sai de um XML (`GatewayTaskXml` em `packaging/windows-bootstrapper/Program.cs`): sem limite de tempo, roda na
bateria, prioridade normal e uma partida a cada minuto, que não faz nada enquanto o gateway roda e o traz de volta se
ele parar. Até a v0.0.128 a tarefa saía do `schtasks /SC ONSTART`, com os padrões do Windows: era encerrada depois de
72 h e nunca religava.

**Instalações de antes da rede única** (v0.0.129 e anteriores) são atualizadas pela mesma oferta. O instalador tira o
que era do LasecSimul: a rede NAT `LasecSimulNat` da faixa 10.42.0.0/16, o encaminhamento IP na TAP e a bridge que ele
criou (no modo `lab-bridge`); numa bridge do próprio usuário, só tira a TAP dela. O encaminhamento IP das outras placas
fica como está, porque outro programa pode depender dele.

### Linux

O `lab-network.sh install` cria:

- a interface `lasecsimul0` (uma TAP do kernel: não há driver), com o computador em `10.42.0.1/16`;
- NAT e liberação no `iptables` para os ESP32 saírem para a internet, mesmo com Docker ou ufw (no Linux não há o
  limite de uma rede NAT do Windows);
- o serviço `lasecsimul-gateway` do systemd, que sobe no boot e roda o gateway do Core (`lasecsimul-core
  --network-gateway`, `core/src/network/LabGateway.cpp`) sem ser root, só com `CAP_NET_ADMIN`.

O nome `.local` é resolvido pelo Avahi, que escuta na interface. Requer systemd, `iproute2` e `iptables`.

```sh
bash lab-network.sh status
sudo bash lab-network.sh uninstall
```

`scripts/test-lab-network-linux.sh` prova a rede inteira no CI com um ESP32 real no QEMU.

## Sem a rede

Se a rede não está instalada, ou o gateway não responde quando a simulação começa, o ESP32 usa a rede interna do QEMU
(SLIRP): tem internet, mas este computador não o alcança (ping, HTTP e `.local` falham), e cada placa fica sozinha. O
log do QEMU registra `network gateway unavailable; falling back to QEMU's internal network (SLIRP)`. A extensão avisa
quando o gateway continua parado um minuto depois de abrir e oferece reparar a instalação.

## O gateway por dentro (Windows)

`packaging/windows-network-gateway/`. Os QEMUs ligam em `127.0.0.1:9011` com o protocolo do backend socket do QEMU
(comprimento big-endian de 32 bits e o quadro Ethernet). O gateway:

- aprende os MACs e troca quadros entre as placas; o que é para a rede `10.42.0.0/16` e não é de uma placa vai à TAP;
- responde o DHCP (`Program.cs`, `TryBuildDhcpReply`) e, sem TAP, o ARP do próprio endereço;
- separa a rede de cada softAP (`SoftAp.cs`): nada dela vai à TAP nem a outras placas; a estação do laboratório pega endereço
  no AP, e `10.42.<slot>.1` na TAP é traduzido para ele, um para um. No Linux, o mesmo em `core/src/network/SoftApNetworks.cpp`;
- traduz para fora (`UserNat.cs`) o que um ESP32 manda para fora da sua rede, e o DNS em `10.42.0.1:53`:
  - TCP com janela e retransmissão: nunca mais que a janela que o ESP32 anuncia, em segmentos cheios (o Wi-Fi do QEMU
    entrega um quadro a cada 5 ms, de qualquer tamanho); o que o ESP32 não confirma volta com espera dobrando até 4 s,
    e depois de 12 tentativas a conexão é encerrada (e registrada no log);
  - UDP, com a porta de origem do destino; ping (ICMP echo pela API do Windows, sem administrador);
  - DNS: os nomes pelo resolvedor do Windows (o que inclui o arquivo hosts), os outros tipos de consulta ao servidor
    DNS do computador.

`LasecSimul.NetworkGateway.exe --self-test` testa o switch, o DHCP, a tradução contra servidores deste computador e o softAP.
`--no-tap --port <p>` roda um gateway sem TAP numa outra porta (testes: `LASECSIMUL_GATEWAY_PORT=<p>` no Core).

### Lição: a recepção do Wi-Fi do ESP32 clássico parava para sempre

Com a tradução nova, downloads grandes no ESP32 clássico paravam no meio (2 de 3 vezes), sem RST nem FIN: o ESP32 não
recebia mais nada. Não era a tradução: o Wi-Fi emulado do clássico não tinha a recarga da lista de descritores de
recepção (`0x84` recarregar, `0x8c` próximo, `0x90` último), que o do S3 já tinha. Quando o firmware ficava para trás e
o DMA chegava ao fim da lista, o driver (`wDev_AppendRxBlocks`, igual nos dois chips) ligava blocos novos e pedia a
recarga, e o QEMU a ignorava. Corrigido no patch 07 (QEMU f1e6b517); no mesmo patch, a fila de quadros do Wi-Fi, quando
esvazia depois de cheia, avisa a rede do QEMU, que de outro modo deixaria de ler o socket do gateway para sempre.

### A rede sempre ligada não custa velocidade

Medido nas 12 aulas do laboratório (velocidade máxima, duas rodadas alternadas): sem rede 1,000, rede interna do QEMU 0,998,
rede do LasecSimul 0,988 — o gateway perdia 7 a 14 % justamente numa aula com Wi-Fi (II1P07), mesmo sem passar nenhum
quadro. A causa era o laço principal do QEMU no Windows, que consultava o socket do gateway com `select()` a cada volta,
segurando o BQL; corrigido no conjunto 03 (ver [73](73-qemu-atualizacao.md), Velocidade). Depois da correção, na II1P07
(4 rodadas alternadas na mesma hora): rede interna 2,30×, gateway 2,29×, e as duas 3 a 4 % acima do QEMU anterior. O
servidor do laboratório é compartilhado, e entre rodadas uma mesma aula varia ±5 %: compare sempre alternando, na mesma
hora. Por isso não há mais como desligar a rede pela configuração: `disabled` ficou só para os testes.

## Para testes e desenvolvimento

`LASECSIMUL_NETWORK_MODE`, no ambiente do Core:

- `enabled` (o que a extensão passa): o gateway, e sem ele a rede interna do QEMU;
- `disabled` (o padrão do Core sozinho, para os testes): sem placa de rede no QEMU;
- `isolated`: só a rede interna do QEMU, para testes e medidas.

`lab-router` e `lab-bridge`, os nomes de antes, valem como `enabled`. `LASECSIMUL_GATEWAY_PORT` troca a porta (a da
instalação vem do `network.json`).

## Requisitos do firmware

Com o frontend padrão `wifi`, **nenhum requisito especial**: um firmware Arduino comum com `#include <WiFi.h>` e
`WiFi.begin(...)` funciona sem `CONFIG_ETH_USE_OPENETH`. A pilha lwIP, DHCP, DNS, TCP, UDP, TLS, HTTP, MQTT e mDNS
ficam dentro do firmware; o modelo `esp32_wifi` converte os quadros 802.11 do driver em Ethernet para o backend do QEMU
(ver [`47-plano-wifi-transparente-esp32-qemu.md`](47-plano-wifi-transparente-esp32-qemu.md) e
[`../examples/esp32-wifi-transparent/`](../examples/esp32-wifi-transparent/)). SSID e senha são ignorados: o simulador
não modela a segurança do Wi-Fi.

### A lista do `WiFi.scanNetworks()`

A busca acha a rede do simulador, chamada `LasecSimul`, e, depois do `WiFi.begin()`, também a rede com o nome que o
firmware pediu, no canal em que entrou. Quem procura a rede antes de conectar, como o `WiFiMulti`, precisa achar o nome
que conhece: ponha os nomes em `lasecsimul.network.wifiNetworks` (por exemplo `["LabRede", "Casa"]`), e a busca passa a
mostrar essas redes no lugar da `LasecSimul`. A senha continua ignorada. Só a busca ativa, a padrão do Arduino e do
ESP-IDF, acha redes; a passiva não acha nenhuma.

### Frontend `openeth` (rollback)

`LASECSIMUL_NETWORK_FRONTEND=openeth`, no ambiente do Core, troca o Wi-Fi pelo MAC Ethernet legado (OpenETH): o
firmware deve ser compilado com `CONFIG_ETH_USE_OPENETH=y` e inicializar `esp_eth`/`esp_netif`; `WiFi.begin()` não usa
a OpenETH. O frontend `wifi` não corresponde ao driver OpenETH e causou `LoadStorePIFAddrError` em
`esp_eth_mac_new_openeth()` em `examples/esp32-openeth-internet`. O teste
`core/test/core/mcu/McuFirmwareOpenEthNetworkTest.cpp` valida o caminho OpenETH com a flash completa de 4 MiB e lê os
resultados de DHCP, DNS e HTTP da UART0.
