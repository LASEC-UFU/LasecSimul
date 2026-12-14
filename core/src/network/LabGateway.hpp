#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace lasecsimul::network {

/** Gateway da rede do LasecSimul no Linux (docs/17), com o mesmo contrato do LasecSimul.NetworkGateway do
 * Windows: todos os QEMUs ligam em 127.0.0.1:<porta> (backend `socket`: tamanho em 32 bits big-endian e
 * o quadro Ethernet), e o gateway troca quadros entre eles e uma unica TAP. O DHCP e' respondido aqui:
 * o MAC do ESP32 (02:4c:<namespace>:<slot>:..) pede o endereco 10.<namespace>.<slot>.15; se outra placa ligada ja' o tem
 * (dois alunos com o mesmo circuito pedem o mesmo), recebe o proximo livre, e so' dela ate' sair.
 *
 * Quem cria a TAP, o NAT e o servico do sistema e' packaging/linux-network/lab-network.sh. */

using Ipv4 = std::array<uint8_t, 4>;
using Mac = std::array<uint8_t, 6>;

/** Resposta DHCP ao quadro, ou vazio se ele nao for um DISCOVER/REQUEST de um ESP32 do LasecSimul. `slotFor` diz o slot que
 * a placa deste MAC recebe (sem ele, o que ela pede). */
std::optional<std::vector<uint8_t>> dhcpReply(std::span<const uint8_t> frame, std::span<const Ipv4> dnsServers,
                                              const std::function<uint8_t(const Mac&)>& slotFor = {});

/** Servidores DNS deste computador que o ESP32 alcanca (os de loopback nao servem para ele). */
std::vector<Ipv4> reachableDnsServers(const std::string& resolvConf);

/** Atende ate' `stop` ficar legivel ou uma das pontas falhar. Verdadeiro se parou por `stop`. */
bool switchFrames(int tap, int listener, int stop);

/** `lasecsimul-core --network-gateway <tap> <porta>`. Devolve o codigo de saida do processo. */
int runLabGateway(const std::string& tapName, uint16_t port);

} // namespace lasecsimul::network
