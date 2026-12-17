/* Ponto flutuante de precisão simples (a FPU do Cortex-M4F): um filtro biquad sobre 4.096 amostras, uma raiz e uma divisão
 * por amostra. Uma linha [V] a cada passada, em centésimos de ciclo por amostra. */
#include "selftest.h"
static float in[4096], out[4096];
int main(void)
{
    cycles_init(); clock_168mhz(); tick_init(); console_init();
    for (int i = 0; i < 4096; i++) in[i] = (float)((i * 37) % 255) / 127.0f - 1.0f;
    const float b0 = 0.0675f, b1 = 0.1349f, b2 = 0.0675f, a1 = -1.1430f, a2 = 0.4128f;
    say("[BENCH] fp");
    for (;;) {
        const uint32_t start = cycles_now();
        float x1 = 0, x2 = 0, y1 = 0, y2 = 0, acc = 0;
        for (int i = 0; i < 4096; i++) {
            const float x = in[i], y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
            x2 = x1; x1 = x; y2 = y1; y1 = y;
            out[i] = y;
            acc += __builtin_sqrtf(y * y + 1.0f) / (1.0f + (float)(i & 7));
        }
        say("[V] %lu %d", (cycles_now() - start) / 41u, (int)acc); /* centésimos de ciclo por amostra */
    }
}
