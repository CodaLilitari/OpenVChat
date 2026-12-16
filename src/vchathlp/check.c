/* Self-check for the vchathlp drop-in, against bytes the original DLL made.
 *
 * ORIGINAL below was produced by the real vchathlp.dll export #4 (run in
 * tools/vchathlp_emu.py) with GetTickCount() = 1 and password "pw"; it is
 * the same fixture python/tests/test_formats.py checks vwp.py against.
 * Build and run via build.bat; exit code is the number of failures.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

int32_t __cdecl VchExport1(const uint8_t *, uint32_t, uint16_t *);
uint32_t __cdecl VchExport2(const char *, int32_t);
int32_t __cdecl VchExport3(const uint8_t *, uint32_t, uint8_t *, uint32_t *, uint16_t *);
int32_t __cdecl VchExport4(const uint8_t *, uint32_t, const char *, uint8_t *, uint32_t *);
int32_t __cdecl VchExport5(const char *, const char *);
int32_t __cdecl VchExport6(uint8_t *, uint32_t, int32_t *, uint16_t *);
void VchathlpKeyFromTick(uint32_t, uint8_t[5]);
int32_t VchathlpEncodeWithKey(const uint8_t *, uint32_t, const char *, const uint8_t *,
                              uint8_t *, uint32_t *);

static int failures = 0;
static void expect(const char *what, int ok)
{
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        failures++;
}

static const char PAYLOAD[] = "OpenVChat test payload: not a real PNG.";
static const uint8_t ORIGINAL[] = {
    0x01, 0xb7, 0xa1, 0x53, 0x59, 0xf2, 0x4e, 0xaa, 0xb2, 0x2a, 0xb4, 0xef,
    0x55, 0x78, 0x61, 0x60, 0x69, 0xa9, 0x64, 0x29, 0x7a, 0x4a, 0x4f, 0xb1,
    0x3a, 0x3b, 0x49, 0x38, 0x8a, 0x48, 0xb5, 0x19, 0x48, 0xe3, 0x2e, 0x16,
    0xca, 0x3f, 0x0d, 0x15, 0xb8, 0x5e, 0x39, 0xdd, 0xb6, 0x47, 0x4a, 0xaa,
    0x0c
};

int main(void)
{
    uint16_t sig = 0;
    int32_t out_len = 0;
    uint32_t size;
    uint8_t buf[512], out[512], key[5];
    FILE *f;
    const char *tmp = "vchathlp_check_avatar.vwp";

    expect("#1 signature of the original is 0x19DE",
           VchExport1(ORIGINAL, (uint32_t)sizeof ORIGINAL, &sig) == 0 && sig == 0x19DE);
    expect("#1 rejects a short buffer",
           VchExport1(ORIGINAL, 7, &sig) == (int32_t)0x80070057u);

    memcpy(buf, ORIGINAL, sizeof ORIGINAL);
    expect("#6 decodes the original in place",
           VchExport6(buf, (uint32_t)sizeof ORIGINAL, &out_len, &sig) == 0 &&
           sig == 0x19DE && out_len == (int32_t)strlen(PAYLOAD) &&
           memcmp(buf, PAYLOAD, (size_t)out_len) == 0);

    size = 0;
    expect("#3 size query, then decode",
           VchExport3(ORIGINAL, (uint32_t)sizeof ORIGINAL, NULL, &size, &sig) == 0 &&
           size == (uint32_t)strlen(PAYLOAD) &&
           VchExport3(ORIGINAL, (uint32_t)sizeof ORIGINAL, out, &size, &sig) == 0 &&
           sig == 0x19DE && memcmp(out, PAYLOAD, size) == 0);
    size = 4;
    expect("#3 small buffer reports the needed size",
           VchExport3(ORIGINAL, (uint32_t)sizeof ORIGINAL, out, &size, &sig) ==
               (int32_t)0x83E90001u && size == (uint32_t)strlen(PAYLOAD));

    VchathlpKeyFromTick(1, key);
    expect("key from tick 1 follows MSVC rand",
           key[0] == 42 && key[1] == 180 && key[2] == 239 && key[3] == 85 && key[4] == 120);
    size = (uint32_t)sizeof out;
    expect("encode with the tick-1 key reproduces the original byte for byte",
           VchathlpEncodeWithKey((const uint8_t *)PAYLOAD, (uint32_t)strlen(PAYLOAD),
                                 "pw", key, out, &size) == 0 &&
           size == (uint32_t)sizeof ORIGINAL && memcmp(out, ORIGINAL, size) == 0);

    size = 0;
    expect("#4 size query, encode, #6 round trip",
           VchExport4((const uint8_t *)PAYLOAD, (uint32_t)strlen(PAYLOAD), "secret",
                      NULL, &size) == 0 &&
           size == (uint32_t)strlen(PAYLOAD) + 1 + 7 + 6 &&
           VchExport4((const uint8_t *)PAYLOAD, (uint32_t)strlen(PAYLOAD), "secret",
                      out, &size) == 0 &&
           VchExport6(out, size, &out_len, &sig) == 0 &&
           out_len == (int32_t)strlen(PAYLOAD) && memcmp(out, PAYLOAD, (size_t)out_len) == 0);
    expect("#4 rejects an overlong password",
           VchExport4((const uint8_t *)PAYLOAD, 4,
                      "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx",
                      out, &size) == (int32_t)0x80070057u);

    f = NULL;
    (void)fopen_s(&f, tmp, "wb");
    if (f) {
        fwrite(ORIGINAL, 1, sizeof ORIGINAL, f);
        fclose(f);
    }
    expect("#2 file signature is 0x19DE, 0 with the flag clear",
           f && VchExport2(tmp, 1) == 0x19DE && VchExport2(tmp, 0) == 0);
    expect("#5 accepts pw, rejects wrong, errors on a missing file",
           VchExport5(tmp, "pw") == 0 && VchExport5(tmp, "wrong") == 1 &&
           VchExport5("vchathlp_check_missing.vwp", "pw") == (int32_t)0x83E90002u);
    remove(tmp);

    memcpy(buf, ORIGINAL, sizeof ORIGINAL);
    buf[0] = 0x02;
    expect("#6 rejects a bad magic byte",
           VchExport6(buf, (uint32_t)sizeof ORIGINAL, &out_len, &sig) ==
               (int32_t)0x80070057u);

    printf(failures ? "%d FAILURES\n" : "ALL PASS\n", failures);
    return failures;
}
