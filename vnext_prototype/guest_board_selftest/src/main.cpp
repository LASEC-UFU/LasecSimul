// Autoteste de placa: cada teste usa um periferico do jeito que um sketch usa, com o sinal dando a volta pelo
// circuito (fios entre pinos, um divisor no ADC, uma RAM I2C, um botao). scripts/test-mcu-board.mjs monta o
// circuito, com a mesma tabela de pinos, e confere o que saiu na UART0 e nos nos'.
#include <Arduino.h>
#include <SPI.h>
#include <Wire.h>
#include "driver/mcpwm.h"
#include "driver/pcnt.h"
#if ESP_ARDUINO_VERSION_MAJOR < 3
#include "driver/rmt.h" // o Arduino 3 tem o seu, sobre o driver novo, e os dois juntos nao iniciam
#endif
#include "driver/rtc_io.h"
#include "driver/spi_master.h"
#include "driver/twai.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"

#if CONFIG_IDF_TARGET_ESP32S3
enum { LED = 4, BUTTON = 5, PWM_OUT = 6, PWM_IN = 7, ADC_IN = 1, U1_TX = 17, U1_RX = 18,
       SCK_PIN = 12, MISO_PIN = 13, MOSI_PIN = 11, CS0_PIN = 10, CS1_PIN = 14, SDA_PIN = 8, SCL_PIN = 9,
       REMAP_TX = 15, REMAP_RX = 16, TOUCH_PAD = 2, FINGER = 21, I2S_DOUT = 40, HOLD_OUT = 41, HOLD_IN = 42,
       I2S_BCK = 38, I2S_WS = 39 };
#elif CONFIG_IDF_TARGET_ESP32
enum { LED = 4, BUTTON = 15, PWM_OUT = 26, PWM_IN = 27, ADC_IN = 34, U1_TX = 17, U1_RX = 16,
       SCK_PIN = 18, MISO_PIN = 19, MOSI_PIN = 23, CS0_PIN = 5, CS1_PIN = 13, SDA_PIN = 21, SCL_PIN = 22,
       REMAP_TX = 32, REMAP_RX = 33, TOUCH_PAD = 14, FINGER = 25, I2S_DOUT = 2, HOLD_OUT = U1_TX, HOLD_IN = U1_RX,
       I2S_BCK = 12, I2S_WS = 0 };
#else
#error "acrescente os pinos deste chip aqui e em scripts/test-mcu-board.mjs"
#endif

RTC_NOINIT_ATTR static uint32_t bootMagic, bootCount, touchIdle, touchDown;

// O USB nativo, nos dois "USB Mode" do Arduino: "Hardware CDC and JTAG" e "USB-OTG (TinyUSB)" (ambiente esp32s3_otg).
// O script le e escreve a porta 3 do monitor serial. Com "USB CDC On Boot" o Serial do sketch e' este mesmo; aqui o
// Serial continua na UART0, a do script.
#if CONFIG_IDF_TARGET_ESP32S3 && !ARDUINO_USB_CDC_ON_BOOT
#define HAS_USB_CDC 1
#if !ARDUINO_USB_MODE
#include "USB.h"
#include "USBCDC.h"
#endif
#if ESP_ARDUINO_VERSION_MAJOR >= 3 && ARDUINO_USB_MODE
static HWCDC USBSerial;
#elif !ARDUINO_USB_MODE
static USBCDC USBSerial;
#endif
#endif
static volatile uint32_t presses = 0, ticks = 0, touches = 0;
static void IRAM_ATTR onButton() { presses = presses + 1; }
static volatile uint32_t firstTickUs = 0, lastTickUs = 0;
static void IRAM_ATTR onTick() {
  lastTickUs = (uint32_t)esp_timer_get_time();
  if (ticks == 0) firstTickUs = lastTickUs;
  ticks = ticks + 1;
}
static void IRAM_ATTR onTouch() { touches = touches + 1; }

static void report(const char *name, bool ok, const char *format, ...) {
  char detail[160];
  va_list args;
  va_start(args, format);
  vsnprintf(detail, sizeof(detail), format, args);
  va_end(args);
  Serial.printf("[T] %s %s %s\n", name, ok ? "OK" : "FALHOU", detail);
}

static void testClock() {
  const uint32_t ms = millis();
  const int64_t us = esp_timer_get_time();
  const uint32_t cycles = ESP.getCycleCount();
  delay(50);
  const uint32_t dc = ESP.getCycleCount() - cycles, dt = esp_timer_get_time() - us, dm = millis() - ms;
  const uint32_t mhz = getCpuFrequencyMhz();
  report("clock", dm >= 49 && dm <= 51 && dt >= 48900 && dt <= 51100 && dc / dt >= mhz - 1 && dc / dt <= mhz,
         "cpu=%u MHz apb=%u Hz, 50 ms = %u ms = %u us = %u ciclos", mhz, getApbFrequency(), dm, dt, dc);
}

static void testTimerInterrupt() {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  hw_timer_t *timer = timerBegin(1000000);
  timerAttachInterrupt(timer, onTick);
  timerAlarm(timer, 500, true, 0);
#else
  hw_timer_t *timer = timerBegin(0, 80, true);
  timerAttachInterrupt(timer, onTick, true);
  timerAlarmWrite(timer, 500, true);
  timerAlarmEnable(timer);
#endif
  delay(50);
  timerEnd(timer);
  // Da primeira 'a ultima, nenhuma pode faltar: o tempo entre elas e' 500 us vezes o numero de intervalos.
  const int32_t off = (int32_t)(lastTickUs - firstTickUs) - (int32_t)(ticks - 1) * 500;
  report("timer", ticks >= 95 && abs(off) < 20, "%u interrupcoes de 500 us em 50 ms, desvio de %d us", ticks, off);
}

static void otherCore(void *arg) {
  volatile uint32_t *cell = (volatile uint32_t *)arg;
  cell[1] = xPortGetCoreID();
  for (int i = 0; i < 1000; i++) cell[0] = cell[0] + 1;
  cell[2] = 1;
  vTaskDelete(nullptr);
}

// Dorme ate' ser chamada: quem chama, no outro nucleo, mede quanto ela demora a rodar.
static void sleeper(void *arg) {
  volatile uint32_t *woken = (volatile uint32_t *)arg;
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    *woken = micros();
  }
}

static void testDualCore() {
#if SOC_CPU_CORES_NUM > 1
  static volatile uint32_t cell[3];
  const int here = xPortGetCoreID();
  xTaskCreatePinnedToCore(otherCore, "outro", 2048, (void *)cell, 5, nullptr, 1 - here);
  for (int i = 0; i < 50 && !cell[2]; i++) delay(1);
  report("dois_nucleos", cell[2] && cell[0] == 1000 && (int)cell[1] == 1 - here, "aqui %d, la' %u, contou %u", here,
         cell[1], cell[0]);

  // Uma tarefa que dorme no outro nucleo acorda na hora em que este a chama, mesmo com este ocupado.
  static volatile uint32_t woken;
  TaskHandle_t task = nullptr;
  xTaskCreatePinnedToCore(sleeper, "dorme", 2048, (void *)&woken, 5, &task, 1 - here);
  uint32_t worst = 0;
  for (int i = 0; i < 20; i++) {
    delay(1);
    delayMicroseconds(37 * i);
    woken = 0;
    const uint32_t called = micros();
    xTaskNotifyGive(task);
    while (!woken && micros() - called < 3000) {}
    worst = max(worst, woken ? woken - called : 3000u);
  }
  vTaskDelete(task);
  report("acorda_nucleo", worst <= 40, "a tarefa do outro nucleo rodou em ate' %u us", worst);
#endif
}

static bool loopback(HardwareSerial &port, int tx, int rx, uint32_t baud, uint32_t config, int count, int *got) {
  port.begin(baud, config, rx, tx);
  delay(2);
  while (port.available()) port.read();
  for (int i = 0; i < count; i++) port.write((uint8_t)(i * 37 + 11));
  port.flush(true); // so' a saida: no Arduino 2 flush() tambem esvazia a entrada
  delay(3);
  int wrong = 0;
  for (*got = 0; port.available(); (*got)++) {
    if (port.read() != (uint8_t)(*got * 37 + 11)) wrong++;
  }
  port.end();
  return *got == count && wrong == 0;
}

static void testUart() {
  int got = 0;
  bool ok = loopback(Serial1, U1_TX, U1_RX, 115200, SERIAL_8N1, 64, &got);
  report("uart1_115200", ok, "%d bytes de volta", got);
  ok = loopback(Serial1, U1_TX, U1_RX, 921600, SERIAL_8E2, 100, &got);
  report("uart1_921600_8E2", ok, "%d bytes de volta", got);
  // Os mesmos sinais por outros pinos, so' pela GPIO matrix.
  ok = loopback(Serial1, REMAP_TX, REMAP_RX, 115200, SERIAL_8N1, 32, &got);
  report("uart1_outros_pinos", ok, "%d bytes de volta", got);
  ok = loopback(Serial2, U1_TX, U1_RX, 57600, SERIAL_7O1, 1, &got);
  report("uart2", ok, "%d bytes de volta", got);
}

static void pwmStart(int pin, double hz, int bits, uint32_t duty) {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttach(pin, hz, bits);
  ledcWrite(pin, duty);
#else
  ledcSetup(0, hz, bits);
  ledcAttachPin(pin, 0);
  ledcWrite(0, duty);
#endif
}

static void pwmStop(int pin) {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcDetach(pin);
#else
  ledcDetachPin(pin);
#endif
}

static void testPwm() {
  pinMode(PWM_IN, INPUT);
  pwmStart(PWM_OUT, 1000, 10, 256); // 25 %
  delay(5);
  const uint32_t high = pulseIn(PWM_IN, HIGH, 20000), low = pulseIn(PWM_IN, LOW, 20000);
  report("pwm_1kHz_25", high >= 248 && high <= 252 && low >= 747 && low <= 753, "alto %u us, baixo %u us", high, low);
  pwmStop(PWM_OUT);
  // O mesmo pino volta a ser uma saida comum.
  pinMode(PWM_OUT, OUTPUT);
  digitalWrite(PWM_OUT, HIGH);
  const int up = digitalRead(PWM_IN);
  digitalWrite(PWM_OUT, LOW);
  const int down = digitalRead(PWM_IN);
  report("pwm_vira_gpio", up == 1 && down == 0, "alto le %d, baixo le %d", up, down);
}

static void testPulls() {
  pinMode(PWM_OUT, INPUT);
  pinMode(PWM_IN, INPUT_PULLUP);
  delayMicroseconds(50);
  const int up = digitalRead(PWM_IN);
  pinMode(PWM_IN, INPUT_PULLDOWN);
  delayMicroseconds(50);
  const int down = digitalRead(PWM_IN);
  pinMode(PWM_OUT, OUTPUT_OPEN_DRAIN);
  pinMode(PWM_IN, INPUT_PULLUP);
  digitalWrite(PWM_OUT, LOW);
  delayMicroseconds(50);
  const int drained = digitalRead(PWM_IN);
  digitalWrite(PWM_OUT, HIGH);
  delayMicroseconds(50);
  const int released = digitalRead(PWM_IN);
  report("pulls", up == 1 && down == 0 && drained == 0 && released == 1, "pull-up %d, pull-down %d, dreno aberto %d e solto %d",
         up, down, drained, released);
}

// Pulsos do LEDC contados pelo PCNT, pelo mesmo fio.
static void testPcnt() {
  pcnt_config_t conf = {};
  conf.pulse_gpio_num = PWM_IN;
  conf.ctrl_gpio_num = PCNT_PIN_NOT_USED;
  conf.pos_mode = PCNT_COUNT_INC;
  conf.neg_mode = PCNT_COUNT_DIS;
  conf.counter_h_lim = 30000;
  conf.counter_l_lim = -1;
  conf.unit = PCNT_UNIT_1;
  conf.channel = PCNT_CHANNEL_0;
  pcnt_unit_config(&conf);
  pcnt_set_filter_value(PCNT_UNIT_1, 100);
  pcnt_filter_enable(PCNT_UNIT_1);
  pwmStart(PWM_OUT, 20000, 8, 128);
  pcnt_counter_pause(PCNT_UNIT_1);
  pcnt_counter_clear(PCNT_UNIT_1);
  const int64_t start = esp_timer_get_time();
  pcnt_counter_resume(PCNT_UNIT_1);
  delay(20);
  pcnt_counter_pause(PCNT_UNIT_1);
  const int us = esp_timer_get_time() - start;
  int16_t count = 0;
  pcnt_get_counter_value(PCNT_UNIT_1, &count);
  report("pcnt", abs(count - us / 50) <= 1, "%d pulsos de 20 kHz em %d us", count, us);
  pwmStop(PWM_OUT);
}

// `items`: 40 pulsos com 20 + i us em alto e 30 + 2i us em baixo. A ultima pausa nao tem outra borda: nao conta.
template <typename Item> static int rmtWrong(const Item *seen, const Item *items, int got) {
  int wrong = 0;
  for (int i = 0; i < got && i < 40; i++)
    if (seen[i].level0 != 1 || abs((int)seen[i].duration0 - (int)items[i].duration0) > 1 ||
        (i != 39 && abs((int)seen[i].duration1 - (int)items[i].duration1) > 1)) wrong++;
  return wrong;
}

template <typename Item> static void rmtFill(Item *items, int count) {
  for (int i = 0; i < count; i++) {
    items[i].level0 = 1;
    items[i].duration0 = 20 + i;
    items[i].level1 = 0;
    items[i].duration1 = 30 + 2 * i;
  }
}

// soma(20+i) + soma(30+2i): 1580 + 2760 us com 40 itens, 4760 + 8720 us com 80 (mais que a memoria do canal nos dois
// chips: o driver a recarrega no meio)
static void rmtReport(int us, int got, int wrong, int us80) {
  report("rmt", got == 40 && wrong == 0 && us >= 4340 && us < 4460, "40 itens em %d us, %d de volta, %d errados", us, got, wrong);
  report("rmt_longo", us80 >= 13480 && us80 < 13600, "80 itens em %d us (13480 no fio)", us80);
}

#if ESP_ARDUINO_VERSION_MAJOR >= 3
static void testRmt() {
  static rmt_data_t items[80], seen[64];
  size_t got = 64;
  int us = 0;
  rmtFill(items, 80);
  if (!rmtInit(PWM_OUT, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_1, 1000000) || !rmtInit(PWM_IN, RMT_RX_MODE, RMT_MEM_NUM_BLOCKS_2, 1000000) ||
      !rmtSetRxMaxThreshold(PWM_IN, 2000)) {
    report("rmt", false, "o driver nao iniciou");
    return;
  }
  // Duas tentativas: no ESP32 o Arduino 3.1 pode recusar a primeira recepcao ("partial receive not supported"), por um
  // campo da configuracao que ele nao inicia.
  bool received = false;
  for (int attempt = 0; attempt < 2 && !received; attempt++) {
    got = 64;
    rmtReadAsync(PWM_IN, seen, &got);
    const int64_t start = esp_timer_get_time();
    rmtWrite(PWM_OUT, items, 40, RMT_WAIT_FOR_EVER);
    us = esp_timer_get_time() - start;
    for (int i = 0; i < 20 && !(received = rmtReceiveCompleted(PWM_IN)); i++) delay(1);
  }
  const int wrong = rmtWrong(seen, items, got);
  const int64_t again = esp_timer_get_time();
  rmtWrite(PWM_OUT, items, 80, RMT_WAIT_FOR_EVER);
  rmtReport(us, got, wrong, esp_timer_get_time() - again);
  rmtDeinit(PWM_OUT);
  rmtDeinit(PWM_IN);
}
#else
static void testRmt() {
  // O S3 recebe nos canais 4 a 7; no ESP32 qualquer um serve.
  const rmt_channel_t rxChannel = RMT_CHANNEL_4;
  rmt_config_t tx = RMT_DEFAULT_CONFIG_TX((gpio_num_t)PWM_OUT, RMT_CHANNEL_1);
  rmt_config_t rx = RMT_DEFAULT_CONFIG_RX((gpio_num_t)PWM_IN, rxChannel);
  rx.rx_config.idle_threshold = 2000;
  RingbufHandle_t ring = nullptr;
  bool ok = rmt_config(&tx) == ESP_OK && rmt_driver_install(tx.channel, 0, 0) == ESP_OK && rmt_config(&rx) == ESP_OK &&
            rmt_driver_install(rx.channel, 1024, 0) == ESP_OK && rmt_get_ringbuf_handle(rx.channel, &ring) == ESP_OK;
  static rmt_item32_t items[80];
  rmtFill(items, 80);
  if (ok) {
    rmt_rx_start(rx.channel, true);
    const int64_t start = esp_timer_get_time();
    rmt_write_items(tx.channel, items, 40, true);
    const int us = esp_timer_get_time() - start;
    size_t bytes = 0;
    rmt_item32_t *seen = (rmt_item32_t *)xRingbufferReceive(ring, &bytes, pdMS_TO_TICKS(100));
    const int got = seen ? bytes / sizeof(*seen) : 0, wrong = seen ? rmtWrong(seen, items, got) : 0;
    if (seen) vRingbufferReturnItem(ring, seen);
    rmt_rx_stop(rx.channel);
    const int64_t again = esp_timer_get_time();
    rmt_write_items(tx.channel, items, 80, true);
    rmtReport(us, got, wrong, esp_timer_get_time() - again);
  } else {
    report("rmt", false, "o driver nao iniciou");
  }
  rmt_driver_uninstall(tx.channel);
  rmt_driver_uninstall(rx.channel);
}
#endif

static void testMcpwm() {
  pinMode(PWM_IN, INPUT); // quem usou o pino antes pode te-lo devolvido sem a entrada
  mcpwm_gpio_init(MCPWM_UNIT_0, MCPWM0A, PWM_OUT);
  mcpwm_config_t conf = {};
  conf.frequency = 1000;
  conf.cmpr_a = 30;
  conf.counter_mode = MCPWM_UP_COUNTER;
  conf.duty_mode = MCPWM_DUTY_MODE_0;
  mcpwm_init(MCPWM_UNIT_0, MCPWM_TIMER_0, &conf);
  delay(5);
  const uint32_t high = pulseIn(PWM_IN, HIGH, 20000), low = pulseIn(PWM_IN, LOW, 20000);
  report("mcpwm", high >= 298 && high <= 302 && low >= 697 && low <= 703, "alto %u us, baixo %u us", high, low);
  mcpwm_stop(MCPWM_UNIT_0, MCPWM_TIMER_0);
}

// Um quadro CAN que sai por um pino e volta pelo outro (sem outro no': no modo que dispensa o ACK).
static void testTwai() {
  twai_general_config_t general = TWAI_GENERAL_CONFIG_DEFAULT((gpio_num_t)PWM_OUT, (gpio_num_t)PWM_IN, TWAI_MODE_NO_ACK);
  twai_timing_config_t timing = TWAI_TIMING_CONFIG_500KBITS();
  twai_filter_config_t filter = TWAI_FILTER_CONFIG_ACCEPT_ALL();
  bool ok = twai_driver_install(&general, &timing, &filter) == ESP_OK && twai_start() == ESP_OK;
  twai_message_t out = {}, in = {};
  out.identifier = 0x1ABCDE5;
  out.extd = 1;
  out.self = 1;
  out.data_length_code = 8;
  for (int i = 0; i < 8; i++) out.data[i] = 0x31 * i + 7;
  const int64_t start = esp_timer_get_time();
  ok = ok && twai_transmit(&out, pdMS_TO_TICKS(50)) == ESP_OK && twai_receive(&in, pdMS_TO_TICKS(50)) == ESP_OK;
  const int us = esp_timer_get_time() - start;
  // 131 bits e mais os de enchimento, a 2 us
  report("twai", ok && in.identifier == out.identifier && !memcmp(in.data, out.data, 8) && us >= 250 && us < 450,
         "id %x em %d us", (unsigned)in.identifier, us);
  twai_stop();
  twai_driver_uninstall();
}

// Toque: o "dedo" e' um capacitor de 100 pF do pad ao FINGER; com o FINGER em saida baixa o pad esta' tocado, em
// entrada esta' solto. touchRead() e a interrupcao: no ESP32 a contagem cai com o toque e a interrupcao vem a cada
// medicao abaixo do limiar; no S3 a contagem sobe, e vem uma ao tocar e outra ao soltar (limiar sobre a linha de base).
static void finger(bool down) {
  pinMode(FINGER, down ? OUTPUT : INPUT);
  if (down) digitalWrite(FINGER, LOW);
  delay(80);
}

static void testTouch() {
  finger(false);
  const uint32_t idle = touchRead(TOUCH_PAD);
  finger(true);
  const uint32_t touched = touchRead(TOUCH_PAD);
  finger(false);
  const uint32_t released = touchRead(TOUCH_PAD);
#if CONFIG_IDF_TARGET_ESP32
  const bool reads = touched < idle / 2 && released > idle * 9 / 10;
  touchAttachInterrupt(TOUCH_PAD, onTouch, (idle + touched) / 2);
#else
  const bool reads = touched > idle * 2 && released < idle * 11 / 10;
  touchAttachInterrupt(TOUCH_PAD, onTouch, (touched - idle) / 2);
#endif
  delay(80);
  const uint32_t before = touches;
  finger(true);
  const uint32_t whileDown = touches - before;
#if CONFIG_IDF_TARGET_ESP32
  const bool pressed = whileDown > 0;
#else
  const bool pressed = touchInterruptGetLastStatus(TOUCH_PAD);
#endif
  finger(false);
  const uint32_t all = touches - before;
#if CONFIG_IDF_TARGET_ESP32
  const bool irq = whileDown >= 1 && all == whileDown;
#else
  const bool irq = whileDown == 1 && all == 2 && pressed && !touchInterruptGetLastStatus(TOUCH_PAD);
#endif
  touchDetachInterrupt(TOUCH_PAD);
  report("toque", reads && irq, "solto %u, tocado %u, solto %u; interrupcoes %u tocando e %u no total", idle, touched, released,
         whileDown, all);
  touchIdle = idle;
  touchDown = touched;
}

// Sono profundo ate' o toque: o dedo fica no pad durante o sono (o FINGER, um pad do RTC, em 0 pelo GPIO do RTC, que o
// sono profundo nao desliga), entao o chip acorda logo.
// Retencao dos pinos: PWM_OUT e' um pad de RTC, HOLD_OUT um digital; cada um volta pelo fio ao seu vizinho, que le com
// pull-down. Retido em alto, o pino nao obedece ao firmware, passa pelo sono profundo (o digital, com
// gpio_deep_sleep_hold_en) e pelo reset da volta, e so' solta com gpio_hold_dis.
static bool heldHigh() {
  pinMode(PWM_IN, INPUT_PULLDOWN);
  pinMode(HOLD_IN, INPUT_PULLDOWN);
  delay(2);
  return digitalRead(PWM_IN) && digitalRead(HOLD_IN);
}

static void holdBeforeSleep() {
  for (int pin : {(int)PWM_OUT, (int)HOLD_OUT}) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, HIGH);
    gpio_hold_en((gpio_num_t)pin);
    digitalWrite(pin, LOW); // retido: fica em alto
  }
  gpio_deep_sleep_hold_en();
  const bool held = heldHigh();
  report("retencao", held, "alto com digitalWrite(LOW): RTC %d, digital %d", digitalRead(PWM_IN), digitalRead(HOLD_IN));
}

static void holdAfterSleep() {
  const bool kept = heldHigh();
  const int rtc = digitalRead(PWM_IN), dig = digitalRead(HOLD_IN);
  gpio_hold_dis((gpio_num_t)PWM_OUT);
  gpio_hold_dis((gpio_num_t)HOLD_OUT);
  gpio_deep_sleep_hold_dis();
  delay(2);
  const bool released = !digitalRead(PWM_IN) && !digitalRead(HOLD_IN);
  report("retencao_sono", kept && released, "depois do sono: RTC %d, digital %d; soltos: %d %d", rtc, dig,
         digitalRead(PWM_IN), digitalRead(HOLD_IN));
}

static void sleepUntilTouched() {
#if CONFIG_IDF_TARGET_ESP32
  touchSleepWakeUpEnable(TOUCH_PAD, (touchIdle + touchDown) / 2);
#else
  touchSleepWakeUpEnable(TOUCH_PAD, (touchDown - touchIdle) / 2);
#endif
  rtc_gpio_init((gpio_num_t)FINGER);
  rtc_gpio_set_direction((gpio_num_t)FINGER, RTC_GPIO_MODE_OUTPUT_ONLY);
  rtc_gpio_set_level((gpio_num_t)FINGER, 0);
  esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);
  Serial.println("[SONO] ate' o toque");
  Serial.flush();
  esp_deep_sleep_start();
}

static void testAdc() {
  analogReadResolution(12);
  const int raw = analogRead(ADC_IN), mv = analogReadMilliVolts(ADC_IN);
  Serial.printf("[ADC] raw=%d mv=%d\n", raw, mv); // quem sabe a tensao do divisor e' o verificador
}

// I2S em full-duplex, 16 kHz, 16 bits, estereo: 200 ms de audio levam 200 ms para sair, e o receptor le o nivel do pino
// de dados (o PWM_IN, ligado ao PWM_OUT). BCK, WS e o dado vao a pinos com um analisador logico, e o que ele ve (o
// esquerdo 0x8001, o direito 0x00FF) e' conferido de fora (scripts/test-mcu-board.mjs). No Arduino 3, a biblioteca ESP_I2S; no 2, o driver do ESP-IDF 4.4.
#if ESP_ARDUINO_VERSION_MAJOR >= 3
#include <ESP_I2S.h>
static I2SClass i2s;
static bool i2sStart() {
  // O ESP-IDF 5.3 aloca o canal onde houver memoria, com PSRAM nela primeiro, e o driver do GDMA o recusa fora da RAM
  // interna (tambem na placa de verdade): com a PSRAM ocupada ele vai para a interna.
  void *hog[16] = {};
  for (void *&block : hog) block = heap_caps_malloc(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), MALLOC_CAP_SPIRAM);
  i2s.setPins(I2S_BCK, I2S_WS, I2S_DOUT, PWM_IN);
  const bool ok = i2s.begin(I2S_MODE_STD, 16000, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  for (void *block : hog) heap_caps_free(block);
  return ok;
}
static size_t i2sWrite(const void *data, size_t size) { return i2s.write((const uint8_t *)data, size); }
static size_t i2sRead(void *data, size_t size) { return i2s.readBytes((char *)data, size); }
static void i2sStop() { i2s.end(); }
#else
#include "driver/i2s.h"
static bool i2sStart() {
  i2s_config_t cfg = {};
  cfg.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX | I2S_MODE_RX);
  cfg.sample_rate = 16000;
  cfg.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
  cfg.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
  cfg.communication_format = I2S_COMM_FORMAT_STAND_I2S;
  cfg.dma_buf_count = 4;
  cfg.dma_buf_len = 160;
  i2s_pin_config_t pins = {};
  pins.mck_io_num = I2S_PIN_NO_CHANGE;
  pins.bck_io_num = I2S_BCK;
  pins.ws_io_num = I2S_WS;
  pins.data_out_num = I2S_DOUT;
  pins.data_in_num = PWM_IN;
  return i2s_driver_install(I2S_NUM_0, &cfg, 0, nullptr) == ESP_OK && i2s_set_pin(I2S_NUM_0, &pins) == ESP_OK;
}
static size_t i2sWrite(const void *data, size_t size) {
  size_t done = 0;
  i2s_write(I2S_NUM_0, data, size, &done, pdMS_TO_TICKS(1000));
  return done;
}
static size_t i2sRead(void *data, size_t size) {
  size_t done = 0;
  i2s_read(I2S_NUM_0, data, size, &done, pdMS_TO_TICKS(1000));
  return done;
}
static void i2sStop() { i2s_driver_uninstall(I2S_NUM_0); }
#endif

static void testI2s() {
  static uint16_t audio[640]; // 20 ms
  size_t sent = 0, right[2] = {0, 0}, got = 0;
  uint32_t us = 0;
  pinMode(PWM_OUT, OUTPUT);
  for (size_t i = 0; i < 640; i++) audio[i] = i % 2 ? 0x00FF : 0x8001; // esquerdo, direito
  if (i2sStart()) {
    for (int i = 0; i < 10; i++) i2sWrite(audio, sizeof audio); // enche os buffers da DMA
    Serial.println("[I2S] tocando"); // o analisador logico e' lido de fora enquanto o padrao toca (~400 ms)
    const int64_t t0 = esp_timer_get_time();
    for (int i = 0; i < 10; i++) sent += i2sWrite(audio, sizeof audio);
    us = esp_timer_get_time() - t0;
    for (int level = 1; level >= 0; level--) {
      digitalWrite(PWM_OUT, level);
      for (int i = 0; i < 8; i++) i2sRead(audio, sizeof audio); // o que a DMA ja' tinha
      got = i2sRead(audio, sizeof audio);
      for (size_t i = 0; i < got / 2; i++) right[level] += audio[i] == (level ? 0xFFFF : 0);
    }
    i2sStop();
  }
  report("i2s", sent == 10 * sizeof audio && us > 190000 && us < 210000 && right[0] == 640 && right[1] == 640,
         "%u bytes em %u us (200 ms de audio); DIN em 1: %u de 640 certas, em 0: %u", (unsigned)sent, us, (unsigned)right[1], (unsigned)right[0]);
}

// ADC continuo (o controlador digital com DMA): a mesma tensao que a leitura unica, na taxa pedida. O Arduino 3 tem
// analogContinuous(); no 2, o driver adc_digi do ESP-IDF 4.4. No ESP32 isso passa pelo I2S0 (o teste mcu_i2s_adc).
#if CONFIG_IDF_TARGET_ESP32S3
#if ESP_ARDUINO_VERSION_MAJOR >= 3
#include "esp32-hal-periman.h"
static volatile uint32_t adcFrames = 0;
static void ARDUINO_ISR_ATTR onAdcFrame() { adcFrames = adcFrames + 1; }
#else
#include "driver/adc.h"
#endif

static void testAdcContinuous() {
  const uint32_t hz = 20000;
  const int oneshot = analogRead(ADC_IN);
  int raw = -1;
  uint32_t samples = 0;
  int64_t us = 0;
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  const uint8_t pins[] = {ADC_IN};
  const uint32_t perFrame = 100;
  perimanClearPinBus(ADC_IN); // a leitura unica solta o ADC1: o Arduino 3 nao roda os dois modos juntos
  analogContinuousSetWidth(12);
  analogContinuousSetAtten(ADC_11db);
  if (analogContinuous(pins, 1, perFrame, hz, onAdcFrame) && analogContinuousStart()) {
    delay(20);
    const uint32_t f0 = adcFrames;
    const int64_t t0 = esp_timer_get_time();
    delay(100);
    samples = (adcFrames - f0) * perFrame;
    us = esp_timer_get_time() - t0;
    adc_continuous_data_t *result = nullptr;
    if (analogContinuousRead(&result, 100)) raw = result[0].avg_read_raw;
    analogContinuousStop();
  }
  analogContinuousDeinit();
#else
  adc_digi_init_config_t init = {};
  init.max_store_buf_size = 4096;
  init.conv_num_each_intr = 400;
  init.adc1_chan_mask = BIT(digitalPinToAnalogChannel(ADC_IN));
  adc_digi_pattern_config_t pattern = {};
  pattern.atten = ADC_ATTEN_DB_11;
  pattern.channel = digitalPinToAnalogChannel(ADC_IN);
  pattern.unit = 0;
  pattern.bit_width = SOC_ADC_DIGI_MAX_BITWIDTH;
  adc_digi_configuration_t cfg = {};
  cfg.pattern_num = 1;
  cfg.adc_pattern = &pattern;
  cfg.sample_freq_hz = hz;
  cfg.conv_mode = ADC_CONV_SINGLE_UNIT_1;
  cfg.format = ADC_DIGI_OUTPUT_FORMAT_TYPE2;
  static uint8_t buf[400];
  long sum = 0;
  if (adc_digi_initialize(&init) == ESP_OK && adc_digi_controller_configure(&cfg) == ESP_OK && adc_digi_start() == ESP_OK) {
    uint32_t got = 0;
    adc_digi_read_bytes(buf, sizeof buf, &got, 100); // o que ja' estava la'
    const int64_t t0 = esp_timer_get_time();
    while (esp_timer_get_time() - t0 < 100000) {
      if (adc_digi_read_bytes(buf, sizeof buf, &got, 100) != ESP_OK) break;
      for (uint32_t i = 0; i + 4 <= got; i += 4) {
        const adc_digi_output_data_t *d = (const adc_digi_output_data_t *)(buf + i);
        sum += d->type2.data;
        samples++;
      }
    }
    us = esp_timer_get_time() - t0;
    adc_digi_stop();
    raw = samples ? sum / (long)samples : -1;
  }
  adc_digi_deinitialize();
#endif
  const uint32_t rate = us > 0 ? (uint32_t)(samples * 1000000ull / us) : 0;
  report("adc_continuo", raw >= 0 && abs(raw - oneshot) <= 40 && rate > hz * 9 / 10 && rate < hz * 11 / 10,
         "leitura unica %d, continua %d; %u amostras em %u us = %u Hz (pedido %u)", oneshot, raw, samples, (uint32_t)us, rate, hz);
}
#endif

// A PSRAM octal de 8 MB da placa N8R8 (o firmware do S3 e' compilado com "OPI PSRAM"): o tamanho (o do heap, que
// guarda alguns KB para si) e 4 MB escritos e lidos de volta pelo cache.
static void testPsram() {
#if CONFIG_IDF_TARGET_ESP32S3
  const uint32_t size = ESP.getPsramSize();
  const size_t words = 1u << 20;
  uint32_t *p = psramFound() ? (uint32_t *)ps_malloc(words * 4) : nullptr;
  uint32_t wrong = 0, us = 0;
  if (p) {
    const int64_t t0 = esp_timer_get_time();
    for (size_t i = 0; i < words; i++) p[i] = i * 2654435761u;
    for (size_t i = 0; i < words; i++) wrong += p[i] != i * 2654435761u;
    us = esp_timer_get_time() - t0;
    free(p);
  }
  report("psram", size > (8u << 20) - (64u << 10) && p && !wrong, "%u bytes, 4 MB escritos e lidos em %u us, %u errados", size, us, wrong);
#endif
}

static void testSpi() {
  SPI.begin(SCK_PIN, MISO_PIN, MOSI_PIN, -1);
  SPI.beginTransaction(SPISettings(8000000, MSBFIRST, SPI_MODE0));
  const uint8_t one = SPI.transfer(0xA7);
  uint8_t out[64], in[64];
  for (int i = 0; i < 64; i++) out[i] = i * 29 + 3;
  SPI.transferBytes(out, in, sizeof(out));
  SPI.endTransaction();
  SPI.end();
  report("spi_arduino", one == 0xA7 && !memcmp(out, in, sizeof(out)), "byte %02x, bloco %s", one,
         memcmp(out, in, sizeof(out)) ? "diferente" : "igual");

  // O driver do ESP-IDF, com DMA e dois dispositivos: cada um com o seu CS, que volta pelo fio ao PWM_IN.
  spi_bus_config_t bus = {};
  bus.mosi_io_num = MOSI_PIN;
  bus.miso_io_num = MISO_PIN;
  bus.sclk_io_num = SCK_PIN;
  bus.quadwp_io_num = bus.quadhd_io_num = -1;
  bus.max_transfer_sz = 1024;
  const spi_host_device_t host = SPI2_HOST;
  bool ok = spi_bus_initialize(host, &bus, SPI_DMA_CH_AUTO) == ESP_OK;
  spi_device_handle_t device[2] = {};
  for (int i = 0; ok && i < 2; i++) {
    spi_device_interface_config_t conf = {};
    conf.clock_speed_hz = 4000000;
    conf.mode = i ? 3 : 0;
    conf.spics_io_num = i ? CS1_PIN : CS0_PIN;
    conf.queue_size = 1;
    ok = spi_bus_add_device(host, &conf, &device[i]) == ESP_OK;
  }
  uint8_t *tx = (uint8_t *)heap_caps_malloc(512, MALLOC_CAP_DMA), *rx = (uint8_t *)heap_caps_calloc(1, 512, MALLOC_CAP_DMA);
  for (int i = 0; i < 512; i++) tx[i] = (i * 73) ^ (i >> 3);
  for (int i = 0; ok && i < 2; i++) {
    spi_transaction_t t = {};
    t.length = 512 * 8;
    t.tx_buffer = tx;
    t.rx_buffer = rx;
    memset(rx, 0, 512);
    const int64_t start = esp_timer_get_time();
    const esp_err_t err = spi_device_transmit(device[i], &t);
    const uint32_t us = esp_timer_get_time() - start;
    int first = 0;
    while (first < 512 && tx[first] == rx[first]) first++;
    const bool same = first == 512;
    // 4096 bits a 4 MHz: 1024 us no fio, mais o driver
    report(i ? "spi_dma_cs1_modo3" : "spi_dma_cs0_modo0", err == ESP_OK && same && us >= 1024 && us < 1200,
           "%d de 512 bytes iguais (depois %02x em vez de %02x) em %u us", first, rx[first & 511], tx[first & 511], us);
  }
  if (!ok) report("spi_dma", false, "o driver nao iniciou");
  for (int i = 0; i < 2; i++) if (device[i]) spi_bus_remove_device(device[i]);
  spi_bus_free(host);
  heap_caps_free(tx);
  heap_caps_free(rx);
}

static void testI2c() {
  Wire.begin(SDA_PIN, SCL_PIN, 400000);
  int found = 0, address = 0;
  for (int a = 8; a < 120; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) {
      found++;
      address = a;
    }
  }
  report("i2c_varredura", found == 1 && address == 0x50, "%d dispositivo(s), o ultimo em 0x%02x", found, address);
  Wire.beginTransmission(0x50);
  Wire.write(0x00);
  Wire.write(0x10);
  for (int i = 0; i < 16; i++) Wire.write(i * 7 + 1);
  const int sent = Wire.endTransmission();
  Wire.beginTransmission(0x50);
  Wire.write(0x00);
  Wire.write(0x10);
  Wire.endTransmission(false); // repeated start
  const int count = Wire.requestFrom(0x50, 16);
  int wrong = 0;
  for (int i = 0; i < count; i++) if (Wire.read() != (uint8_t)(i * 7 + 1)) wrong++;
  report("i2c_ram", sent == 0 && count == 16 && wrong == 0, "escrita %d, leu %d, %d errados", sent, count, wrong);
  Wire.end();
}

static void testCpuClock() {
  bool ok = true;
  char detail[96] = "";
  for (const uint32_t mhz : {80u, 160u, 240u}) {
    setCpuFrequencyMhz(mhz);
    const int64_t us = esp_timer_get_time();
    const uint32_t cycles = ESP.getCycleCount();
    delayMicroseconds(2000);
    const uint32_t dt = esp_timer_get_time() - us, rate = (ESP.getCycleCount() - cycles) / dt;
    ok = ok && rate >= mhz - 2 && rate <= mhz + 1 && dt >= 2000 && dt < 2100;
    snprintf(detail + strlen(detail), sizeof(detail) - strlen(detail), "%u MHz conta %u; ", mhz, rate);
  }
  report("troca_de_clock", ok, "%s", detail);
}

static void testLightSleep() {
  Serial.flush();
  const int64_t start = esp_timer_get_time();
  // O ESP-IDF acorda antes para descontar o tempo de religar o cristal (perto de 1 ms no ESP32), que aqui nao existe.
  esp_sleep_enable_timer_wakeup(30000);
  const esp_err_t err = esp_light_sleep_start();
  const int us = esp_timer_get_time() - start;
  report("sono_leve", err == ESP_OK && esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TIMER && us >= 28000 && us < 36000,
         "30 ms dormindo = %d us, motivo %d", us, (int)esp_sleep_get_wakeup_cause());
}

static void deepSleepNow(uint32_t ms) {
  Serial.printf("[SONO] %u ms\n", ms);
  Serial.flush();
  esp_sleep_enable_timer_wakeup(ms * 1000ull);
  rtc_gpio_pullup_en((gpio_num_t)BUTTON); // solto, o botao nao acorda o chip
  rtc_gpio_pulldown_dis((gpio_num_t)BUTTON);
  esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);
  esp_sleep_enable_ext0_wakeup((gpio_num_t)BUTTON, 0);
  esp_deep_sleep_start();
}

void setup() {
  Serial.begin(115200);
  pinMode(LED, OUTPUT);
  if (bootMagic != 0x1A5EC51Au || esp_reset_reason() == ESP_RST_POWERON) {
    bootMagic = 0x1A5EC51Au;
    bootCount = 0;
  }
  bootCount++;
  Serial.printf("[BOOT] %u motivo=%d chip=%s nucleos=%d flash=%u\n", bootCount, esp_reset_reason(), ESP.getChipModel(),
                ESP.getChipCores(), ESP.getFlashChipSize());
  if (bootCount == 1) {
    testClock();
    testTimerInterrupt();
    testDualCore();
    testUart();
    testPwm();
    testPcnt();
    testRmt();
    testMcpwm();
    testTwai();
    testPulls();
    testTouch();
    testI2s();
    testAdc();
#if CONFIG_IDF_TARGET_ESP32S3
    testAdcContinuous();
#endif
    testPsram();
    testSpi();
    testI2c();
    testCpuClock();
    testLightSleep();
    Serial.println("[RESTART]");
    Serial.flush();
    esp_restart();
  }
  if (bootCount == 2) {
    report("reinicio", esp_reset_reason() == ESP_RST_SW, "boot %u, motivo %d", bootCount, esp_reset_reason());
    holdBeforeSleep();
    deepSleepNow(50);
  }
  if (bootCount == 3) {
    report("sono_profundo", esp_reset_reason() == ESP_RST_DEEPSLEEP && esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TIMER,
           "boot %u, motivo %d, acordado por %d", bootCount, esp_reset_reason(), (int)esp_sleep_get_wakeup_cause());
    holdAfterSleep();
    sleepUntilTouched();
  }
  rtc_gpio_deinit((gpio_num_t)FINGER);
  const int pad = esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TOUCHPAD ? (int)esp_sleep_get_touchpad_wakeup_status() : -1;
  report("acorda_toque", bootCount == 4 && esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TOUCHPAD &&
         pad == digitalPinToTouchChannel(TOUCH_PAD), "boot %u, acordado por %d, pad %d", bootCount,
         (int)esp_sleep_get_wakeup_cause(), pad);
  pinMode(BUTTON, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(BUTTON), onButton, FALLING);
#ifdef HAS_USB_CDC
  USBSerial.begin();
#if !ARDUINO_USB_MODE
  USB.begin();
  while (!USBSerial) delay(1); // o computador enumera o dispositivo e abre a porta
#endif
  USBSerial.println("[USB] ola pelo USB");
#endif
  Serial.println("[PRONTO]");
}

// Depois dos testes: pisca o LED e responde em maiusculas ao que chega na UART0; a cada volta diz quantas vezes o
// botao foi apertado.
void loop() {
  static uint32_t last = 0, shown = 0;
  while (Serial.available()) {
    const int c = Serial.read();
    Serial.write(toupper(c));
  }
#ifdef HAS_USB_CDC
  while (USBSerial.available()) USBSerial.write(toupper(USBSerial.read()));
#endif
  if (millis() - last >= 50) {
    last += 50;
    digitalWrite(LED, !digitalRead(LED));
  }
  if (presses != shown) {
    shown = presses;
    Serial.printf("[BOTAO] %u\n", shown);
  }
}
