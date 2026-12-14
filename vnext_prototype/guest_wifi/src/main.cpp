// Wi-Fi do firmware comum, sem nada do LasecSimul: WiFi.begin() com uma rede que nao existe conecta pela
// rede do PC. Cada etapa imprime a linha que core/test/core/mcu/McuFirmwareOpenEthNetworkTest.cpp espera;
// o nome mDNS e' conferido por scripts/test-esp32-firmware.mjs. Depois vira um servidor HTTP, para
// scripts/test-lab-network-linux.sh falar com ele pelo IP e pelo nome.
#include <Arduino.h>
#include <ESPmDNS.h>
#include <WiFi.h>

WiFiServer server(80);

// A lista do WiFi.scanNetworks(): "SCAN: 1 rede(s): LasecSimul/1" antes de conectar (a rede do simulador), e depois
// tambem a que o WiFi.begin() pediu, no canal em que entrou.
static void scan(const char *label) {
    const int found = WiFi.scanNetworks(false, false, false, 120);
    Serial.printf("%s: %d rede(s):", label, found);
    for (int i = 0; i < found; ++i) Serial.printf(" %s/%ld", WiFi.SSID(i).c_str(), (long)WiFi.channel(i));
    Serial.println();
    WiFi.scanDelete();
}

void setup() {
    Serial.begin(115200);
    WiFi.mode(WIFI_STA);
    scan("SCAN");
    WiFi.begin("rede-que-nao-existe", "senha-qualquer");
    while (WiFi.status() != WL_CONNECTED) delay(50);
    Serial.printf("DHCP: ip=%s\n", WiFi.localIP().toString().c_str());
    scan("SCAN conectado");

    MDNS.begin("esp32-bateria");
    MDNS.addService("http", "tcp", 80);
    server.begin();
    delay(2500);  // sondagem e anuncio do mDNS

    IPAddress address;
    if (!WiFi.hostByName("example.com", address)) {
        Serial.println("DNS: falhou");
        return;
    }
    Serial.printf("DNS: example.com -> %s\n", address.toString().c_str());

    WiFiClient client;
    const unsigned long start = millis();
    if (!client.connect(address, 80)) {
        Serial.println("HTTP: sem conexao");
        return;
    }
    const unsigned long connected = millis();
    client.setTimeout(15000);  // o padrao e' 1 s, e o example.com as vezes demora mais
    client.print("GET / HTTP/1.1\r\nHost: example.com\r\nConnection: close\r\n\r\n");
    String status = client.readStringUntil('\n');
    status.trim();
    Serial.printf("HTTP: %s (conexao %lu ms, resposta %lu ms)\n", status.c_str(), connected - start, millis() - connected);
}

void loop() {
    WiFiClient visitor = server.accept();
    if (visitor) {
        while (visitor.readStringUntil('\n').length() > 1) {}
        visitor.print("HTTP/1.1 200 OK\r\nContent-Length: 14\r\nConnection: close\r\n\r\nola do ESP32\r\n");
        visitor.stop();
    }
    delay(10);
}
