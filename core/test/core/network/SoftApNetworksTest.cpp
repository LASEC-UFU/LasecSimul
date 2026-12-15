// softAP no gateway do Linux (network/SoftApNetworks): o mesmo roteiro do SoftApSelfTest do gateway do Windows. Tres
// QEMUs: uma placa AP, uma da mesma simulacao que entra nele e uma de outra simulacao que nao pode ver nada; o computador
// e' a TAP. Sem sockets: a classe so' decide o que vai para onde.
#include "network/SoftApNetworks.hpp"

#include <algorithm>
#include <cstdio>
#include <string>

using namespace lasecsimul::network;
using Bytes = std::vector<uint8_t>;
using Out = SoftApNetworks::Out;

static int failures = 0;

static void check(bool ok, const std::string& what) {
    std::printf("  %s: softAP: %s\n", ok ? "OK" : "FALHOU", what.c_str());
    if (!ok) ++failures;
}

static const Bytes kApBoard{0x02, 0x4c, 42, 7, 0x10, 0x00}, kBssid{0x06, 0x4c, 42, 7, 0x10, 0x01};
static const Bytes kStation{0x02, 0x4c, 42, 8, 0x20, 0x00}, kStranger{0x02, 0x4c, 42, 9, 0x30, 0x00};
static const Bytes kLabMac{0x02, 0x4c, 42, 7, 0xfe, 0x01}, kTapMac{0x02, 0x4c, 42, 7, 0xfe, 0x02};
static const Bytes kPcMac{0x00, 0xff, 0x11, 0x22, 0x33, 0x44}, kEveryone(6, 0xff);
static const Bytes kPcIp{10, 42, 0, 1}, kLabIp{10, 42, 7, 1}, kApIp{192, 168, 4, 1}, kStationIp{192, 168, 4, 2};
static const int apPort = 1, stationPort = 2, strangerPort = 3;
static const SoftApNetworks::Port AP = &apPort, STA = &stationPort, STRANGER = &strangerPort;

static Bytes cat(std::initializer_list<Bytes> parts) {
    Bytes all;
    for (const Bytes& part : parts) all.insert(all.end(), part.begin(), part.end());
    return all;
}
static Bytes group(uint32_t value) { return {uint8_t(value >> 24), uint8_t(value >> 16), uint8_t(value >> 8), uint8_t(value)}; }
static Bytes text(const char* s) { return Bytes(s, s + std::char_traits<char>::length(s)); }

/** Um quadro de controle como o QEMU manda: do MAC da placa. */
static Bytes control(const Bytes& from, uint8_t type, const Bytes& body) {
    Bytes frame = SoftApNetworks::control(type, body);
    std::copy(from.begin(), from.end(), frame.begin() + 6);
    return frame;
}

static bool isControl(const Out& out, SoftApNetworks::Port port, uint8_t type, const Bytes& mac) {
    std::span<const uint8_t> body;
    return out.port == port && SoftApNetworks::parseControl(out.frame, body) == type && body.size() >= 6 &&
           std::equal(mac.begin(), mac.end(), body.begin());
}
static bool has(const std::vector<Out>& outs, SoftApNetworks::Port port, uint8_t type, const Bytes& mac) {
    return std::any_of(outs.begin(), outs.end(), [&](const Out& out) { return isControl(out, port, type, mac); });
}
static const Out* firstTo(const std::vector<Out>& outs, SoftApNetworks::Port port) {
    for (const Out& out : outs) {
        std::span<const uint8_t> body;
        if (out.port == port && !out.everyone && SoftApNetworks::parseControl(out.frame, body) == 0) return &out;
    }
    return nullptr;
}

static uint16_t sum16(const Bytes& bytes, size_t at, size_t length, uint32_t sum = 0) {
    for (size_t i = 0; i + 1 < length; i += 2) sum += uint32_t{bytes[at + i]} << 8 | bytes[at + i + 1];
    if (length & 1) sum += uint32_t{bytes[at + length - 1]} << 8;
    while (sum >> 16) sum = (sum & 0xffff) + (sum >> 16);
    return uint16_t(~sum);
}
static uint16_t transportSum(const Bytes& f, size_t length, uint8_t protocol) {
    uint32_t sum = protocol + uint32_t(length);
    for (size_t i = 0; i < 8; i += 2) sum += uint32_t{f[26 + i]} << 8 | f[27 + i];
    return sum16(f, 34, length, sum);
}
/** Como quem recebe confere: a soma sobre o cabecalho, e sobre TCP/UDP com o pseudo-cabecalho, da' 0. */
static bool checksumsValid(const Bytes& f) {
    if (sum16(f, 14, 20) != 0) return false;
    const size_t length = (size_t(f[16]) << 8 | f[17]) - 20;
    return (f[23] != 6 && f[23] != 17) || transportSum(f, length, f[23]) == 0;
}

static Bytes ipv4(const Bytes& dst, const Bytes& src, const Bytes& from, const Bytes& to, uint8_t protocol, const Bytes& transport) {
    Bytes f = cat({dst, src, {0x08, 0x00}});
    Bytes ip(20);
    ip[0] = 0x45;
    ip[2] = uint8_t((20 + transport.size()) >> 8);
    ip[3] = uint8_t(20 + transport.size());
    ip[8] = 64;
    ip[9] = protocol;
    std::copy(from.begin(), from.end(), ip.begin() + 12);
    std::copy(to.begin(), to.end(), ip.begin() + 16);
    f = cat({f, ip, transport});
    const uint16_t s = sum16(f, 14, 20);
    f[24] = uint8_t(s >> 8);
    f[25] = uint8_t(s);
    return f;
}
static Bytes udp(const Bytes& dst, const Bytes& src, const Bytes& from, const Bytes& to, uint16_t sport, uint16_t dport,
                 Bytes payload = {1, 2, 3, 4, 5}) {
    Bytes u = cat({{uint8_t(sport >> 8), uint8_t(sport), uint8_t(dport >> 8), uint8_t(dport),
                    uint8_t((8 + payload.size()) >> 8), uint8_t(8 + payload.size()), 0, 0}, payload});
    Bytes f = ipv4(dst, src, from, to, 17, u);
    const uint16_t s = transportSum(f, u.size(), 17);
    f[40] = uint8_t(s >> 8);
    f[41] = uint8_t(s);
    return f;
}
static Bytes tcp(const Bytes& dst, const Bytes& src, const Bytes& from, const Bytes& to, uint16_t sport, uint16_t dport) {
    Bytes t(20);
    t[0] = uint8_t(sport >> 8); t[1] = uint8_t(sport); t[2] = uint8_t(dport >> 8); t[3] = uint8_t(dport);
    t[12] = 0x50; t[13] = 0x02; t[14] = 0xfa; t[15] = 0xf0;
    Bytes f = ipv4(dst, src, from, to, 6, t);
    const uint16_t s = transportSum(f, 20, 6);
    f[50] = uint8_t(s >> 8);
    f[51] = uint8_t(s);
    return f;
}
static Bytes arp(const Bytes& mac, const Bytes& ip, const Bytes& target) {
    return cat({kEveryone, mac, {0x08, 0x06, 0, 1, 0x08, 0, 6, 4, 0, 1}, mac, ip, Bytes(6), target});
}
static Bytes dhcpReply(uint8_t type, uint32_t xid) {
    Bytes p(240);
    p[0] = 2; p[1] = 1; p[2] = 6;
    for (int i = 0; i < 4; ++i) p[4 + i] = uint8_t(xid >> (24 - 8 * i));
    std::copy(kStationIp.begin(), kStationIp.end(), p.begin() + 16);
    std::copy(kLabMac.begin(), kLabMac.end(), p.begin() + 28);
    p[236] = 0x63; p[237] = 0x82; p[238] = 0x53; p[239] = 0x63;
    p = cat({p, {53, 1, type, 54, 4, 192, 168, 4, 1, 255}});
    return udp(kEveryone, kBssid, kApIp, {255, 255, 255, 255}, 67, 68, p);
}
static bool isDhcp(const Out& out, uint8_t type) {
    const Bytes& f = out.frame;
    if (out.port != AP || f.size() < 42 + 240 || f[23] != 17 || f[35] != 68 || f[42] != 1) return false;
    const Bytes want{53, 1, type};
    return std::search(f.begin() + 42 + 240, f.end(), want.begin(), want.end()) != f.end() &&
           std::equal(kLabMac.begin(), kLabMac.end(), f.begin() + 6);
}

int main() {
    SoftApNetworks nets;
    std::vector<Out> out;

    auto translated = udp(kBssid, kLabMac, kStationIp, kApIp, 4000, 53);
    translateIpv4(translated, {10, 42, 0, 1}, {10, 42, 7, 1});
    check(checksumsValid(translated) && std::equal(kPcIp.begin(), kPcIp.end(), translated.begin() + 26),
          "traducao UDP refaz as somas");

    // Sem AP nenhum, ligar e desligar uma placa nao poe quadro nenhum na rede.
    nets.portConnected(STRANGER, out);
    nets.portGone(STRANGER, out);
    check(out.empty(), "sem AP, nenhum quadro de controle");

    // Uma placa da mesma simulacao pede "AulaAP" antes de o AP existir: fica no laboratorio por enquanto.
    check(nets.fromPort(STA, control(kStation, 3, cat({group(1), kStation, {6}, text("AulaAP")})), out), "STA_SSID e' de controle");
    out.clear();
    check(!nets.fromPort(STA, udp(kEveryone, kStation, Bytes(4), {255, 255, 255, 255}, 68, 67), out),
          "antes do AP, a placa que pediu o SSID fica no laboratorio");

    // O AP sobe: a estacao do laboratorio e aquela placa entram nele, a placa e' mandada reconectar, todos recebem a lista.
    out.clear();
    nets.fromPort(AP, control(kApBoard, 1, cat({group(1), kBssid, {6, 6}, text("AulaAP")})), out);
    check(has(out, AP, 17, kLabMac), "a estacao do laboratorio entra no AP");
    check(has(out, AP, 17, kStation), "a placa que ja' pedia o SSID entra no AP");
    check(has(out, STA, 20, kStation), "e o QEMU dela a manda reconectar");
    check(std::any_of(out.begin(), out.end(), [](const Out& o) { return o.everyone; }), "a lista de APs vai para todos");

    out.clear();
    nets.portConnected(STRANGER, out);
    std::span<const uint8_t> listed;
    check(out.size() == 1 && out[0].port == STRANGER && !out[0].everyone &&
              SoftApNetworks::parseControl(out[0].frame, listed) == 16 && listed[0] == 1,
          "quem liga com um AP no ar recebe a lista, so' ele");

    // Associada, a estacao do laboratorio pede endereco ao AP.
    out.clear();
    nets.fromPort(AP, control(kApBoard, 4, cat({kBssid, kLabMac})), out);
    check(nets.waiting(), "a estacao do laboratorio espera o DHCP");
    nets.tick(SoftApNetworks::Clock::now(), out);
    check(!out.empty() && isDhcp(out.back(), 1), "DHCP DISCOVER da estacao do laboratorio ao AP");
    const Bytes& discover = out.back().frame;
    const uint32_t xid = uint32_t{discover[46]} << 24 | uint32_t{discover[47]} << 16 | uint32_t{discover[48]} << 8 | discover[49];
    out.clear();
    nets.fromPort(AP, dhcpReply(2, xid), out);
    check(!out.empty() && isDhcp(out.front(), 3), "DHCP REQUEST depois da oferta");
    out.clear();
    nets.fromPort(AP, dhcpReply(5, xid), out);
    std::span<const uint8_t> info;
    check(std::any_of(out.begin(), out.end(), [&](const Out& o) {
              return o.port == AP && SoftApNetworks::parseControl(o.frame, info) == 19 && info.size() >= 14 &&
                     std::equal(kLabIp.begin(), kLabIp.end(), info.begin() + 6) &&
                     std::equal(kApIp.begin(), kApIp.end(), info.begin() + 10);
          }),
          "o QEMU do AP fica sabendo do 10.42.7.1 -> 192.168.4.1");
    check(!nets.waiting(), "pronta, nada mais a tentar");

    // O computador: ARP pelo 10.42.7.1, depois TCP, traduzido ao AP e de volta.
    out.clear();
    check(nets.fromTap(arp(kPcMac, kPcIp, kLabIp), out) && out.size() == 1 && out[0].port == SoftApNetworks::kTap &&
              std::equal(kTapMac.begin(), kTapMac.end(), out[0].frame.begin() + 22),
          "o ARP do computador pelo 10.42.7.1 e' respondido com o MAC do AP na TAP");
    out.clear();
    nets.fromTap(tcp(kTapMac, kPcMac, kPcIp, kLabIp, 50000, 80), out);
    const Out* toAp = firstTo(out, AP);
    check(toAp && std::equal(kStationIp.begin(), kStationIp.end(), toAp->frame.begin() + 26) &&
              std::equal(kApIp.begin(), kApIp.end(), toAp->frame.begin() + 30) &&
              std::equal(kBssid.begin(), kBssid.end(), toAp->frame.begin()) && checksumsValid(toAp->frame),
          "TCP do computador chega ao AP como da estacao do laboratorio (somas conferem)");
    out.clear();
    nets.fromPort(AP, tcp(kLabMac, kBssid, kApIp, kStationIp, 80, 50000), out);
    const Out* back = firstTo(out, SoftApNetworks::kTap);
    check(back && std::equal(kLabIp.begin(), kLabIp.end(), back->frame.begin() + 26) &&
              std::equal(kPcIp.begin(), kPcIp.end(), back->frame.begin() + 30) &&
              std::equal(kPcMac.begin(), kPcMac.end(), back->frame.begin()) && checksumsValid(back->frame),
          "a resposta do AP volta ao computador como do 10.42.7.1");

    // A placa entra de novo: ja' era do AP, nada muda nele; os quadros dela vao so' ao AP.
    out.clear();
    nets.fromPort(STA, control(kStation, 3, cat({group(1), kStation, {6}, text("AulaAP")})), out);
    check(out.empty(), "reassociar ao mesmo AP nao tira a placa dele");
    check(nets.fromPort(STA, udp(kEveryone, kStation, Bytes(4), {255, 255, 255, 255}, 68, 67), out) &&
              firstTo(out, AP) != nullptr, "o DHCP da placa vai ao AP (nao ao gateway)");
    out.clear();
    nets.fromPort(AP, udp(kEveryone, kBssid, kApIp, {255, 255, 255, 255}, 67, 68), out);
    check(firstTo(out, STA) != nullptr, "o broadcast do AP chega a' placa");
    check(firstTo(out, STRANGER) == nullptr && firstTo(out, SoftApNetworks::kTap) == nullptr,
          "nem a placa de outra simulacao nem o computador veem a rede do AP");

    // Outra simulacao pedindo o mesmo SSID nao entra: os quadros dela sao do laboratorio.
    out.clear();
    nets.fromPort(STRANGER, control(kStranger, 3, cat({group(2), kStranger, {6}, text("AulaAP")})), out);
    check(out.empty(), "outro grupo com o mesmo SSID nao entra no AP");
    check(!nets.fromPort(STRANGER, udp(kEveryone, kStranger, Bytes(4), {255, 255, 255, 255}, 68, 67), out),
          "e o DHCP dela continua sendo o do laboratorio");

    // Um segundo AP com o mesmo slot (outro aluno) ganha o proximo endereco de laboratorio.
    out.clear();
    const Bytes otherBssid{0x06, 0x4c, 42, 7, 0x77, 0x01};
    nets.fromPort(STRANGER, control(kApBoard, 1, cat({group(2), otherBssid, {6, 4}, text("Outro")})), out);
    check(has(out, STRANGER, 17, Bytes{0x02, 0x4c, 42, 8, 0xfe, 0x01}), "dois APs no mesmo slot: o segundo vai para 10.42.8.1");

    // O AP sai: a placa dele e' mandada reconectar, e ninguem responde pelo 10.42.7.1.
    out.clear();
    nets.portGone(AP, out);
    check(has(out, STA, 20, kStation), "sem o AP, a placa e' mandada reconectar");
    out.clear();
    check(!nets.fromTap(arp(kPcMac, kPcIp, kLabIp), out), "sem o AP, ninguem responde pelo 10.42.7.1");
    check(!nets.takeLog().empty(), "o log conta o que aconteceu");

    std::printf("%d falha(s)\n", failures);
    return failures ? 1 : 0;
}
