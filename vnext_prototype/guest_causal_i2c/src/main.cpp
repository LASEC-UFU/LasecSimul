#include <Arduino.h>
#include <Wire.h>
static uint32_t seq = 0;
static void sendCommand(uint8_t value) {
  Wire.beginTransmission(0x3c);
  Wire.write(static_cast<uint8_t>(0x00));
  Wire.write(value);
  const uint8_t err = Wire.endTransmission();
  Serial.printf("I2CCMD err=%u\n", err);
}
void setup() {
  Serial.begin(115200);
  Wire.begin(21, 22, 400000);
  delay(100);
  Serial.println("I2C_START");
  sendCommand(0xAF);
  Serial.println("I2CBENCH_READY");
}
void loop() {
  uint8_t frame[32];
  const uint32_t n = seq++;
  for (uint8_t i = 0; i < sizeof(frame); ++i) frame[i] = static_cast<uint8_t>((n + i * 13u) & 0xffu);
  Wire.beginTransmission(0x3c);
  Wire.write(static_cast<uint8_t>(0x40));
  Wire.write(frame, sizeof(frame));
  const uint8_t err = Wire.endTransmission();
  if ((n % 2u) == 0u) Serial.printf("I2CBENCH n=%u err=%u\n", n, err);
  delay(500);
}