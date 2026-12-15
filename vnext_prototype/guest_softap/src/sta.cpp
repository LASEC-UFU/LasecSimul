#include <WiFi.h>
#include <HTTPClient.h>

void setup() {
  Serial.begin(115200);
  WiFi.mode(WIFI_STA);
  WiFi.begin("AulaAP", "12345678");
  Serial.println("[STA] conectando");
}

void loop() {
  static bool connected;
  static uint32_t last;
  if (!connected && WiFi.status() == WL_CONNECTED) {
    connected = true;
    Serial.printf("[STA] conectado ip %s gw %s\n", WiFi.localIP().toString().c_str(), WiFi.gatewayIP().toString().c_str());
  }
  if (connected && millis() - last > 1000) {
    last = millis();
    HTTPClient http;
    http.begin("http://192.168.4.1/");
    const int code = http.GET();
    Serial.printf("[STA] GET %d %s\n", code, code > 0 ? http.getString().c_str() : "");
    http.end();
  }
  delay(10);
}
