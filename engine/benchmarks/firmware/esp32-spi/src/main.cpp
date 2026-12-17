#include <Arduino.h>
#include <SPI.h>
#include "soc/spi_struct.h"
static const int kDc = 16, kCs = 5, kRst = 17;
static uint8_t frame[4096];
static void command(uint8_t c) { digitalWrite(kDc, LOW); SPI.transfer(c); digitalWrite(kDc, HIGH); }
void setup() {
  Serial.begin(115200);
  pinMode(kCs, OUTPUT); pinMode(kDc, OUTPUT); pinMode(kRst, OUTPUT); digitalWrite(kRst, HIGH); digitalWrite(kCs, LOW); digitalWrite(kDc, HIGH);
  SPI.begin(18, 19, 23, -1); SPI.beginTransaction(SPISettings(MHZ, MSBFIRST, SPI_MODE0));
  for (int i = 0; i < 4096; i++) frame[i] = i * 37 >> 3;
  command(0x11); delay(5); command(0x29); command(0x2C);
#ifdef SEM_MISO
  SPI3.user.usr_miso = 0; SPI3.user.doutdin = 0;
#endif
  Serial.print("[BENCH] esp\n");
}
void loop() {
  const uint32_t t0 = micros();
#ifdef UM_A_UM
  for (int k = 0; k < 4; k++) for (int i = 0; i < 4096; i++) SPI.transfer(frame[i]);
  Serial.printf("[V] %u\n", (unsigned)((micros() - t0) * 16800 / 16384)); // centesimos de ciclo a 168 MHz por byte
#else
  for (int k = 0; k < 64; k++) SPI.writeBytes(frame, 4096);
  Serial.printf("[V] %u\n", (unsigned)((uint64_t)(micros() - t0) * 16800 / 262144));
#endif
}
