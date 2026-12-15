#include "network/SoftApNetworks.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace lasecsimul::network {
namespace {

constexpr uint8_t kVersion = 1;
constexpr uint8_t kApUp = 1, kApDown = 2, kStaSsid = 3, kStaJoined = 4;                         // do QEMU
constexpr uint8_t kApList = 16, kApStaAdd = 17, kApStaDel = 18, kApInfo = 19, kStaReconnect = 20; // para o QEMU
constexpr std::array<uint8_t, 4> kMagic{'L', 'S', 'A', 'P'};
constexpr Mac kBroadcast{0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
constexpr Ipv4 kAllHosts{255, 255, 255, 255};

uint16_t read16(std::span<const uint8_t> bytes, size_t at) { return static_cast<uint16_t>(bytes[at] << 8 | bytes[at + 1]); }
void write16(std::span<uint8_t> bytes, size_t at, uint32_t value) {
    bytes[at] = static_cast<uint8_t>(value >> 8);
    bytes[at + 1] = static_cast<uint8_t>(value);
}
uint32_t read32(std::span<const uint8_t> bytes, size_t at) {
    return uint32_t{bytes[at]} << 24 | uint32_t{bytes[at + 1]} << 16 | uint32_t{bytes[at + 2]} << 8 | bytes[at + 3];
}
Mac macAt(std::span<const uint8_t> bytes, size_t at) {
    Mac mac{};
    std::copy_n(bytes.begin() + static_cast<std::ptrdiff_t>(at), 6, mac.begin());
    return mac;
}
Ipv4 ipAt(std::span<const uint8_t> bytes, size_t at) {
    Ipv4 ip{};
    std::copy_n(bytes.begin() + static_cast<std::ptrdiff_t>(at), 4, ip.begin());
    return ip;
}
bool isGroup(uint8_t first) { return (first & 1) != 0; }
uint16_t checksum(std::span<const uint8_t> bytes, uint32_t sum = 0) {
    for (size_t i = 0; i + 1 < bytes.size(); i += 2) sum += uint32_t{bytes[i]} << 8 | bytes[i + 1];
    if (bytes.size() & 1) sum += uint32_t{bytes.back()} << 8;
    while (sum >> 16) sum = (sum & 0xffff) + (sum >> 16);
    return static_cast<uint16_t>(~sum);
}
uint16_t transportChecksum(std::span<const uint8_t> frame, size_t transport, size_t length, uint8_t protocol) {
    uint32_t sum = protocol + static_cast<uint32_t>(length);
    for (size_t i = 0; i < 8; i += 2) sum += uint32_t{frame[26 + i]} << 8 | frame[27 + i];
    return checksum(frame.subspan(transport, length), sum);
}
std::string text(std::span<const uint8_t> ssid) { return std::string(ssid.begin(), ssid.end()); }
std::string ipText(const Ipv4& ip) {
    return std::to_string(ip[0]) + "." + std::to_string(ip[1]) + "." + std::to_string(ip[2]) + "." + std::to_string(ip[3]);
}
std::vector<uint8_t> arpReply(std::span<const uint8_t> request, const Mac& mac, const Ipv4& ip) {
    std::vector<uint8_t> reply(42);
    std::copy_n(request.begin() + 6, 6, reply.begin());
    std::copy(mac.begin(), mac.end(), reply.begin() + 6);
    reply[12] = 0x08;
    reply[13] = 0x06;
    std::copy_n(request.begin() + 14, 6, reply.begin() + 14);
    write16(reply, 20, 2);
    std::copy(mac.begin(), mac.end(), reply.begin() + 22);
    std::copy(ip.begin(), ip.end(), reply.begin() + 28);
    std::copy_n(request.begin() + 22, 10, reply.begin() + 32);
    return reply;
}
bool isIpv4(std::span<const uint8_t> frame) {
    return frame.size() >= 34 && frame[12] == 0x08 && frame[13] == 0x00 && (frame[14] >> 4) == 4;
}
bool isArpRequest(std::span<const uint8_t> frame) {
    return frame.size() >= 42 && frame[12] == 0x08 && frame[13] == 0x06 && read16(frame, 20) == 1;
}

} // namespace

void translateIpv4(std::span<uint8_t> frame, const Ipv4& source, const Ipv4& destination) {
    const size_t ihl = (frame[14] & 0x0f) * 4u;
    std::copy(source.begin(), source.end(), frame.begin() + 26);
    std::copy(destination.begin(), destination.end(), frame.begin() + 30);
    write16(frame, 24, 0);
    write16(frame, 24, checksum(frame.subspan(14, ihl)));
    const size_t total = std::min<size_t>(read16(frame, 16), frame.size() - 14);
    if ((read16(frame, 20) & 0x1fff) != 0 || total < ihl + 8) return; // fragmento: sem cabecalho de transporte
    const size_t transport = 14 + ihl, length = total - ihl;
    const uint8_t protocol = frame[23];
    size_t at = 0;
    if (protocol == 6 && length >= 20) at = transport + 16;
    else if (protocol == 17) at = transport + 6;
    else return; // ICMP: a soma nao cobre os enderecos
    if (protocol == 17 && read16(frame, at) == 0) return;
    write16(frame, at, 0);
    const uint16_t sum = transportChecksum(frame, transport, length, protocol);
    write16(frame, at, protocol == 17 && sum == 0 ? 0xffff : sum);
}

std::vector<uint8_t> SoftApNetworks::control(uint8_t type, std::span<const uint8_t> body) {
    std::vector<uint8_t> frame(20 + body.size());
    std::copy(kBroadcast.begin(), kBroadcast.end(), frame.begin());
    const Mac gateway{0x02, 0x4c, 0x00, 0xff, 0xff, 0x02};
    std::copy(gateway.begin(), gateway.end(), frame.begin() + 6);
    write16(frame, 12, kControlEtherType);
    std::copy(kMagic.begin(), kMagic.end(), frame.begin() + 14);
    frame[18] = kVersion;
    frame[19] = type;
    std::copy(body.begin(), body.end(), frame.begin() + 20);
    return frame;
}

uint8_t SoftApNetworks::parseControl(std::span<const uint8_t> frame, std::span<const uint8_t>& body) {
    if (frame.size() < 20 || read16(frame, 12) != kControlEtherType ||
        !std::equal(kMagic.begin(), kMagic.end(), frame.begin() + 14) || frame[18] != kVersion)
        return 0;
    body = frame.subspan(20);
    return frame[19];
}

bool SoftApNetworks::fromPort(Port source, std::span<const uint8_t> frame, std::vector<Out>& out) {
    if (frame.size() < 14) return false;
    std::span<const uint8_t> body;
    if (const uint8_t type = parseControl(frame, body)) {
        onControl(source, macAt(frame, 6), type, body, out);
        return true;
    }
    const Mac sourceMac = macAt(frame, 6), destination = macAt(frame, 0);
    if (const auto joined = m_stations.find(sourceMac); joined != m_stations.end()) {
        if (ApNetwork* target = findAp(joined->second.group, joined->second.ssid)) {
            // Uma placa que entrou num AP: tudo dela e' do AP.
            if (target->stations.contains(sourceMac)) out.push_back({target->port, {frame.begin(), frame.end()}});
            return true;
        }
    }
    const auto found = m_aps.find(sourceMac);
    if (found == m_aps.end()) return false;
    // Os quadros do proprio AP: as estacoes dele e a do laboratorio, nunca a rede do laboratorio.
    ApNetwork& ap = *found->second;
    const bool group = isGroup(frame[0]);
    if (group || destination == ap.lab.mac) onFromAp(ap, frame, out);
    for (const Mac& station : ap.stations) {
        const auto member = m_stations.find(station);
        if ((group || destination == station) && member != m_stations.end())
            out.push_back({member->second.port, {frame.begin(), frame.end()}});
    }
    return true;
}

void SoftApNetworks::onControl(Port source, const Mac& board, uint8_t type, std::span<const uint8_t> b,
                               std::vector<Out>& out) {
    switch (type) {
    case kApUp: {
        if (b.size() < 12 || b.size() < 12u + b[11]) return;
        const uint32_t group = read32(b, 0);
        const Mac bssid = macAt(b, 4);
        auto& slot = m_aps[bssid];
        if (!slot) {
            // O MAC da placa (02:4c:<namespace>:<slot>:..., McuController) diz onde ela esta'; o BSSID e' derivado dele
            // pelo firmware, nem sempre do mesmo jeito (no S3, 06:4c:...).
            slot = std::make_unique<ApNetwork>();
            const uint8_t space = board[2], labSlotNumber = labSlot(space, board[3], bssid);
            slot->lab.mac = {0x02, 0x4c, space, labSlotNumber, 0xfe, 0x01};
            slot->lab.tapMac = {0x02, 0x4c, space, labSlotNumber, 0xfe, 0x02};
            slot->lab.labIp = {10, space, labSlotNumber, 1};
            slot->bssid = bssid;
        }
        ApNetwork& ap = *slot;
        ap.port = source;
        ap.group = group;
        ap.channel = b[10];
        ap.ssid.assign(b.begin() + 12, b.begin() + 12 + b[11]);
        m_log.push_back("softAP '" + text(ap.ssid) + "': no laboratorio em " + ipText(ap.lab.labIp));
        out.push_back({source, control(kApStaAdd, ap.lab.mac)});
        // Placas da mesma simulacao que ja' tinham pedido este SSID (o QEMU delas responde por qualquer nome: estavam na
        // rede do laboratorio). Mandadas reconectar, entram de novo, agora na rede deste AP.
        for (const auto& [station, joined] : m_stations) {
            if (joined.group == group && joined.ssid == ap.ssid && ap.stations.insert(station).second) {
                out.push_back({source, control(kApStaAdd, station)});
                out.push_back({joined.port, control(kStaReconnect, station)});
            }
        }
        apList(out);
        return;
    }
    case kApDown:
        if (b.size() >= 10) {
            removeAp(macAt(b, 4), out);
            apList(out);
        }
        return;
    case kStaSsid: {
        if (b.size() < 11 || b.size() < 11u + b[10]) return;
        const uint32_t group = read32(b, 0);
        const Mac station = macAt(b, 4);
        const std::vector<uint8_t> ssid(b.begin() + 11, b.begin() + 11 + b[10]);
        ApNetwork* target = ssid.empty() ? nullptr : findAp(group, ssid);
        // Entrar de novo no mesmo AP nao muda nada nele; um outro AP em que ela estava a deixa ir.
        for (auto& [bssid, ap] : m_aps) {
            if (ap.get() != target && ap->stations.erase(station)) out.push_back({ap->port, control(kApStaDel, station)});
        }
        m_stations.erase(station);
        if (ssid.empty()) return;
        m_stations[station] = StationNetwork{source, group, ssid};
        if (target && target->stations.insert(station).second) out.push_back({target->port, control(kApStaAdd, station)});
        return;
    }
    case kStaJoined: {
        if (b.size() < 12) return;
        const auto found = m_aps.find(macAt(b, 0));
        if (found == m_aps.end() || macAt(b, 6) != found->second->lab.mac || found->second->lab.associated) return;
        LabStation& lab = found->second->lab;
        lab.associated = true;
        lab.tries = 0;
        lab.nextTry = {}; // o DHCP da estacao do laboratorio comeca no proximo tick
        return;
    }
    default:
        return;
    }
}

void SoftApNetworks::onFromAp(ApNetwork& ap, std::span<const uint8_t> frame, std::vector<Out>& out) {
    LabStation& lab = ap.lab;
    if (frame.size() >= 42 && frame[12] == 0x08 && frame[13] == 0x06) {
        // O AP pergunta quem tem o endereco da estacao do laboratorio.
        if (lab.ready && read16(frame, 20) == 1 && ipAt(frame, 38) == lab.stationIp)
            out.push_back({ap.port, arpReply(frame, lab.mac, lab.stationIp)});
        return;
    }
    if (!isIpv4(frame)) return;
    const size_t udp = 14 + (frame[14] & 0x0f) * 4u;
    if (frame[23] == 17 && frame.size() >= udp + 8 + 240 && read16(frame, udp) == 67 && read16(frame, udp + 2) == 68) {
        const size_t bootp = udp + 8;
        if (frame[bootp] != 2 || read32(frame, bootp + 4) != lab.xid) return;
        uint8_t type = 0;
        Ipv4 server = ipAt(frame, 26); // sem a opcao 54, quem mandou
        for (size_t at = bootp + 240; at < frame.size() && frame[at] != 255;) {
            if (frame[at] == 0) { ++at; continue; }
            if (at + 2 > frame.size() || at + 2 + frame[at + 1] > frame.size()) break;
            if (frame[at] == 53 && frame[at + 1] >= 1) type = frame[at + 2];
            if (frame[at] == 54 && frame[at + 1] == 4) server = ipAt(frame, at + 2);
            at += 2u + frame[at + 1];
        }
        const Ipv4 yiaddr = ipAt(frame, bootp + 16);
        if (type == 2 && !lab.offered) {
            lab.offered = true;
            std::vector<uint8_t> options{53, 1, 3, 50, 4};
            options.insert(options.end(), yiaddr.begin(), yiaddr.end());
            options.insert(options.end(), {54, 4});
            options.insert(options.end(), server.begin(), server.end());
            options.push_back(255);
            out.push_back({ap.port, dhcp(lab, options)});
        } else if (type == 5) {
            lab.stationIp = yiaddr;
            lab.apIp = server;
            lab.apMac = macAt(frame, 6);
            lab.ready = true;
            m_log.push_back("softAP '" + text(ap.ssid) + "': " + ipText(lab.labIp) + " leva a " + ipText(server) +
                            " (estacao do laboratorio " + ipText(yiaddr) + ")");
            std::vector<uint8_t> info(ap.bssid.begin(), ap.bssid.end());
            info.insert(info.end(), lab.labIp.begin(), lab.labIp.end());
            info.insert(info.end(), server.begin(), server.end());
            out.push_back({ap.port, control(kApInfo, info)});
        }
        return;
    }
    // A resposta do AP ao computador: volta ao endereco de laboratorio.
    if (!lab.ready || !lab.pcKnown || ipAt(frame, 30) != lab.stationIp || ipAt(frame, 26) != lab.apIp) return;
    std::vector<uint8_t> copy(frame.begin(), frame.end());
    std::copy(lab.pcMac.begin(), lab.pcMac.end(), copy.begin());
    std::copy(lab.tapMac.begin(), lab.tapMac.end(), copy.begin() + 6);
    translateIpv4(copy, lab.labIp, lab.pcIp);
    out.push_back({kTap, std::move(copy)});
}

bool SoftApNetworks::fromTap(std::span<const uint8_t> frame, std::vector<Out>& out) {
    if (isArpRequest(frame)) {
        ApNetwork* ap = apOfLabIp(frame.subspan(38, 4));
        if (!ap) return false;
        out.push_back({kTap, arpReply(frame, ap->lab.tapMac, ap->lab.labIp)});
        return true;
    }
    if (!isIpv4(frame)) return false;
    ApNetwork* ap = apOfLabIp(frame.subspan(30, 4));
    if (!ap) return false;
    LabStation& lab = ap->lab;
    if (!lab.ready) return true; // ainda entrando no AP: perdido
    lab.pcMac = macAt(frame, 6);
    lab.pcIp = ipAt(frame, 26);
    lab.pcKnown = true;
    std::vector<uint8_t> copy(frame.begin(), frame.end());
    std::copy(lab.apMac.begin(), lab.apMac.end(), copy.begin());
    std::copy(lab.mac.begin(), lab.mac.end(), copy.begin() + 6);
    translateIpv4(copy, lab.stationIp, lab.apIp);
    out.push_back({ap->port, std::move(copy)});
    return true;
}

void SoftApNetworks::portConnected(Port port, std::vector<Out>& out) {
    if (!m_aps.empty()) apList(out, port); // sem AP nenhum, nada a dizer: a rede e' a de sempre, quadro a quadro
}

void SoftApNetworks::portGone(Port port, std::vector<Out>& out) {
    std::vector<Mac> gone;
    for (const auto& [bssid, ap] : m_aps)
        if (ap->port == port) gone.push_back(bssid);
    for (const Mac& bssid : gone) removeAp(bssid, out);
    std::erase_if(m_stations, [&](const auto& entry) {
        if (entry.second.port != port) return false;
        for (auto& [bssid, ap] : m_aps) ap->stations.erase(entry.first);
        return true;
    });
    std::erase_if(out, [&](const Out& item) { return !item.everyone && item.port == port && port != kTap; });
    if (!gone.empty()) apList(out); // a lista so' muda quando um AP sai
}

void SoftApNetworks::tick(Clock::time_point now, std::vector<Out>& out) {
    for (auto& [bssid, ap] : m_aps) {
        LabStation& lab = ap->lab;
        if (!lab.associated || lab.ready || now < lab.nextTry) continue;
        if (++lab.tries > 20) {
            lab.associated = false; // o AP nunca respondeu: entra de novo desde o comeco
            lab.tries = 0;
            out.push_back({ap->port, control(kApStaDel, lab.mac)});
            out.push_back({ap->port, control(kApStaAdd, lab.mac)});
            continue;
        }
        lab.offered = false;
        lab.xid = m_nextXid++;
        lab.nextTry = now + std::chrono::seconds(2);
        const std::vector<uint8_t> options{53, 1, 1, 55, 3, 1, 3, 6, 255};
        out.push_back({ap->port, dhcp(lab, options)});
    }
}

bool SoftApNetworks::waiting() const {
    return std::any_of(m_aps.begin(), m_aps.end(),
                       [](const auto& entry) { return entry.second->lab.associated && !entry.second->lab.ready; });
}

void SoftApNetworks::removeAp(const Mac& bssid, std::vector<Out>& out) {
    const auto found = m_aps.find(bssid);
    if (found == m_aps.end()) return;
    // As placas dele sao mandadas reconectar (sem AP com esse nome: a rede do laboratorio).
    for (const Mac& station : found->second->stations) {
        if (const auto joined = m_stations.find(station); joined != m_stations.end())
            out.push_back({joined->second.port, control(kStaReconnect, station)});
    }
    std::erase_if(m_labSlots, [&](const auto& entry) { return entry.second == bssid; });
    m_log.push_back("softAP '" + text(found->second->ssid) + "' saiu do ar");
    m_aps.erase(found);
}

void SoftApNetworks::apList(std::vector<Out>& out, Port only) const {
    std::vector<uint8_t> body{static_cast<uint8_t>(std::min<size_t>(m_aps.size(), 255))};
    size_t count = 0;
    for (const auto& [bssid, ap] : m_aps) {
        if (count++ == 255) break;
        for (int shift = 24; shift >= 0; shift -= 8) body.push_back(static_cast<uint8_t>(ap->group >> shift));
        body.insert(body.end(), bssid.begin(), bssid.end());
        body.push_back(ap->channel);
        body.push_back(static_cast<uint8_t>(ap->ssid.size()));
        body.insert(body.end(), ap->ssid.begin(), ap->ssid.end());
    }
    out.push_back({only, control(kApList, body), only == kTap});
}

SoftApNetworks::ApNetwork* SoftApNetworks::findAp(uint32_t group, std::span<const uint8_t> ssid) {
    for (auto& [bssid, ap] : m_aps)
        if (ap->group == group && std::equal(ap->ssid.begin(), ap->ssid.end(), ssid.begin(), ssid.end())) return ap.get();
    return nullptr;
}

SoftApNetworks::ApNetwork* SoftApNetworks::apOfLabIp(std::span<const uint8_t> ip) {
    for (auto& [bssid, ap] : m_aps)
        if (std::equal(ap->lab.labIp.begin(), ap->lab.labIp.end(), ip.begin(), ip.end())) return ap.get();
    return nullptr;
}

/** O slot pedido (o da placa), ou o proximo livre: dois alunos com o mesmo exercicio. O 0 e' a rede do computador. */
uint8_t SoftApNetworks::labSlot(uint8_t space, uint8_t wanted, const Mac& bssid) {
    for (int step = 0; step < 256; ++step) {
        const auto found = m_labSlots.find({space, static_cast<uint8_t>(wanted + step)});
        if (found != m_labSlots.end() && found->second == bssid) return static_cast<uint8_t>(wanted + step);
    }
    for (int step = 0; step < 256; ++step) {
        const auto slot = static_cast<uint8_t>(wanted + step);
        if (slot != 0 && m_labSlots.try_emplace({space, slot}, bssid).second) return slot;
    }
    return wanted;
}

std::vector<uint8_t> SoftApNetworks::dhcp(const LabStation& lab, std::span<const uint8_t> options) const {
    const size_t udpLength = 8 + 240 + options.size();
    std::vector<uint8_t> frame(14 + 20 + udpLength);
    std::copy(kBroadcast.begin(), kBroadcast.end(), frame.begin());
    std::copy(lab.mac.begin(), lab.mac.end(), frame.begin() + 6);
    frame[12] = 0x08;
    frame[14] = 0x45;
    frame[22] = 64;
    frame[23] = 17;
    write16(frame, 16, static_cast<uint32_t>(20 + udpLength));
    std::copy(kAllHosts.begin(), kAllHosts.end(), frame.begin() + 30);
    write16(frame, 24, checksum(std::span(frame).subspan(14, 20)));
    write16(frame, 34, 68);
    write16(frame, 36, 67);
    write16(frame, 38, static_cast<uint32_t>(udpLength));
    const size_t bootp = 42;
    frame[bootp] = 1;
    frame[bootp + 1] = 1;
    frame[bootp + 2] = 6;
    for (int i = 0; i < 4; ++i) frame[bootp + 4 + i] = static_cast<uint8_t>(lab.xid >> (24 - 8 * i));
    write16(frame, bootp + 10, 0x8000); // a resposta em broadcast: a estacao ainda nao tem endereco
    std::copy(lab.mac.begin(), lab.mac.end(), frame.begin() + bootp + 28);
    frame[bootp + 236] = 0x63;
    frame[bootp + 237] = 0x82;
    frame[bootp + 238] = 0x53;
    frame[bootp + 239] = 0x63;
    std::copy(options.begin(), options.end(), frame.begin() + bootp + 240);
    write16(frame, 40, transportChecksum(frame, 34, udpLength, 17));
    return frame;
}

} // namespace lasecsimul::network
