/* Self-check for the vchpng (libpng 0.95) drop-in.
 *
 * Reads a known 2x2 paletted PNG (made with modern Python zlib) through the
 * same calls vcgfx20.dll makes - create_read_struct, set_read_fn,
 * set_sig_bytes, read_info, get_IHDR, get_PLTE, read_image, read_end -
 * then writes it back out and re-reads it. Pixel and palette values are
 * the goldens; compressed bytes are not compared.
 */
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "png.h"

static int failures = 0;
static void expect(const char *what, int ok)
{
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        failures++;
}

static const uint8_t GOLDEN[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
    0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02,
    0x08, 0x03, 0x00, 0x00, 0x00, 0x45, 0x68, 0xfd, 0x16, 0x00, 0x00, 0x00,
    0x0c, 0x50, 0x4c, 0x54, 0x45, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00,
    0x00, 0xff, 0xff, 0xff, 0x00, 0xd6, 0x02, 0x8f, 0x7b, 0x00, 0x00, 0x00,
    0x0e, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0x60, 0x60, 0x64, 0x60,
    0x62, 0x06, 0x00, 0x00, 0x11, 0x00, 0x07, 0x9e, 0xa2, 0x2a, 0x12, 0x00,
    0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82
};

typedef struct { const uint8_t *next; size_t left; } mem_reader;
typedef struct { uint8_t *next; size_t space; size_t written; } mem_writer;

static void read_memory(png_structp png_ptr, png_bytep data, png_size_t length)
{
    mem_reader *r = (mem_reader *)png_get_io_ptr(png_ptr);
    if (length > r->left)
        png_error(png_ptr, "read past end");
    memcpy(data, r->next, length);
    r->next += length;
    r->left -= length;
}

static void write_memory(png_structp png_ptr, png_bytep data, png_size_t length)
{
    mem_writer *w = (mem_writer *)png_get_io_ptr(png_ptr);
    if (length > w->space)
        png_error(png_ptr, "write past end");
    memcpy(w->next, data, length);
    w->next += length;
    w->space -= length;
    w->written += length;
}

static void flush_nothing(png_structp png_ptr) { (void)png_ptr; }

/* Reads data[0..length) into rows (4 bytes) + palette; returns 1 on success. */
static int read_png(const uint8_t *data, size_t length, uint8_t rows[4],
                    png_colorp *palette, int *num_palette,
                    png_uint_32 *width, png_uint_32 *height)
{
    png_structp png_ptr;
    png_infop info_ptr;
    mem_reader r;
    png_bytep row_ptrs[2];
    uint8_t storage[4];
    int bit_depth = 0, color_type = 0;

    if (!png_check_sig((png_bytep)data, 8))
        return 0;
    png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png_ptr)
        return 0;
    info_ptr = png_create_info_struct(png_ptr);
    if (!info_ptr) {
        png_destroy_read_struct(&png_ptr, (png_infopp)NULL, (png_infopp)NULL);
        return 0;
    }
    if (setjmp(png_ptr->jmpbuf)) {
        png_destroy_read_struct(&png_ptr, &info_ptr, (png_infopp)NULL);
        return 0;
    }
    r.next = data;
    r.left = length;
    png_set_read_fn(png_ptr, &r, read_memory);
    png_set_sig_bytes(png_ptr, 0);
    png_read_info(png_ptr, info_ptr);
    png_get_IHDR(png_ptr, info_ptr, width, height, &bit_depth, &color_type,
                 NULL, NULL, NULL);
    if (*width != 2 || *height != 2 || bit_depth != 8 || color_type != 3)
        return 0;
    if (!png_get_PLTE(png_ptr, info_ptr, palette, num_palette))
        return 0;
    row_ptrs[0] = storage;
    row_ptrs[1] = storage + 2;
    png_read_image(png_ptr, row_ptrs);
    png_read_end(png_ptr, info_ptr);
    memcpy(rows, storage, 4);
    png_destroy_read_struct(&png_ptr, &info_ptr, (png_infopp)NULL);
    return 1;
}

int __cdecl main(void)
{
    uint8_t rows[4] = {0, 0, 0, 0};
    png_colorp palette = NULL;
    int num_palette = 0;
    png_uint_32 width = 0, height = 0;
    uint8_t written[512];
    png_structp png_ptr;
    png_infop info_ptr;
    mem_writer w;
    png_color palette_out[4] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 0}};
    png_bytep rows_out[2];
    uint8_t pixels[4] = {0, 1, 2, 3};
    uint8_t rows2[4] = {0, 0, 0, 0};
    png_colorp palette2 = NULL;
    int num2 = 0;
    png_uint_32 w2 = 0, h2 = 0;

    expect("png_sig_cmp accepts the golden, rejects junk",
           png_sig_cmp((png_bytep)GOLDEN, 0, 8) == 0 &&
           png_sig_cmp((png_bytep)"notapng!", 0, 8) != 0);
    expect("reads the golden 2x2 paletted PNG (vcgfx's call sequence)",
           read_png(GOLDEN, sizeof GOLDEN, rows, &palette, &num_palette, &width, &height) &&
           rows[0] == 0 && rows[1] == 1 && rows[2] == 2 && rows[3] == 3 &&
           num_palette == 4 && palette[0].red == 255 && palette[1].green == 255 &&
           palette[2].blue == 255 && palette[3].red == 255 && palette[3].green == 255);

    png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    info_ptr = png_ptr ? png_create_info_struct(png_ptr) : NULL;
    expect("write structs created", png_ptr != NULL && info_ptr != NULL);
    if (png_ptr && info_ptr && !setjmp(png_ptr->jmpbuf)) {
        w.next = written;
        w.space = sizeof written;
        w.written = 0;
        png_set_write_fn(png_ptr, &w, write_memory, flush_nothing);
        png_set_IHDR(png_ptr, info_ptr, 2, 2, 8, PNG_COLOR_TYPE_PALETTE,
                     PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);
        png_set_PLTE(png_ptr, info_ptr, palette_out, 4);
        png_write_info(png_ptr, info_ptr);
        rows_out[0] = pixels;
        rows_out[1] = pixels + 2;
        png_write_image(png_ptr, rows_out);
        png_write_end(png_ptr, info_ptr);
        png_destroy_write_struct(&png_ptr, &info_ptr);
        expect("written PNG re-reads with the same pixels",
               w.written > 8 &&
               read_png(written, w.written, rows2, &palette2, &num2, &w2, &h2) &&
               memcmp(rows2, pixels, 4) == 0 && num2 == 4);
    } else {
        expect("written PNG re-reads with the same pixels", 0);
        if (png_ptr)
            png_destroy_write_struct(&png_ptr, &info_ptr);
    }

    printf(failures ? "%d FAILURES\n" : "ALL PASS\n", failures);
    return failures;
}
