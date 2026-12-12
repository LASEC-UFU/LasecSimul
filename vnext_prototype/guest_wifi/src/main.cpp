// Wi-Fi do firmware comum, sem nada do LasecSimul: WiFi.begin() com uma rede que nao existe conecta pela
// rede do PC. Cada etapa imprime a linha que core/test/core/mcu/McuFirmwareOpenEthNetworkTest.cpp espera;
// o nome mDNS e' conferido por scripts/test-esp32-firmware.mjs.
#include <Arduino.h>
#include <ESPmDNS.h>
#include <WiFi.h>

void setup() {
    Serial.begin(115200);
    WiFi.begin("rede-que-nao-existe", "senha-qualquer");
    while (WiFi.status() != WL_CONNECTED) delay(50);
    Serial.printf("DHCP: ip=%s\n", WiFi.localIP().toString().c_str());

    MDNS.begin("esp32-bateria");
    MDNS.addService("http", "tcp", 80);
    delay(2500);  // sondagem e anuncio do mDNS

    IPAddress address;
    if (!WiFi.hostByName("example.com", address)) {
        Serial.println("DNS: falhou");
        return;
    }
    Serial.printf("DNS: example.com -> %s\n", address.toString().c_str());

    WiFiClient client;
    if (!client.connect(address, 80)) {
        Serial.println("HTTP: sem conexao");
        return;
    }
    client.print("GET / HTTP/1.1\r\nHost: example.com\r\nConnection: close\r\n\r\n");
    Serial.printf("HTTP: %s\n", client.readStringUntil('\n').c_str());
}

void loop() { delay(100); }
