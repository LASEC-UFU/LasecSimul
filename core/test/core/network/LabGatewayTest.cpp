// Gateway do modo de rede lab-router no Linux (o papel do LasecSimul.NetworkGateway do Windows): DHCP e
// troca de quadros entre os QEMUs e a TAP. Aqui a TAP e' um par de sockets; a TAP de verdade, com NAT e
// um ESP32 rodando, e' exercitada por scripts/test-lab-network-linux.sh.
#include "network/LabGateway.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <csignal>
#include <cstdio>
#include <netinet/in.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

using namespace lasecsimul::network;
using Bytes = std::vector<uint8_t>;

static int failures = 0;

static void check(bool ok, const std::string& what) {
    std::printf("  %s: %s\n", ok ? "OK" : "FALHOU", what.c_str());
    if (!ok) ++failures;
}

static const Bytes kEspA{0x02, 0x4c, 42, 7, 0xaa, 0x55}, kEspB{0x02, 0x4c, 42, 8, 0xaa, 0x56};
static const Bytes kHost{0x0a, 1, 2, 3, 4, 5}, kEveryone(6, 0xff);

static Bytes ethernet(const Bytes& to, const Bytes& from, const std::string& text) {
    Bytes frame(to);
    frame.insert(frame.end(), from.begin(), from.end());
    frame.insert(frame.end(), {0x88, 0xb5});
    frame.insert(frame.end(), text.begin(), text.end());
    return frame;
}

/** DISCOVER (1) ou REQUEST (3) como o lwIP do ESP32 manda. */
static Bytes dhcpRequest(const Bytes& mac, uint8_t type, bool broadcastFlag) {
    Bytes frame(14 + 20 + 8 + 240);
    std::fill_n(frame.begin(), 6, uint8_t{0xff});
    std::copy(mac.begin(), mac.end(), frame.begin() + 6);
    frame[12] = 0x08;
    uint8_t* ip = &frame[14];
    ip[0] = 0x45;
    ip[9] = 17;
    uint8_t* udp = ip + 20;
    udp[1] = 68;
    udp[3] = 67;
    uint8_t* bootp = udp + 8;
    bootp[0] = bootp[1] = 1;
    bootp[2] = 6;
    bootp[4] = 0x12; // xid
    if (broadcastFlag) bootp[10] = 0x80;
    std::copy(mac.begin(), mac.end(), bootp + 28);
    const Bytes rest{0x63, 0x82, 0x53, 0x63};
    std::copy(rest.begin(), rest.end(), bootp + 236);
    const Bytes options{0, 12, 3, 'e', 's', 'p', 53, 1, type, 255};
    const size_t udpLength = 8 + 240 + options.size();
    udp[4] = static_cast<uint8_t>(udpLength >> 8);
    udp[5] = static_cast<uint8_t>(udpLength);
    frame.insert(frame.end(), options.begin(), options.end());
    return frame;
}

static Bytes option(const Bytes& reply, uint8_t tag) {
    for (size_t at = 14 + 20 + 8 + 240; at + 1 < reply.size() && reply[at] != 255; at += 2 + reply[at + 1]) {
        if (reply[at] == tag) return Bytes(reply.begin() + at + 2, reply.begin() + at + 2 + reply[at + 1]);
    }
    return {};
}

static bool sumsToZero(Bytes words) {
    if (words.size() % 2) words.push_back(0);
    uint32_t sum = 0;
    for (size_t i = 0; i < words.size(); i += 2) sum += words[i] << 8 | words[i + 1];
    while (sum >> 16) sum = (sum & 0xffff) + (sum >> 16);
    return sum == 0xffff;
}

static void testDhcp() {
    std::puts("DHCP");
    const std::vector<Ipv4> dns{{192, 168, 0, 1}, {8, 8, 4, 4}};
    const auto offer = dhcpReply(dhcpRequest(kEspA, 1, false), dns);
    check(offer.has_value(), "DISCOVER tem resposta");
    if (!offer) return;
    const Bytes& reply = *offer;
    const uint8_t* bootp = &reply[42];
    check(option(reply, 53) == Bytes{2}, "e' um OFFER");
    check(Bytes(bootp + 16, bootp + 20) == Bytes{10, 42, 7, 15}, "endereco 10.<namespace>.<slot>.15");
    check(option(reply, 1) == Bytes{255, 255, 0, 0} && option(reply, 3) == Bytes{10, 42, 0, 1}, "mascara e gateway");
    check(option(reply, 6) == Bytes{192, 168, 0, 1, 8, 8, 4, 4}, "DNS deste computador");
    check(bootp[4] == 0x12 && Bytes(bootp + 28, bootp + 34) == kEspA, "devolve xid e MAC do pedido");
    check(Bytes(reply.begin(), reply.begin() + 6) == kEveryone, "OFFER vai em broadcast");
    check(sumsToZero(Bytes(reply.begin() + 14, reply.begin() + 34)), "checksum do IP");
    Bytes pseudo(reply.begin() + 26, reply.end());
    const size_t udpLength = reply.size() - 34;
    pseudo.insert(pseudo.begin(), {0, 17, static_cast<uint8_t>(udpLength >> 8), static_cast<uint8_t>(udpLength)});
    check(sumsToZero(pseudo), "checksum do UDP");

    const auto ack = dhcpReply(dhcpRequest(kEspA, 3, false), {});
    check(ack && option(*ack, 53) == Bytes{5} && Bytes(ack->begin(), ack->begin() + 6) == kEspA, "REQUEST recebe ACK direto");
    check(ack && option(*ack, 6) == Bytes{10, 42, 0, 1}, "sem DNS conhecido, o gateway");
    const auto broadcastAck = dhcpReply(dhcpRequest(kEspA, 3, true), {});
    check(broadcastAck && (*broadcastAck)[0] == 0xff, "ACK em broadcast quando o ESP32 pede");

    check(!dhcpReply(dhcpRequest(kHost, 1, false), dns), "ignora quem nao e' um ESP32 do LasecSimul");
    check(!dhcpReply(dhcpRequest(kEspA, 7, false), dns), "ignora RELEASE");
    const Bytes whole = dhcpRequest(kEspA, 1, false);
    bool survived = true;
    for (size_t size = 0; size < whole.size(); ++size) {
        survived = survived && !dhcpReply(Bytes(whole.begin(), whole.begin() + size), dns);
    }
    check(survived, "quadro cortado em qualquer ponto nao e' respondido");
}

static void testDnsServers() {
    std::puts("DNS do computador");
    const auto servers = reachableDnsServers(
        "# nameserver 9.9.9.9\nnameserver 127.0.0.53\nnameserver 2001:db8::1\n  nameserver 192.168.1.1\nnameserver 999.1.1.1\nsearch casa\n");
    check(servers == std::vector<Ipv4>{{192, 168, 1, 1}}, "so' IPv4 alcancavel pelo ESP32");
}

static bool readable(int fd, int milliseconds) {
    pollfd wait{fd, POLLIN, 0};
    return ::poll(&wait, 1, milliseconds) == 1;
}

struct Qemu {
    int fd = -1;

    explicit Qemu(uint16_t port) {
        fd = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = port;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (::connect(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) std::perror("connect");
    }
    ~Qemu() { if (fd >= 0) ::close(fd); }

    static Bytes wire(const Bytes& frame) {
        const uint32_t length = htonl(static_cast<uint32_t>(frame.size()));
        Bytes bytes(4);
        std::copy_n(reinterpret_cast<const uint8_t*>(&length), 4, bytes.begin());
        bytes.insert(bytes.end(), frame.begin(), frame.end());
        return bytes;
    }
    void send(const Bytes& frame) {
        const Bytes bytes = wire(frame);
        if (::send(fd, bytes.data(), bytes.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(bytes.size())) std::perror("send");
    }
    /** Proximo quadro, ou vazio se nada chegar a tempo. */
    Bytes receive(int milliseconds = 2000) {
        Bytes header = exactly(4, milliseconds);
        if (header.size() != 4) return {};
        return exactly(static_cast<size_t>(header[0]) << 24 | header[1] << 16 | header[2] << 8 | header[3], 2000);
    }

private:
    Bytes exactly(size_t size, int milliseconds) {
        Bytes bytes(size);
        for (size_t got = 0; got < size;) {
            if (!readable(fd, milliseconds)) return {};
            const ssize_t count = ::recv(fd, bytes.data() + got, size - got, 0);
            if (count <= 0) return {};
            got += static_cast<size_t>(count);
        }
        return bytes;
    }
};

static Bytes readTap(int fd, int milliseconds = 2000) {
    if (!readable(fd, milliseconds)) return {};
    Bytes frame(65536);
    const ssize_t got = ::read(fd, frame.data(), frame.size());
    frame.resize(got > 0 ? static_cast<size_t>(got) : 0);
    return frame;
}

static void testSwitch() {
    std::puts("Troca de quadros");
    int tap[2];
    if (::socketpair(AF_UNIX, SOCK_SEQPACKET, 0, tap) != 0) std::perror("socketpair");
    const int listener = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t addressSize = sizeof(address);
    ::bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address));
    ::listen(listener, 8);
    ::getsockname(listener, reinterpret_cast<sockaddr*>(&address), &addressSize);
    const int stop = ::eventfd(0, 0);
    bool stoppedCleanly = false;
    std::thread gateway([&] { stoppedCleanly = switchFrames(tap[0], listener, stop); });

    Qemu a(address.sin_port);
    {
        Qemu b(address.sin_port);
        // B se apresenta; A e a TAP veem o broadcast, B nao recebe o proprio quadro.
        b.send(ethernet(kEveryone, kEspB, "oi, sou B"));
        check(a.receive() == ethernet(kEveryone, kEspB, "oi, sou B"), "broadcast chega ao outro ESP32");
        check(readTap(tap[1]) == ethernet(kEveryone, kEspB, "oi, sou B"), "broadcast chega ao computador");
        check(b.receive(100).empty(), "broadcast nao volta para quem mandou");

        a.send(ethernet(kEspB, kEspA, "A para B"));
        check(b.receive() == ethernet(kEspB, kEspA, "A para B"), "ESP32 fala direto com o outro ESP32");
        check(readTap(tap[1], 100).empty(), "conversa entre ESP32 nao passa pela TAP");

        const Bytes toA = ethernet(kEspA, kHost, "computador para A");
        check(::write(tap[1], toA.data(), toA.size()) == static_cast<ssize_t>(toA.size()) && a.receive() == toA, "computador fala com o ESP32");
        check(b.receive(100).empty(), "o outro ESP32 nao recebe esse quadro");

        a.send(ethernet(kHost, kEspA, "A para o computador"));
        check(readTap(tap[1]) == ethernet(kHost, kEspA, "A para o computador"), "ESP32 fala com o computador");
        check(b.receive() == ethernet(kHost, kEspA, "A para o computador"), "destino fora do gateway vai a todos, como num switch");

        const Bytes echo = ethernet(kEveryone, kEspA, "eco");
        [[maybe_unused]] const ssize_t ignored = ::write(tap[1], echo.data(), echo.size());
        check(b.receive(100).empty(), "eco da TAP e' descartado");

        // Quadro grande entregue em pedacos: o tamanho vem no meio de um recv e o resto depois.
        const Bytes big = ethernet(kEspB, kEspA, std::string(1500, 'x'));
        const Bytes wire = Qemu::wire(big);
        for (size_t at = 0; at < wire.size(); at += 700) {
            ::send(a.fd, wire.data() + at, std::min<size_t>(700, wire.size() - at), MSG_NOSIGNAL);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        check(b.receive() == big, "quadro em pedacos e' remontado");

        a.send(dhcpRequest(kEspA, 1, false));
        const Bytes offer = a.receive();
        check(offer.size() > 300 && option(offer, 53) == Bytes{2}, "DHCP respondido pelo gateway");
        check(readTap(tap[1], 100).empty() && b.receive(100).empty(), "pedido DHCP nao sai do gateway");

        // Outra placa com o mesmo circuito (o mesmo slot 7): cada uma fica com um endereco seu ate' sair.
        const Bytes twin{0x02, 0x4c, 42, 7, 0xbb, 0x66};
        const auto addressOf = [](Qemu& board, const Bytes& mac, uint8_t type) {
            board.send(dhcpRequest(mac, type, false));
            const Bytes reply = board.receive();
            return reply.size() > 62 ? Bytes(reply.begin() + 58, reply.begin() + 62) : Bytes{};
        };
        {
            Qemu c(address.sin_port);
            check(addressOf(c, twin, 1) == Bytes{10, 42, 8, 15} && addressOf(c, twin, 3) == Bytes{10, 42, 8, 15},
                  "duas placas com o mesmo slot nao dividem o endereco");
            check(addressOf(a, kEspA, 3) == Bytes{10, 42, 7, 15}, "quem chegou primeiro continua com o seu");
        }

        // B para de ler (simulacao pausada): A continua sendo atendido.
        for (int i = 0; i < 4000; ++i) a.send(ethernet(kEspB, kEspA, std::string(1400, 'y')));
        a.send(ethernet(kHost, kEspA, "depois"));
        check(readTap(tap[1], 5000) == ethernet(kHost, kEspA, "depois"), "um ESP32 parado nao trava os outros");
    }
    // Um quadro mandado no instante da saida ainda pode ir para quem saiu, como num switch; os seguintes nao.
    bool forgotten = false;
    for (int i = 0; i < 20 && !forgotten; ++i) {
        a.send(ethernet(kEspB, kEspA, "B saiu"));
        forgotten = readTap(tap[1], 100) == ethernet(kEspB, kEspA, "B saiu");
    }
    while (!readTap(tap[1], 100).empty()) {} // repeticoes atrasadas
    check(forgotten, "MAC de quem saiu e' esquecido");
    {
        Qemu broken(address.sin_port);
        const Bytes garbage(64, 0xff);
        ::send(broken.fd, garbage.data(), garbage.size(), MSG_NOSIGNAL);
        check(readable(broken.fd, 2000) && broken.receive().empty(), "tamanho absurdo derruba so' aquela conexao");
    }
    a.send(ethernet(kHost, kEspA, "fim"));
    check(readTap(tap[1]) == ethernet(kHost, kEspA, "fim"), "o gateway continua atendendo");

    const uint64_t one = 1;
    [[maybe_unused]] const ssize_t ignored = ::write(stop, &one, sizeof(one));
    gateway.join();
    check(stoppedCleanly, "para quando o servico manda");
    for (const int fd : {tap[0], tap[1], listener, stop}) ::close(fd);
}

int main() {
    std::signal(SIGPIPE, SIG_IGN);
    testDhcp();
    testDnsServers();
    testSwitch();
    std::printf("%d falha(s)\n", failures);
    return failures ? 1 : 0;
}
