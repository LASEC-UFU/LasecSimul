// SPDX-License-Identifier: GPL-3.0-or-later
// The SDK supplies main/init/variant/interrupts/time/GPIO/ADC and USB unchanged.
#include <Arduino.h>
#include <stdint.h>
extern "C" {
volatile uint32_t sam_arduino_state[16];
uint32_t sam_arduino_initialized = 0x13579bdf;
}
namespace {
struct ConstructorWitness {
    ConstructorWitness() { sam_arduino_state[0] = 0x43544f52; }
} witness;
void edge() {
    // Masked startup status can remain pending before attachInterrupt.
    // Count the witnessed high input, not a stale low-level callback.
    if (digitalRead(22) != HIGH) return;
    ++sam_arduino_state[6];
    sam_arduino_state[7] = __get_IPSR();
}
void fail(uint32_t code) {
    sam_arduino_state[15] = code;
    for (;;) __WFI();
}
}
void setup() {
    if (sam_arduino_state[0] != 0x43544f52 || sam_arduino_initialized != 0x13579bdf) fail(1);
    if (SystemCoreClock != 84000000 || millis() < 1) fail(2);
    sam_arduino_state[1] = 0x41524455;
    sam_arduino_state[2] = millis();
    sam_arduino_state[3] = micros();
    pinMode(LED_BUILTIN, OUTPUT);
    pinMode(22, INPUT);
    attachInterrupt(digitalPinToInterrupt(22), edge, RISING);
    digitalWrite(LED_BUILTIN, HIGH);
    sam_arduino_state[4] = digitalRead(22);
    sam_arduino_state[5] = 1;
}
void loop() {
    if (sam_arduino_state[5] == 1 && sam_arduino_state[6]) {
        sam_arduino_state[8] = digitalRead(22);
        sam_arduino_state[9] = analogRead(A0);
        const auto begin = millis();
        delay(3);
        sam_arduino_state[10] = millis() - begin;
        sam_arduino_state[11] = micros();
        if (sam_arduino_state[8] != HIGH || sam_arduino_state[10] < 3 || sam_arduino_state[11] < sam_arduino_state[3]) fail(3);
        digitalWrite(LED_BUILTIN, LOW);
        detachInterrupt(digitalPinToInterrupt(22));
        sam_arduino_state[5] = 2;
    }
    if (sam_arduino_state[5] == 2) __WFI();
}
