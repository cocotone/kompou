// For each code point >= U+0080 (BMP), print "U+XXXX hexbytes" when iconv converts it to the
// code page and back to the same code point (the same round-trip rule as msi-probe codepage).
#include <iconv.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
int main(int argc, char** argv) {
    iconv_t to = iconv_open(argv[1], "UTF-32LE"), from = iconv_open("UTF-32LE", argv[1]);
    if (to == (iconv_t)-1 || from == (iconv_t)-1) { printf("iconv_open failed for %s\n", argv[1]); return 1; }
    for (uint32_t u = 0x80; u <= 0xFFFF; ++u) {
        if (u >= 0xD800 && u <= 0xDFFF) continue;
        char in[4] = {(char)u, (char)(u >> 8), 0, 0}, out[16], back[16];
        char *ip = in, *op = out; size_t il = 4, ol = sizeof out;
        iconv(to, NULL, NULL, NULL, NULL);
        if (iconv(to, &ip, &il, &op, &ol) == (size_t)-1) continue;
        size_t n = sizeof out - ol;
        char *bp = out, *rp = back; size_t bl = n, rl = sizeof back;
        iconv(from, NULL, NULL, NULL, NULL);
        if (iconv(from, &bp, &bl, &rp, &rl) == (size_t)-1 || sizeof back - rl != 4) continue;
        uint32_t r = (uint8_t)back[0] | (uint8_t)back[1] << 8 | (uint8_t)back[2] << 16 | (uint32_t)(uint8_t)back[3] << 24;
        if (r != u) continue;
        printf("U+%04X ", u);
        for (size_t i = 0; i < n; ++i) printf("%02x", (uint8_t)out[i]);
        printf("\n");
    }
    return 0;
}
