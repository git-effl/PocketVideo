#include "ui.h"
#include "network.h"
#include "emoji_colr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <setjmp.h>
#include <png.h>
#include <jpeglib.h>

#if defined(__has_include)
  #if __has_include(<ft2build.h>)
    #include <ft2build.h>
    #include FT_FREETYPE_H
    #define PV_HAS_FREETYPE 1
  #elif __has_include(<freetype2/ft2build.h>)
    #include <freetype2/ft2build.h>
    #include FT_FREETYPE_H
    #define PV_HAS_FREETYPE 1
  #endif
#endif

SDL_Texture *g_tex_bg           = NULL;
SDL_Texture *g_tex_bubble_glass = NULL;

static SDL_Window   *s_window           = NULL;
static SDL_Renderer *s_renderer         = NULL;
static int           s_colr_emoji_ready = 0;

#ifdef PV_HAS_FREETYPE
static FT_Library    s_ft_lib   = NULL;
static FT_Face       s_ft_noto  = NULL;
static FT_Face       s_ft_jp    = NULL;
static FT_Face       s_last_face = NULL;
static unsigned int  s_last_size = 0;

#define GLYPH_CACHE_SIZE 256
typedef struct {
    FT_Face      face;
    uint32_t     cp;
    unsigned int size;
    uint32_t     last_used;
    int          valid;
    int          width;
    int          height;
    int          bearing_x;
    int          bearing_y;
    float        advance_x;
    SDL_Texture *tex;
} GlyphCacheEntry;

static GlyphCacheEntry s_glyph_cache[GLYPH_CACHE_SIZE];
static uint32_t        s_glyph_tick = 1;

static FT_Face load_ft_face_dual(const char *app0_path, const char *rel_path) {
    if (!s_ft_lib) return NULL;
    FT_Face face = NULL;
    if (FT_New_Face(s_ft_lib, app0_path, 0, &face) == 0) return face;
    if (FT_New_Face(s_ft_lib, rel_path, 0, &face) == 0) return face;
    return NULL;
}
#endif

#define THUMB_CACHE_SIZE 32
typedef struct {
    char key[256];
    int attempted;
    SDL_Texture *tex;
} ThumbCacheEntry;

static ThumbCacheEntry s_thumb_cache[THUMB_CACHE_SIZE];
static int s_thumb_next = 0;

/* --- SDL2 CPU Software Drawing Primitives --- */

static inline void pv_set_color(unsigned int col) {
    if (!s_renderer) return;
    Uint8 r = (Uint8)(col & 0xFFu);
    Uint8 g = (Uint8)((col >> 8) & 0xFFu);
    Uint8 b = (Uint8)((col >> 16) & 0xFFu);
    Uint8 a = (Uint8)((col >> 24) & 0xFFu);
    SDL_SetRenderDrawColor(s_renderer, r, g, b, a);
}

static void pv_fill_rect(float x, float y, float w, float h, unsigned int col) {
    if (!s_renderer || w <= 0.0f || h <= 0.0f) return;
    pv_set_color(col);
    SDL_Rect r;
    r.x = (int)lroundf(x);
    r.y = (int)lroundf(y);
    r.w = (int)lroundf(w);
    r.h = (int)lroundf(h);
    SDL_RenderFillRect(s_renderer, &r);
}

static void pv_draw_line(float x1, float y1, float x2, float y2, unsigned int col) {
    if (!s_renderer) return;
    pv_set_color(col);
    SDL_RenderDrawLine(s_renderer, (int)lroundf(x1), (int)lroundf(y1),
                       (int)lroundf(x2), (int)lroundf(y2));
}

static void pv_draw_rect_border(float x, float y, float w, float h, unsigned int col) {
    pv_draw_line(x, y, x + w, y, col);
    pv_draw_line(x, y + h, x + w, y + h, col);
    pv_draw_line(x, y, x, y + h, col);
    pv_draw_line(x + w, y, x + w, y + h, col);
}

static void pv_fill_circle(float cx, float cy, float radius, unsigned int col) {
    if (!s_renderer || radius <= 0.0f) return;
    pv_set_color(col);
    int r_i = (int)ceilf(radius);
    int cx_i = (int)lroundf(cx);
    int cy_i = (int)lroundf(cy);
    float r2 = radius * radius;
    for (int dy = -r_i; dy <= r_i; dy++) {
        float rem = r2 - (float)(dy * dy);
        if (rem < 0.0f) continue;
        int dx = (int)sqrtf(rem);
        SDL_RenderDrawLine(s_renderer, cx_i - dx, cy_i + dy, cx_i + dx, cy_i + dy);
    }
}

static void pv_draw_texture(SDL_Texture *tex, float x, float y) {
    if (!s_renderer || !tex) return;
    int tw = 0, th = 0;
    if (SDL_QueryTexture(tex, NULL, NULL, &tw, &th) != 0) return;
    SDL_Rect dst = { (int)lroundf(x), (int)lroundf(y), tw, th };
    SDL_RenderCopy(s_renderer, tex, NULL, &dst);
}

static void pv_draw_texture_scale(SDL_Texture *tex, float x, float y, float sx, float sy) {
    if (!s_renderer || !tex) return;
    int tw = 0, th = 0;
    if (SDL_QueryTexture(tex, NULL, NULL, &tw, &th) != 0) return;
    SDL_Rect dst;
    dst.x = (int)lroundf(x);
    dst.y = (int)lroundf(y);
    dst.w = (int)lroundf((float)tw * sx);
    dst.h = (int)lroundf((float)th * sy);
    if (dst.w <= 0 || dst.h <= 0) return;
    SDL_RenderCopy(s_renderer, tex, NULL, &dst);
}

static SDL_Texture *pv_create_texture_rgba(const uint8_t *rgba, int w, int h, int use_blend) {
    if (!s_renderer || !rgba || w <= 0 || h <= 0) return NULL;
    SDL_Texture *tex = SDL_CreateTexture(s_renderer,
                                         SDL_PIXELFORMAT_ABGR8888,
                                         SDL_TEXTUREACCESS_STATIC,
                                         w, h);
    if (!tex) return NULL;
    if (SDL_UpdateTexture(tex, NULL, rgba, w * 4) != 0) {
        SDL_DestroyTexture(tex);
        return NULL;
    }
    SDL_SetTextureBlendMode(tex, use_blend ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    return tex;
}

/* --- Image Decoding (libpng / libjpeg -> CPU SDL_Texture) --- */

typedef struct {
    const unsigned char *data;
    size_t size;
    size_t offset;
} PngMemReader;

static void png_mem_read_cb(png_structp png_ptr, png_bytep out, png_size_t count) {
    PngMemReader *reader = (PngMemReader *)png_get_io_ptr(png_ptr);
    if (!reader || reader->offset + count > reader->size) {
        png_error(png_ptr, "Unexpected EOF in PNG buffer");
        return;
    }
    memcpy(out, reader->data + reader->offset, count);
    reader->offset += count;
}

static SDL_Texture *load_png_buffer(const unsigned char *data, size_t size) {
    if (!s_renderer || !data || size < 8) return NULL;
    if (png_sig_cmp(data, 0, 8) != 0) return NULL;

    png_structp png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png_ptr) return NULL;

    png_infop info_ptr = png_create_info_struct(png_ptr);
    if (!info_ptr) {
        png_destroy_read_struct(&png_ptr, NULL, NULL);
        return NULL;
    }

    unsigned char * volatile pixels = NULL;
    png_bytep * volatile rows = NULL;
    SDL_Texture *tex = NULL;

    if (setjmp(png_jmpbuf(png_ptr))) {
        free((void *)rows);
        free((void *)pixels);
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        return NULL;
    }

    PngMemReader reader;
    reader.data = data;
    reader.size = size;
    reader.offset = 0;
    png_set_read_fn(png_ptr, &reader, png_mem_read_cb);
    png_read_info(png_ptr, info_ptr);

    png_uint_32 w = png_get_image_width(png_ptr, info_ptr);
    png_uint_32 h = png_get_image_height(png_ptr, info_ptr);
    int bit_depth = png_get_bit_depth(png_ptr, info_ptr);
    int color_type = png_get_color_type(png_ptr, info_ptr);
    int has_trns = (png_get_valid(png_ptr, info_ptr, PNG_INFO_tRNS) != 0);

    if (w == 0 || h == 0 || w > 4096 || h > 4096) {
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        return NULL;
    }

    if (bit_depth == 16) png_set_strip_16(png_ptr);
    if (color_type == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png_ptr);
    if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8) png_set_expand_gray_1_2_4_to_8(png_ptr);
    if (has_trns) png_set_tRNS_to_alpha(png_ptr);
    if (color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_GRAY_ALPHA) {
        png_set_gray_to_rgb(png_ptr);
    }
    if (color_type == PNG_COLOR_TYPE_RGB ||
        color_type == PNG_COLOR_TYPE_GRAY ||
        (color_type == PNG_COLOR_TYPE_PALETTE && !has_trns)) {
        png_set_add_alpha(png_ptr, 0xFF, PNG_FILLER_AFTER);
    }

    png_set_interlace_handling(png_ptr);
    png_read_update_info(png_ptr, info_ptr);

    size_t row_bytes = (size_t)w * 4u;
    pixels = (unsigned char *)malloc(row_bytes * (size_t)h);
    rows = (png_bytep *)malloc(sizeof(png_bytep) * (size_t)h);
    if (!pixels || !rows) {
        free((void *)rows);
        free((void *)pixels);
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        return NULL;
    }

    for (png_uint_32 y = 0; y < h; y++) {
        rows[y] = (png_bytep)(pixels + (size_t)y * row_bytes);
    }
    png_read_image(png_ptr, (png_bytep *)rows);
    png_read_end(png_ptr, NULL);

    int use_blend = (color_type == PNG_COLOR_TYPE_RGBA ||
                     color_type == PNG_COLOR_TYPE_GRAY_ALPHA ||
                     has_trns);
    tex = pv_create_texture_rgba((const uint8_t *)pixels, (int)w, (int)h, use_blend);

    free((void *)rows);
    free((void *)pixels);
    png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
    return tex;
}

static SDL_Texture *load_png_file(const char *path) {
    if (!path || path[0] == '\0') return NULL;
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return NULL;
    }
    long fsize = ftell(fp);
    if (fsize <= 0 || fsize > 16 * 1024 * 1024) {
        fclose(fp);
        return NULL;
    }
    rewind(fp);
    unsigned char *buf = (unsigned char *)malloc((size_t)fsize);
    if (!buf) {
        fclose(fp);
        return NULL;
    }
    size_t got = fread(buf, 1, (size_t)fsize, fp);
    fclose(fp);
    SDL_Texture *tex = (got == (size_t)fsize) ? load_png_buffer(buf, got) : NULL;
    free(buf);
    return tex;
}

struct PvJpegErrorMgr {
    struct jpeg_error_mgr pub;
    jmp_buf setjmp_buffer;
};

static void pv_jpeg_error_exit(j_common_ptr cinfo) {
    struct PvJpegErrorMgr *myerr = (struct PvJpegErrorMgr *)cinfo->err;
    longjmp(myerr->setjmp_buffer, 1);
}

static SDL_Texture *load_jpeg_buffer(const unsigned char *data, size_t size) {
    if (!s_renderer || !data || size < 4) return NULL;
    if (data[0] != 0xFF || data[1] != 0xD8) return NULL;

    struct jpeg_decompress_struct cinfo;
    struct PvJpegErrorMgr jerr;
    uint8_t * volatile rgba = NULL;
    uint8_t * volatile row_buf = NULL;
    SDL_Texture *tex = NULL;

    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = pv_jpeg_error_exit;

    if (setjmp(jerr.setjmp_buffer)) {
        jpeg_destroy_decompress(&cinfo);
        free((void *)row_buf);
        free((void *)rgba);
        return NULL;
    }

    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, (unsigned char *)data, (unsigned long)size);
    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&cinfo);
        return NULL;
    }

    cinfo.out_color_space = JCS_RGB;
    jpeg_start_decompress(&cinfo);

    int w = (int)cinfo.output_width;
    int h = (int)cinfo.output_height;
    int comps = (int)cinfo.output_components;
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || comps < 3) {
        jpeg_finish_decompress(&cinfo);
        jpeg_destroy_decompress(&cinfo);
        return NULL;
    }

    size_t row_stride = (size_t)w * (size_t)comps;
    row_buf = (uint8_t *)malloc(row_stride);
    rgba = (uint8_t *)malloc((size_t)w * (size_t)h * 4u);
    if (!row_buf || !rgba) {
        free((void *)row_buf);
        free((void *)rgba);
        jpeg_destroy_decompress(&cinfo);
        return NULL;
    }

    JSAMPROW row_ptrs[1];
    row_ptrs[0] = (JSAMPROW)row_buf;
    int row_idx = 0;
    while (cinfo.output_scanline < cinfo.output_height) {
        jpeg_read_scanlines(&cinfo, row_ptrs, 1);
        const uint8_t *src = (const uint8_t *)row_buf;
        uint8_t *dst = (uint8_t *)rgba + (size_t)row_idx * (size_t)w * 4u;
        for (int x = 0; x < w; x++) {
            dst[x * 4 + 0] = src[x * comps + 0];
            dst[x * 4 + 1] = src[x * comps + 1];
            dst[x * 4 + 2] = src[x * comps + 2];
            dst[x * 4 + 3] = 255;
        }
        row_idx++;
    }

    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);

    tex = pv_create_texture_rgba((const uint8_t *)rgba, w, h, 0);
    free((void *)row_buf);
    free((void *)rgba);
    return tex;
}

/* --- Formatting & Helpers --- */

static void format_views_commas(long long val, char *buf, size_t max_len) {
    if (!buf || max_len == 0) return;
    if (val < 0) val = 0;

    unsigned long long u = (unsigned long long)val;
    char rev[40];
    size_t rpos = 0;
    int digits = 0;

    do {
        if (digits > 0 && (digits % 3) == 0 && rpos + 1 < sizeof(rev)) {
            rev[rpos++] = ',';
        }
        rev[rpos++] = (char)('0' + (u % 10ULL));
        u /= 10ULL;
        digits++;
    } while (u > 0 && rpos + 1 < sizeof(rev));

    size_t out = 0;
    while (rpos > 0 && out + 1 < max_len) {
        buf[out++] = rev[--rpos];
    }
    buf[out] = '\0';
}

static void draw_button_box(float x, float y, float w, float h,
                            unsigned int bg_col, unsigned int border_col,
                            const char *label, unsigned int text_col, unsigned int font_size) {
    pv_fill_rect(x, y, w, h, bg_col);
    pv_draw_rect_border(x, y, w, h, border_col);
    if (label) {
        ui_draw_text_centered(x + (w * 0.5f), y + (h * 0.5f) + (font_size * 0.35f),
                              text_col, font_size, label);
    }
}

/* --- UI Lifecycle --- */

SDL_Renderer *ui_get_renderer(void) {
    return s_renderer;
}

void ui_begin_frame(void) {
    if (!s_renderer) return;
    pv_set_color(COLOR_BRAND_NAVY);
    SDL_RenderClear(s_renderer);
}

void ui_end_frame(void) {
    if (!s_renderer) return;
    SDL_RenderPresent(s_renderer);
}

int ui_init(void) {
    SDL_SetMainReady();
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "software");
    SDL_SetHint(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0");

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        return -1;
    }

    s_window = SDL_CreateWindow("PocketVideo",
                                SDL_WINDOWPOS_UNDEFINED,
                                SDL_WINDOWPOS_UNDEFINED,
                                SCREEN_WIDTH, SCREEN_HEIGHT, 0);
    if (!s_window) {
        SDL_Quit();
        return -1;
    }

    s_renderer = SDL_CreateRenderer(s_window, -1, SDL_RENDERER_SOFTWARE);
    if (!s_renderer) {
        SDL_DestroyWindow(s_window);
        s_window = NULL;
        SDL_Quit();
        return -1;
    }

    SDL_SetRenderDrawBlendMode(s_renderer, SDL_BLENDMODE_BLEND);
    memset(s_thumb_cache, 0, sizeof(s_thumb_cache));

#ifdef PV_HAS_FREETYPE
    memset(s_glyph_cache, 0, sizeof(s_glyph_cache));
    if (FT_Init_FreeType(&s_ft_lib) == 0) {
        /* 1. NotoSans-Regular.ttf for Latin, Cyrillic, Greek, Numbers & Symbols */
        s_ft_noto = load_ft_face_dual("app0:assets/fonts/NotoSans-Regular.ttf",
                                      "assets/fonts/NotoSans-Regular.ttf");
        /* 2. NotoSansJP-Regular.ttf for Japanese Kanji, Hiragana & Katakana */
        s_ft_jp = load_ft_face_dual("app0:assets/fonts/NotoSansJP-Regular.ttf",
                                    "assets/fonts/NotoSansJP-Regular.ttf");
    }
#endif

    /* 3. NotoColorEmoji-Regular.ttf via COLRv1 + CPAL + FreeType RGBA renderer */
    s_colr_emoji_ready = (emoji_colr_init() == 0);

    g_tex_bg = load_png_file("app0:assets/textures/bg.png");
    if (!g_tex_bg) g_tex_bg = load_png_file("assets/textures/bg.png");

    g_tex_bubble_glass = load_png_file("app0:assets/textures/bubble_glass.png");
    if (!g_tex_bubble_glass) g_tex_bubble_glass = load_png_file("assets/textures/bubble_glass.png");

    return 0;
}

void ui_clear_thumbnails(void) {
    for (int i = 0; i < THUMB_CACHE_SIZE; i++) {
        if (s_thumb_cache[i].tex) {
            SDL_DestroyTexture(s_thumb_cache[i].tex);
            s_thumb_cache[i].tex = NULL;
        }
        s_thumb_cache[i].key[0] = '\0';
        s_thumb_cache[i].attempted = 0;
    }
    s_thumb_next = 0;
}

void ui_term(void) {
    ui_clear_thumbnails();
    emoji_colr_term();
    s_colr_emoji_ready = 0;
#ifdef PV_HAS_FREETYPE
    for (int i = 0; i < GLYPH_CACHE_SIZE; i++) {
        if (s_glyph_cache[i].tex) {
            SDL_DestroyTexture(s_glyph_cache[i].tex);
            s_glyph_cache[i].tex = NULL;
        }
        s_glyph_cache[i].valid = 0;
    }
    s_last_face = NULL;
    s_last_size = 0;
    if (s_ft_noto) { FT_Done_Face(s_ft_noto);    s_ft_noto = NULL; }
    if (s_ft_jp)   { FT_Done_Face(s_ft_jp);      s_ft_jp = NULL; }
    if (s_ft_lib)  { FT_Done_FreeType(s_ft_lib); s_ft_lib = NULL; }
#endif
    if (g_tex_bg)           { SDL_DestroyTexture(g_tex_bg);           g_tex_bg = NULL; }
    if (g_tex_bubble_glass) { SDL_DestroyTexture(g_tex_bubble_glass); g_tex_bubble_glass = NULL; }
    if (s_renderer)         { SDL_DestroyRenderer(s_renderer);        s_renderer = NULL; }
    if (s_window)           { SDL_DestroyWindow(s_window);            s_window = NULL; }
    SDL_Quit();
}

SDL_Texture *ui_get_cached_thumbnail(const char *key) {
    if (!key || key[0] == '\0') return NULL;
    for (int i = 0; i < THUMB_CACHE_SIZE; i++) {
        if (s_thumb_cache[i].key[0] != '\0' &&
            strcmp(s_thumb_cache[i].key, key) == 0) {
            return s_thumb_cache[i].tex;
        }
    }
    return NULL;
}

static int is_thumbnail_attempted(const char *key) {
    for (int i = 0; i < THUMB_CACHE_SIZE; i++) {
        if (s_thumb_cache[i].key[0] != '\0' &&
            strcmp(s_thumb_cache[i].key, key) == 0) {
            return s_thumb_cache[i].attempted;
        }
    }
    return 0;
}

static void ui_fetch_url_to_cache(const char *url) {
    if (!url || url[0] == '\0') return;
    if (is_thumbnail_attempted(url)) return;

    ThumbCacheEntry *slot = &s_thumb_cache[s_thumb_next];
    if (slot->tex) {
        SDL_DestroyTexture(slot->tex);
        slot->tex = NULL;
    }
    snprintf(slot->key, sizeof(slot->key), "%s", url);
    slot->attempted = 1;
    s_thumb_next = (s_thumb_next + 1) % THUMB_CACHE_SIZE;

    HttpResponse resp;
    if (http_get(url, &resp) == 0 && resp.data && resp.size > 0) {
        slot->tex = load_jpeg_buffer((const unsigned char *)resp.data, resp.size);
        if (!slot->tex) {
            slot->tex = load_png_buffer((const unsigned char *)resp.data, resp.size);
        }
    }
    http_response_free(&resp);
}

void ui_fetch_channel_assets(const ChannelInfo *channel) {
    if (!channel) return;
    if (channel->avatar_url[0] != '\0') {
        ui_fetch_url_to_cache(channel->avatar_url);
    }
    if (channel->banner_url[0] != '\0') {
        ui_fetch_url_to_cache(channel->banner_url);
    }
}

void ui_fetch_one_visible_thumbnail(const VideoList *list, int offset, int visible_count) {
    if (!list || list->count <= 0) return;

    for (int i = 0; i < visible_count && (offset + i) < list->count; i++) {
        const VideoItem *item = &list->items[offset + i];
        const char *key = (item->thumbnail_url[0] != '\0') ? item->thumbnail_url : item->id;
        if (key[0] == '\0') continue;
        if (is_thumbnail_attempted(key)) continue;

        ui_fetch_url_to_cache(key);
        return;
    }
}

void ui_draw_background(void) {
    if (g_tex_bg) {
        pv_draw_texture(g_tex_bg, 0.0f, 0.0f);
    } else {
        pv_fill_rect(0.0f, 0.0f, SCREEN_WIDTH, SCREEN_HEIGHT, COLOR_BRAND_NAVY);
    }
}

/* --- UTF-8 & Multi-Font FreeType CPU Text Engine --- */

static uint32_t utf8_next_codepoint(const char **p) {
    if (!p || !*p || !**p) return 0;
    const unsigned char *s = (const unsigned char *)*p;
    uint32_t cp = 0;
    int len = 0;

    if (s[0] < 0x80) {
        cp = s[0];
        len = 1;
    } else if ((s[0] & 0xE0) == 0xC0) {
        cp = s[0] & 0x1F;
        len = 2;
    } else if ((s[0] & 0xF0) == 0xE0) {
        cp = s[0] & 0x0F;
        len = 3;
    } else if ((s[0] & 0xF8) == 0xF0) {
        cp = s[0] & 0x07;
        len = 4;
    } else {
        (*p)++;
        return 0xFFFD;
    }

    for (int i = 1; i < len; i++) {
        if ((s[i] & 0xC0) != 0x80) {
            *p += i;
            return 0xFFFD;
        }
        cp = (cp << 6) | (s[i] & 0x3F);
    }

    *p += len;
    return cp;
}

static int is_full_emoji_unicode_codepoint(uint32_t cp) {
    /* 1. Primary Unicode Emoji Blocks & Supplements (SMP U+1F000..U+1FAFF) */
    if (cp >= 0x1F300 && cp <= 0x1F5FF) return 1;
    if (cp >= 0x1F600 && cp <= 0x1F64F) return 1;
    if (cp >= 0x1F680 && cp <= 0x1F6FF) return 1;
    if (cp >= 0x1F700 && cp <= 0x1F77F) return 1;
    if (cp >= 0x1F780 && cp <= 0x1F7FF) return 1;
    if (cp >= 0x1F800 && cp <= 0x1F8FF) return 1;
    if (cp >= 0x1F900 && cp <= 0x1F9FF) return 1;
    if (cp >= 0x1FA00 && cp <= 0x1FA6F) return 1;
    if (cp >= 0x1FA70 && cp <= 0x1FAFF) return 1;
    if (cp >= 0x1F000 && cp <= 0x1F02F) return 1;
    if (cp >= 0x1F030 && cp <= 0x1F09F) return 1;
    if (cp >= 0x1F0A0 && cp <= 0x1F0FF) return 1;
    if (cp >= 0x1F100 && cp <= 0x1F1FF) return 1;
    if (cp >= 0x1F200 && cp <= 0x1F2FF) return 1;

    /* 2. BMP Emoji & Symbol Blocks (U+2000..U+3300) */
    if (cp >= 0x2600  && cp <= 0x26FF)  return 1;
    if (cp >= 0x2700  && cp <= 0x27BF)  return 1;
    if (cp >= 0x2300  && cp <= 0x23FF)  return 1;
    if (cp >= 0x2B00  && cp <= 0x2BFF)  return 1;
    if (cp >= 0x2190  && cp <= 0x21FF)  return 1;
    if (cp >= 0x2934  && cp <= 0x2935)  return 1;
    if (cp >= 0x2B05  && cp <= 0x2B07)  return 1;
    if (cp >= 0x2B50  && cp <= 0x2B55)  return 1;
    if (cp == 0x3297  || cp == 0x3299)  return 1;
    if (cp == 0x3030  || cp == 0x303D)  return 1;
    if (cp == 0x00A9  || cp == 0x00AE)  return 1;
    if (cp == 0x203C  || cp == 0x2049)  return 1;
    if (cp == 0x2122  || cp == 0x2139)  return 1;
    if (cp >= 0x21A9  && cp <= 0x21AA)  return 1;
    if (cp == 0x24C2)                   return 1;
    if (cp >= 0x25AA  && cp <= 0x25AB)  return 1;
    if (cp >= 0x25FB  && cp <= 0x25FE)  return 1;

    /* 3. Modifiers, Joiners & Tags */
    if (cp >= 0x1F3FB && cp <= 0x1F3FF) return 1;
    if (cp >= 0xFE00  && cp <= 0xFE0F)  return 1;
    if (cp == 0x200D)                   return 1;
    if (cp >= 0xE0000 && cp <= 0xE007F) return 1;

    return 0;
}

static int is_invisible_format_codepoint(uint32_t cp) {
    if (cp >= 0xFE00 && cp <= 0xFE0F) return 1;
    if (cp >= 0x200B && cp <= 0x200D) return 1;
    if (cp == 0x20E3) return 1;
    if (cp >= 0xE0000 && cp <= 0xE007F) return 1;
    return 0;
}

#ifdef PV_HAS_FREETYPE
static FT_Face select_ft_face(uint32_t cp) {
    if (is_invisible_format_codepoint(cp)) return NULL;

    int is_cjk = (cp >= 0x3040 && cp <= 0x309F) ||
                 (cp >= 0x30A0 && cp <= 0x30FF) ||
                 (cp >= 0x31F0 && cp <= 0x31FF) ||
                 (cp >= 0x4E00 && cp <= 0x9FFF) ||
                 (cp >= 0x3400 && cp <= 0x4DBF) ||
                 (cp >= 0x3000 && cp <= 0x303F) ||
                 (cp >= 0xFF00 && cp <= 0xFFEF);

    if (is_cjk) {
        if (s_ft_jp   && FT_Get_Char_Index(s_ft_jp,   (FT_ULong)cp) != 0) return s_ft_jp;
        if (s_ft_noto && FT_Get_Char_Index(s_ft_noto, (FT_ULong)cp) != 0) return s_ft_noto;
        return NULL;
    }

    if (s_ft_noto && FT_Get_Char_Index(s_ft_noto, (FT_ULong)cp) != 0) return s_ft_noto;
    if (s_ft_jp   && FT_Get_Char_Index(s_ft_jp,   (FT_ULong)cp) != 0) return s_ft_jp;
    return NULL;
}

static void ft_ensure_size(FT_Face face, unsigned int size) {
    if (s_last_face != face || s_last_size != size) {
        FT_Set_Pixel_Sizes(face, 0, size);
        s_last_face = face;
        s_last_size = size;
    }
}

static GlyphCacheEntry *get_cached_glyph(FT_Face face, uint32_t cp, unsigned int size) {
    if (!face || size == 0) return NULL;

    int empty_idx = -1;
    int lru_idx = 0;
    uint32_t min_tick = 0xFFFFFFFFu;
    for (int i = 0; i < GLYPH_CACHE_SIZE; i++) {
        GlyphCacheEntry *e = &s_glyph_cache[i];
        if (e->valid && e->face == face && e->cp == cp && e->size == size) {
            e->last_used = ++s_glyph_tick;
            return e;
        }
        if (!e->valid) {
            if (empty_idx < 0) empty_idx = i;
            continue;
        }
        if (e->last_used < min_tick) {
            min_tick = e->last_used;
            lru_idx = i;
        }
    }

    int slot_idx = (empty_idx >= 0) ? empty_idx : lru_idx;
    GlyphCacheEntry *slot = &s_glyph_cache[slot_idx];
    if (slot->tex) {
        SDL_DestroyTexture(slot->tex);
        slot->tex = NULL;
    }
    slot->valid = 0;

    ft_ensure_size(face, size);
    if (FT_Load_Char(face, (FT_ULong)cp, FT_LOAD_RENDER | FT_LOAD_TARGET_NORMAL) != 0) {
        return NULL;
    }

    FT_GlyphSlot g = face->glyph;
    int w = (int)g->bitmap.width;
    int h = (int)g->bitmap.rows;
    slot->face = face;
    slot->cp = cp;
    slot->size = size;
    slot->last_used = ++s_glyph_tick;
    slot->width = w;
    slot->height = h;
    slot->bearing_x = g->bitmap_left;
    slot->bearing_y = g->bitmap_top;
    slot->advance_x = (float)g->advance.x / 64.0f;
    slot->tex = NULL;

    if (w > 0 && h > 0 && g->bitmap.buffer) {
        uint8_t *rgba = (uint8_t *)malloc((size_t)w * (size_t)h * 4u);
        if (rgba) {
            int pitch = g->bitmap.pitch;
            for (int row = 0; row < h; row++) {
                const uint8_t *src_row = (pitch >= 0)
                    ? (g->bitmap.buffer + (size_t)row * (size_t)pitch)
                    : (g->bitmap.buffer + (size_t)(h - 1 - row) * (size_t)(-pitch));
                uint8_t *dst_row = rgba + (size_t)row * (size_t)w * 4u;
                for (int col = 0; col < w; col++) {
                    uint8_t alpha = 0;
                    if (g->bitmap.pixel_mode == FT_PIXEL_MODE_MONO) {
                        alpha = ((src_row[col >> 3] >> (7 - (col & 7))) & 1) ? 255 : 0;
                    } else {
                        alpha = src_row[col];
                    }
                    dst_row[col * 4 + 0] = 255;
                    dst_row[col * 4 + 1] = 255;
                    dst_row[col * 4 + 2] = 255;
                    dst_row[col * 4 + 3] = alpha;
                }
            }
            slot->tex = pv_create_texture_rgba(rgba, w, h, 1);
            free(rgba);
        }
    }

    slot->valid = 1;
    return slot;
}

static float get_glyph_advance(FT_Face face, uint32_t cp, unsigned int size) {
    if (!face || size == 0) return 0.0f;
    for (int i = 0; i < GLYPH_CACHE_SIZE; i++) {
        GlyphCacheEntry *e = &s_glyph_cache[i];
        if (e->valid && e->face == face && e->cp == cp && e->size == size) {
            return e->advance_x;
        }
    }
    ft_ensure_size(face, size);
    if (FT_Load_Char(face, (FT_ULong)cp, FT_LOAD_NO_BITMAP) != 0) {
        return 0.0f;
    }
    return (float)face->glyph->advance.x / 64.0f;
}
#endif

void ui_draw_text(float x, float y, unsigned int color, unsigned int size, const char *text) {
    if (!s_renderer || !text || text[0] == '\0' || size == 0) return;

    const char *p = text;
    float cur_x = x;
    Uint8 r = (Uint8)(color & 0xFFu);
    Uint8 g = (Uint8)((color >> 8) & 0xFFu);
    Uint8 b = (Uint8)((color >> 16) & 0xFFu);
    Uint8 a = (Uint8)((color >> 24) & 0xFFu);

    while (*p) {
        uint32_t cp = utf8_next_codepoint(&p);
        if (cp == 0xFFFD || is_invisible_format_codepoint(cp)) {
            continue;
        }

        if (s_colr_emoji_ready && is_full_emoji_unicode_codepoint(cp) && emoji_colr_has_codepoint(cp)) {
            emoji_colr_draw(cp, cur_x, y, size, color);
            cur_x += emoji_colr_advance(size);
            continue;
        }

#ifdef PV_HAS_FREETYPE
        FT_Face face = select_ft_face(cp);
        if (!face) continue;
        GlyphCacheEntry *ge = get_cached_glyph(face, cp, size);
        if (!ge) continue;
        if (ge->tex) {
            SDL_SetTextureColorMod(ge->tex, r, g, b);
            SDL_SetTextureAlphaMod(ge->tex, a);
            SDL_Rect dst;
            dst.x = (int)lroundf(cur_x + (float)ge->bearing_x);
            dst.y = (int)lroundf(y - (float)ge->bearing_y);
            dst.w = ge->width;
            dst.h = ge->height;
            SDL_RenderCopy(s_renderer, ge->tex, NULL, &dst);
        }
        cur_x += ge->advance_x;
#else
        (void)r; (void)g; (void)b; (void)a;
#endif
    }
}

int ui_get_text_width(unsigned int size, const char *text) {
    if (!text || text[0] == '\0' || size == 0) return 0;

    const char *p = text;
    float total_w = 0.0f;

    while (*p) {
        uint32_t cp = utf8_next_codepoint(&p);
        if (cp == 0xFFFD || is_invisible_format_codepoint(cp)) {
            continue;
        }

        if (s_colr_emoji_ready && is_full_emoji_unicode_codepoint(cp) && emoji_colr_has_codepoint(cp)) {
            total_w += emoji_colr_advance(size);
            continue;
        }

#ifdef PV_HAS_FREETYPE
        FT_Face face = select_ft_face(cp);
        if (!face) continue;
        total_w += get_glyph_advance(face, cp, size);
#endif
    }

    return (int)ceilf(total_w);
}

void ui_draw_text_centered(float center_x, float y, unsigned int color, unsigned int size, const char *text) {
    if (!text) return;
    int w = ui_get_text_width(size, text);
    ui_draw_text(center_x - ((float)w * 0.5f), y, color, size, text);
}

/* --- UI Views & Widgets --- */

void ui_draw_status_bar(const char *title) {
    pv_fill_rect(0, 0, SCREEN_WIDTH, 32, RGBA8(8, 14, 24, 235));
    pv_draw_line(0, 32, SCREEN_WIDTH, 32, RGBA8(35, 55, 90, 255));

    ui_draw_text(16, 22, COLOR_BRAND_CYAN, 16, "PocketVideo (yt.chocolatemoo53.com)");

    if (title) {
        ui_draw_text_centered(480.0f, 22, COLOR_TEXT_LIGHT, 17, title);
    }

    ui_draw_text(850, 22, COLOR_TEXT_LIGHT, 16, "100%");
    pv_fill_rect(905, 10, 24, 12, RGBA8(255, 255, 255, 180));
    pv_fill_rect(907, 12, 20, 8, RGBA8(46, 204, 113, 255));
    pv_fill_rect(929, 13, 3, 6, RGBA8(255, 255, 255, 180));
}

void ui_draw_bubble(float cx, float cy, float radius, const char *title,
                    unsigned int base_col, int is_pressed, int is_selected) {
    float r = radius;
    if (is_pressed) {
        r *= 0.94f;
        cy += 2.0f;
    }

    pv_fill_circle(cx + 3, cy + 6, r + 2, COLOR_BUBBLE_SHADOW);

    if (is_selected) {
        pv_fill_circle(cx, cy, r + 7.0f, COLOR_HIGHLIGHT_AMBER);
        pv_fill_circle(cx, cy, r + 1.0f, RGBA8(10, 18, 36, 255));
    }

    pv_fill_circle(cx, cy, r, base_col);

    if (g_tex_bubble_glass) {
        int gw = 0, gh = 0;
        if (SDL_QueryTexture(g_tex_bubble_glass, NULL, NULL, &gw, &gh) == 0 && gw > 0) {
            float scale = (r * 2.0f) / (float)gw;
            pv_draw_texture_scale(g_tex_bubble_glass, cx - r, cy - r, scale, scale);
        }
    } else {
        pv_fill_circle(cx - (r * 0.22f), cy - (r * 0.25f), r * 0.42f, COLOR_GLASS_SHEEN);
    }

    if (title) {
        ui_draw_text_centered(cx, cy + r + 24.0f, COLOR_TEXT_LIGHT, 16, title);
    }
}

void ui_draw_search_bar(const char *query, int is_search_mode, int search_type) {
    pv_fill_rect(20, 38, 700, 34, RGBA8(8, 15, 28, 240));
    pv_draw_rect_border(20, 38, 700, 34, RGBA8(0, 174, 239, 190));

    pv_fill_circle(37, 53, 6.0f, COLOR_BRAND_CYAN);
    pv_fill_circle(37, 53, 3.5f, RGBA8(8, 15, 28, 255));
    pv_draw_line(41, 57, 46, 62, COLOR_BRAND_CYAN);

    if (query && query[0] != '\0') {
        char display_q[72];
        size_t qlen = strlen(query);
        if (qlen <= 60) {
            snprintf(display_q, sizeof(display_q), "%s", query);
        } else {
            memcpy(display_q, query, 60);
            memcpy(display_q + 60, "...", 4);
        }
        ui_draw_text(54, 61, COLOR_TEXT_LIGHT, 15, display_q);
    } else {
        ui_draw_text(54, 61, COLOR_TEXT_DIM, 14,
                     (search_type == 1) ? "Search Channels (Press \xCE\x94 TRIANGLE / [SQ] SQUARE)..."
                                        : "Search Invidious (Press \xCE\x94 TRIANGLE / [SQ] SQUARE)...");
    }

    /* Mode button: Videos / Channels (x = 728..818) */
    unsigned int mode_bg = (search_type == 1) ? RGBA8(200, 45, 120, 235) : RGBA8(0, 130, 195, 235);
    draw_button_box(728.0f, 38.0f, 90.0f, 34.0f,
                    mode_bg, COLOR_BRAND_CYAN,
                    (search_type == 1) ? "Channels [SQ]" : "Videos [SQ]",
                    COLOR_TEXT_LIGHT, 12);

    /* Search button (x = 824..880) with Delta symbol \xCE\x94 */
    draw_button_box(824.0f, 38.0f, 56.0f, 34.0f,
                    RGBA8(0, 150, 215, 235), COLOR_BRAND_CYAN,
                    "\xCE\x94 Search", COLOR_TEXT_LIGHT, 12);

    /* Reset button (x = 886..940) */
    if (is_search_mode) {
        draw_button_box(886.0f, 38.0f, 54.0f, 34.0f,
                        RGBA8(217, 119, 6, 235), COLOR_HIGHLIGHT_AMBER,
                        "Reset", COLOR_TEXT_LIGHT, 12);
    } else {
        draw_button_box(886.0f, 38.0f, 54.0f, 34.0f,
                        RGBA8(24, 44, 76, 235), RGBA8(65, 105, 165, 255),
                        "Refresh", COLOR_TEXT_LIGHT, 12);
    }
}

void ui_draw_video_card(float x, float y, float w, float h, const VideoItem *item, int is_focused) {
    if (!item) return;

    if (item->is_channel) {
        /* CHANNEL SEARCH RESULT CARD */
        unsigned int bg_col = is_focused ? RGBA8(38, 22, 54, 240) : RGBA8(18, 12, 28, 210);
        pv_fill_rect(x, y, w, h, bg_col);

        unsigned int border_col = is_focused ? COLOR_HIGHLIGHT_AMBER : RGBA8(85, 45, 115, 180);
        pv_draw_rect_border(x, y, w, h, border_col);

        /* Direct streamed channel squared avatar icon */
        float icon_x = x + 12.0f;
        float icon_y = y + 8.0f;
        float icon_w = 60.0f;
        float icon_h = 60.0f;

        pv_fill_rect(icon_x - 2.0f, icon_y - 2.0f, icon_w + 4.0f, icon_h + 4.0f, COLOR_BRAND_CYAN);
        pv_fill_rect(icon_x, icon_y, icon_w, icon_h, RGBA8(8, 14, 28, 255));

        const char *thumb_key = (item->thumbnail_url[0] != '\0') ? item->thumbnail_url : item->id;
        SDL_Texture *avatar = ui_get_cached_thumbnail(thumb_key);
        if (avatar) {
            int tw = 0, th = 0;
            if (SDL_QueryTexture(avatar, NULL, NULL, &tw, &th) == 0 && tw > 0 && th > 0) {
                pv_draw_texture_scale(avatar, icon_x, icon_y, icon_w / (float)tw, icon_h / (float)th);
            }
        }

        /* Channel Name */
        char truncated_name[58];
        size_t nlen = strlen(item->title);
        if (nlen <= 50) {
            snprintf(truncated_name, sizeof(truncated_name), "%s", item->title);
        } else {
            memcpy(truncated_name, item->title, 50);
            memcpy(truncated_name + 50, "...", 4);
        }
        ui_draw_text(x + 82.0f, y + 25.0f,
                     is_focused ? COLOR_HIGHLIGHT_AMBER : COLOR_TEXT_LIGHT, 17, truncated_name);

        /* Channel Stats & Description snippet ending in ... */
        char stats_buf[256];
        if (item->sub_count > 0) {
            char sub_buf[40];
            format_views_commas(item->sub_count, sub_buf, sizeof(sub_buf));
            snprintf(stats_buf, sizeof(stats_buf), "Channel  *  %s subscribers", sub_buf);
        } else {
            snprintf(stats_buf, sizeof(stats_buf), "YouTube Channel");
        }
        ui_draw_text(x + 82.0f, y + 46.0f, COLOR_BRAND_CYAN, 13, stats_buf);

        char desc_snippet[128];
        size_t dlen = strlen(item->description);
        if (dlen <= 65) {
            snprintf(desc_snippet, sizeof(desc_snippet), "%s", item->description[0] ? item->description : "YouTube Channel");
        } else {
            memcpy(desc_snippet, item->description, 62);
            memcpy(desc_snippet + 62, "...", 4);
        }
        ui_draw_text(x + 82.0f, y + 64.0f, COLOR_TEXT_DIM, 12, desc_snippet);

        /* View Channel button */
        draw_button_box(x + w - 128.0f, y + 22.0f, 114.0f, 32.0f,
                        is_focused ? RGBA8(217, 119, 6, 230) : RGBA8(140, 70, 10, 180),
                        COLOR_HIGHLIGHT_AMBER,
                        "View Channel", COLOR_TEXT_LIGHT, 13);
        return;
    }

    /* STANDARD VIDEO CARD */
    unsigned int bg_col = is_focused ? RGBA8(22, 42, 74, 240) : RGBA8(14, 22, 38, 210);
    pv_fill_rect(x, y, w, h, bg_col);

    unsigned int border_col = is_focused ? COLOR_BRAND_CYAN : RGBA8(35, 55, 85, 180);
    pv_draw_rect_border(x, y, w, h, border_col);

    float thumb_x = x + 8.0f;
    float thumb_y = y + 6.0f;
    float thumb_w = 114.0f;
    float thumb_h = 64.0f;
    pv_fill_rect(thumb_x, thumb_y, thumb_w, thumb_h, RGBA8(4, 8, 14, 255));

    const char *key = (item->thumbnail_url[0] != '\0') ? item->thumbnail_url : item->id;
    SDL_Texture *thumb = ui_get_cached_thumbnail(key);
    if (thumb) {
        int tw = 0, th = 0;
        if (SDL_QueryTexture(thumb, NULL, NULL, &tw, &th) == 0 && tw > 0 && th > 0) {
            pv_draw_texture_scale(thumb, thumb_x, thumb_y, thumb_w / (float)tw, thumb_h / (float)th);
        }
    }

    char dur[16];
    format_duration(item->length_seconds, dur, sizeof(dur));
    unsigned int badge_col = (item->length_seconds <= 0) ? RGBA8(200, 30, 45, 235) : RGBA8(0, 0, 0, 225);
    pv_fill_rect(thumb_x + thumb_w - 46.0f, thumb_y + thumb_h - 16.0f, 46.0f, 16.0f, badge_col);
    ui_draw_text_centered(thumb_x + thumb_w - 23.0f, thumb_y + thumb_h - 3.0f, COLOR_TEXT_LIGHT, 11, dur);

    char truncated_title[58];
    size_t tlen = strlen(item->title);
    if (tlen <= 50) {
        snprintf(truncated_title, sizeof(truncated_title), "%s", item->title);
    } else {
        memcpy(truncated_title, item->title, 50);
        memcpy(truncated_title + 50, "...", 4);
    }
    ui_draw_text(x + thumb_w + 18.0f, y + 27.0f,
                 is_focused ? COLOR_BRAND_CYAN : COLOR_TEXT_LIGHT, 17, truncated_title);

    char meta_info[384];
    if (item->view_count > 0) {
        char views_buf[40];
        format_views_commas(item->view_count, views_buf, sizeof(views_buf));
        if (item->published_text[0] != '\0') {
            snprintf(meta_info, sizeof(meta_info), "%s  *  %s views  *  %s",
                     item->author, views_buf, item->published_text);
        } else {
            snprintf(meta_info, sizeof(meta_info), "%s  *  %s views",
                     item->author, views_buf);
        }
    } else if (item->published_text[0] != '\0' && strcmp(item->published_text, "0 seconds ago") != 0) {
        snprintf(meta_info, sizeof(meta_info), "%s  *  %s", item->author, item->published_text);
    } else {
        snprintf(meta_info, sizeof(meta_info), "%s  *  Live / Featured", item->author);
    }
    ui_draw_text(x + thumb_w + 18.0f, y + 53.0f, COLOR_TEXT_DIM, 14, meta_info);

    unsigned int chan_btn_bg = is_focused ? RGBA8(16, 185, 129, 230) : RGBA8(12, 130, 90, 170);
    unsigned int chan_btn_border = is_focused ? RGBA8(52, 211, 153, 255) : RGBA8(16, 110, 78, 210);
    draw_button_box(x + w - 118.0f, y + 22.0f, 104.0f, 30.0f,
                    chan_btn_bg, chan_btn_border,
                    "Channel", COLOR_TEXT_LIGHT, 13);
}

void ui_draw_player_screen(const VideoItem *item, SDL_Texture *video_tex,
                           SDL_Texture *fallback_thumb, float hud_alpha,
                           int is_paused, uint64_t cur_ms, uint64_t total_ms,
                           int desc_open, int desc_scroll, const char *player_status) {
    pv_fill_rect(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, RGBA8(0, 0, 0, 255));

    if (video_tex) {
        int vw = 0, vh = 0;
        if (SDL_QueryTexture(video_tex, NULL, NULL, &vw, &vh) == 0 && vw > 0 && vh > 0) {
            float sx = (float)SCREEN_WIDTH / (float)vw;
            float sy = (float)SCREEN_HEIGHT / (float)vh;
            float scale = (sx < sy) ? sx : sy;
            float dx = ((float)SCREEN_WIDTH - ((float)vw * scale)) * 0.5f;
            float dy = ((float)SCREEN_HEIGHT - ((float)vh * scale)) * 0.5f;
            pv_draw_texture_scale(video_tex, dx, dy, scale, scale);
        }
    } else if (fallback_thumb) {
        int tw = 0, th = 0;
        if (SDL_QueryTexture(fallback_thumb, NULL, NULL, &tw, &th) == 0 && tw > 0 && th > 0) {
            float sx = (float)SCREEN_WIDTH / (float)tw;
            float sy = (float)SCREEN_HEIGHT / (float)th;
            float scale = (sx < sy) ? sx : sy;
            float dx = ((float)SCREEN_WIDTH - ((float)tw * scale)) * 0.5f;
            float dy = ((float)SCREEN_HEIGHT - ((float)th * scale)) * 0.5f;
            pv_draw_texture_scale(fallback_thumb, dx, dy, scale, scale);
            pv_fill_rect(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, RGBA8(6, 12, 24, 135));
        }
    }

    if (!video_tex && player_status && player_status[0] != '\0') {
        ui_draw_text_centered(480.0f, 272.0f, COLOR_TEXT_LIGHT, 18, player_status);
    }

    if (desc_open && item) {
        ui_draw_description_modal(item, desc_scroll);
        return;
    }

    if (hud_alpha > 0.01f && item) {
        if (hud_alpha > 1.0f) hud_alpha = 1.0f;
        uint8_t a = (uint8_t)(hud_alpha * 255.0f);
        uint8_t bar_a = (uint8_t)(hud_alpha * 218.0f);

        pv_fill_rect(0, 0, SCREEN_WIDTH, 58, RGBA8(8, 14, 26, bar_a));
        pv_draw_line(0, 58, SCREEN_WIDTH, 58, RGBA8(0, 174, 239, (uint8_t)(hud_alpha * 160.0f)));

        char title_buf[72];
        size_t tlen = strlen(item->title);
        if (tlen <= 64) {
            snprintf(title_buf, sizeof(title_buf), "%s", item->title);
        } else {
            memcpy(title_buf, item->title, 64);
            memcpy(title_buf + 64, "...", 4);
        }
        ui_draw_text(20, 26, RGBA8(245, 245, 248, a), 18, title_buf);

        char sub_buf[384];
        if (item->view_count > 0) {
            char vbuf[40];
            format_views_commas(item->view_count, vbuf, sizeof(vbuf));
            snprintf(sub_buf, sizeof(sub_buf), "%s   |   %s views   |   ID: %s",
                     item->author, vbuf, item->id);
        } else {
            snprintf(sub_buf, sizeof(sub_buf), "%s   |   ID: %s", item->author, item->id);
        }
        ui_draw_text(20, 48, RGBA8(0, 174, 239, a), 13, sub_buf);

        pv_fill_rect(0, 444, SCREEN_WIDTH, 100, RGBA8(8, 14, 26, bar_a));
        pv_draw_line(0, 444, SCREEN_WIDTH, 444, RGBA8(40, 68, 110, (uint8_t)(hud_alpha * 200.0f)));

        float bar_x = 24.0f;
        float bar_y = 458.0f;
        float bar_w = 912.0f;
        pv_fill_rect(bar_x, bar_y, bar_w, 6.0f, RGBA8(45, 65, 100, a));

        uint64_t effective_total = total_ms;
        if (effective_total == 0 && item->length_seconds > 0) {
            effective_total = (uint64_t)item->length_seconds * 1000ULL;
        }
        float ratio = 0.0f;
        if (effective_total > 0) {
            ratio = (float)cur_ms / (float)effective_total;
            if (ratio < 0.0f) ratio = 0.0f;
            if (ratio > 1.0f) ratio = 1.0f;
        }
        float fill_w = bar_w * ratio;
        pv_fill_rect(bar_x, bar_y, fill_w, 6.0f, RGBA8(0, 174, 239, a));
        pv_fill_circle(bar_x + fill_w, bar_y + 3.0f, 6.5f, RGBA8(255, 175, 20, a));

        char cur_str[16], tot_str[16], time_label[64];
        format_duration((int)(cur_ms / 1000ULL), cur_str, sizeof(cur_str));
        if (effective_total > 0) {
            format_duration((int)(effective_total / 1000ULL), tot_str, sizeof(tot_str));
        } else {
            snprintf(tot_str, sizeof(tot_str), "LIVE");
        }
        snprintf(time_label, sizeof(time_label), "%s / %s%s",
                 (cur_ms == 0 && effective_total == 0) ? "LIVE" : cur_str,
                 tot_str,
                 is_paused ? "  [PAUSED]" : "");
        ui_draw_text(24, 486, RGBA8(245, 245, 248, a), 14, time_label);

        draw_button_box(160.0f, 492.0f, 104.0f, 38.0f,
                        RGBA8(22, 42, 74, bar_a), RGBA8(75, 115, 175, a),
                        "<< -10s (L)", RGBA8(245, 245, 248, a), 13);

        draw_button_box(276.0f, 492.0f, 120.0f, 38.0f,
                        RGBA8(0, 125, 195, bar_a), RGBA8(0, 174, 239, a),
                        is_paused ? "Play (X)" : "Pause (X)", RGBA8(245, 245, 248, a), 14);

        draw_button_box(408.0f, 492.0f, 104.0f, 38.0f,
                        RGBA8(22, 42, 74, bar_a), RGBA8(75, 115, 175, a),
                        "+10s (R) >>", RGBA8(245, 245, 248, a), 13);

        draw_button_box(524.0f, 492.0f, 140.0f, 38.0f,
                        RGBA8(205, 45, 120, bar_a), RGBA8(255, 120, 190, a),
                        "Description [SQ]", RGBA8(245, 245, 248, a), 13);

        draw_button_box(676.0f, 492.0f, 130.0f, 38.0f,
                        RGBA8(0, 140, 190, bar_a), RGBA8(0, 185, 245, a),
                        "Comments [\xCE\x94]", RGBA8(245, 245, 248, a), 13);

        draw_button_box(818.0f, 492.0f, 118.0f, 38.0f,
                        RGBA8(30, 44, 68, bar_a), RGBA8(120, 145, 185, a),
                        "Back (O)", RGBA8(245, 245, 248, a), 13);
    }
}

void ui_draw_description_modal(const VideoItem *item, int scroll_line) {
    if (!item) return;

    pv_fill_rect(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, RGBA8(0, 0, 0, 185));

    float mx = 90.0f;
    float my = 54.0f;
    float mw = 780.0f;
    float mh = 436.0f;

    pv_fill_rect(mx + 6, my + 8, mw, mh, RGBA8(0, 0, 0, 140));
    pv_fill_rect(mx, my, mw, mh, RGBA8(12, 20, 36, 248));

    pv_fill_rect(mx, my, mw, 3, COLOR_BRAND_CYAN);
    pv_draw_line(mx, my, mx, my + mh, RGBA8(40, 65, 105, 255));
    pv_draw_line(mx + mw, my, mx + mw, my + mh, RGBA8(40, 65, 105, 255));
    pv_draw_line(mx, my + mh, mx + mw, my + mh, RGBA8(40, 65, 105, 255));

    ui_draw_text(mx + 24, my + 34, COLOR_BRAND_CYAN, 20, "Video Description & Metadata [SQ]");
    pv_draw_line(mx + 24, my + 46, mx + mw - 24, my + 46, RGBA8(30, 50, 80, 255));

    char truncated_title[74];
    size_t tlen = strlen(item->title);
    if (tlen <= 66) {
        snprintf(truncated_title, sizeof(truncated_title), "%s", item->title);
    } else {
        memcpy(truncated_title, item->title, 66);
        memcpy(truncated_title + 66, "...", 4);
    }
    ui_draw_text(mx + 24, my + 76, COLOR_TEXT_LIGHT, 17, truncated_title);

    char views_buf[40];
    format_views_commas(item->view_count, views_buf, sizeof(views_buf));
    char meta[512];
    snprintf(meta, sizeof(meta), "Channel: %s   |   Views: %s   |   Published: %s",
             item->author, views_buf, item->published_text[0] ? item->published_text : "N/A");
    ui_draw_text(mx + 24, my + 104, COLOR_HIGHLIGHT_AMBER, 14, meta);

    pv_fill_rect(mx + 24, my + 120, mw - 48, 254, RGBA8(6, 10, 18, 245));

    const char *desc = (strlen(item->description) > 0) ? item->description : "No description provided.";
    int len = (int)strlen(desc);
    int start = 0;
    int line_idx = 0;
    int drawn = 0;
    int max_visible = 10;
    if (scroll_line < 0) scroll_line = 0;

    char line_buf[88];
    while (start < len) {
        int take = 78;
        if (start + take > len) take = len - start;

        int space_pos = -1;
        if (start + take < len) {
            for (int k = take - 1; k >= 20; k--) {
                if (desc[start + k] == ' ' || desc[start + k] == '\n') {
                    space_pos = k;
                    break;
                }
            }
        }
        if (space_pos > 0) take = space_pos;

        if (line_idx >= scroll_line && drawn < max_visible) {
            memcpy(line_buf, desc + start, (size_t)take);
            line_buf[take] = '\0';
            ui_draw_text(mx + 36, my + 144 + (drawn * 23), COLOR_TEXT_LIGHT, 14, line_buf);
            drawn++;
        }
        line_idx++;
        start += take;
        while (start < len && (desc[start] == ' ' || desc[start] == '\n' || desc[start] == '\r')) start++;
    }

    draw_button_box(mx + mw - 180.0f, my + mh - 44.0f, 156.0f, 32.0f,
                    RGBA8(0, 130, 195, 235), COLOR_BRAND_CYAN,
                    "Close (Circle / [SQ])", COLOR_TEXT_LIGHT, 12);
}

void ui_draw_comments_modal(const CommentList *comments, int scroll_line) {
    pv_fill_rect(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, RGBA8(0, 0, 0, 185));

    float mx = 80.0f;
    float my = 40.0f;
    float mw = 800.0f;
    float mh = 464.0f;

    pv_fill_rect(mx + 6, my + 8, mw, mh, RGBA8(0, 0, 0, 140));
    pv_fill_rect(mx, my, mw, mh, RGBA8(12, 20, 36, 248));

    pv_fill_rect(mx, my, mw, 3, COLOR_BRAND_CYAN);
    pv_draw_line(mx, my, mx, my + mh, RGBA8(40, 65, 105, 255));
    pv_draw_line(mx + mw, my, mx + mw, my + mh, RGBA8(40, 65, 105, 255));
    pv_draw_line(mx, my + mh, mx + mw, my + mh, RGBA8(40, 65, 105, 255));

    ui_draw_text(mx + 24, my + 32, COLOR_BRAND_CYAN, 20, "Video Comments (\xCE\x94 TRIANGLE)");
    pv_draw_line(mx + 24, my + 44, mx + mw - 24, my + 44, RGBA8(30, 50, 80, 255));

    if (!comments || comments->count <= 0) {
        ui_draw_text_centered(mx + (mw * 0.5f), my + 200.0f, COLOR_TEXT_DIM, 16,
                              "No comments loaded or comments disabled.");
    } else {
        int visible = 4;
        if (scroll_line < 0) scroll_line = 0;
        if (scroll_line > comments->count - visible) scroll_line = comments->count - visible;
        if (scroll_line < 0) scroll_line = 0;

        for (int i = 0; i < visible && (scroll_line + i) < comments->count; i++) {
            int idx = scroll_line + i;
            const CommentItem *c = &comments->items[idx];
            float cy = my + 54.0f + (i * 92.0f);

            pv_fill_rect(mx + 24, cy, mw - 48, 84, RGBA8(6, 12, 22, 240));
            pv_draw_line(mx + 24, cy, mx + mw - 24, cy, RGBA8(35, 55, 85, 180));

            char header[256];
            if (c->published_text[0] != '\0') {
                snprintf(header, sizeof(header), "%s  *  %s  *  Likes: %ld",
                         c->author[0] ? c->author : "User", c->published_text, c->like_count);
            } else {
                snprintf(header, sizeof(header), "%s  *  Likes: %ld",
                         c->author[0] ? c->author : "User", c->like_count);
            }
            ui_draw_text(mx + 36, cy + 22, COLOR_HIGHLIGHT_AMBER, 14, header);

            char content_snip[180];
            size_t clen = strlen(c->content);
            if (clen <= 110) {
                snprintf(content_snip, sizeof(content_snip), "%s", c->content);
            } else {
                memcpy(content_snip, c->content, 106);
                memcpy(content_snip + 106, "...", 4);
            }
            ui_draw_text(mx + 36, cy + 50, COLOR_TEXT_LIGHT, 13, content_snip);
        }
    }

    draw_button_box(mx + mw - 190.0f, my + mh - 42.0f, 166.0f, 32.0f,
                    RGBA8(0, 130, 195, 235), COLOR_BRAND_CYAN,
                    "Close (Circle / \xCE\x94)", COLOR_TEXT_LIGHT, 12);
}

void ui_draw_channel_description_modal(const ChannelInfo *channel, int scroll_line) {
    if (!channel) return;

    pv_fill_rect(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, RGBA8(0, 0, 0, 185));

    float mx = 90.0f;
    float my = 54.0f;
    float mw = 780.0f;
    float mh = 436.0f;

    pv_fill_rect(mx + 6, my + 8, mw, mh, RGBA8(0, 0, 0, 140));
    pv_fill_rect(mx, my, mw, mh, RGBA8(12, 20, 36, 248));

    pv_fill_rect(mx, my, mw, 3, COLOR_HIGHLIGHT_AMBER);
    pv_draw_line(mx, my, mx, my + mh, RGBA8(40, 65, 105, 255));
    pv_draw_line(mx + mw, my, mx + mw, my + mh, RGBA8(40, 65, 105, 255));
    pv_draw_line(mx, my + mh, mx + mw, my + mh, RGBA8(40, 65, 105, 255));

    ui_draw_text(mx + 24, my + 34, COLOR_HIGHLIGHT_AMBER, 20, "Channel Bio & Full Description [SQ]");
    pv_draw_line(mx + 24, my + 46, mx + mw - 24, my + 46, RGBA8(30, 50, 80, 255));

    ui_draw_text(mx + 24, my + 76, COLOR_TEXT_LIGHT, 18, channel->author[0] ? channel->author : "Channel Info");

    char sub_str[40];
    format_views_commas(channel->sub_count, sub_str, sizeof(sub_str));
    char meta[128];
    snprintf(meta, sizeof(meta), "Subscribers: %s   |   ID: %s", sub_str, channel->author_id);
    ui_draw_text(mx + 24, my + 104, COLOR_BRAND_CYAN, 14, meta);

    pv_fill_rect(mx + 24, my + 120, mw - 48, 254, RGBA8(6, 10, 18, 245));

    const char *desc = (strlen(channel->description) > 0) ? channel->description : "No description provided for this channel.";
    int len = (int)strlen(desc);
    int start = 0;
    int line_idx = 0;
    int drawn = 0;
    int max_visible = 10;
    if (scroll_line < 0) scroll_line = 0;

    char line_buf[88];
    while (start < len) {
        int take = 78;
        if (start + take > len) take = len - start;

        int space_pos = -1;
        if (start + take < len) {
            for (int k = take - 1; k >= 20; k--) {
                if (desc[start + k] == ' ' || desc[start + k] == '\n') {
                    space_pos = k;
                    break;
                }
            }
        }
        if (space_pos > 0) take = space_pos;

        if (line_idx >= scroll_line && drawn < max_visible) {
            memcpy(line_buf, desc + start, (size_t)take);
            line_buf[take] = '\0';
            ui_draw_text(mx + 36, my + 144 + (drawn * 23), COLOR_TEXT_LIGHT, 14, line_buf);
            drawn++;
        }
        line_idx++;
        start += take;
        while (start < len && (desc[start] == ' ' || desc[start] == '\n' || desc[start] == '\r')) start++;
    }

    draw_button_box(mx + mw - 180.0f, my + mh - 44.0f, 156.0f, 32.0f,
                    RGBA8(217, 119, 6, 235), COLOR_HIGHLIGHT_AMBER,
                    "Close (Circle / [SQ])", COLOR_TEXT_LIGHT, 12);
}

void ui_draw_channel_view(const ChannelInfo *channel, const VideoList *videos,
                          int selected_tab, int selected_video_idx, int desc_modal_open,
                          int desc_scroll) {
    pv_fill_rect(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, COLOR_BRAND_NAVY);
    if (channel) {
        ui_fetch_channel_assets(channel);
    }

    /* Channel Banner Header (960x157) */
    pv_fill_rect(0, 0, SCREEN_WIDTH, 157, RGBA8(16, 28, 52, 255));
    if (channel && channel->banner_url[0] != '\0') {
        SDL_Texture *banner_tex = ui_get_cached_thumbnail(channel->banner_url);
        if (banner_tex) {
            int bw = 0, bh = 0;
            if (SDL_QueryTexture(banner_tex, NULL, NULL, &bw, &bh) == 0 && bw > 0 && bh > 0) {
                pv_draw_texture_scale(banner_tex, 0, 0, (float)SCREEN_WIDTH / (float)bw, 157.0f / (float)bh);
                pv_fill_rect(0, 0, SCREEN_WIDTH, 157, RGBA8(0, 0, 0, 80));
            }
        }
    }
    pv_draw_line(0, 157, SCREEN_WIDTH, 157, COLOR_BRAND_CYAN);

    /* Channel Squared Avatar Icon (X: 24..104, Y: 62..142) */
    float icon_x = 24.0f;
    float icon_y = 62.0f;
    float icon_w = 80.0f;
    float icon_h = 80.0f;

    pv_fill_rect(icon_x - 3.0f, icon_y - 3.0f, icon_w + 6.0f, icon_h + 6.0f, COLOR_HIGHLIGHT_AMBER);
    pv_fill_rect(icon_x, icon_y, icon_w, icon_h, RGBA8(8, 14, 28, 255));

    if (channel && channel->avatar_url[0] != '\0') {
        SDL_Texture *avatar_tex = ui_get_cached_thumbnail(channel->avatar_url);
        if (avatar_tex) {
            int aw = 0, ah = 0;
            if (SDL_QueryTexture(avatar_tex, NULL, NULL, &aw, &ah) == 0 && aw > 0 && ah > 0) {
                pv_draw_texture_scale(avatar_tex, icon_x, icon_y, icon_w / (float)aw, icon_h / (float)ah);
            }
        }
    }

    /* Channel Name & Sub Count (X: 118, Y: 98 / 126) */
    if (channel) {
        ui_draw_text(118, 98, COLOR_TEXT_LIGHT, 22, channel->author[0] ? channel->author : "YouTube Channel");

        char sub_str[40];
        format_views_commas(channel->sub_count, sub_str, sizeof(sub_str));
        char stats_buf[128];
        snprintf(stats_buf, sizeof(stats_buf), "%s subscribers", sub_str);
        ui_draw_text(118, 126, COLOR_HIGHLIGHT_AMBER, 14, stats_buf);
    }

    /* Channel Description Snippet (Y: 158..194) */
    pv_fill_rect(0, 158, SCREEN_WIDTH, 36, RGBA8(12, 20, 36, 245));
    pv_draw_line(0, 194, SCREEN_WIDTH, 194, RGBA8(35, 55, 85, 255));

    if (channel && channel->description[0] != '\0') {
        char desc_snip[120];
        size_t dlen = strlen(channel->description);
        if (dlen <= 75) {
            snprintf(desc_snip, sizeof(desc_snip), "%s", channel->description);
        } else {
            memcpy(desc_snip, channel->description, 72);
            memcpy(desc_snip + 72, "...", 4);
        }
        ui_draw_text(20, 180, COLOR_TEXT_DIM, 13, desc_snip);
    } else {
        ui_draw_text(20, 180, COLOR_TEXT_DIM, 13, "Official YouTube Channel");
    }

    /* Bio button / Square hint on right of description snippet */
    draw_button_box(SCREEN_WIDTH - 170.0f, 161.0f, 150.0f, 30.0f,
                    RGBA8(205, 45, 120, 230), RGBA8(255, 120, 190, 255),
                    "Full Bio [SQ]", COLOR_TEXT_LIGHT, 12);

    /* Category Tabs: Home, Videos, Shorts, Live, Playlists (Y: 198..230) */
    const char *tabs[] = {"Home", "Videos", "Shorts", "Live", "Playlists"};
    int num_tabs = 5;
    float tab_w = 176.0f;
    float tab_start_x = 20.0f;
    float tab_y = 198.0f;

    for (int t = 0; t < num_tabs; t++) {
        float tx = tab_start_x + (t * (tab_w + 10.0f));
        int is_active = (t == selected_tab);
        unsigned int bg = is_active ? RGBA8(0, 140, 210, 240) : RGBA8(18, 30, 52, 210);
        unsigned int border = is_active ? COLOR_HIGHLIGHT_AMBER : RGBA8(40, 65, 100, 200);
        draw_button_box(tx, tab_y, tab_w, 32.0f, bg, border, tabs[t],
                        is_active ? COLOR_HIGHLIGHT_AMBER : COLOR_TEXT_LIGHT, 14);
    }

    /* Channel Videos Feed (Y: 236..530) */
    int card_h = 68;
    int gap = 6;
    int start_y = 236;
    int visible = 4;

    int offset = 0;
    if (selected_video_idx >= visible) {
        offset = selected_video_idx - visible + 1;
    }

    if (videos && videos->count > 0) {
        ui_fetch_one_visible_thumbnail(videos, offset, visible);

        for (int i = 0; i < visible && (offset + i) < videos->count; i++) {
            int idx = offset + i;
            float cy = (float)(start_y + (i * (card_h + gap)));
            ui_draw_video_card(20, cy, 920, (float)card_h, &videos->items[idx], (idx == selected_video_idx));
        }
    } else {
        ui_draw_text_centered(480.0f, 350.0f, COLOR_TEXT_DIM, 16,
                              "No content available under this category tab.");
    }

    /* Full Channel Description Modal */
    if (desc_modal_open && channel) {
        ui_draw_channel_description_modal(channel, desc_scroll);
    }
}
