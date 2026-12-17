// A UART e os pinos do ESP32 com e sem uma interrupção de pino armada (docs/85). Uma linha [V] por segundo de tempo do chip com
// o que o laço fez nele (linhas impressas ou trocas do LED), para conferir que duas versões do simulador fazem o mesmo.
#include <Arduino.h>
static volatile uint32_t presses;
static void IRAM_ATTR pressed() { presses++; }
void setup() {
  Serial.begin(115200);
  pinMode(2, OUTPUT);
#ifdef BOTAO
  pinMode(4, INPUT_PULLUP);
  attachInterrupt(4, pressed, FALLING);
#endif
  Serial.print("[BENCH] esp-uart\n");
}
void loop() {
  static uint32_t count, second = millis() / 1000;
#ifdef IMPRIME
  Serial.print("0123456789abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJKLMNOPQRS\n");
#endif
#ifdef PISCA
  digitalWrite(2, count & 1);
  delayMicroseconds(50);
#endif
  count++;
  if (millis() / 1000 != second) {
    second = millis() / 1000;
    Serial.printf("[V] %u %u\n", (unsigned)count, (unsigned)presses);
    count = 0;
  }
}
