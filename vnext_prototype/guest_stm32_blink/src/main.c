/* Pisca o PB0 (500 ms aceso, 500 ms apagado): o firmware do teste "Depurar com GDB" do STM32
 * (extension/test/e2e/run-gdb-debug-e2e.cjs), com o mesmo roteiro do guest_blink_gpio13 do ESP32. */
#include "blink.h"

int main(void)
{
    pinMode(LED);
    for (;;) {
        digitalWrite(LED, HIGH);
        delay(500);
        digitalWrite(LED, LOW);
        delay(500);
    }
}
