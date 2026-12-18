/* Diagnostic output contract against a positional reference model.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/cutils.h"
static unsigned checks;
#define CHECK(x) do { ++checks; if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); abort(); } } while (0)
int main(void)
{
    unsigned char data[513];
    for (unsigned i = 0; i < sizeof(data); ++i) data[i] = (unsigned char)(i * 29 + 7);
    for (size_t length = 0; length <= sizeof(data); ++length)
    for (unsigned unit = 0; unit <= 17; ++unit)
    for (unsigned block = 0; block <= 17; ++block) {
        GString *expected = g_string_new("prefix:");
        for (size_t i = 0; i < length; ++i) {
            if (i && unit && i % unit == 0) g_string_append_c(expected, ' ');
            if (i && block && i % block == 0) g_string_append_c(expected, ' ');
            g_string_append_printf(expected, "%02x", (unsigned)data[i]);
        }
        GString *actual = g_string_new("prefix:");
        CHECK(qemu_hexdump_line(actual, data, length, unit, block) == actual);
        CHECK(actual->len == expected->len && !memcmp(actual->str, expected->str, actual->len + 1));
        GString *allocated = qemu_hexdump_line(NULL, data, length, unit, block);
        CHECK(!strcmp(allocated->str, expected->str + 7));
        g_string_free(allocated, true); g_string_free(actual, true); g_string_free(expected, true);
    }
    for (size_t length = 0; length <= sizeof(data); ++length) {
        FILE *file = tmpfile(); CHECK(file != NULL);
        qemu_hexdump(file, "probe", data, length);
        CHECK(fflush(file) == 0);
        long size = ftell(file); CHECK(size >= 0);
        rewind(file);
        char *actual = g_malloc(size + 1);
        CHECK(fread(actual, 1, size, file) == (size_t)size); actual[size] = 0;
        GString *expected = g_string_new(NULL);
        for (size_t offset = 0; offset < length; offset += 16) {
            size_t width = MIN((size_t)16, length - offset);
            GString *row = g_string_new(NULL);
            char ascii[17];
            for (size_t i = 0; i < width; ++i) {
                if (i) g_string_append(row, i % 4 == 0 ? "  " : " ");
                unsigned c = data[offset + i];
                g_string_append_printf(row, "%02x", c);
                ascii[i] = c >= 32 && c <= 126 ? (char)c : '.';
            }
            ascii[width] = 0;
            g_string_append_printf(expected, "probe: %04zx: %-36s %s\n", offset, row->str, ascii);
            g_string_free(row, true);
        }
        CHECK(!strcmp(actual, expected->str));
        g_free(actual); g_string_free(expected, true); fclose(file);
    }
    printf("hexdump: %u checks passed\n", checks);
    return 0;
}
