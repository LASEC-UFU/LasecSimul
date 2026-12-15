#include "network/LabGateway.hpp"
#include "network/SoftApNetworks.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

#include <arpa/inet.h>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <map>
#include <memory>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/signalfd.h>
#include <unistd.h>

#include <linux/if.h>
#include <linux/if_tun.h>

namespace lasecsimul::network {
namespace {

constexpr size_t kEthernet = 14, kIp = 20, kUdp = 8, kBootp = 240;

uint16_t read16(std::span<const uint8_t> bytes, size_t at) {
    return static_cast<uint16_t>(bytes[at] << 8 | bytes[at + 1]);
}

void write16(std::span<uint8_t> bytes, size_t at, size_t value) {
    bytes[at] = static_cast<uint8_t>(value >> 8);
    bytes[at + 1] = static_cast<uint8_t>(value);
}

uint32_t sumWords(std::span<const uint8_t> bytes, uint32_t sum = 0) {
    for (size_t i = 0; i < bytes.size(); ++i) sum += i % 2 ? bytes[i] : bytes[i] << 8;
    return sum;
}

uint16_t checksum(uint32_t sum) {
    while (sum >> 16) sum = (sum & 0xffff) + (sum >> 16);
    return static_cast<uint16_t>(~sum);
}

Mac macAt(std::span<const uint8_t> frame, size_t at) {
    Mac mac;
    std::copy_n(frame.begin() + static_cast<std::ptrdiff_t>(at), mac.size(), mac.begin());
    return mac;
}

/** Tipo da mensagem DHCP (opcao 53), ou 0. */
uint8_t dhcpMessageType(std::span<const uint8_t> options) {
    for (size_t at = 0; at + 1 < options.size() && options[at] != 255;) {
        if (options[at] == 0) {
            ++at;
            continue;
        }
        const size_t length = options[at + 1];
        if (at + 2 + length > options.size()) break;
        if (options[at] == 53 && length == 1) return options[at + 2];
        at += 2 + length;
    }
    return 0;
}

} // namespace

std::optional<std::vector<uint8_t>> dhcpReply(std::span<const uint8_t> frame, std::span<const Ipv4> dnsServers,
                                              const std::function<uint8_t(const Mac&)>& slotFor) {
    constexpr uint8_t kMagic[]{0x63, 0x82, 0x53, 0x63};
    if (frame.size() < kEthernet + kIp + kUdp + kBootp || read16(frame, 12) != 0x0800) return std::nullopt;
    if (frame[6] != 0x02 || frame[7] != 0x4c) return std::nullopt;
    const auto ip = frame.subspan(kEthernet);
    const size_t ipHeader = (ip[0] & 0x0fu) * 4u;
    if (ip[0] >> 4 != 4 || ipHeader < kIp || ip[9] != 17 || ip.size() < ipHeader + kUdp + kBootp) return std::nullopt;
    const auto udp = ip.subspan(ipHeader);
    const size_t udpLength = read16(udp, 4);
    if (read16(udp, 0) != 68 || read16(udp, 2) != 67 || udpLength < kUdp + kBootp || udpLength > udp.size()) {
        return std::nullopt;
    }
    const auto request = udp.subspan(kUdp, udpLength - kUdp);
    if (request[0] != 1 || request[1] != 1 || request[2] != 6 || std::memcmp(&request[236], kMagic, 4) != 0 ||
        !std::equal(&request[28], &request[34], &frame[6])) return std::nullopt;
    const uint8_t type = dhcpMessageType(request.subspan(kBootp));
    if (type != 1 && type != 3) return std::nullopt; // DISCOVER, REQUEST

    const uint8_t space = frame[8], slot = slotFor ? slotFor(macAt(frame, 6)) : frame[9];
    const Ipv4 address{10, space, slot, 15}, gateway{10, space, 0, 1};
    const bool broadcast = type == 1 || (request[10] & 0x80) != 0;

    std::vector<uint8_t> options;
    const auto add = [&](uint8_t tag, std::span<const uint8_t> value) {
        options.push_back(tag);
        options.push_back(static_cast<uint8_t>(value.size()));
        options.insert(options.end(), value.begin(), value.end());
    };
    add(53, std::array<uint8_t, 1>{static_cast<uint8_t>(type == 1 ? 2 : 5)}); // OFFER, ACK
    add(54, gateway);
    add(51, std::array<uint8_t, 4>{0, 1, 0, 0}); // 65536 s
    add(1, Ipv4{255, 255, 0, 0});
    add(3, gateway);
    std::vector<uint8_t> dns;
    for (const Ipv4& server : dnsServers.first(std::min<size_t>(dnsServers.size(), 3))) {
        dns.insert(dns.end(), server.begin(), server.end());
    }
    if (dns.empty()) dns.assign(gateway.begin(), gateway.end());
    add(6, dns);
    options.push_back(255);

    const size_t udpOut = kUdp + kBootp + options.size();
    std::vector<uint8_t> reply(kEthernet + kIp + udpOut);
    const std::span<uint8_t> out(reply);
    if (broadcast) std::fill_n(out.begin(), 6, uint8_t{0xff});
    else std::copy_n(&frame[6], 6, out.begin());
    const std::array<uint8_t, 6> gatewayMac{0x02, 0x4c, space, 0xff, 0xff, 0x01};
    std::copy(gatewayMac.begin(), gatewayMac.end(), out.begin() + 6);
    write16(out, 12, 0x0800);

    const auto outIp = out.subspan(kEthernet);
    outIp[0] = 0x45;
    write16(outIp, 2, kIp + udpOut);
    outIp[8] = 64;
    outIp[9] = 17;
    std::copy(gateway.begin(), gateway.end(), outIp.begin() + 12);
    if (broadcast) std::fill_n(outIp.begin() + 16, 4, uint8_t{0xff});
    else std::copy(address.begin(), address.end(), outIp.begin() + 16);
    write16(outIp, 10, checksum(sumWords(outIp.first(kIp))));

    const auto outUdp = outIp.subspan(kIp);
    write16(outUdp, 0, 67);
    write16(outUdp, 2, 68);
    write16(outUdp, 4, udpOut);

    const auto answer = outUdp.subspan(kUdp);
    answer[0] = 2;
    answer[1] = 1;
    answer[2] = 6;
    std::copy_n(&request[4], 8, answer.begin() + 4); // xid, secs, flags
    std::copy(address.begin(), address.end(), answer.begin() + 16);
    std::copy_n(&request[28], 16, answer.begin() + 28); // chaddr
    std::copy(std::begin(kMagic), std::end(kMagic), answer.begin() + 236);
    std::copy(options.begin(), options.end(), answer.begin() + kBootp);

    // Pseudo-cabecalho: enderecos IP, protocolo e tamanho do UDP.
    const uint16_t udpSum = checksum(sumWords(outUdp, sumWords(outIp.subspan(12, 8), 17 + static_cast<uint32_t>(udpOut))));
    write16(outUdp, 6, udpSum ? udpSum : 0xffff);
    return reply;
}

std::vector<Ipv4> reachableDnsServers(const std::string& resolvConf) {
    std::vector<Ipv4> servers;
    std::istringstream lines(resolvConf);
    for (std::string line; std::getline(lines, line);) {
        unsigned a = 0, b = 0, c = 0, d = 0;
        if (std::sscanf(line.c_str(), " nameserver %3u.%3u.%3u.%3u", &a, &b, &c, &d) != 4) continue;
        if (a == 127 || a == 0 || a > 255 || b > 255 || c > 255 || d > 255) continue;
        servers.push_back({static_cast<uint8_t>(a), static_cast<uint8_t>(b), static_cast<uint8_t>(c), static_cast<uint8_t>(d)});
    }
    return servers;
}

namespace {

constexpr size_t kMaxFrame = 65536;
/** Fila de um QEMU parado (simulacao pausada): passando disto os quadros se perdem, como num switch. */
constexpr size_t kMaxPending = 1u << 20;

void setNonBlocking(int fd) { ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK); }

bool wouldBlock() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }

std::string readText(const char* path) {
    std::ostringstream text;
    text << std::ifstream(path).rdbuf();
    return text.str();
}

/** O systemd-resolved poe 127.0.0.53 no /etc/resolv.conf e os servidores de verdade no arquivo dele. */
std::vector<Ipv4> hostDnsServers() {
    for (const char* path : {"/run/systemd/resolve/resolv.conf", "/etc/resolv.conf"}) {
        if (auto servers = reachableDnsServers(readText(path)); !servers.empty()) return servers;
    }
    return {{1, 1, 1, 1}, {8, 8, 8, 8}};
}

struct Client {
    explicit Client(int descriptor) : fd(descriptor) {}
    ~Client() { ::close(fd); }
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    const int fd;
    bool alive = true;
    std::vector<uint8_t> input, output;

    void send(std::span<const uint8_t> frame) {
        if (output.size() + frame.size() > kMaxPending) return;
        const uint32_t length = htonl(static_cast<uint32_t>(frame.size()));
        const auto* header = reinterpret_cast<const uint8_t*>(&length);
        output.insert(output.end(), header, header + sizeof(length));
        output.insert(output.end(), frame.begin(), frame.end());
    }

    void flush() {
        while (alive && !output.empty()) {
            const ssize_t sent = ::send(fd, output.data(), output.size(), MSG_NOSIGNAL);
            if (sent > 0) output.erase(output.begin(), output.begin() + sent);
            else if (wouldBlock()) return;
            else alive = false;
        }
    }
};

class Switch {
public:
    explicit Switch(int tap) : m_tap(tap) {}

    std::vector<std::unique_ptr<Client>> clients;

    void connect(int fd) {
        clients.push_back(std::make_unique<Client>(fd));
        m_dns = hostDnsServers(); // um notebook muda de rede entre um ESP32 e outro
        std::vector<SoftApNetworks::Out> out;
        m_softAp.portConnected(clients.back().get(), out); // os APs que o scan dele pode listar
        dispatch(out);
    }

    /** As tentativas de DHCP das estacoes do laboratorio (softAP): o poll acorda a cada 0,5 s enquanto ha'. */
    bool softApWaiting() const { return m_softAp.waiting(); }
    void tick() {
        std::vector<SoftApNetworks::Out> out;
        m_softAp.tick(SoftApNetworks::Clock::now(), out);
        dispatch(out);
    }

    /** Le o que chegou do QEMU e entrega os quadros completos. */
    void receive(Client& client) {
        uint8_t buffer[kMaxFrame];
        const ssize_t got = ::recv(client.fd, buffer, sizeof(buffer), 0);
        if (got <= 0) {
            if (got == 0 || !wouldBlock()) client.alive = false;
            return;
        }
        client.input.insert(client.input.end(), buffer, buffer + got);
        size_t at = 0;
        while (client.input.size() - at >= 4) {
            uint32_t length;
            std::memcpy(&length, client.input.data() + at, sizeof(length));
            length = ntohl(length);
            if (length < kEthernet || length > kMaxFrame) {
                client.alive = false;
                return;
            }
            if (client.input.size() - at - 4 < length) break;
            fromClient(client, std::span(client.input).subspan(at + 4, length));
            at += 4 + length;
        }
        client.input.erase(client.input.begin(), client.input.begin() + static_cast<std::ptrdiff_t>(at));
    }

    /** Le um quadro da TAP. Falso quando a interface sumiu. */
    bool receiveFromTap() {
        uint8_t buffer[kMaxFrame];
        const ssize_t got = ::read(m_tap, buffer, sizeof(buffer));
        if (got < 0) return wouldBlock();
        const std::span<const uint8_t> frame(buffer, static_cast<size_t>(got));
        if (frame.size() < kEthernet || m_owners.contains(macAt(frame, 6))) return true; // eco de um quadro local
        std::vector<SoftApNetworks::Out> out;
        if (m_softAp.fromTap(frame, out)) { // 10.<namespace>.<slot>.1 de um AP
            dispatch(out);
            return true;
        }
        if (!deliver(frame, nullptr)) broadcast(frame, nullptr);
        return true;
    }

    void dropDeadClients() {
        std::vector<SoftApNetworks::Out> out;
        for (const auto& client : clients)
            if (!client->alive) m_softAp.portGone(client.get(), out);
        dispatch(out);
        std::erase_if(m_owners, [this](const auto& entry) {
            if (entry.second->alive) return false;
            std::erase_if(m_leases, [&](const auto& lease) { return lease.second == entry.first; });
            return true;
        });
        std::erase_if(clients, [](const auto& client) { return !client->alive; });
    }

private:
    void fromClient(Client& source, std::span<const uint8_t> frame) {
        // A rede de um AP (e as mensagens do softAP) antes de tudo: nada dela entra na rede do laboratorio.
        std::vector<SoftApNetworks::Out> out;
        if (m_softAp.fromPort(&source, frame, out)) {
            dispatch(out);
            return;
        }
        m_owners[macAt(frame, 6)] = &source;
        if (const auto reply = dhcpReply(frame, m_dns, [this](const Mac& mac) { return leaseSlot(mac); })) {
            source.send(*reply);
            return;
        }
        if (deliver(frame, &source)) return;
        broadcast(frame, &source);
        // TAP cheia ou desligada: o quadro se perde, como num cabo.
        [[maybe_unused]] const ssize_t written = ::write(m_tap, frame.data(), frame.size());
    }

    /** O slot que a placa pede (o numero do componente no circuito dela), ou o proximo livre. */
    uint8_t leaseSlot(const Mac& mac) {
        const uint8_t space = mac[2], wanted = mac[3];
        const auto slotAt = [&](int step) { return static_cast<uint8_t>(wanted + step); };
        for (int step = 0; step < 256; ++step) {
            const auto lease = m_leases.find({space, slotAt(step)});
            if (lease != m_leases.end() && lease->second == mac) return slotAt(step);
        }
        for (int step = 0; step < 256; ++step) {
            if (m_leases.try_emplace({space, slotAt(step)}, mac).second) return slotAt(step);
        }
        return wanted; // 256 placas ligadas
    }

    /** Entrega a um ESP32 deste computador; falso se o destino nao for um deles. */
    bool deliver(std::span<const uint8_t> frame, const Client* source) {
        if (frame[0] & 1) return false; // broadcast, multicast
        const auto owner = m_owners.find(macAt(frame, 0));
        if (owner == m_owners.end()) return false;
        if (owner->second != source) owner->second->send(frame);
        return true;
    }

    void broadcast(std::span<const uint8_t> frame, const Client* source) {
        for (const auto& client : clients) {
            if (client.get() != source) client->send(frame);
        }
    }

    /** O que o softAP decidiu: a uma conexao, a todas, ou a' TAP. */
    void dispatch(std::vector<SoftApNetworks::Out>& out) {
        for (SoftApNetworks::Out& item : out) {
            if (item.everyone) {
                for (const auto& client : clients) client->send(item.frame);
            } else if (item.port == SoftApNetworks::kTap) {
                [[maybe_unused]] const ssize_t written = ::write(m_tap, item.frame.data(), item.frame.size());
            } else {
                for (const auto& client : clients)
                    if (client.get() == item.port && client->alive) client->send(item.frame);
            }
        }
        for (const std::string& line : m_softAp.takeLog()) std::fprintf(stderr, "%s\n", line.c_str());
    }

    const int m_tap;
    SoftApNetworks m_softAp;
    std::vector<Ipv4> m_dns;
    std::map<Mac, Client*> m_owners;
    std::map<std::array<uint8_t, 2>, Mac> m_leases; // namespace e slot -> a placa que tem esse endereco
};

} // namespace

bool switchFrames(int tap, int listener, int stop) {
    setNonBlocking(tap);
    setNonBlocking(listener);
    Switch ports(tap);
    std::vector<pollfd> waits;
    for (;;) {
        waits = {{stop, POLLIN, 0}, {tap, POLLIN, 0}, {listener, POLLIN, 0}};
        for (const auto& client : ports.clients) {
            waits.push_back({client->fd, static_cast<short>(client->output.empty() ? POLLIN : POLLIN | POLLOUT), 0});
        }
        if (::poll(waits.data(), static_cast<nfds_t>(waits.size()), ports.softApWaiting() ? 500 : -1) < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        ports.tick();
        if (waits[0].revents) return true;
        if (waits[1].revents && !ports.receiveFromTap()) return false;
        for (size_t i = 3; i < waits.size(); ++i) {
            if (waits[i].revents & ~POLLOUT) ports.receive(*ports.clients[i - 3]);
        }
        if (waits[2].revents) {
            const int fd = ::accept(listener, nullptr, nullptr);
            if (fd >= 0) {
                const int on = 1;
                ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
                setNonBlocking(fd);
                ports.connect(fd);
            } else if (!wouldBlock() && errno != ECONNABORTED) {
                return false;
            }
        }
        for (const auto& client : ports.clients) client->flush();
        ports.dropDeadClients();
    }
}

int runLabGateway(const std::string& tapName, uint16_t port) {
    const auto fail = [](const std::string& what) {
        std::fprintf(stderr, "[gateway] %s: %s\n", what.c_str(), std::strerror(errno));
        return 1;
    };
    ifreq request{};
    if (tapName.empty() || tapName.size() >= sizeof(request.ifr_name)) {
        errno = EINVAL;
        return fail("nome de interface " + tapName);
    }
    tapName.copy(request.ifr_name, tapName.size());
    request.ifr_flags = IFF_TAP | IFF_NO_PI;
    const int tap = ::open("/dev/net/tun", O_RDWR | O_CLOEXEC);
    if (tap < 0) return fail("/dev/net/tun");
    if (::ioctl(tap, TUNSETIFF, &request) < 0) return fail("interface " + tapName);

    const int listener = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    const int on = 1;
    ::setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // so' programas deste computador
    if (::bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) < 0 || ::listen(listener, 512) < 0) {
        return fail("porta " + std::to_string(port));
    }

    sigset_t signals;
    ::sigemptyset(&signals);
    ::sigaddset(&signals, SIGTERM);
    ::sigaddset(&signals, SIGINT);
    ::sigprocmask(SIG_BLOCK, &signals, nullptr);
    const int stop = ::signalfd(-1, &signals, SFD_CLOEXEC);
    std::printf("[gateway] ativo: %s, 127.0.0.1:%u\n", tapName.c_str(), port);
    std::fflush(stdout);
    return switchFrames(tap, listener, stop) ? 0 : fail("rede interrompida");
}

} // namespace lasecsimul::network
