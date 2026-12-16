/* Self-check for the vchcomp (zlib 1.0.4) drop-in.
 *
 * Known values cross-checked against Python's zlib (a different, modern
 * implementation): adler32/crc32 of "hello", and a level-6 stream Python
 * produced, which this 1998 inflate must still decode - and the reverse,
 * this deflate's output printed for tools/vchcomp_check.py to inflate.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "zlib.h"

static int failures = 0;
static void expect(const char *what, int ok)
{
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        failures++;
}

int __cdecl main(void) /* __cdecl even under /Gz: the CRT expects it */
{
    static const uint8_t python_stream[] = {
        0x78, 0x9c, 0xcb, 0x48, 0xcd, 0xc9, 0xc9, 0x57, 0xc8, 0x40,
        0x90, 0x00, 0x3a, 0x2e, 0x06, 0x7d
    };
    const char *hello = "hello hello hello";
    uLong bound, out_len;
    Bytef out[256], back[256];
    unsigned i;

    expect("zlibVersion is 1.0.4", strcmp(zlibVersion(), "1.0.4") == 0);
    expect("adler32(hello)", adler32(1L, (const Bytef *)"hello", 5) == 0x062C0215uL);
    expect("crc32(hello)", crc32(0L, (const Bytef *)"hello", 5) == 0x3610A686uL);

    bound = (uLong)sizeof out;
    expect("compress then uncompress round trip",
           compress(out, &bound, (const Bytef *)hello, (uLong)strlen(hello)) == Z_OK &&
           (out_len = (uLong)sizeof back,
            uncompress(back, &out_len, out, bound) == Z_OK) &&
           out_len == (uLong)strlen(hello) && memcmp(back, hello, (size_t)out_len) == 0);
    printf("STREAM ");
    for (i = 0; i < bound; i++)
        printf("%02x", out[i]);
    printf("\n");

    out_len = (uLong)sizeof back;
    expect("inflates a stream from modern Python zlib",
           uncompress(back, &out_len, python_stream, (uLong)sizeof python_stream) == Z_OK &&
           out_len == (uLong)strlen(hello) && memcmp(back, hello, (size_t)out_len) == 0);

    printf(failures ? "%d FAILURES\n" : "ALL PASS\n", failures);
    return failures;
}
