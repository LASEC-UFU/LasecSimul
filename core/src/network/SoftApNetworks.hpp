#pragma once

#include "network/LabGateway.hpp"

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace lasecsimul::network {

/** softAP no gateway do Linux, o mesmo de packaging/windows-network-gateway/SoftAp.cs (docs/74).
 *
 * Uma placa cujo firmware chamou WiFi.softAP(): o QEMU dela (hw/misc/esp32_wifi_transparent.c) faz, para o firmware,
 * as estacoes que entram no AP de fora, e fala com o gateway por quadros de controle (EtherType 0x88B5, "LSAP"). Cada AP
 * tem uma rede so' dele: o AP, as placas da mesma simulacao que entraram no SSID dele e uma estacao do laboratorio do
 * gateway. Nada dela chega a' rede do laboratorio nem a' internet; o DHCP das placas que entraram vem do servidor do
 * proprio AP. A estacao do laboratorio tambem pega endereco no AP, e o computador alcanca o AP em
 * 10.<namespace>.<slot>.1 pela TAP: uma traducao 1:1 para o endereco do AP.
 *
 * Sem sockets nem sistema: recebe o quadro e de onde veio, devolve o que mandar para onde. LabGateway.cpp liga. */
class SoftApNetworks {
public:
    using Port = const void*;                    // uma conexao de QEMU
    static constexpr Port kTap = nullptr;        // a TAP: o computador
    struct Out {
        Port port = kTap;
        std::vector<uint8_t> frame;
        bool everyone = false;                   // a todas as conexoes (a lista de APs)
    };
    using Clock = std::chrono::steady_clock;

    static constexpr uint16_t kControlEtherType = 0x88B5;

    /** Verdadeiro se o quadro era do softAP: de controle, ou da rede de um AP. */
    bool fromPort(Port source, std::span<const uint8_t> frame, std::vector<Out>& out);
    /** Verdadeiro se o quadro da TAP era para o endereco de laboratorio de um AP (o ARP dele, ou IPv4 para ele). */
    bool fromTap(std::span<const uint8_t> frame, std::vector<Out>& out);
    /** A lista de APs para quem acabou de ligar (o scan dele pode listar os da simulacao dele). */
    void portConnected(Port port, std::vector<Out>& out);
    /** Os APs da conexao saem do ar; as estacoes dela saem das redes em que entraram. */
    void portGone(Port port, std::vector<Out>& out);
    /** As tentativas de DHCP das estacoes do laboratorio. Chamar a cada ~0,5 s enquanto `waiting()`. */
    void tick(Clock::time_point now, std::vector<Out>& out);
    bool waiting() const;
    /** O que aconteceu, para o log do servico. */
    std::vector<std::string> takeLog() { return std::exchange(m_log, {}); }

    /** Quadro de controle (para os testes e o gateway): broadcast, do gateway. */
    static std::vector<uint8_t> control(uint8_t type, std::span<const uint8_t> body);
    /** O tipo e o corpo de um quadro de controle, ou 0. */
    static uint8_t parseControl(std::span<const uint8_t> frame, std::span<const uint8_t>& body);

private:
    struct LabStation {
        Mac mac{}, tapMac{};
        Ipv4 labIp{};
        bool associated = false, offered = false, ready = false;
        Ipv4 stationIp{}, apIp{};
        Mac apMac{};
        uint32_t xid = 0;
        int tries = 0;
        Clock::time_point nextTry{};
        Mac pcMac{};
        Ipv4 pcIp{};
        bool pcKnown = false;
    };
    struct ApNetwork {
        Port port = kTap;
        uint32_t group = 0;
        Mac bssid{};
        uint8_t channel = 0;
        std::vector<uint8_t> ssid;
        std::set<Mac> stations;                  // placas que entraram (o MAC de estacao delas)
        LabStation lab;
    };
    struct StationNetwork {
        Port port = kTap;
        uint32_t group = 0;
        std::vector<uint8_t> ssid;
    };

    void onControl(Port source, const Mac& board, uint8_t type, std::span<const uint8_t> body, std::vector<Out>& out);
    void onFromAp(ApNetwork& ap, std::span<const uint8_t> frame, std::vector<Out>& out);
    void removeAp(const Mac& bssid, std::vector<Out>& out);
    void apList(std::vector<Out>& out, Port only = kTap) const;
    ApNetwork* findAp(uint32_t group, std::span<const uint8_t> ssid);
    ApNetwork* apOfLabIp(std::span<const uint8_t> ip);
    uint8_t labSlot(uint8_t space, uint8_t wanted, const Mac& bssid);
    std::vector<uint8_t> dhcp(const LabStation& lab, std::span<const uint8_t> options) const;

    std::map<Mac, std::unique_ptr<ApNetwork>> m_aps;     // pelo BSSID
    std::map<Mac, StationNetwork> m_stations;            // a rede em que cada estacao entrou
    std::map<std::array<uint8_t, 2>, Mac> m_labSlots;    // 10.<ns>.<slot>.1 -> BSSID
    std::vector<std::string> m_log;
    uint32_t m_nextXid = 0x4c534150;
};

/** Reescreve os enderecos IPv4 (origem, destino) e as somas que os cobrem (IP, TCP, UDP). */
void translateIpv4(std::span<uint8_t> frame, const Ipv4& source, const Ipv4& destination);

} // namespace lasecsimul::network
