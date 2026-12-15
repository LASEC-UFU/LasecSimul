#include <WiFi.h>
#include <WebServer.h>

WebServer server(80);

void setup() {
  Serial.begin(115200);
  WiFi.mode(WIFI_AP);
  const bool ok = WiFi.softAP("AulaAP", "12345678");
  Serial.printf("[AP] softAP %s ip %s\n", ok ? "ok" : "falhou", WiFi.softAPIP().toString().c_str());
  server.on("/", [] {
    server.send(200, "text/plain", "ola do AP");
    Serial.printf("[AP] GET / de %s\n", server.client().remoteIP().toString().c_str());
  });
  server.begin();
}

void loop() {
  server.handleClient();
  static uint32_t last;
  static int count = -1;
  if (millis() - last > 500) {
    last = millis();
    const int now = WiFi.softAPgetStationNum();
    if (now != count) Serial.printf("[AP] estacoes %d\n", count = now);
  }
  delay(2);
}
