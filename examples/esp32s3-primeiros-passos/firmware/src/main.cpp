// Primeiros passos com o ESP32-S3 no LasecSimul: um botao, um potenciometro, um LED ligado/desligado e outro com
// brilho (PWM), e mensagens na serial.
#include <Arduino.h>

const int LED = 4;            // aceso enquanto o modo estiver ligado
const int LED_BRILHO = 5;     // PWM
const int BOTAO = 6;          // entre o pino e o GND: apertado le LOW
const int POTENCIOMETRO = 1;  // ADC1

const int CANAL_PWM = 0;

volatile bool apertou = false;
bool ligado = false;

void IRAM_ATTR aoApertar() {
  apertou = true;
}

void setup() {
  Serial.begin(115200);
  pinMode(LED, OUTPUT);
  pinMode(BOTAO, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(BOTAO), aoApertar, FALLING);
  ledcSetup(CANAL_PWM, 1000, 10);  // 1 kHz, 10 bits
  ledcAttachPin(LED_BRILHO, CANAL_PWM);
  Serial.printf("%s com %d nucleos a %d MHz\n", ESP.getChipModel(), ESP.getChipCores(), getCpuFrequencyMhz());
  Serial.println("Aperte o botao e gire o potenciometro.");
}

void loop() {
  static uint32_t ultimaMensagem = 0, ultimoAperto = 0;

  if (apertou) {
    apertou = false;
    if (millis() - ultimoAperto > 50) {  // o contato de um botao de verdade treme
      ligado = !ligado;
      digitalWrite(LED, ligado);
      Serial.println(ligado ? "Ligado" : "Desligado");
    }
    ultimoAperto = millis();
  }

  const int milivolts = analogReadMilliVolts(POTENCIOMETRO);
  ledcWrite(CANAL_PWM, ligado ? constrain(map(milivolts, 0, 3000, 0, 1023), 0, 1023) : 0);

  if (millis() - ultimaMensagem >= 500) {
    ultimaMensagem = millis();
    Serial.printf("Potenciometro: %d mV\n", milivolts);
  }
  delay(10);
}
