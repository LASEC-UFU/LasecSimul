#include <WiFi.h>
#include <WebServer.h>

WebServer server(80);

void setup() {
  Serial.begin(115200);
  WiFi.mode(WIFI_AP_STA);
  const bool ok = WiFi.softAP("AulaAP", "12345678");
  Serial.printf("[AP] softAP %s ip %s\n", ok ? "ok" : "falhou", WiFi.softAPIP().toString().c_str());
  WiFi.begin("LasecSimul");
  server.on("/", [] {
    server.send(200, "text/plain", "ola do AP");
    Serial.printf("[AP] GET / de %s\n", server.client().remoteIP().toString().c_str());
  });
  server.begin();
}

void loop() {
  server.handleClient();
  static bool connected;
  if (!connected && WiFi.status() == WL_CONNECTED) {
    connected = true;
    Serial.printf("[APSTA] estacao no laboratorio ip %s\n", WiFi.localIP().toString().c_str());
  }
  delay(2);
}
