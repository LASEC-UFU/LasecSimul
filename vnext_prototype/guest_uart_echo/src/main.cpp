#include <Arduino.h>

// Eco de UART0 para o teste de RX no VNEXT_B: devolve cada byte recebido em maiúscula (distingue o
// eco da entrada) e marca o boot. Uma linha iniciada por '#' nao tem eco: como um firmware que le um
// comando, ele so' responde depois do fim dela, com quantos caracteres recebeu.
static int lineLength = -1;

void setup() {
    Serial.begin(115200);
    Serial.print("ECHO_READY\n");
}

void loop() {
    while (Serial.available() > 0) {
        const int c = Serial.read();
        if (lineLength >= 0) {
            if (c == '\n') {
                Serial.printf("LINHA n=%d\n", lineLength);
                lineLength = -1;
            } else {
                ++lineLength;
            }
        } else if (c == '#') {
            lineLength = 0;
        } else {
            Serial.write(static_cast<uint8_t>(toupper(c)));
        }
    }
    delay(1);
}
