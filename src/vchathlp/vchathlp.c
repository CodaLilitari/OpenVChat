/* OpenVChat drop-in replacement for Microsoft V-Chat 2.0's vchathlp.dll.
 *
 * The original is the private-avatar (.vwp) codec: six __cdecl exports by
 * ordinal only. This file reimplements them in plain C from the format in
 * docs/formats.md (python/vchatfmt/vwp.py, emulator-checked against the
 * original in tools/vchathlp_emu.py) and the Ghidra reading in
 * docs/binary-notes.md. No MFC: callers import by ordinal, so nothing here
 * needs the original's extension-DLL frame.
 *
 * Error values are the original's HRESULTs: 0 on success, E_INVALIDARG
 * (0x80070057) for bad arguments, 0x83E90001 when an output buffer is too
 * small (the needed size is still stored), 0x83E90002/03/04 for file-open,
 * not-a-private-avatar and damaged-block failures in export #5.
 *
 * Two deliberate hardenings over the original, neither observable on
 * well-formed input: export #4 rejects images too small for the layout
 * (the original reads past the end), and no file handle is leaked when
 * export #2 is called with its flag clear.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#ifdef _WIN32
#include <windows.h>
#endif

#define VWP_MAGIC 0x01
#define VWP_KEY_LENGTH 5
#define VWP_MAX_PASSWORD 64
#define LCG_SEED 0x45A353BAu
#define LCG_MULTIPLIER 0x41C64E6Du
#define LCG_INCREMENT 0x3039u

#define HR_OK 0
#define HR_INVALIDARG ((int32_t)0x80070057u)
#define HR_TOO_SMALL ((int32_t)0x83E90001u)
#define HR_OPEN_FAILED ((int32_t)0x83E90002u)
#define HR_NOT_PRIVATE ((int32_t)0x83E90003u)
#define HR_DAMAGED ((int32_t)0x83E90004u)

/* ---- the keystream (vchathlp FUN_12001d40 seeding, FUN_12001d80 stepping) ---- */

typedef struct { uint32_t state; } vwp_stream;

static uint32_t vwp_step(uint32_t state)
{
    return state * LCG_MULTIPLIER + LCG_INCREMENT;
}

static void vwp_seed(vwp_stream *s, const uint8_t *seed, size_t length)
{
    /* The original takes a C string: seeding stops at the first NUL. */
    uint32_t state = LCG_SEED;
    size_t i;
    for (i = 0; i < length && seed[i] != 0; i++) {
        state += (uint32_t)(int32_t)(int8_t)seed[i];
        state = (state << 7) | (state >> 25);
    }
    s->state = vwp_step(state); /* one step is thrown away */
}

static uint8_t vwp_byte(vwp_stream *s)
{
    s->state = vwp_step(s->state);
    return (uint8_t)(s->state & 0xFF);
}

static void vwp_xor(vwp_stream *s, const uint8_t *in, uint8_t *out, size_t length)
{
    size_t i;
    for (i = 0; i < length; i++)
        out[i] = (uint8_t)(in[i] ^ vwp_byte(s));
}

/* FUN_12001d00: two bytes skipped, then high, then low. */
static uint16_t vwp_key_signature(const uint8_t key[VWP_KEY_LENGTH])
{
    vwp_stream s;
    uint8_t high;
    vwp_seed(&s, key, VWP_KEY_LENGTH);
    (void)vwp_byte(&s);
    (void)vwp_byte(&s);
    high = vwp_byte(&s);
    return (uint16_t)(((uint16_t)high << 8) | vwp_byte(&s));
}

/* ---- the .vwp key block (FUN_12001950; layout in docs/formats.md) ---- */

typedef struct {
    uint32_t where; /* offset of the key block: total length / 5 */
    uint8_t key[VWP_KEY_LENGTH];
    uint8_t password[VWP_MAX_PASSWORD];
    uint32_t password_length;
} vwp_header;

static int32_t vwp_parse(const uint8_t *data, uint32_t length, vwp_header *out)
{
    vwp_stream s;
    uint16_t encoded;
    if (!data || length < 8 || data[0] != VWP_MAGIC)
        return HR_INVALIDARG;
    out->where = length / 5;
    if (out->where + VWP_KEY_LENGTH + 2 > length)
        return HR_DAMAGED;
    memcpy(out->key, data + out->where, VWP_KEY_LENGTH);
    if (memchr(out->key, 0, VWP_KEY_LENGTH))
        return HR_DAMAGED;
    vwp_seed(&s, out->key, VWP_KEY_LENGTH);
    encoded = (uint16_t)(data[out->where + 5] ^ vwp_byte(&s));
    encoded |= (uint16_t)((data[out->where + 6] ^ vwp_byte(&s)) << 8);
    out->password_length = encoded;
    if (encoded > VWP_MAX_PASSWORD || out->where + 7u + encoded > length)
        return HR_DAMAGED;
    vwp_xor(&s, data + out->where + 7, out->password, encoded);
    return HR_OK;
}

static uint32_t vwp_png_length(uint32_t length, const vwp_header *h)
{
    return length - 8u - h->password_length;
}

/* The image stream is seeded with the password followed by the key's last byte. */
static void vwp_image_stream(vwp_stream *s, const vwp_header *h)
{
    uint8_t seed[VWP_MAX_PASSWORD + 1];
    memcpy(seed, h->password, h->password_length);
    seed[h->password_length] = h->key[VWP_KEY_LENGTH - 1];
    vwp_seed(s, seed, h->password_length + 1);
}

/* ---- exports (ordinals in vchathlp.def) ---- */

/* #1: the 16-bit signature of a buffer. No magic check in the original. */
int32_t __cdecl VchExport1(const uint8_t *data, uint32_t length, uint16_t *signature)
{
    if (!data || length < 8 || !signature)
        return HR_INVALIDARG;
    *signature = vwp_key_signature(data + length / 5);
    return HR_OK;
}

/* #2: the 16-bit signature of a file; 0 on any failure or a clear flag. */
uint32_t __cdecl VchExport2(const char *path, int32_t flag)
{
    FILE *f;
    long size;
    uint8_t key[VWP_KEY_LENGTH];
    if (!path || !flag)
        return 0;
    if (fopen_s(&f, path, "rb") != 0 || !f)
        return 0;
    if (fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < 0 ||
        fseek(f, size / 5, SEEK_SET) != 0 ||
        fread(key, 1, VWP_KEY_LENGTH, f) != VWP_KEY_LENGTH) {
        fclose(f);
        return 0;
    }
    fclose(f);
    return vwp_key_signature(key);
}

/* #6: decode in place; the PNG ends up at the buffer's start. */
int32_t __cdecl VchExport6(uint8_t *data, uint32_t length, int32_t *out_length,
                           uint16_t *signature)
{
    vwp_header h;
    vwp_stream s;
    int32_t hr;
    if (!data || length < 8 || !out_length || !signature)
        return HR_INVALIDARG;
    hr = vwp_parse(data, length, &h);
    if (hr)
        return hr;
    *signature = vwp_key_signature(h.key);
    vwp_image_stream(&s, &h);
    vwp_xor(&s, data + 1, data, h.where - 1);
    vwp_xor(&s, data + h.where + 7 + h.password_length, data + (h.where - 1),
            length - (h.where + 7 + h.password_length));
    *out_length = (int32_t)vwp_png_length(length, &h);
    return HR_OK;
}

/* #3: decode into a new buffer (NULL out queries the size). */
int32_t __cdecl VchExport3(const uint8_t *data, uint32_t length, uint8_t *out,
                           uint32_t *out_size, uint16_t *signature)
{
    vwp_header h;
    vwp_stream s;
    int32_t hr;
    uint32_t needed;
    if (!data || length < 8 || !out_size || !signature)
        return HR_INVALIDARG;
    hr = vwp_parse(data, length, &h);
    if (hr)
        return hr;
    needed = vwp_png_length(length, &h);
    if (!out) {
        *out_size = needed;
        return HR_OK;
    }
    if (*out_size < needed) {
        *out_size = needed;
        return HR_TOO_SMALL;
    }
    *signature = vwp_key_signature(h.key);
    vwp_image_stream(&s, &h);
    vwp_xor(&s, data + 1, out, h.where - 1);
    vwp_xor(&s, data + h.where + 7 + h.password_length, out + (h.where - 1),
            length - (h.where + 7 + h.password_length));
    *out_size = needed;
    return HR_OK;
}

/* The key export #4 draws: srand(GetTickCount()) then rand() % 254 + 1,
 * with the MSVC CRT rand(). Not exported; check.c uses it for goldens. */
void VchathlpKeyFromTick(uint32_t tick, uint8_t key[VWP_KEY_LENGTH])
{
    uint32_t state = tick;
    int i;
    for (i = 0; i < VWP_KEY_LENGTH; i++) {
        state = state * 214013u + 2531011u;
        key[i] = (uint8_t)(((state >> 16) & 0x7FFF) % 254 + 1);
    }
}

static uint32_t vwp_tick(void)
{
#ifdef _WIN32
    return (uint32_t)GetTickCount();
#else
    return 0;
#endif
}

/* Export #4 with the key supplied (check.c); VchExport4 draws it from the tick. */
int32_t VchathlpEncodeWithKey(const uint8_t *png, uint32_t length, const char *password,
                              const uint8_t key[VWP_KEY_LENGTH], uint8_t *out,
                              uint32_t *out_size)
{
    vwp_stream s;
    vwp_header h;
    uint8_t block[VWP_KEY_LENGTH + 2 + VWP_MAX_PASSWORD];
    uint32_t pw_length, needed, where;
    if (!password || !out_size || (!png && length))
        return HR_INVALIDARG;
    pw_length = (uint32_t)strlen(password);
    if (pw_length == 0 || pw_length > VWP_MAX_PASSWORD)
        return HR_INVALIDARG;
    needed = length + 1 + VWP_KEY_LENGTH + 2 + pw_length;
    if (!out) {
        *out_size = needed;
        return HR_OK;
    }
    if (*out_size < needed) {
        *out_size = needed;
        return HR_TOO_SMALL;
    }
    where = needed / 5;
    if (where - 1 > length)
        return HR_INVALIDARG; /* the original reads past the image here */
    memcpy(block, key, VWP_KEY_LENGTH);
    block[VWP_KEY_LENGTH] = (uint8_t)(pw_length & 0xFF);
    block[VWP_KEY_LENGTH + 1] = (uint8_t)(pw_length >> 8);
    memcpy(block + VWP_KEY_LENGTH + 2, password, pw_length);
    vwp_seed(&s, key, VWP_KEY_LENGTH);
    vwp_xor(&s, block + VWP_KEY_LENGTH, block + VWP_KEY_LENGTH, 2 + pw_length);
    h.where = where;
    memcpy(h.key, key, VWP_KEY_LENGTH);
    memcpy(h.password, password, pw_length);
    h.password_length = pw_length;
    out[0] = VWP_MAGIC;
    vwp_image_stream(&s, &h);
    vwp_xor(&s, png, out + 1, where - 1);
    memcpy(out + where, block, VWP_KEY_LENGTH + 2 + pw_length);
    vwp_xor(&s, png + (where - 1), out + where + VWP_KEY_LENGTH + 2 + pw_length,
            length - (where - 1));
    *out_size = needed;
    return HR_OK;
}

/* #4: encode a buffer with a password (NULL out queries the size). */
int32_t __cdecl VchExport4(const uint8_t *png, uint32_t length, const char *password,
                           uint8_t *out, uint32_t *out_size)
{
    uint8_t key[VWP_KEY_LENGTH];
    if (!out)
        return VchathlpEncodeWithKey(png, length, password,
                                     (const uint8_t *)"\x01\x01\x01\x01\x01", NULL, out_size);
    VchathlpKeyFromTick(vwp_tick(), key);
    return VchathlpEncodeWithKey(png, length, password, key, out, out_size);
}

/* #5: does a file's password match? 0 = yes, 1 = no, negative = error. */
int32_t __cdecl VchExport5(const char *path, const char *password)
{
    FILE *f;
    long size;
    uint8_t *data;
    vwp_header h;
    int32_t hr;
    if (!path || !*path || !password || !*password)
        return HR_INVALIDARG;
    if (fopen_s(&f, path, "rb") != 0 || !f)
        return HR_OPEN_FAILED;
    if (fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < 0 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return HR_NOT_PRIVATE;
    }
    data = (uint8_t *)malloc(size > 0 ? (size_t)size : 1);
    if (!data) {
        fclose(f);
        return HR_NOT_PRIVATE;
    }
    if (size > 0 && fread(data, 1, (size_t)size, f) != (size_t)size) {
        free(data);
        fclose(f);
        return HR_NOT_PRIVATE;
    }
    fclose(f);
    if (size < 8 || data[0] != VWP_MAGIC) {
        free(data);
        return HR_NOT_PRIVATE;
    }
    hr = vwp_parse(data, (uint32_t)size, &h);
    free(data);
    if (hr == HR_INVALIDARG)
        return HR_NOT_PRIVATE;
    if (hr)
        return hr;
    return (strlen(password) == h.password_length &&
            memcmp(password, h.password, h.password_length) == 0) ? 0 : 1;
}

#ifdef VCHATHLP_DLL
BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
    (void)instance;
    (void)reason;
    (void)reserved;
    return TRUE;
}
#endif


