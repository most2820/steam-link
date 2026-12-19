#include "platform/ui_renderer.h"
#include "artwork.h"
#include "gfx_backend.h"
#include "mainpanel_assets.h"
#include "platform/system.h"
#include "services/i18n.h"
#include <SDL.h>
#include <SDL_ttf.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define FONT_SIZE_COUNT 10
static const int sizes[FONT_SIZE_COUNT] = {24, 26, 28, 30, 32, 36, 40, 44, 72, 80};
typedef struct glyph {
    uint32_t code;
    int size, w, h, advance, left, top;
    sl_gfx_texture *texture;
    uint64_t used;
} glyph;
struct sl_ui_renderer {
    sl_gfx *renderer;
    TTF_Font *fonts[3][FONT_SIZE_COUNT];
    glyph cache[512];
    uint64_t tick;
    sl_gfx_texture *backdrop, *outline, *overlay;
    sl_gfx_texture *icons[SL_MP_COUNT];
    sl_ui_model *base_ui;
    sl_artwork *artwork;
    struct {
        uint64_t id, used, ready_at;
        sl_gfx_texture *texture, *blurred, *grayscale;
        int w, h;
    } covers[8];
    float text_alpha;
    bool painted, focus_valid;
    sl_page page;
    int focus_id;
    uint64_t focus_at, title_at, title_host;
    int title_focus;
    char title_text[512];
    struct {
        uint64_t id, used;
        int language;
        char name[512];
    } titles[16];
    sl_gfx_frect focus_from, focus_to, focus_box;
};
/* Steam official dark palette: #171a21 / #1b2838 / #2a475e + accent #66c0f4. */
static const sl_gfx_color kTile = {0, 133, 204, 255}, kTileDim = {0, 105, 170, 255};
static sl_gfx_color bg = {23, 26, 33, 255}, panel = {42, 71, 94, 255},
                    accent = {102, 192, 244, 255}, fg = {245, 249, 255, 255},
                    muted = {170, 184, 198, 255}, green = {78, 201, 102, 255},
                    amber = {255, 183, 77, 255}, violet = {179, 158, 238, 255},
                    coral = {239, 130, 130, 255};
static void rect(sl_gfx *r, sl_gfx_rect box, sl_gfx_color c) {
    sl_gfx_draw_color(r, c.r, c.g, c.b, c.a);
    sl_gfx_fill(r, &box);
}
static void rounded(sl_gfx *r, sl_gfx_rect b, int radius, sl_gfx_color c) {
    rect(r, (sl_gfx_rect){b.x, b.y + radius, b.w, b.h - 2 * radius}, c);
    for (int y = 0; y < radius; ++y) {
        float dy = radius - y - .5f;
        float edge = radius - sqrtf(radius * radius - dy * dy);
        int inset = (int)edge;
        sl_gfx_draw_color(r, c.r, c.g, c.b, c.a);
        sl_gfx_line(r, b.x + inset + 1, b.y + y, b.x + b.w - inset - 2, b.y + y);
        sl_gfx_line(r, b.x + inset + 1, b.y + b.h - y - 1, b.x + b.w - inset - 2,
                    b.y + b.h - y - 1);
        sl_gfx_draw_color(r, c.r, c.g, c.b, (Uint8)(c.a * (1.f - edge + inset)));
        sl_gfx_point(r, b.x + inset, b.y + y);
        sl_gfx_point(r, b.x + b.w - inset - 1, b.y + y);
        sl_gfx_point(r, b.x + inset, b.y + b.h - y - 1);
        sl_gfx_point(r, b.x + b.w - inset - 1, b.y + b.h - y - 1);
    }
}
static float ease(uint64_t elapsed, float duration) {
    float t = elapsed / duration;
    if (t >= 1.f)
        return 1.f;
    float remaining = 1.f - t;
    return 1.f - remaining * remaining * remaining;
}
static sl_gfx_color mix(sl_gfx_color a, sl_gfx_color b, float t) {
    return (sl_gfx_color){a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t,
                          a.a + (b.a - a.a) * t};
}
static void line(sl_gfx *r, int x1, int y1, int x2, int y2, sl_gfx_color c) {
    sl_gfx_draw_color(r, c.r, c.g, c.b, c.a);
    sl_gfx_line(r, x1, y1, x2, y2);
    sl_gfx_line(r, x1, y1 + 1, x2, y2 + 1);
}
static void play_icon(sl_gfx *r, int x, int y, int size, sl_gfx_color color) {
    sl_gfx_draw_color(r, color.r, color.g, color.b, color.a);
    for (int i = 0; i < size; ++i) {
        int half = (size - i) / 2;
        sl_gfx_line(r, x + i, y - half, x + i, y + half);
    }
}
static void monitor(sl_gfx *r, int x, int y, int size, sl_gfx_color color) {
    rounded(r, (sl_gfx_rect){x, y, size, size * 2 / 3}, 6, color);
    rounded(r, (sl_gfx_rect){x + 2, y + 2, size - 4, size * 2 / 3 - 4}, 4,
            (sl_gfx_color){4, 34, 70, 255});
    line(r, x + size / 2, y + size * 2 / 3, x + size / 2, y + size * 2 / 3 + 7, color);
    line(r, x + size / 2 - 9, y + size * 2 / 3 + 8, x + size / 2 + 9, y + size * 2 / 3 + 8, color);
}

/* Vector icons of the original Steam Link design, drawn with sl_gfx primitives. */
static void fill_circle(sl_gfx *r, int cx, int cy, int radius, sl_gfx_color c) {
    if (radius <= 0)
        return;
    sl_gfx_draw_color(r, c.r, c.g, c.b, c.a);
    for (int dy = -radius; dy <= radius; ++dy) {
        int dx = (int)sqrtf((float)(radius * radius - dy * dy));
        sl_gfx_line(r, cx - dx, cy + dy, cx + dx, cy + dy);
    }
}

static void circle_outline(sl_gfx *r, int cx, int cy, int radius, sl_gfx_color c, int thickness) {
    for (int t = 0; t < thickness; ++t) {
        int rad = radius - t;
        if (rad <= 0)
            break;
        sl_gfx_draw_color(r, c.r, c.g, c.b, c.a);
        int x = rad, y = 0, err = 1 - x;
        while (x >= y) {
            sl_gfx_point(r, cx + x, cy + y);
            sl_gfx_point(r, cx + y, cy + x);
            sl_gfx_point(r, cx - y, cy + x);
            sl_gfx_point(r, cx - x, cy + y);
            sl_gfx_point(r, cx - x, cy - y);
            sl_gfx_point(r, cx - y, cy - x);
            sl_gfx_point(r, cx + y, cy - x);
            sl_gfx_point(r, cx + x, cy - y);
            ++y;
            if (err < 0)
                err += 2 * y + 1;
            else {
                --x;
                err += 2 * (y - x) + 1;
            }
        }
    }
}

static void thick_line(sl_gfx *r, int x0, int y0, int x1, int y1, sl_gfx_color c, int thickness) {
    sl_gfx_draw_color(r, c.r, c.g, c.b, c.a);
    for (int i = -thickness / 2; i <= thickness / 2; ++i)
        sl_gfx_line(r, x0, y0 + i, x1, y1 + i);
}

static void fill_triangle(sl_gfx *r, int x0, int y0, int x1, int y1, int x2, int y2,
                          sl_gfx_color c) {
    sl_gfx_draw_color(r, c.r, c.g, c.b, c.a);
    int min_y = y0 < y1 ? y0 : y1;
    if (y2 < min_y)
        min_y = y2;
    int max_y = y0 > y1 ? y0 : y1;
    if (y2 > max_y)
        max_y = y2;
    int ax[3] = {x0, x1, x2}, ay[3] = {y0, y1, y2};
    int bx[3] = {x1, x2, x0}, by[3] = {y1, y2, y0};
    for (int y = min_y; y <= max_y; ++y) {
        int xa = 0x7fffffff, xb = -0x7fffffff - 1;
        for (int k = 0; k < 3; ++k) {
            int lo = ay[k] < by[k] ? ay[k] : by[k];
            int hi = ay[k] > by[k] ? ay[k] : by[k];
            if (ay[k] == by[k] || y < lo || y > hi)
                continue;
            int x = ax[k] +
                  (int)((float)(bx[k] - ax[k]) * (float)(y - ay[k]) / (float)(by[k] - ay[k]));
            if (x < xa)
                xa = x;
            if (x > xb)
                xb = x;
        }
        if (xa <= xb)
            sl_gfx_line(r, xa, y, xb, y);
    }
}

static void arc_line(sl_gfx *r, int cx, int cy, int radius, int from_deg, int to_deg,
                     sl_gfx_color c, int thickness) {
    int px = 0, py = 0;
    bool first = true;
    for (int a = from_deg; a <= to_deg; ++a) {
        float rad = (float)a * 3.14159265f / 180.0f;
        int x = cx + (int)(sinf(rad) * radius);
        int y = cy - (int)(cosf(rad) * radius);
        if (!first)
            thick_line(r, px, py, x, y, c, thickness);
        px = x;
        py = y;
        first = false;
    }
}

static void rect_outline(sl_gfx *r, int x, int y, int w, int h, sl_gfx_color c, int thickness) {
    sl_gfx_draw_color(r, c.r, c.g, c.b, c.a);
    for (int i = 0; i < thickness; ++i) {
        sl_gfx_line(r, x + i, y + i, x + w - 1 - i, y + i);
        sl_gfx_line(r, x + i, y + h - 1 - i, x + w - 1 - i, y + h - 1 - i);
        sl_gfx_line(r, x + i, y + i, x + i, y + h - 1 - i);
        sl_gfx_line(r, x + w - 1 - i, y + i, x + w - 1 - i, y + h - 1 - i);
    }
}

static void check_icon(sl_gfx *r, int cx, int cy, int radius, sl_gfx_color c) {
    fill_circle(r, cx, cy, radius, c);
    thick_line(r, cx - 9, cy, cx - 3, cy + 7, fg, 4);
    thick_line(r, cx - 3, cy + 7, cx + 10, cy - 8, fg, 4);
}

static void gear_icon(sl_gfx *r, int cx, int cy, int radius, sl_gfx_color c) {
    circle_outline(r, cx, cy, radius, c, 3);
    circle_outline(r, cx, cy, radius / 2, c, 3);
    for (int i = 0; i < 8; ++i) {
        float a = (float)i * 3.14159265f / 4.0f;
        int x0 = cx + (int)(cosf(a) * (radius + 2));
        int y0 = cy + (int)(sinf(a) * (radius + 2));
        int x1 = cx + (int)(cosf(a) * (radius + 7));
        int y1 = cy + (int)(sinf(a) * (radius + 7));
        thick_line(r, x0, y0, x1, y1, c, 5);
    }
}

static void wifi_icon(sl_gfx *r, int cx, int cy, sl_gfx_color c) {
    arc_line(r, cx, cy, 14, -55, 55, c, 3);
    arc_line(r, cx, cy, 24, -55, 55, c, 3);
    arc_line(r, cx, cy, 34, -55, 55, c, 3);
    fill_circle(r, cx, cy, 4, c);
}

static void touch_icon(sl_gfx *r, int x, int y, int w, int h, sl_gfx_color c) {
    rect_outline(r, x, y, w, h, c, 2);
    rect_outline(r, x + w - 32, y + h - 46, 30, 50, c, 2);
    fill_circle(r, x + w - 17, y + h / 2, 11, c);
}

static void steam_logo(sl_gfx *r, int cx, int cy, int radius, sl_gfx_color fgc,
                       sl_gfx_color bgc) {
    if (radius <= 0)
        return;
    fill_circle(r, cx, cy, radius, fgc);
    int inner = (int)(radius * 0.30f);
    fill_circle(r, cx + inner / 2, cy - inner / 2, inner, bgc);
    int px = cx - (int)(radius * 0.34f);
    int py = cy + (int)(radius * 0.34f);
    int small = radius * 22 / 100;
    if (small < 2)
        small = 2;
    thick_line(r, px, py, cx + inner / 2, cy - inner / 2, bgc, small);
    fill_circle(r, px, py, small, fgc);
    fill_circle(r, cx + inner / 2, cy - inner / 2, (int)(inner * 0.55f), fgc);
}

static void desktop_icon(sl_gfx *r, int cx, int cy, int w, int h, sl_gfx_color c) {
    int lw = w / 42;
    if (lw < 2)
        lw = 2;
    int mon_w = (int)(w * 0.70f), mon_h = (int)(h * 0.64f);
    int left = cx - w / 2, top = cy - h / 2;
    int screen_x = left, screen_y = top + h / 10;
    rect_outline(r, screen_x, screen_y, mon_w, mon_h, c, lw);
    int stand_y = screen_y + mon_h;
    thick_line(r, screen_x + mon_w / 2, stand_y, screen_x + mon_w / 2, stand_y + h / 14, c, lw);
    thick_line(r, screen_x + mon_w / 4, stand_y + h / 14, screen_x + 3 * mon_w / 4,
               stand_y + h / 14, c, lw);
    int logo_r = (mon_w < mon_h ? mon_w : mon_h) / 4;
    steam_logo(r, screen_x + mon_w / 2, screen_y + mon_h / 2, logo_r, c, kTileDim);
    int tower_w = (int)(w * 0.20f), tower_h = (int)(h * 0.80f);
    int tower_x = left + w - tower_w, tower_y = cy - tower_h / 2;
    rect_outline(r, tower_x, tower_y, tower_w, tower_h, c, lw);
    thick_line(r, tower_x + tower_w / 5, tower_y + tower_h / 5, tower_x + tower_w * 4 / 5,
               tower_y + tower_h / 5, c, lw);
    thick_line(r, tower_x + tower_w / 5, tower_y + tower_h / 5 + lw * 3,
               tower_x + tower_w * 4 / 5, tower_y + tower_h / 5 + lw * 3, c, lw);
    int dot = tower_w / 9;
    if (dot < 2)
        dot = 2;
    fill_circle(r, tower_x + tower_w / 2, tower_y + tower_h / 2 + tower_h / 12, dot, c);
    fill_circle(r, tower_x + tower_w / 2, tower_y + tower_h * 3 / 4, dot, c);
}

static void search_icon(sl_gfx *r, int cx, int cy, int radius, sl_gfx_color c) {
    circle_outline(r, cx - 8, cy - 8, radius, c, 6);
    thick_line(r, cx + 8, cy + 8, cx + 28, cy + 28, c, 7);
}
extern const unsigned char nsl_background[];
extern const size_t nsl_background_size;
static sl_gfx_texture *make_backdrop(sl_gfx *r) {
    SDL_Surface *s =
        SDL_LoadBMP_RW(SDL_RWFromConstMem(nsl_background, (int)nsl_background_size), 1);
    if (!s)
        return NULL;
    sl_gfx_texture *texture = sl_gfx_from_surface(r, s);
    SDL_FreeSurface(s);
    return texture;
}
static sl_gfx_texture *make_outline(sl_gfx *r) {
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, 64, 64, 32, SDL_PIXELFORMAT_RGBA32);
    if (!s)
        return NULL;
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            float qx = fabsf(x - 31.5f) - 18.f, qy = fabsf(y - 31.5f) - 18.f;
            float ax = fmaxf(qx, 0), ay = fmaxf(qy, 0);
            float distance = sqrtf(ax * ax + ay * ay) + fminf(fmaxf(qx, qy), 0) - 13.5f;
            float outer = fminf(1, fmaxf(0, .5f - distance));
            float inner = fminf(1, fmaxf(0, .5f - distance - 2));
            Uint8 *p = (Uint8 *)s->pixels + y * s->pitch + x * 4;
            p[0] = p[1] = p[2] = 255;
            p[3] = (Uint8)((outer - inner) * 255);
        }
    sl_gfx_texture *texture = sl_gfx_from_surface(r, s);
    SDL_FreeSurface(s);
    if (texture)
        sl_gfx_texture_blend(texture, SL_GFX_BLEND_ALPHA);
    return texture;
}
static void outline(sl_ui_renderer *r, sl_gfx_rect b) {
    if (!r->outline)
        return;
    sl_gfx_texture_color(r->outline, fg.r, fg.g, fg.b);
    const int source[] = {0, 16, 48, 64};
    int xs[] = {b.x, b.x + 16, b.x + b.w - 16, b.x + b.w};
    int ys[] = {b.y, b.y + 16, b.y + b.h - 16, b.y + b.h};
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 3; ++x) {
            if (x == 1 && y == 1)
                continue;
            sl_gfx_rect src = {source[x], source[y], source[x + 1] - source[x],
                               source[y + 1] - source[y]};
            sl_gfx_rect dst = {xs[x], ys[y], xs[x + 1] - xs[x], ys[y + 1] - ys[y]};
            sl_gfx_copy(r->renderer, r->outline, &src, &dst);
        }
}
static void animate_focus(sl_ui_renderer *r, const sl_ui_model *m) {
    bool page_changed = !r->painted || r->page != m->page;
    if (page_changed)
        r->title_focus = 0;
    if (page_changed) {
        r->page = m->page;
        r->focus_valid = false;
    }
    r->painted = true;
    const sl_control *target = NULL;
    for (int i = 0; i < m->layout.count; ++i)
        if (m->layout.controls[i].id == m->focus && !m->layout.controls[i].disabled)
            target = &m->layout.controls[i];
    if (!target) {
        r->focus_valid = false;
        return;
    }
    sl_gfx_frect dest = {(float)target->x, (float)target->y, (float)target->w, (float)target->h};
    if (m->page == SL_HOME || !r->focus_valid) {
        r->focus_from = r->focus_to = r->focus_box = dest;
        r->focus_id = m->focus;
        r->focus_at = m->now;
        r->focus_valid = true;
    } else if (r->focus_id != m->focus || memcmp(&dest, &r->focus_to, sizeof(dest))) {
        r->focus_from = r->focus_box;
        r->focus_to = dest;
        r->focus_id = m->focus;
        r->focus_at = m->now;
    }
    float t = ease(m->now >= r->focus_at ? m->now - r->focus_at : 0, 140);
    r->focus_box = (sl_gfx_frect){r->focus_from.x + (dest.x - r->focus_from.x) * t,
                                  r->focus_from.y + (dest.y - r->focus_from.y) * t,
                                  r->focus_from.w + (dest.w - r->focus_from.w) * t,
                                  r->focus_from.h + (dest.h - r->focus_from.h) * t};
}
static uint32_t utf8(const char **s) {
    const unsigned char *p = (const unsigned char *)*s;
    uint32_t c = *p++;
    int n = 0;
    if (c >= 0xf0) {
        c &= 7;
        n = 3;
    } else if (c >= 0xe0) {
        c &= 15;
        n = 2;
    } else if (c >= 0xc0) {
        c &= 31;
        n = 1;
    }
    for (int i = 0; i < n; ++i) {
        if ((*p & 0xc0) != 0x80) {
            *s = (const char *)p;
            return 0xfffd;
        }
        c = (c << 6) | (*p++ & 63);
    }
    *s = (const char *)p;
    return c;
}
static glyph *get_glyph(sl_ui_renderer *r, uint32_t code, int size) {
    int slot = 0;
    uint64_t oldest = UINT64_MAX;
    for (int i = 0; i < 512; ++i) {
        glyph *g = &r->cache[i];
        if (g->texture && g->code == code && g->size == size) {
            g->used = ++r->tick;
            return g;
        }
        if (g->used < oldest) {
            oldest = g->used;
            slot = i;
        }
    }
    int sz = 0;
    while (sz < FONT_SIZE_COUNT - 1 && sizes[sz] < size)
        sz++;
    TTF_Font *font = NULL;
    for (int f = 0; f < 3; ++f) {
        if (r->fonts[f][sz] && TTF_GlyphIsProvided32(r->fonts[f][sz], code)) {
            font = r->fonts[f][sz];
            break;
        }
    }
    if (!font)
        font = r->fonts[0][sz];
    if (!font)
        return NULL;
    SDL_Surface *surface = TTF_RenderGlyph32_Blended(font, code, (SDL_Color){255, 255, 255, 255});
    if (!surface)
        return NULL;
    glyph *g = &r->cache[slot];
    sl_gfx_destroy_texture(g->texture);
    *g = (glyph){.code = code, .size = size, .w = surface->w, .h = surface->h, .used = ++r->tick};
    TTF_GlyphMetrics32(font, code, NULL, NULL, NULL, NULL, &g->advance);
    /* Crop transparent font padding, retaining a common baseline across fallback
     * fonts. Point size is not the visible glyph height (notably Switch CJK). */
    SDL_Surface *rgba = SDL_ConvertSurfaceFormat(surface, SDL_PIXELFORMAT_RGBA32, 0);
    if (!rgba) {
        SDL_FreeSurface(surface);
        return NULL;
    }
    int left = rgba->w, right = -1, top = rgba->h, bottom = -1;
    for (int y = 0; y < rgba->h; ++y)
        for (int x = 0; x < rgba->w; ++x) {
            Uint8 *pixel = (Uint8 *)rgba->pixels + y * rgba->pitch + x * 4;
            if (pixel[3]) {
                if (x < left)
                    left = x;
                if (x > right)
                    right = x;
                if (y < top)
                    top = y;
                if (y > bottom)
                    bottom = y;
            }
        }
    sl_gfx_rect crop = right >= left ? (sl_gfx_rect){left, top, right - left + 1, bottom - top + 1}
                                     : (sl_gfx_rect){0, 0, 1, 1};
    g->left = crop.x;
    g->top = crop.y - TTF_FontAscent(font);
    g->w = crop.w;
    g->h = crop.h;
    SDL_Surface *trimmed =
        SDL_CreateRGBSurfaceWithFormat(0, crop.w, crop.h, 32, SDL_PIXELFORMAT_RGBA32);
    if (!trimmed) {
        SDL_FreeSurface(rgba);
        SDL_FreeSurface(surface);
        return NULL;
    }
    SDL_SetSurfaceBlendMode(rgba, SDL_BLENDMODE_NONE);
    SDL_Rect pixel_crop = {crop.x, crop.y, crop.w, crop.h};
    SDL_BlitSurface(rgba, &pixel_crop, trimmed, NULL);
    g->texture = sl_gfx_glyph_surface(r->renderer, trimmed);
    SDL_FreeSurface(trimmed);
    SDL_FreeSurface(rgba);
    SDL_FreeSurface(surface);
    return g;
}
static void draw_text(sl_ui_renderer *r, const char *s, int x, int y, int width, int height,
                      int size, sl_gfx_color color) {
    color.a = (Uint8)(color.a * r->text_alpha);
    int px = x, py = y, line = size + 10;
    while (*s) {
        uint32_t cp = utf8(&s);
        if (cp == '\n') {
            px = x;
            py += line;
            continue;
        }
        glyph *g = get_glyph(r, cp, size);
        if (!g)
            continue;
        if (px + g->advance > x + width) {
            px = x;
            py += line;
        }
        if (py + size > y + height) {
            glyph *dot = get_glyph(r, 0x2026, size);
            if (dot) {
                sl_gfx_texture_color(dot->texture, color.r, color.g, color.b);
                sl_gfx_texture_alpha(dot->texture, color.a);
                sl_gfx_rect dst = {x + width - dot->w, y + height - line + size + dot->top, dot->w,
                                   dot->h};
                sl_gfx_copy(r->renderer, dot->texture, NULL, &dst);
            }
            break;
        }
        sl_gfx_texture_color(g->texture, color.r, color.g, color.b);
        sl_gfx_texture_alpha(g->texture, color.a);
        sl_gfx_rect dst = {px + g->left, py + size + g->top, g->w, g->h};
        sl_gfx_copy(r->renderer, g->texture, NULL, &dst);
        px += g->advance;
    }
}
static int text_width(sl_ui_renderer *r, const char *s, int size) {
    int width = 0;
    while (*s) {
        glyph *g = get_glyph(r, utf8(&s), size);
        if (g)
            width += g->advance;
    }
    return width;
}
static int centered_y(sl_ui_renderer *r, const char *s, int size, int y, int height, int width) {
    int top = 0, bottom = 0, advance = 0, line = 0;
    bool any = false;
    while (*s) {
        uint32_t cp = utf8(&s);
        if (cp == '\n') {
            line += size + 10;
            advance = 0;
            continue;
        }
        glyph *g = get_glyph(r, cp, size);
        if (!g)
            continue;
        if (advance + g->advance > width) {
            if (line + size + 10 >= height)
                break;
            line += size + 10;
            advance = 0;
        }
        if (cp != ' ') {
            if (!any || g->top + line < top)
                top = g->top + line;
            if (!any || g->top + line + g->h > bottom)
                bottom = g->top + line + g->h;
            any = true;
        }
        advance += g->advance;
    }
    return y + (height - (bottom - top)) / 2 - size - top;
}
static const char *localized_title(sl_ui_renderer *r, uint64_t id, const char *fallback) {
    int language = sl_i18n_resolved(), slot = -1;
    for (int i = 0; i < 16; ++i)
        if (r->titles[i].id == id && r->titles[i].language == language) {
            slot = i;
            break;
        }
    if (slot < 0) {
        slot = 0;
        for (int i = 1; i < 16; ++i)
            if (r->titles[i].used < r->titles[slot].used)
                slot = i;
        r->titles[slot].id = id;
        r->titles[slot].language = language;
        r->titles[slot].name[0] = 0;
    }
    r->titles[slot].used = ++r->tick;
    char name[512];
    if (sl_artwork_title(r->artwork, id, language, name, sizeof(name)))
        strcpy(r->titles[slot].name, name);
    return r->titles[slot].name[0] ? r->titles[slot].name : fallback;
}
/* A card title is always one line. Measure visible glyph bounds independently
 * of clipping so neither truncation nor scrolling changes its baseline. */
static void card_title(sl_ui_renderer *r, const char *label, sl_gfx_rect box, sl_gfx_rect viewport,
                       bool focused, const sl_ui_model *m) {
    char text[512];
    snprintf(text, sizeof(text), "%s", label);
    for (char *p = text; *p; ++p)
        if (*p == '\n' || *p == '\r')
            *p = ' ';
    const int size = 30;
    int measured = text_width(r, text, size), top = 0, bottom = 0;
    bool any = false;
    for (const char *p = text; *p;) {
        uint32_t cp = utf8(&p);
        glyph *g = get_glyph(r, cp, size);
        if (g && cp != ' ') {
            if (!any || g->top < top)
                top = g->top;
            if (!any || g->top + g->h > bottom)
                bottom = g->top + g->h;
            any = true;
        }
    }
    float offset = 0.f;
    if (focused) {
        if (r->title_focus != m->focus || r->title_host != m->games_host ||
            strcmp(r->title_text, text) || m->games_dragging ||
            fabsf(m->games_target - m->games_scroll) > .5f) {
            r->title_focus = m->focus;
            r->title_host = m->games_host;
            snprintf(r->title_text, sizeof(r->title_text), "%s", text);
            r->title_at = m->now;
        }
        if (measured > box.w && m->now >= r->title_at) {
            float travel = (measured - box.w) / 30.f; /* 30 pixels / second. */
            float t = fmodf((m->now - r->title_at) / 1000.f, 2.f * travel + 2.4f);
            if (t > 1.2f && t <= 1.2f + travel)
                offset = (t - 1.2f) * 30.f;
            else if (t > 1.2f + travel && t <= 2.4f + travel)
                offset = measured - box.w;
            else if (t > 2.4f + travel)
                offset = (2.4f + 2.f * travel - t) * 30.f;
        }
    }
    sl_gfx_rect clip;
    if (!sl_gfx_intersect(&box, &viewport, &clip))
        return;
    sl_gfx_clip(r->renderer, &clip);
    int baseline = box.y + (box.h - (bottom - top)) / 2 - top;
    bool truncated = !focused && measured > box.w;
    int dots = truncated ? text_width(r, "...", size) : 0;
    int pen = box.x - (int)offset;
    const char *p = text;
    while (*p) {
        glyph *g = get_glyph(r, utf8(&p), size);
        if (!g)
            continue;
        if (truncated && pen + g->advance > box.x + box.w - dots)
            break;
        sl_gfx_texture_color(g->texture, fg.r, fg.g, fg.b);
        sl_gfx_texture_alpha(g->texture, (Uint8)(255 * r->text_alpha));
        sl_gfx_rect dst = {pen + g->left, baseline + g->top, g->w, g->h};
        sl_gfx_copy(r->renderer, g->texture, NULL, &dst);
        pen += g->advance;
    }
    if (truncated) {
        glyph *dot = get_glyph(r, '.', size);
        if (dot) {
            sl_gfx_texture_color(dot->texture, fg.r, fg.g, fg.b);
            sl_gfx_texture_alpha(dot->texture, (Uint8)(255 * r->text_alpha));
            for (int i = 0; i < 3; ++i) {
                sl_gfx_rect dst = {pen + dot->left, baseline + dot->top, dot->w, dot->h};
                sl_gfx_copy(r->renderer, dot->texture, NULL, &dst);
                pen += dot->advance;
            }
        }
    }
    sl_gfx_clip(r->renderer, NULL);
}
static void badge(sl_ui_renderer *r, const char *key, int x, int y, sl_gfx_color ink) {
    sl_gfx_rect b = {x, y, 34, 34};
    rounded(r->renderer, b, 17, ink);
    sl_gfx_color dark = ink.r < 80 ? fg : bg;
    dark.a = ink.a;
    draw_text(r, key, x + (34 - text_width(r, key, 24)) / 2, centered_y(r, key, 24, y, 34, 34), 34,
              44, 24, dark);
}
static void chevron(sl_gfx *r, int x, int y, sl_gfx_color c) {
    sl_gfx_draw_color(r, c.r, c.g, c.b, c.a);
    for (int k = 0; k < 2; ++k) {
        sl_gfx_line(r, x + k, y - 6, x + 6 + k, y);
        sl_gfx_line(r, x + 6 + k, y, x + k, y + 6);
    }
}
static sl_gfx_color action_color(sl_action a) {
    switch (a) {
    case SL_START:
    case SL_RECENT:
    case SL_BACK:
        return green;
    case SL_OPEN_SETTINGS:
    case SL_OPEN_AV_SETTINGS:
    case SL_OPEN_APP_SETTINGS:
    case SL_OPEN_BANDWIDTH:
    case SL_SET_BANDWIDTH:
    case SL_OPEN_QUALITY:
    case SL_SET_QUALITY:
    case SL_OPEN_RESOLUTION:
    case SL_SET_RESOLUTION:
    case SL_OPEN_GUIDE_KEY:
    case SL_SET_GUIDE_KEY:
        return violet;
    case SL_OPEN_MANUAL:
        return amber;
    case SL_OPEN_FORGET:
    case SL_CONFIRM_FORGET:
    case SL_OPEN_END_GAME:
    case SL_CONFIRM_END_GAME:
    case SL_CONFIRM_STOP:
        return coral;
    default:
        return accent;
    }
}
/* Native two-pixel pictograms, sharing the same 28px optical box. */
static void action_icon(sl_gfx *r, sl_action a, int x, int y, sl_gfx_color c) {
    if (a == SL_BACK || a == SL_START || a == SL_RECENT) {
        play_icon(r, x + 7, y + 14, 19, c);
    } else if (a == SL_OPEN_SETTINGS || a == SL_OPEN_APP_SETTINGS || a == SL_OPEN_BANDWIDTH ||
               a == SL_SET_QUALITY) {
        for (int i = 0; i < 3; ++i) {
            int yy = y + 6 + i * 8, xx = x + (i == 1 ? 17 : 9);
            line(r, x + 3, yy, x + 27, yy, c);
            rounded(r, (sl_gfx_rect){xx - 2, yy - 3, 5, 8}, 2, c);
        }
    } else if (a == SL_OPEN_FORGET || a == SL_CONFIRM_FORGET) {
        line(r, x + 4, y + 6, x + 26, y + 6, c);
        line(r, x + 11, y + 2, x + 19, y + 2, c);
        line(r, x + 7, y + 10, x + 9, y + 26, c);
        line(r, x + 23, y + 10, x + 21, y + 26, c);
        line(r, x + 9, y + 26, x + 21, y + 26, c);
    } else if (a == SL_OPEN_END_GAME || a == SL_CONFIRM_END_GAME || a == SL_OPEN_DISCONNECT ||
               a == SL_CONFIRM_STOP || a == SL_CONFIRM_EXIT) {
        line(r, x + 14, y + 2, x + 14, y + 15, c);
        for (int i = 0; i < 25; ++i) {
            float u = (50 + i * 260.f / 25) * 3.14159265f / 180;
            float v = (50 + (i + 1) * 260.f / 25) * 3.14159265f / 180;
            line(r, x + 14 + 11 * sinf(u), y + 15 - 11 * cosf(u), x + 14 + 11 * sinf(v),
                 y + 15 - 11 * cosf(v), c);
        }
    } else if (a == SL_SOUND) {
        line(r, x + 3, y + 10, x + 9, y + 10, c);
        line(r, x + 3, y + 18, x + 9, y + 18, c);
        line(r, x + 3, y + 10, x + 3, y + 18, c);
        line(r, x + 9, y + 10, x + 16, y + 4, c);
        line(r, x + 9, y + 18, x + 16, y + 24, c);
        line(r, x + 16, y + 4, x + 16, y + 24, c);
        line(r, x + 23, y + 8, x + 27, y + 14, c);
        line(r, x + 27, y + 14, x + 23, y + 20, c);
    } else if (a == SL_OPEN_LANGUAGE || a == SL_OPEN_NETWORK_SETTINGS) {
        for (int i = 0; i < 32; ++i) {
            float u = i * 6.2831853f / 32, v = (i + 1) * 6.2831853f / 32;
            line(r, x + 14 + 12 * cosf(u), y + 14 + 12 * sinf(u), x + 14 + 12 * cosf(v),
                 y + 14 + 12 * sinf(v), c);
            line(r, x + 14 + 6 * cosf(u), y + 14 + 12 * sinf(u), x + 14 + 6 * cosf(v),
                 y + 14 + 12 * sinf(v), c);
        }
        line(r, x + 2, y + 14, x + 26, y + 14, c);
    } else if (a == SL_OPEN_QUALITY || a == SL_OPEN_RESOLUTION || a == SL_OPEN_MANUAL ||
               a == SL_OPEN_AV_SETTINGS || a == SL_OPEN_HOST_SETTINGS) {
        monitor(r, x + 1, y + 3, 28, c);
    } else {
        rounded(r, (sl_gfx_rect){x + 2, y + 2, 26, 26}, 13, c);
        line(r, x + 14, y + 7, x + 14, y + 9, bg);
        line(r, x + 14, y + 13, x + 14, y + 22, bg);
    }
}
sl_ui_renderer *sl_ui_renderer_create(sl_gfx *native) {
    if (TTF_Init())
        return NULL;
    sl_ui_renderer *r = calloc(1, sizeof(*r));
    if (!r) {
        TTF_Quit();
        return NULL;
    }
    r->renderer = native;
    r->backdrop = make_backdrop(r->renderer);
    r->outline = make_outline(r->renderer);
    r->text_alpha = 1.f;
    r->base_ui = calloc(1, sizeof(*r->base_ui));
    r->overlay = sl_gfx_create_texture(r->renderer, SL_GFX_RGBA8, SL_GFX_TARGET, 1280, 720);
    if (r->overlay)
        sl_gfx_texture_blend(r->overlay, SL_GFX_BLEND_ALPHA);
    for (int i = 0; i < SL_MP_COUNT; ++i) {
        const sl_mp_asset *asset = &nsl_mainpanel_icons[i];
        sl_gfx_texture *texture = sl_gfx_create_texture(native, SL_GFX_RGBA8, SL_GFX_STATIC,
                                                        asset->width, asset->height);
        if (texture && sl_gfx_upload(texture, NULL, asset->pixels, asset->width * 4)) {
            sl_gfx_destroy_texture(texture);
            texture = NULL;
        }
        if (texture)
            sl_gfx_texture_blend(texture, SL_GFX_BLEND_ALPHA);
        r->icons[i] = texture;
    }
    for (int f = 0; f < 3; ++f) {
        size_t bytes;
        const char *path;
        const void *data = sl_system_font(f, &bytes, &path);
        for (int s = 0; s < FONT_SIZE_COUNT; ++s) {
            if (data && bytes)
                r->fonts[f][s] = TTF_OpenFontRW(SDL_RWFromConstMem(data, (int)bytes), 1, sizes[s]);
            else if (path)
                r->fonts[f][s] = TTF_OpenFont(path, sizes[s]);
        }
    }
    if (!r->base_ui || !r->fonts[0][0] || !r->fonts[1][0]) {
        sl_ui_renderer_destroy(r);
        return NULL;
    }
    sl_gfx_draw_blend(r->renderer, SL_GFX_BLEND_ALPHA);
    return r;
}
/* Precompute a small separable blur once per downloaded image. No readback,
 * allocation or filtering is needed during the launch animation. */
static sl_gfx_texture *blurred_cover(sl_ui_renderer *r, const sl_artwork_image *image) {
    int w = 192, h = (int)(192.f * image->height / image->width);
    if (h < 1)
        h = 1;
    if (h > 192)
        h = 192;
    unsigned char *pixels = malloc((size_t)w * h * 8);
    if (!pixels)
        return NULL;
    unsigned char *temp = pixels + w * h * 4;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            memcpy(pixels + (y * w + x) * 4,
                   image->pixels +
                       ((y * image->height / h) * image->width + x * image->width / w) * 4,
                   4);
    for (int pass = 0; pass < 2; ++pass) {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                for (int c = 0; c < 4; ++c) {
                    unsigned sum = 0;
                    for (int k = -1; k <= 1; ++k) {
                        int sx = x, sy = y;
                        if (pass % 2)
                            sy = y + k;
                        else
                            sx = x + k;
                        if (sx < 0)
                            sx = 0;
                        if (sx >= w)
                            sx = w - 1;
                        if (sy < 0)
                            sy = 0;
                        if (sy >= h)
                            sy = h - 1;
                        sum += pixels[(sy * w + sx) * 4 + c];
                    }
                    temp[(y * w + x) * 4 + c] = sum / 3;
                }
        memcpy(pixels, temp, (size_t)w * h * 4);
    }
    sl_gfx_texture *texture = sl_gfx_create_texture(r->renderer, SL_GFX_RGBA8, SL_GFX_STATIC, w, h);
    if (texture) {
        sl_gfx_upload(texture, NULL, pixels, w * 4);
        sl_gfx_texture_blend(texture, SL_GFX_BLEND_ALPHA);
        sl_gfx_texture_linear(texture, 1);
    }
    free(pixels);
    return texture;
}
static bool launch_background(sl_ui_renderer *r, const sl_ui_model *m) {
    bool handoff = m->page == SL_STREAM && m->now >= m->stream_started_at &&
                   m->now - m->stream_started_at < 180;
    if ((!handoff && m->page != SL_CONNECTING) || !m->intent.game_id)
        return false;
    int index = -1;
    for (int i = 0; i < 8; ++i)
        if (r->covers[i].id == m->intent.game_id && r->covers[i].texture)
            index = i;
    if (index < 0)
        return false;
    r->covers[index].used = ++r->tick;
    float t = fminf(1.f, (m->now >= m->launch_at ? m->now - m->launch_at : 0) / 420.f);
    /* Strong initial acceleration and a short settle, without spring overshoot. */
    float p = handoff ? 1.f : 1.f - powf(1.f - t, 4.f);
    float alpha = handoff ? 1.f - (m->now - m->stream_started_at) / 180.f : 1.f;
    int iw = r->covers[index].w, ih = r->covers[index].h;
    const sl_control *c = &m->launch_card;
    float start_scale = c->w ? fminf(c->w / (float)iw, c->h / (float)ih) : 0.f;
    float end_scale = fmaxf(1280.f / iw, 720.f / ih);
    float scale = start_scale + (end_scale - start_scale) * p;
    float cx = c->w ? c->x + c->w / 2.f : 640.f;
    float cy = c->h ? c->y + c->h / 2.f : 360.f;
    cx += (640.f - cx) * p;
    cy += (360.f - cy) * p;
    sl_gfx_frect dest = {cx - iw * scale / 2, cy - ih * scale / 2, iw * scale, ih * scale};
    {
        sl_gfx_texture_alpha(r->covers[index].texture, (Uint8)(255 * alpha));
        sl_gfx_copy_f(r->renderer, r->covers[index].texture, NULL, &dest);
    }
    if (r->covers[index].blurred) {
        sl_gfx_texture_alpha(r->covers[index].blurred, (Uint8)(90 * p * alpha));
        sl_gfx_copy_f(r->renderer, r->covers[index].blurred, NULL, &dest);
    }
    rect(r->renderer, (sl_gfx_rect){0, 0, 1280, 720},
         (sl_gfx_color){9, 12, 20, (Uint8)(120 * p * alpha)});
    return true;
}
static bool draw_cover(sl_ui_renderer *r, uint64_t id, sl_gfx_rect box, uint64_t now,
                       bool unavailable) {
    if (!r->artwork || !sl_artwork_appid(id))
        return false;
    int index = -1;
    for (int i = 0; i < 8; ++i)
        if (r->covers[i].id == id) {
            index = i;
            break;
        }
    if (index < 0) {
        sl_artwork_request(r->artwork, id);
        sl_artwork_image image;
        if (!sl_artwork_take(r->artwork, id, &image))
            return false;
        index = 0;
        for (int i = 1; i < 8; ++i)
            if (r->covers[i].used < r->covers[index].used)
                index = i;
        sl_gfx_destroy_texture(r->covers[index].texture);
        sl_gfx_destroy_texture(r->covers[index].blurred);
        sl_gfx_destroy_texture(r->covers[index].grayscale);
        r->covers[index].blurred = blurred_cover(r, &image);
        r->covers[index].texture = sl_gfx_create_texture(r->renderer, SL_GFX_RGBA8, SL_GFX_STATIC,
                                                         image.width, image.height);
        if (r->covers[index].texture) {
            sl_gfx_upload(r->covers[index].texture, NULL, image.pixels, image.width * 4);
            sl_gfx_texture_blend(r->covers[index].texture, SL_GFX_BLEND_ALPHA);
        }
        /* Reuse the decoded pixels once; no filtering or allocation on status changes. */
        for (size_t i = 0; i < (size_t)image.width * image.height; ++i) {
            unsigned char *pixel = image.pixels + i * 4;
            unsigned char gray = (77U * pixel[0] + 150U * pixel[1] + 29U * pixel[2]) >> 8;
            pixel[0] = pixel[1] = pixel[2] = gray;
        }
        r->covers[index].grayscale = sl_gfx_create_texture(r->renderer, SL_GFX_RGBA8, SL_GFX_STATIC,
                                                           image.width, image.height);
        if (r->covers[index].grayscale) {
            if (sl_gfx_upload(r->covers[index].grayscale, NULL, image.pixels, image.width * 4)) {
                sl_gfx_destroy_texture(r->covers[index].grayscale);
                r->covers[index].grayscale = NULL;
            } else
                sl_gfx_texture_blend(r->covers[index].grayscale, SL_GFX_BLEND_ALPHA);
        }
        r->covers[index].w = image.width;
        r->covers[index].h = image.height;
        free(image.pixels);
        r->covers[index].id = id;
        r->covers[index].ready_at = now;
    }
    r->covers[index].used = ++r->tick;
    sl_gfx_texture *texture = unavailable ? r->covers[index].grayscale : r->covers[index].texture;
    if (!texture)
        return false;
    /* Contain the complete header artwork; never crop the game's logo. */
    float scale = fminf((float)box.w / r->covers[index].w, (float)box.h / r->covers[index].h);
    int w = (int)(r->covers[index].w * scale), h = (int)(r->covers[index].h * scale);
    sl_gfx_rect target = {box.x + (box.w - w) / 2, box.y + (box.h - h) / 2, w, h};
    Uint8 alpha = (Uint8)(255.f * fminf(1.f, (float)(now - r->covers[index].ready_at) / 180.f));
    sl_gfx_texture_alpha(texture, alpha);
    sl_gfx_copy(r->renderer, texture, NULL, &target);
    return true;
}
static const sl_gfx_color kHomeButton = {7, 141, 219, 128}, kHomeHover = {26, 178, 255, 255},
                    kHomeDescription = {187, 197, 205, 255},
                    kHomeStatus = {157, 172, 184, 255};
static void home_icon(sl_ui_renderer *ur, int icon, int x, int y, Uint8 alpha) {
    sl_gfx_texture *texture = ur->icons[icon];
    if (!texture)
        return;
    sl_gfx_texture_alpha(texture, alpha);
    sl_gfx_rect dst = {x, y, nsl_mainpanel_icons[icon].width, nsl_mainpanel_icons[icon].height};
    sl_gfx_copy(ur->renderer, texture, NULL, &dst);
}
/* The original Steam Link MainPanel, laid out from shell.qss metrics. */
static void home_panel(sl_ui_renderer *ur, const sl_ui_model *m) {
    const sl_host_registry *reg = &m->store.registry;
    bool adding = sl_ui_adding_host(m);
    const sl_host *h = !adding && reg->selected >= 0 && reg->selected < reg->count
                           ? &reg->hosts[reg->selected]
                           : NULL;
    const char *brand = sl_tr(SL_T_BRAND);
    draw_text(ur, brand, 50, centered_y(ur, brand, 80, 50, 96, 700), 700, 110, 80, fg);
    const char *description = sl_tr(SL_T_MAIN_DESCRIPTION);
    draw_text(ur, description, 50, centered_y(ur, description, 30, 148, 44, 1180), 1180, 44, 30,
              kHomeDescription);
    if (adding) {
        const char *search = sl_tr(SL_T_SEARCHING);
        int width = text_width(ur, search, 30);
        int start_x = (1280 - width) / 2 - 40;
        search_icon(ur->renderer, start_x + 12, 236 + 25, 12, fg);
        draw_text(ur, search, (1280 - width) / 2, centered_y(ur, search, 30, 236, 50, width + 2),
                  width + 2, 50, 30, fg);
        int found = 0;
        for (int i = 0; i < reg->count; ++i)
            if (!reg->hosts[i].paired && sl_host_online(&reg->hosts[i], m->now))
                ++found;
        if (!m->cloud_ready) {
            const char *message = sl_tr(SL_T_CLOUD_SERVICE_UNAVAILABLE);
            int message_width = text_width(ur, message, 24);
            draw_text(ur, message, (1280 - message_width) / 2,
                      centered_y(ur, message, 24, found ? 662 : 514, 40, message_width + 2),
                      message_width + 2, 40, 24, muted);
        }
        return;
    }
    bool online = h && sl_host_online(h, m->now);
    char host_status[192];
    if (!h)
        snprintf(host_status, sizeof(host_status), "%s", sl_tr(SL_T_SEARCHING));
    else if (!online)
        snprintf(host_status, sizeof(host_status), "%s", sl_tr(SL_T_OFFLINE));
    else if (!h->paired)
        snprintf(host_status, sizeof(host_status), "%s", sl_tr(SL_T_READY_TO_PAIR));
    else
        snprintf(host_status, sizeof(host_status), "%s", h->name[0] ? h->name : h->address);
    bool controller = SDL_NumJoysticks() > 0;
    const char *labels[3] = {sl_tr(SL_T_COMPUTER), sl_tr(SL_T_CONTROLLER),
                             sl_tr(SL_T_NETWORK)};
    const char *texts[3] = {host_status, sl_tr(controller ? SL_T_CONNECTED : SL_T_NO_CONTROLLER),
                            sl_tr(m->network_ok ? SL_T_LOCAL_NETWORK : SL_T_NO_NETWORK)};
    const int icons[3] = {SL_MP_COMPUTER, SL_MP_GAMEPAD, SL_MP_NETWORK};
    const bool ready[3] = {h && online && h->paired, controller, m->network_ok};
    for (int i = 0; i < 3; ++i) {
        int y = 203 + i * 80;
        int w = nsl_mainpanel_icons[icons[i]].width;
        int h_icon = nsl_mainpanel_icons[icons[i]].height;
        home_icon(ur, icons[i], 405 + (100 - w) / 2, y + (80 - h_icon) / 2, 255);
        draw_text(ur, labels[i], 505, centered_y(ur, labels[i], 30, y, 40, 640), 640, 44, 30, fg);
        draw_text(ur, texts[i], 505, centered_y(ur, texts[i], 30, y + 40, 40, 640), 640, 44, 30,
                  kHomeStatus);
        if (ready[i])
            home_icon(ur, SL_MP_READY, 1178, y + 16, 255);
    }
}
/* Home controls are painted from the original icons and QSS button colours. */
static bool home_control(sl_ui_renderer *ur, const sl_ui_model *m, const sl_control *c) {
    sl_gfx *r = ur->renderer;
    const sl_host_registry *reg = &m->store.registry;
    const sl_host *h =
        !sl_ui_adding_host(m) && reg->selected >= 0 && reg->selected < reg->count
            ? &reg->hosts[reg->selected]
            : NULL;
    bool online = h && sl_host_online(h, m->now);
    bool focused = c->id == m->focus && !c->disabled;
    sl_gfx_rect box = {c->x, c->y, c->w, c->h};
    if (c->id == 10)
        return true;
    switch (c->action) {
    case SL_START: {
        bool enabled = online;
        rect(r, box, focused ? kHomeHover : kHomeButton);
        Uint8 alpha = enabled ? 255 : 204;
        home_icon(ur, SL_MP_PLAY, box.x + (box.w - 120) / 2, box.y + 16, alpha);
        sl_gfx_color ink = fg;
        ink.a = alpha;
        int measured = text_width(ur, c->label, 40);
        int x = measured <= box.w - 40 ? box.x + (box.w - measured) / 2 : box.x + 20;
        draw_text(ur, c->label, x,
                  centered_y(ur, c->label, 40, box.y + 140, 54, box.w - 40), box.w - 40, 54, 40,
                  ink);
        return true;
    }
    case SL_OPEN_SETTINGS:
        home_icon(ur, focused ? SL_MP_SETTINGS_HOVER : SL_MP_SETTINGS, box.x, box.y, 255);
        return true;
    case SL_OPEN_MANUAL:
    case SL_OPEN_REMOTE_PAIR:
    case SL_BACK: {
        bool disabled = c->disabled;
        if (focused && !disabled)
            rounded(r, (sl_gfx_rect){box.x - 2, box.y - 2, box.w + 4, box.h + 4}, 18, accent);
        rounded(r, box, 16, focused && !disabled ? kHomeHover : kHomeButton);
        sl_gfx_color ink = fg;
        if (disabled)
            ink.a = 204;
        int measured = text_width(ur, c->label, 30);
        int x = measured <= box.w - 32 ? box.x + (box.w - measured) / 2 : box.x + 16;
        draw_text(ur, c->label, x,
                  centered_y(ur, c->label, 30, box.y, box.h, box.w - 32), box.w - 32, box.h, 30,
                  ink);
        return true;
    }
    case SL_CONNECT_HOST: {
        const sl_host *fh =
            c->arg >= 0 && c->arg < reg->count ? &reg->hosts[c->arg] : NULL;
        const char *name = fh && fh->name[0] ? fh->name : fh ? fh->address : c->label;
        const char *status = sl_tr(SL_T_READY_TO_PAIR);
        rect(r, box, focused ? kHomeHover : kHomeButton);
        int status_width = text_width(ur, status, 22);
        int name_width = box.w - 48 - status_width - 16;
        if (name_width < 80)
            name_width = 80;
        draw_text(ur, name, box.x + 24,
                  centered_y(ur, name, 28, box.y, box.h, name_width), name_width, box.h, 28, fg);
        draw_text(ur, status, box.x + box.w - status_width - 24,
                  centered_y(ur, status, 22, box.y, box.h, status_width + 2), status_width + 2,
                  box.h, 22, muted);
        return true;
    }
    case SL_RECENT: {
        const sl_game *game = h && c->arg >= 0 && c->arg < SL_RECENT_LIMIT ? &h->games[c->arg] : NULL;
        const char *title = localized_title(ur, game ? game->id : 0, c->label);
        sl_gfx_color game_color = c->arg % 2 ? amber : violet;
        sl_gfx_rect art = {box.x, box.y, box.w, box.h};
        bool drawn = game && draw_cover(ur, game->id, art, m->now, c->disabled);
        if (!drawn) {
            rounded(r, art, 8, mix(panel, c->disabled ? muted : game_color, .16f));
            if (!c->disabled)
                play_icon(r, box.x + box.w / 2 - 10, box.y + box.h / 2 - 34, 28,
                          game_color);
            int y = box.y + box.h / 2 - 2;
            draw_text(ur, title, box.x + 14, y, box.w - 28, box.h - (y - box.y) - 8, 24, fg);
        } else if (focused) {
            sl_gfx_rect edge = {box.x, box.y, box.w, box.h};
            rect_outline(r, edge.x, edge.y, edge.w, edge.h, kHomeHover, 3);
        }
        if (c->disabled)
            rounded(r, art, 8, (sl_gfx_color){24, 24, 24, 112});
        return true;
    }
    default:
        return false;
    }
}

/* Custom settings surface: a single dark panel with card controls. */
static const sl_gfx_color kSetPanel = {15, 23, 35, 252}, kSetCard = {25, 39, 57, 255},
                           kSetHover = {32, 59, 88, 255}, kSetLine = {54, 79, 105, 255};
static bool settings_page(const sl_ui_model *m) {
    switch (m->page) {
    case SL_SETTINGS:
    case SL_AV_SETTINGS:
    case SL_NETWORK_SETTINGS:
    case SL_HOST_SETTINGS:
    case SL_APP_SETTINGS:
    case SL_STREAM_SETTINGS:
    case SL_QUALITY:
    case SL_RESOLUTION:
    case SL_BANDWIDTH:
    case SL_AUDIO_BUFFER:
    case SL_CODEC:
    case SL_LANGUAGE:
    case SL_GUIDE_KEY:
    case SL_MENU:
        return true;
    default:
        return false;
    }
}
static bool settings_choice(const sl_ui_model *m) {
    return m->page == SL_QUALITY || m->page == SL_RESOLUTION || m->page == SL_BANDWIDTH ||
           m->page == SL_AUDIO_BUFFER || m->page == SL_CODEC || m->page == SL_LANGUAGE ||
           m->page == SL_GUIDE_KEY;
}
static const char *settings_host_name(const sl_ui_model *m) {
    const sl_host_registry *reg = &m->store.registry;
    if (sl_ui_adding_host(m) || reg->selected < 0 || reg->selected >= reg->count)
        return sl_tr(SL_T_NO_HOSTS);
    const sl_host *h = &reg->hosts[reg->selected];
    return h->name[0] ? h->name : h->address[0] ? h->address : sl_tr(SL_T_NO_HOSTS);
}
static const char *settings_subtitle(const sl_ui_model *m) {
    switch (m->page) {
    case SL_SETTINGS:
        return sl_tr(SL_T_SETTINGS_HINT);
    case SL_AV_SETTINGS:
        return sl_tr(SL_T_AV_SETTINGS_HINT);
    case SL_NETWORK_SETTINGS:
        return sl_tr(SL_T_NETWORK_SETTINGS_HINT);
    case SL_HOST_SETTINGS:
        return settings_host_name(m);
    case SL_APP_SETTINGS:
        return sl_tr(SL_T_APP_SETTINGS_HINT);
    case SL_STREAM_SETTINGS:
        return sl_tr(SL_T_APPLY_NEXT_STREAM);
    default:
        return sl_tr(SL_T_SETTINGS_CHOOSE);
    }
}
static sl_gfx_color settings_role(const sl_control *c) {
    if (c->action == SL_OPEN_AV_SETTINGS)
        return violet;
    if (c->action == SL_OPEN_NETWORK_SETTINGS)
        return accent;
    if (c->action == SL_OPEN_HOST_SETTINGS)
        return green;
    if (c->action == SL_OPEN_APP_SETTINGS)
        return amber;
    if (c->action == SL_START || c->action == SL_BACK)
        return green;
    return action_color(c->action);
}
static bool settings_selected(const sl_ui_model *m, const sl_control *c) {
    switch (c->action) {
    case SL_SET_QUALITY:
        return m->store.quality == (uint32_t)c->arg;
    case SL_SET_RESOLUTION:
        return (int)m->resolution == c->arg;
    case SL_SET_BANDWIDTH:
        return m->store.bitrate_kbps == (uint32_t)c->arg;
    case SL_SET_CODEC:
        return m->store.video_codec == (uint8_t)c->arg;
    case SL_SET_AUDIO_BUFFER:
        return m->store.audio_buffer == (uint32_t)c->arg;
    case SL_SET_LANGUAGE:
        return (int)sl_i18n_language() == c->arg;
    case SL_SET_GUIDE_KEY:
        return (int)m->guide_key == c->arg;
    default:
        return false;
    }
}
static bool settings_control(sl_ui_renderer *ur, const sl_ui_model *m, const sl_control *c,
                             bool focused_scene) {
    if (!settings_page(m))
        return false;
    sl_gfx *r = ur->renderer;
    sl_gfx_rect box = {c->x, c->y, c->w, c->h};
    bool focused = focused_scene && c->id == m->focus && !c->disabled;
    if (c->id == 9) {
        /* Touch/back pill in the header. */
        const char *label = c->label;
        char key = 'B';
        if (label[0] && label[1] == ' ') {
            key = label[0];
            label += label[2] == ' ' ? 3 : 2;
        }
        if (focused)
            rounded(r, (sl_gfx_rect){box.x - 2, box.y - 2, box.w + 4, box.h + 4}, 18, accent);
        rounded(r, box, 16, focused ? fg : kSetCard);
        char k[2] = {key, 0};
        badge(ur, k, box.x + 14, box.y + (box.h - 34) / 2, focused ? bg : accent);
        draw_text(ur, label, box.x + 58,
                  centered_y(ur, label, 24, box.y, box.h, box.w - 66), box.w - 66, box.h, 24,
                  focused ? bg : fg);
        return true;
    }
    sl_gfx_color role = settings_role(c);
    if (c->disabled)
        role = muted;
    if (m->page == SL_SETTINGS) {
        if (focused)
            rounded(r, (sl_gfx_rect){box.x - 2, box.y - 2, box.w + 4, box.h + 4}, 22, accent);
        rounded(r, box, 20, focused ? kSetHover : kSetCard);
        rounded(r, (sl_gfx_rect){box.x + 30, box.y + 30, 64, 64}, 16, mix(kSetCard, role, .24f));
        action_icon(r, c->action, box.x + 46, box.y + 46, role);
        draw_text(ur, c->label, box.x + 30, box.y + 112, box.w - 90, 46, 34, fg);
        const char *desc;
        if (c->action == SL_OPEN_HOST_SETTINGS)
            desc = settings_host_name(m);
        else if (c->action == SL_OPEN_AV_SETTINGS)
            desc = sl_tr(SL_T_AV_SETTINGS_HINT);
        else if (c->action == SL_OPEN_NETWORK_SETTINGS)
            desc = sl_tr(SL_T_NETWORK_SETTINGS_HINT);
        else if (c->action == SL_OPEN_APP_SETTINGS)
            desc = sl_tr(SL_T_APP_SETTINGS_HINT);
        else
            desc = sl_tr(SL_T_SETTINGS_HINT);
        draw_text(ur, desc, box.x + 30, box.y + 154, box.w - 82, 38, 24, muted);
        chevron(r, box.x + box.w - 38, box.y + box.h / 2, focused ? accent : muted);
        return true;
    }
    if (settings_choice(m) && c->kind == SL_CONTROL_RADIO) {
        if (focused)
            rounded(r, (sl_gfx_rect){box.x - 2, box.y - 2, box.w + 4, box.h + 4}, 16, accent);
        rounded(r, box, 14, focused ? kSetHover : kSetCard);
        bool selected = settings_selected(m, c);
        int cx = box.x + 42, cy = box.y + box.h / 2;
        rounded(r, (sl_gfx_rect){cx - 16, cy - 16, 32, 32}, 16,
                selected ? green : focused ? fg : muted);
        rounded(r, (sl_gfx_rect){cx - 13, cy - 13, 26, 26}, 13, focused ? kSetHover : kSetCard);
        if (selected)
            rounded(r, (sl_gfx_rect){cx - 7, cy - 7, 14, 14}, 7, green);
        draw_text(ur, c->label, box.x + 78,
                  centered_y(ur, c->label, 30, box.y, box.h, box.w - 104), box.w - 104, box.h,
                  30, fg);
        return true;
    }
    /* Submenu row, toggle or action. */
    if (focused)
        rounded(r, (sl_gfx_rect){box.x - 2, box.y - 2, box.w + 4, box.h + 4}, 18, accent);
    rounded(r, box, 16, focused ? kSetHover : kSetCard);
    int tile_y = box.y + (box.h - 56) / 2;
    rounded(r, (sl_gfx_rect){box.x + 18, tile_y, 56, 56}, 14, mix(kSetCard, role, .22f));
    action_icon(r, c->action, box.x + 30, tile_y + 12, role);
    sl_gfx_color ink = c->disabled ? muted : fg;
    int right = 44;
    if (c->value[0]) {
        if (c->kind == SL_CONTROL_SUBMENU || c->action == SL_OPEN_SHORTCUT)
            chevron(r, box.x + box.w - 34, box.y + box.h / 2, focused ? accent : muted);
    } else if (c->kind == SL_CONTROL_TOGGLE) {
        bool enabled = c->action == SL_FEC                ? m->store.unreliable_fec
                       : c->action == SL_HEVC              ? m->store.enable_hevc
                       : c->action == SL_SHOW_STATS        ? m->store.show_stats
                       : c->action == SL_ADAPTIVE_BITRATE  ? m->store.adaptive_bitrate
                       : c->action == SL_AUTO_RECONNECT    ? m->store.auto_reconnect
                       : c->action == SL_UPDATE_CHECK      ? m->update_check
                                                           : m->store.sound;
        int tx = box.x + box.w - 28 - 58, ty = box.y + (box.h - 32) / 2;
        rounded(r, (sl_gfx_rect){tx, ty, 58, 32}, 16, enabled ? green : kSetLine);
        rounded(r, (sl_gfx_rect){tx + (enabled ? 30 : 4), ty + 4, 24, 24}, 12, fg);
        right = 102;
    } else if (c->kind == SL_CONTROL_SUBMENU || c->action == SL_OPEN_SHORTCUT) {
        chevron(r, box.x + box.w - 34, box.y + box.h / 2, focused ? accent : muted);
    }
    int label_x = box.x + 92;
    int label_w = box.w - 92 - 12 - right;
    if (label_w < 80)
        label_w = box.w - 116;
    if (c->value[0]) {
        draw_text(ur, c->label, label_x, box.y + 12, label_w, 38, 28, ink);
        draw_text(ur, c->value, label_x, box.y + 54, label_w, 34, 24, muted);
    } else {
        draw_text(ur, c->label, label_x,
                  centered_y(ur, c->label, 30, box.y, box.h, label_w), label_w, box.h, 30, ink);
    }
    return true;
}
static void network_result_cards(sl_ui_renderer *r, const sl_ui_model *m,
                                  const sl_layout *l) {
    int x = l->panel_x + 48, w = l->panel_w - 96;
    char first[192], second[192];
    if (m->network_test.bandwidth_test)
        snprintf(first, sizeof(first), sl_tr(SL_T_TEST_RATE),
                 m->network_test.previous_target_kbps / 1000.0);
    else
        snprintf(first, sizeof(first), sl_tr(SL_T_TEST_LOSS), m->network_test.loss_percent);
    snprintf(second, sizeof(second), sl_tr(SL_T_TEST_TIMING), m->network_test.mean_ms,
             m->network_test.deviation_ms);
    const char *description =
        sl_tr(m->network_test.recommendation == 1   ? SL_T_TEST_RECOMMEND_FAST
              : m->network_test.recommendation == 2 ? SL_T_TEST_RECOMMEND_ENHANCED
                                                    : SL_T_TEST_KEEP_SETTINGS);
    sl_gfx_color rec = m->network_test.recommendation == 1   ? amber
                       : m->network_test.recommendation == 2 ? green
                                                             : accent;
    sl_gfx_rect boxes[] = {{x, 220, w, 88}, {x, 316, w, 88}, {x, 412, w, 88}};
    const char *labels[] = {first, second, description};
    sl_gfx_color tints[] = {accent, violet, rec};
    for (int i = 0; i < 3; ++i) {
        rounded(r->renderer, (sl_gfx_rect){boxes[i].x - 1, boxes[i].y - 1, boxes[i].w + 2,
                                           boxes[i].h + 2},
                15, mix(kSetLine, kSetCard, .45f));
        rounded(r->renderer, boxes[i], 14, i == 2 ? mix(kSetCard, rec, .14f) : kSetCard);
        rounded(r->renderer, (sl_gfx_rect){boxes[i].x + 22, boxes[i].y + 24, 6, 40}, 3,
                tints[i]);
        draw_text(r, labels[i], boxes[i].x + 48,
                  centered_y(r, labels[i], 28, boxes[i].y, boxes[i].h, boxes[i].w - 76),
                  boxes[i].w - 76, boxes[i].h, 28, fg);
    }
}
static void network_result_control(sl_ui_renderer *r, const sl_control *c, bool focused) {
    sl_gfx_rect box = {c->x, c->y, c->w, c->h};
    if (focused)
        rounded(r->renderer, (sl_gfx_rect){box.x - 3, box.y - 3, box.w + 6, box.h + 6}, 21,
                accent);
    rounded(r->renderer, box, 18, focused ? fg : mix(fg, panel, .15f));
    int text_w = text_width(r, c->label, 30);
    int group = text_w + 46;
    int x = box.x + (box.w - group) / 2;
    badge(r, "A", x, box.y + (box.h - 34) / 2, bg);
    sl_gfx_color ink = focused ? bg : muted;
    draw_text(r, c->label, x + 46,
              centered_y(r, c->label, 30, box.y, box.h, text_w + 2), text_w + 2, box.h, 30, ink);
}
static void settings_header(sl_ui_renderer *r, const sl_ui_model *m, const sl_layout *l) {
    draw_text(r, l->title, l->panel_x + 48, 42, l->panel_w - 320, 62, 44, fg);
    const char *sub = settings_subtitle(m);
    if (sub && sub[0])
        draw_text(r, sub, l->panel_x + 48, 102, l->panel_w - 320, 34, 22, muted);
    rect(r->renderer, (sl_gfx_rect){l->panel_x + 48, 150, l->panel_w - 96, 1}, kSetLine);
}

static void draw_scene(sl_ui_renderer *r, const sl_ui_model *m, const sl_debug_snapshot *d,
                       bool focused_scene) {
    const sl_layout *l = &m->layout;
    r->text_alpha = 1.f;
    sl_gfx_texture *previous_target = sl_gfx_get_target(r->renderer);
    sl_gfx_rect previous_viewport;
    sl_gfx_get_viewport(r->renderer, &previous_viewport);
    bool layer = false;
    if (!l->fullscreen && !l->dialog) {
        if (r->backdrop)
            sl_gfx_copy(r->renderer, r->backdrop, NULL, NULL);
        else
            rect(r->renderer, (sl_gfx_rect){0, 0, 1280, 720}, bg);
        launch_background(r, m);
    } else if (m->page == SL_STREAM) {
        launch_background(r, m);
    }
    if (l->dialog) {
        rect(r->renderer, (sl_gfx_rect){0, 0, 1280, 720},
             (sl_gfx_color){0, 0, 0, (Uint8)(130 * l->opacity)});
        layer = r->overlay && sl_gfx_target(r->renderer, r->overlay) == 0;
        if (layer) {
            sl_gfx_draw_color(r->renderer, 0, 0, 0, 0);
            sl_gfx_clear(r->renderer);
        } else {
            sl_gfx_rect viewport = {l->offset_x, l->offset_y, 1280, 720};
            sl_gfx_viewport(r->renderer, &viewport);
            r->text_alpha = l->opacity;
        }
        sl_gfx_rect box = {l->panel_x, l->panel_y, l->panel_w, l->panel_h};
        if (settings_page(m)) {
            rect(r->renderer, box, (sl_gfx_color){15, 23, 35, 255});
        } else if (l->drawer) {
            rect(r->renderer, box, panel);
            rect(r->renderer, (sl_gfx_rect){box.x, 0, 1, 720}, (sl_gfx_color){90, 140, 190, 150});
            rect(r->renderer, (sl_gfx_rect){784, 139, 456, 1}, (sl_gfx_color){40, 85, 130, 255});
            draw_text(r, sl_tr(SL_T_BRAND), 784, 29, 440, 42, 24, muted);
        } else {
            for (int i = 20; i > 0; i -= 2)
                rounded(r->renderer,
                        (sl_gfx_rect){box.x - i, box.y - i + 8, box.w + i * 2, box.h + i * 2},
                        16 + i, (sl_gfx_color){0, 0, 0, 6});
            rounded(r->renderer, (sl_gfx_rect){box.x - 1, box.y - 1, box.w + 2, box.h + 2}, 17,
                    (sl_gfx_color){80, 140, 195, 255});
            rounded(r->renderer, box, 16, panel);
        }
    }
    if (l->title[0] && !settings_page(m)) {
        if (!l->dialog) {
            draw_text(r, sl_tr(SL_T_BRAND), 52, centered_y(r, sl_tr(SL_T_BRAND), 28, 18, 44, 220),
                      220, 64, 28, fg);
            char version[64];
            snprintf(version, sizeof(version), sl_tr(SL_T_VERSION), NSL_APP_VERSION);
            int w = text_width(r, version, 24) + 32;
            rounded(r->renderer, (sl_gfx_rect){1228 - w, 23, w, 34}, 10,
                    (sl_gfx_color){0, 64, 110, 255});
            draw_text(r, version, 1244 - w, centered_y(r, version, 24, 23, 34, w), w, 48, 24,
                      muted);
            rect(r->renderer, (sl_gfx_rect){52, 76, 1176, 1}, (sl_gfx_color){130, 180, 225, 60});
        } else {
            int x = l->panel_x + 40, y = l->panel_y + (l->drawer ? 78 : 36);
            if (m->page == SL_STOPPING || m->page == SL_INSTALLING || m->page == SL_UPDATING) {
                int width = text_width(r, l->title, 36);
                draw_text(r, l->title, l->panel_x + (l->panel_w - width) / 2,
                          centered_y(r, l->title, 36, l->panel_y + 40, 64, l->panel_w - 80),
                          l->panel_w - 80, 68, 36, fg);
            } else
                draw_text(r, l->title, x, y, l->panel_w - 80, 68, l->drawer ? 36 : 40, fg);
        }
    }
    if (settings_page(m))
        settings_header(r, m, l);
    if (m->page == SL_STOPPING || m->page == SL_INSTALLING || m->page == SL_UPDATING ||
        m->page == SL_CONNECTING || m->page == SL_NETWORK_TEST || m->page == SL_SAVING ||
        (m->page == SL_PAIRING && !sl_ui_pair_prompt_visible(m))) {
        int bar_y = (m->page == SL_STOPPING || m->page == SL_INSTALLING || m->page == SL_UPDATING)
                        ? l->panel_y + 140
                        : 426;
        rounded(r->renderer, (sl_gfx_rect){532, bar_y, 216, 3}, 1, (sl_gfx_color){45, 64, 81, 255});
        float phase = ((m->now - m->entered_at) % 1500) / 1500.f;
        float travel = phase < .5f ? phase * 2 : 2 - phase * 2;
        rounded(r->renderer, (sl_gfx_rect){532 + (int)(156 * travel), bar_y, 60, 3}, 1, accent);
    }
    if (m->page == SL_NETWORK_RESULT) {
        rect(r->renderer, (sl_gfx_rect){l->panel_x + 48, 194, l->panel_w - 96, 1}, kSetLine);
        network_result_cards(r, m, l);
    }
    for (int i = 0; i < (settings_page(m) || m->page == SL_NETWORK_RESULT ? 0 : l->label_count);
         ++i) {
        const sl_label *t = &l->labels[i];
        int x = t->x, width = l->dialog ? l->panel_x + l->panel_w - 40 - x : 1216 - x;
        if (t->after_previous && i > 0) {
            const sl_label *previous = &l->labels[i - 1];
            x = previous->x + text_width(r, previous->text, previous->size) + 16;
            width = 1216 - x;
        }
        if (t->center) {
            int measured = text_width(r, t->text, t->size);
            if (measured < 1152) {
                x = (t->center_x ? t->center_x : 640) - measured / 2;
                if (x < 52)
                    x = 52;
                if (x + measured > 1228)
                    x = 1228 - measured;
                width = measured + 2;
            }
        }
        if (m->page == SL_PAIRING && t->size == 72 && m->pairing_code[0]) {
            for (int digit = 0; digit < 4; ++digit) {
                int dx = 430 + digit * 108;
                rounded(r->renderer, (sl_gfx_rect){dx, 322, 96, 104}, 12, mix(panel, amber, .13f));
                char value[] = {m->pairing_code[digit], 0};
                draw_text(r, value, dx + (96 - text_width(r, value, 72)) / 2,
                          centered_y(r, value, 72, 322, 104, 96), 96, 114, 72, amber);
            }
        } else if (!strcmp(t->text, sl_tr(SL_T_CONFIRM_KEY))) {
            badge(r, "A", x, 647, muted);
            draw_text(r, sl_tr(SL_T_CONFIRM), x + 48,
                      centered_y(r, sl_tr(SL_T_CONFIRM), 26, 632, 64, width - 48), width - 48, 70,
                      26, fg);
        } else
            draw_text(r, t->text, x, t->y, width,
                      t->after_previous ? t->size + 10 : t->size * 2 + 22, t->size,
                      t->muted     ? muted
                      : t->pairing ? amber
                                   : fg);
    }
    if (m->page == SL_HOME && !l->dialog)
        home_panel(r, m);
    for (int i = 0; i < l->count; ++i) {
        const sl_control *c = &l->controls[i];
        sl_gfx_rect box = {c->x, c->y, c->w, c->h};
        bool card = c->action == SL_RECENT && m->page != SL_HOME;
        sl_gfx_rect viewport = {40, SL_CARD_Y - 8, 1200, SL_CARD_HEIGHT + 16}, clip;
        if (card) {
            if (!sl_gfx_intersect(&box, &viewport, &clip))
                continue;
            sl_gfx_clip(r->renderer, &clip);
        }
        bool tab = c->action == SL_SELECT_HOST;
        bool footer = c->label[0] && c->label[1] == ' ' && c->label[2] == ' ';
        bool shoulder = c->action == SL_PREV_HOST || c->action == SL_NEXT_HOST;
        bool focused = focused_scene && c->id == m->focus && !c->disabled;
        bool menu_row = l->drawer && !footer;
        if (m->page == SL_NETWORK_RESULT && c->action == SL_TEST_APPLY) {
            network_result_control(r, c, focused);
            continue;
        }
        if (settings_page(m)) {
            if (settings_control(r, m, c, focused_scene))
                continue;
        } else if (m->page == SL_HOME && !l->dialog && home_control(r, m, c))
            continue;
        if (c->kind == SL_CONTROL_CHECKBOX) {
            int cx = box.x, cy = box.y + (box.h - 26) / 2;
            if (focused)
                rounded(r->renderer, (sl_gfx_rect){cx - 4, cy - 4, 34, 34}, 8, accent);
            rounded(r->renderer, (sl_gfx_rect){cx, cy, 26, 26}, 4,
                    m->skip_update ? accent : muted);
            if (m->skip_update) {
                line(r->renderer, cx + 6, cy + 13, cx + 11, cy + 18, bg);
                line(r->renderer, cx + 11, cy + 18, cx + 20, cy + 8, bg);
            } else
                rounded(r->renderer, (sl_gfx_rect){cx + 2, cy + 2, 22, 22}, 2, panel);
            draw_text(r, c->label, cx + 42,
                      centered_y(r, c->label, 24, box.y, box.h, box.w - 42),
                      box.w - 42, box.h, 24, fg);
            continue;
        }
        bool disabled_submenu = c->disabled && c->kind == SL_CONTROL_SUBMENU;
        sl_gfx_color disabled_ink = {140, 165, 190, 255};
        sl_gfx_color role = action_color(c->action);
        if (tab) {
            const sl_host *host = c->arg >= 0 && c->arg < m->store.registry.count
                                      ? &m->store.registry.hosts[c->arg]
                                      : NULL;
            bool online = sl_host_online(host, m->now);
            sl_gfx_color status = !host ? accent : !online ? muted : host->paired ? green : amber;
            sl_gfx_color ink = !host                      ? (c->primary ? accent : fg)
                               : !online || !host->paired ? status
                               : c->primary               ? accent
                                                          : fg;
            char name[192];
            snprintf(name, sizeof(name), "%s%s", host ? "" : "+  ", c->label);
            int name_width = text_width(r, name, 30);
            if (name_width > box.w - 60)
                name_width = box.w - 60;
            int name_x = box.x + (box.w - name_width) / 2;
            if (host)
                rounded(r->renderer, (sl_gfx_rect){name_x - 24, box.y + (box.h - 12) / 2, 12, 12},
                        6, status);
            if (c->primary)
                rounded(r->renderer, (sl_gfx_rect){box.x + 28, box.y + box.h - 4, box.w - 56, 4}, 2,
                        ink);
            sl_gfx_clip(r->renderer, &box);
            draw_text(r, name, name_x, centered_y(r, name, 30, box.y, box.h, name_width),
                      name_width + 2, box.h, 30, ink);
            sl_gfx_clip(r->renderer, NULL);
            continue;
        }
        if (c->action == SL_START &&
            !m->store.registry
                 .hosts[m->store.registry.selected >= 0 ? m->store.registry.selected : 0]
                 .paired)
            role = amber;
        bool plain =
            tab || (footer && !c->primary) || shoulder || (c->action == SL_START && !c->primary);
        sl_gfx_color ink = focused || (c->primary && !tab) ? bg : fg;
        bool home_quick = m->page == SL_HOME && !l->dialog &&
                          (c->action == SL_OPEN_QUALITY || c->action == SL_OPEN_RESOLUTION ||
                           c->action == SL_OPEN_BANDWIDTH || c->action == SL_SOUND);
        if (l->compact) {
            /* White always means the explicitly labelled A action. */
            ink = c->primary ? bg : fg;
            rounded(r->renderer, box, 9, c->primary ? fg : (sl_gfx_color){30, 54, 78, 255});
        } else if (home_quick) {
            sl_gfx_color base = mix(panel, bg, .42f);
            rounded(r->renderer, box, 16, focused ? mix(kTileDim, accent, .12f) : base);
            rect(r->renderer, (sl_gfx_rect){box.x + 16, box.y + 12, 4, box.h - 24},
                 c->action == SL_SOUND ? (m->store.sound ? green : muted) : accent);
            draw_text(r, c->label, box.x + 32, box.y + 10, box.w - 44, 26, 20, muted);
            if (c->value[0])
                draw_text(r, c->value, box.x + 32, box.y + 38, box.w - 44, 30, 26, fg);
            continue;
        } else if (card) {
            ink = fg;
            rounded(r->renderer, box, 14, focused ? (sl_gfx_color){10, 60, 110, 255} : panel);
        } else if (menu_row) {
            if (focused)
                rounded(r->renderer, box, 8, fg);
            if (c->kind == SL_CONTROL_RADIO) {
                int x = box.x + 23, y = box.y + (box.h - 26) / 2;
                sl_gfx_color surface = focused ? fg : panel;
                sl_gfx_color ring = focused ? bg : muted;
                rounded(r->renderer, (sl_gfx_rect){x, y, 26, 26}, 13, ring);
                rounded(r->renderer, (sl_gfx_rect){x + 2, y + 2, 22, 22}, 11, surface);
                if (c->arg == (c->action == SL_SET_RESOLUTION  ? (int)m->resolution
                               : c->action == SL_SET_LANGUAGE  ? (int)sl_i18n_language()
                               : c->action == SL_SET_GUIDE_KEY ? (int)m->guide_key
                               : c->action == SL_SET_BANDWIDTH ? (int)m->store.bitrate_kbps
                                                               : (int)m->store.quality))
                    rounded(r->renderer, (sl_gfx_rect){x + 6, y + 6, 14, 14}, 7,
                            focused ? bg : green);
            } else {
                sl_gfx_color tile = mix(panel, role, .16f);
                int tile_y = box.y + (box.h - 44) / 2;
                rounded(r->renderer, (sl_gfx_rect){box.x + 14, tile_y, 44, 44}, 10, tile);
                action_icon(r->renderer, c->action, box.x + 21, tile_y + 7, role);
            }
        } else if (!plain || focused) {
            sl_gfx_color fill = focused              ? fg
                                : c->primary && !tab ? role
                                                     : (sl_gfx_color){30, 54, 78, 255};
            if (c->primary && !tab)
                fill = focused ? mix(role, fg, .18f) : role;
            if (disabled_submenu)
                fill = (sl_gfx_color){26, 28, 34, 255};
            rounded(r->renderer, box, c->action == SL_RECENT ? 14 : 9, fill);
        }
        int size = c->action == SL_RECENT ? 30 : footer ? 26 : 30;
        if (c->action == SL_ERASE)
            size = 24;
        const char *label = footer ? c->label + 3 : c->label;
        if (c->disabled)
            ink = disabled_submenu ? disabled_ink : muted;
        int x = c->x + (menu_row ? 70 : 24), width = c->w - (menu_row ? 82 : 48);
        bool centered = l->compact || tab || c->action == SL_START || c->action == SL_DIGIT ||
                        c->action == SL_SUBMIT || c->action == SL_ERASE || shoulder || footer;
        int value_width = c->value[0] ? text_width(r, c->value, 24) : 0;
        int label_width = width - (c->kind == SL_CONTROL_TOGGLE ? 64
                                   : c->kind == SL_CONTROL_SUBMENU ? 28 : 0);
        if (value_width)
            label_width -= value_width + 16;
        if (menu_row) {
            width = label_width;
            while (size > 24 && text_width(r, label, size) > width)
                size -= 2;
        }
        int measured = text_width(r, label, size);
        if (footer) {
            int group = measured + 48;
            x = c->x + (c->w - group) / 2;
            char key[2] = {c->label[0], 0};
            badge(r, key, x, c->y + (c->h - 34) / 2, c->primary || focused ? bg : muted);
            x += 48;
            width = measured + 2;
        } else if (shoulder) {
            width = c->w - 8;
            rounded(r->renderer, (sl_gfx_rect){box.x + 8, box.y + (box.h - 32) / 2, box.w - 16, 32},
                    9, muted);
            ink = bg;
            x = c->x + (c->w - measured) / 2;
        } else if (centered && !tab && measured < width) {
            x = c->x + (c->w - measured) / 2;
            width = measured + 2;
        }
        int y = centered_y(r, label, size, c->y, c->h, width);
        /* Left-aligned rows render their value below, beside the chevron. */
        if (value_width && centered)
            draw_text(r, c->value, box.x + box.w - 52 - value_width,
                      centered_y(r, c->value, 24, box.y, box.h, value_width + 2), value_width + 2,
                      box.h, 24, focused ? bg : muted);
        if (c->action == SL_RECENT) {
            sl_gfx_color game_color = c->disabled ? muted : c->arg % 2 ? amber : violet;
            sl_gfx_rect art = {box.x + 8, box.y + 8, box.w - 16, box.h - 72};
            rounded(r->renderer, art, 10, mix(panel, game_color, .16f));
            if (!c->disabled)
                play_icon(r->renderer, box.x + box.w / 2 - 10, box.y + art.h / 2, 28, game_color);
            int selected = m->store.registry.selected;
            if (selected >= 0 && selected < m->store.registry.count && c->arg < SL_RECENT_LIMIT)
                draw_cover(r, m->store.registry.hosts[selected].games[c->arg].id, art, m->now,
                           c->disabled);
            if (c->disabled)
                rounded(r->renderer, art, 10, (sl_gfx_color){24, 24, 24, 112});
            if (selected >= 0 && selected < m->store.registry.count && c->arg < SL_RECENT_LIMIT)
                label =
                    localized_title(r, m->store.registry.hosts[selected].games[c->arg].id, label);
            float alpha = r->text_alpha;
            if (c->disabled)
                r->text_alpha *= .7f;
            card_title(r, label, (sl_gfx_rect){box.x + 24, box.y + box.h - 62, box.w - 48, 54},
                       viewport, focused, m);
            r->text_alpha = alpha;
            continue;
        } else if (!centered && !footer) {
            if (!menu_row)
                width -= 28;
            if (c->kind == SL_CONTROL_TOGGLE) {
                bool enabled = c->action == SL_FEC               ? m->store.unreliable_fec
                               : c->action == SL_HEVC             ? m->store.enable_hevc
                               : c->action == SL_SHOW_STATS       ? m->store.show_stats
                               : c->action == SL_ADAPTIVE_BITRATE ? m->store.adaptive_bitrate
                               : c->action == SL_AUTO_RECONNECT   ? m->store.auto_reconnect
                               : c->action == SL_UPDATE_CHECK     ? m->update_check
                                                                  : m->store.sound;
                sl_gfx_color track = enabled ? green : muted;
                int tx = box.x + box.w - 74, ty = box.y + (box.h - 28) / 2;
                rounded(r->renderer, (sl_gfx_rect){tx, ty, 50, 28}, 14, track);
                rounded(r->renderer, (sl_gfx_rect){tx + (enabled ? 25 : 3), ty + 3, 22, 22}, 11,
                        bg);
            } else if (c->kind == SL_CONTROL_SUBMENU && !c->disabled)
                chevron(r->renderer, box.x + box.w - 35, box.y + box.h / 2, focused ? bg : muted);
            if (value_width) {
                int value_x = box.x + box.w - 56 - value_width;
                draw_text(r, c->value, value_x,
                          centered_y(r, c->value, 24, c->y, c->h, value_width + 2), value_width + 2,
                          c->h, 24, disabled_submenu ? disabled_ink : focused ? bg : muted);
            }
        }
        sl_gfx_clip(r->renderer, card ? &clip : &box);
        draw_text(r, label, x, y, width, c->y + c->h - 8 - y, size, ink);
        sl_gfx_clip(r->renderer, NULL);
    }
    if (focused_scene && r->focus_valid && m->page != SL_STREAM && !l->dialog) {
        sl_gfx_frect f = r->focus_box;
        sl_gfx_draw_color(r->renderer, accent.r, accent.g, accent.b, 210);
        /* Only the focus indicator moves; control layout and hit testing stay fixed. */
        sl_gfx_rect b = {(int)f.x - 3, (int)f.y - 3, (int)f.w + 6, (int)f.h + 6};
        outline(r, b);
    }

    if (l->dialog) {
        if (layer) {
            sl_gfx_target(r->renderer, previous_target);
            sl_gfx_viewport(r->renderer, &previous_viewport);
            sl_gfx_texture_alpha(r->overlay, l->drawer ? 255 : (Uint8)(255 * l->opacity));
            sl_gfx_rect destination = {l->offset_x, l->offset_y, 1280, 720};
            sl_gfx_copy(r->renderer, r->overlay, NULL, &destination);
        } else
            sl_gfx_viewport(r->renderer, &previous_viewport);
        r->text_alpha = 1.f;
    }

    if (m->page == SL_STREAM && m->now >= m->stream_started_at) {
        uint64_t elapsed = m->now - m->stream_started_at;
        if (elapsed < 4200) {
            Uint8 alpha = elapsed < 2800 ? 255 : (Uint8)((4200 - elapsed) * 255 / 1400);
            const char *before = sl_tr(SL_T_HOLD_TOGETHER), *after = sl_tr(SL_T_OPEN_MENU);
            int before_w = text_width(r, before, 26), after_w = text_width(r, after, 26);
            int total = before_w + after_w + 96 + 32 + 48;
            int left = (1280 - total) / 2;
            rounded(r->renderer, (sl_gfx_rect){left, 592, total, 64}, 18,
                    (sl_gfx_color){17, 24, 35, (Uint8)(alpha * 220 / 255)});
            sl_gfx_color ink = fg;
            ink.a = alpha;
            int x = left + 24;
            draw_text(r, before, x, centered_y(r, before, 26, 592, 64, before_w + 2), before_w + 2,
                      70, 26, ink);
            x += before_w + 16;
            badge(r, "−", x, 607, ink);
            badge(r, "+", x + 46, 607, ink);
            x += 96 + 16;
            draw_text(r, after, x, centered_y(r, after, 26, 592, 64, after_w + 2), after_w + 2, 70,
                      26, ink);
        }
    }

    if (m->debug && m->streaming && m->page == SL_STREAM) {
        rect(r->renderer, (sl_gfx_rect){24, 24, 640, 320}, panel);
        draw_text(r, d->title[0] ? d->title : sl_tr(SL_T_DIAGNOSTICS), 44, 42, 600, 38, 24, muted);
        const char *names[] = {sl_tr(SL_T_PRESENTATION),  sl_tr(SL_T_LOCAL_VIDEO),
                               sl_tr(SL_T_DECODE_UPLOAD), sl_tr(SL_T_AUDIO_BUFFER),
                               sl_tr(SL_T_HID_QUEUE),     sl_tr(SL_T_MAX_ACK)};
        for (int i = 0; i < 6; ++i) {
            draw_text(r, names[i], 44, 90 + i * 36, 310, 34, 24, fg);
            draw_text(r, d->values[i][0] ? d->values[i] : "—", 370, 90 + i * 36, 274, 34, 24, fg);
        }
        if (m->now > d->sampled_at + 3000)
            draw_text(r, sl_tr(SL_T_STALE), 44, 304, 400, 32, 24, muted);
    }
    (void)d;
}
void sl_ui_renderer_set_artwork(sl_ui_renderer *r, sl_artwork *artwork) {
    r->artwork = artwork;
}
void sl_ui_renderer_draw(sl_ui_renderer *r, const sl_ui_model *m, const sl_debug_snapshot *d) {
    animate_focus(r, m);
    if (m->layout.dialog) {
        *r->base_ui = *m;
        r->base_ui->leaving = false;
        r->base_ui->entered_at = 0;
        if (!m->streaming) {
            r->base_ui->page = SL_HOME;
            sl_ui_layout(r->base_ui);
            draw_scene(r, r->base_ui, d, false);
        }
        /* A confirmation keeps the menu it belongs to underneath it. */
        if (m->depth) {
            r->base_ui->page = m->stack[m->depth - 1];
            sl_ui_layout(r->base_ui);
            if (r->base_ui->layout.drawer || settings_page(r->base_ui)) {
                r->base_ui->layout.opacity = 1.f;
                r->base_ui->layout.offset_x = 0;
                draw_scene(r, r->base_ui, d, false);
            }
        }
    }
    draw_scene(r, m, d, true);
}
void sl_ui_renderer_destroy(sl_ui_renderer *r) {
    if (!r)
        return;
    for (int i = 0; i < 8; ++i) {
        sl_gfx_destroy_texture(r->covers[i].texture);
        sl_gfx_destroy_texture(r->covers[i].blurred);
        sl_gfx_destroy_texture(r->covers[i].grayscale);
    }
    sl_gfx_destroy_texture(r->overlay);
    for (int i = 0; i < SL_MP_COUNT; ++i)
        sl_gfx_destroy_texture(r->icons[i]);
    free(r->base_ui);
    sl_gfx_destroy_texture(r->backdrop);
    sl_gfx_destroy_texture(r->outline);
    for (int i = 0; i < 512; ++i)
        sl_gfx_destroy_texture(r->cache[i].texture);
    for (int f = 0; f < 3; ++f)
        for (int s = 0; s < FONT_SIZE_COUNT; ++s)
            if (r->fonts[f][s])
                TTF_CloseFont(r->fonts[f][s]);
    free(r);
    TTF_Quit();
}
