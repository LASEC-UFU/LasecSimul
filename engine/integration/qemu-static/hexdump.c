/* Independent diagnostic formatting. SPDX-License-Identifier: GPL-3.0-or-later */
#include "qemu/osdep.h"
#include "qemu/cutils.h"

GString *qemu_hexdump_line(GString *output, const void *data, size_t count,
                         size_t unit, size_t block)
{
    static const char digits[] = "0123456789abcdef";
    const unsigned char *bytes = data;
    if (!output) output = g_string_new(NULL);
    for (size_t position = 0; position < count; ++position) {
        char fragment[4];
        size_t length = 0;
        if (position) {
            if (unit && position % unit == 0) fragment[length++] = ' ';
            if (block && position % block == 0) fragment[length++] = ' ';
        }
        fragment[length++] = digits[bytes[position] >> 4];
        fragment[length++] = digits[bytes[position] & 15];
        g_string_append_len(output, fragment, length);
    }
    return output;
}

void qemu_hexdump(FILE *file, const char *prefix, const void *data, size_t count)
{
    const unsigned char *bytes = data;
    size_t offset = 0;
    while (offset < count) {
        size_t width = MIN(count - offset, (size_t)16);
        GString *hex = qemu_hexdump_line(NULL, bytes + offset, width, 1, 4);
        char ascii[17];
        for (size_t i = 0; i < width; ++i) {
            unsigned char c = bytes[offset + i];
            ascii[i] = c >= 32 && c <= 126 ? c : '.';
        }
        ascii[width] = 0;
        fprintf(file, "%s: %04zx: %-36s %s\n", prefix, offset, hex->str, ascii);
        g_string_free(hex, true);
        offset += width;
    }
}
