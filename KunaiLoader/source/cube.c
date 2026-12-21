#include "cube.h"
#include <string.h>
#include <zlib.h>

// tools/cube_model.py packs the model. Units are 1/16 mm, x is right, y is up
// and z points to the front. Its origin is the center of the console.
extern const u8 cube_data[], cube_end[];

typedef enum {
    SHELL,
    SEAM,
    PANEL,
    PORT,
    JEWEL,
    HANDLE,
    LOGO,
    BUTTON,
    LAMP,
    MATERIALS
} Material;

typedef struct {
    float x, y, z;
} Vec;
typedef struct {
    s16 p[3];
    s8 n[3];
    u8 material;
} Vertex;
typedef struct {
    float x, y;
    s32 z, light;
} Projected;

enum { MAX_VERTICES = 4400, MAX_TRIANGLES = 3900 };
static Vertex vertices[MAX_VERTICES];
static Projected projected[MAX_VERTICES];
static u16 triangles[MAX_TRIANGLES][3];
static unsigned vertex_count, triangle_count;

// Four samples per pixel, drawn in bands that fit the cache. A depth of 0
// means nothing was drawn. All samples are 0 between two calls.
enum { GRID = 2, BAND = 18, SAMPLES = CUBE_WIDTH * GRID, LINES = BAND * GRID };
static u32 color[LINES][SAMPLES] __attribute__((aligned(32)));
static u16 depth[LINES][SAMPLES] __attribute__((aligned(32)));

static bool load(void)
{
    // Unpack in the sample buffer. It is free outside of cube_draw.
    u8 *raw = (u8 *)color;
    uLongf size = sizeof(color);
    bool ok = uncompress(raw, &size, cube_data, (uintptr_t)cube_end - (uintptr_t)cube_data) == Z_OK;
    enum { HEADER = 2 + 2 * MATERIALS };
    unsigned v = raw[0] << 8 | raw[1], t = 0;
    for (int i = 0; i < MATERIALS; ++i)
        t += raw[2 + 2 * i] << 8 | raw[3 + 2 * i];
    ok = ok && v && v <= MAX_VERTICES && t <= MAX_TRIANGLES && size == HEADER + 9 * v + 6 * t;
    const u8 *index = raw + HEADER + 6 * v, *normal = index + 6 * t;
    s16 p[3] = {0};
    for (unsigned i = 0; ok && i < v; ++i)
        for (int k = 0; k < 3; ++k) {
            const u8 *plane = raw + HEADER + 2 * k * v;
            p[k] += (s16)(plane[i] << 8 | plane[v + i]);
            vertices[i].p[k] = p[k];
            vertices[i].n[k] = normal[k * v + i];
        }
    unsigned next = 0, material = 0, left = raw[2] << 8 | raw[3];
    for (unsigned i = 0; ok && i < t; ++i) {
        while (!left--) {
            ++material;
            left = raw[2 + 2 * material] << 8 | raw[3 + 2 * material];
        }
        for (int k = 0; k < 3; ++k) {
            unsigned back = index[3 * i + k] << 8 | index[3 * t + 3 * i + k];
            ok = ok && back <= next && next - back < v;
            if (!ok)
                break;
            triangles[i][k] = next - back;
            if (!back)
                vertices[next++].material = material;
        }
    }
    memset(color, 0, sizeof(color));
    if (ok) {
        vertex_count = v;
        triangle_count = t;
    }
    return ok;
}

// Every material maps its light to a color. The lower part goes from black
// to the full color, the upper part from there to a white highlight. A color
// holds the sums of up to four samples for Y, Cb and Cr in 10 bits each.
enum { LIGHTS = 512, FULL = 352 };
static u32 ramp[MATERIALS][LIGHTS];
#define PACK(y, cb, cr) ((u32)(y) << 20 | (u32)(cb) << 10 | (u32)(cr))

static void set_ramp(Material material, int rgb, int gloss)
{
    int r = rgb >> 16, g = (rgb >> 8) & 255, b = rgb & 255;
    float y = (66 * r + 129 * g + 25 * b) / 256.f, cb = (-38 * r - 74 * g + 112 * b) / 256.f,
          cr = (112 * r - 94 * g - 18 * b) / 256.f;
    for (int i = 0; i < LIGHTS; ++i) {
        float base = i < FULL ? (float)i / FULL : 1;
        float white = i < FULL ? 0 : (float)(i - FULL) / (LIGHTS - 1 - FULL) * gloss / 256;
        float luma = y * base, tint = base * (1 - white);
        luma += (219 - luma) * white;
        ramp[material][i] = PACK(16.5f + luma, 128.5f + cb * tint, 128.5f + cr * tint);
    }
}

static int scaled(int rgb, int amount)
{
    return ((rgb >> 16) * amount / 256) << 16 | (((rgb >> 8) & 255) * amount / 256) << 8 |
           (rgb & 255) * amount / 256;
}

void cube_color(int rgb)
{
    static int current = -1;
    if (rgb == current)
        return;
    current = rgb;
    set_ramp(SHELL, rgb, 150);
    set_ramp(SEAM, scaled(rgb, 90), 60);
    set_ramp(PANEL, 0xa9abb5, 120);
    set_ramp(PORT, 0x15151a, 60);
    set_ramp(JEWEL, 0x17171f, 210);
    set_ramp(HANDLE, 0x34343c, 130);
    set_ramp(LOGO, 0xf3f0ff, 200);
    set_ramp(BUTTON, 0xd8dae0, 180);
    set_ramp(LAMP, 0xff9a20, 100);
}

static inline int round_up(float v)
{
    int i = (int)v;
    return i + (v > i);
}

// Fill the samples whose center lies inside. Shared edges fill only once.
__attribute__((optimize("O2"))) static void fill(const Projected *a, const Projected *b,
                                                 const Projected *c, const u32 *colors, int first)
{
    float abx = b->x - a->x, aby = b->y - a->y, acx = c->x - a->x, acy = c->y - a->y;
    float inverse = 1 / (abx * acy - aby * acx);
    float abz = b->z - a->z, acz = c->z - a->z, abl = b->light - a->light,
          acl = c->light - a->light;
    float dz = (abz * acy - acz * aby) * inverse, zy = (acz * abx - abz * acx) * inverse;
    float dl = (abl * acy - acl * aby) * inverse, ly = (acl * abx - abl * acx) * inverse;
    const Projected *top = a, *mid = b, *low = c, *swap;
    if (mid->y < top->y)
        swap = top, top = mid, mid = swap;
    if (low->y < top->y)
        swap = top, top = low, low = swap;
    if (low->y < mid->y)
        swap = mid, mid = low, low = swap;
    int y = round_up(top->y - .5f), end = round_up(low->y - .5f);
    if (y < first)
        y = first;
    if (end > first + LINES)
        end = first + LINES;
    if (y >= end)
        return;
    float edge = (low->x - top->x) / (low->y - top->y);
    float upper = mid->y > top->y ? (mid->x - top->x) / (mid->y - top->y) : 0;
    float lower = low->y > mid->y ? (low->x - mid->x) / (low->y - mid->y) : 0;
    s32 step_z = (s32)dz, step_light = (s32)dl;
    for (; y < end; ++y) {
        float cy = y + .5f;
        float x0 = top->x + (cy - top->y) * edge;
        float x1 = cy < mid->y ? top->x + (cy - top->y) * upper : mid->x + (cy - mid->y) * lower;
        if (x0 > x1) {
            float x = x0;
            x0 = x1;
            x1 = x;
        }
        // The model always fits the picture. The limits only guard memory.
        int x = round_up(x0 - .5f), stop = round_up(x1 - .5f);
        if (x < 0)
            x = 0;
        if (stop > SAMPLES)
            stop = SAMPLES;
        if (x >= stop)
            continue;
        float cx = x + .5f - a->x, down = cy - a->y;
        s32 z = a->z + (s32)(cx * dz + down * zy);
        s32 light = a->light + (s32)(cx * dl + down * ly);
        u32 *pixel = color[y - first] + x;
        u16 *near = depth[y - first] + x;
        for (int n = stop - x; n; --n, ++pixel, ++near) {
            s32 now = z >> 12;
            if (now > *near) {
                *near = now;
                // Extrapolation to a sample center can leave the range slightly.
                s32 index = light >> 16;
                *pixel = colors[index < 0 ? 0 : index >= LIGHTS ? LIGHTS - 1 : index];
            }
            z += step_z;
            light += step_light;
        }
    }
}

// Average the samples of each pixel over the picture and clear them. Pixel
// pairs share Cb and Cr. A small pattern hides steps in slow gradients.
__attribute__((optimize("O2"))) static void resolve(u8 *line, u32 *above, u32 *below, int row)
{
    static const u8 pattern[2][2] = {{0, 2}, {3, 1}};
    const u8 *noise = pattern[row & 1];
    for (int x = 0; x < CUBE_WIDTH; x += 2, line += 4, above += 4, below += 4) {
        if (!(above[0] | above[1] | above[2] | above[3] | below[0] | below[1] | below[2] | below[3]))
            continue;
        u32 sum[2], rest[2];
        for (int i = 0; i < 2; ++i) {
            u32 *s = above + 2 * i, *t = below + 2 * i;
            sum[i] = s[0] + s[1] + t[0] + t[1];
            rest[i] = !s[0] + !s[1] + !t[0] + !t[1];
            s[0] = s[1] = t[0] = t[1] = 0;
        }
        line[0] = ((sum[0] >> 20) + line[0] * rest[0] + noise[0]) >> 2;
        line[2] = ((sum[1] >> 20) + line[2] * rest[1] + noise[1]) >> 2;
        u32 both = rest[0] + rest[1];
        line[1] = (((sum[0] >> 10) & 1023) + ((sum[1] >> 10) & 1023) + line[1] * both + 4) >> 3;
        line[3] = ((sum[0] & 1023) + (sum[1] & 1023) + line[3] * both + 4) >> 3;
    }
}

static float dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// The CPU has no square root instruction, and the library call is too slow
// for every vertex. Two Newton steps are precise enough.
static Vec unit(Vec a)
{
    union {
        float f;
        u32 u;
    } r = {.f = dot(a, a)};
    float half = r.f / 2;
    r.u = 0x5f3759df - (r.u >> 1);
    r.f *= 1.5f - half * r.f * r.f;
    r.f *= 1.5f - half * r.f * r.f;
    return (Vec){a.x * r.f, a.y * r.f, a.z * r.f};
}

// The library versions need 6 KB of tables. turn is a part of a full turn.
static float sine(float turn)
{
    turn -= (int)turn; // 0 to 1
    if (turn > .5f)
        return -sine(turn - .5f);
    if (turn > .25f)
        turn = .5f - turn;
    float x = turn * 6.2831853f, q = x * x;
    return x * (1 - q * (1 / 6.f - q * (1 / 120.f - q * (1 / 5040.f - q / 362880))));
}

__attribute__((optimize("O2"))) static void project(float turn)
{
    enum { DISTANCE = 760, GLOSSY = 1 << JEWEL | 1 << SHELL | 1 << BUTTON | 1 << HANDLE };
    const float st = .4794f, ct = .8776f, scale = 1.04f * GRID, millimeter = 1 / 16.f, one = 1 / 127.f;
    const Vec key = {-330, 480, 760}, lamp = {-80, 330, -215}, side_light = {.86f, .19f, .48f};
    float s = sine(turn), c = sine(turn + .25f);
    for (unsigned i = 0; i < vertex_count; ++i) {
        const Vertex *v = vertices + i;
        // Turn around the vertical axis, then look down at the console.
        Vec p = {v->p[0] * millimeter, v->p[1] * millimeter, v->p[2] * millimeter};
        Vec n = {v->n[0] * one, v->n[1] * one, v->n[2] * one};
        bool lid = n.y > .5f;
        p = (Vec){p.x * c + p.z * s, p.y, p.z * c - p.x * s};
        p = (Vec){p.x, p.y * ct - p.z * st, p.y * st + p.z * ct};
        n = (Vec){n.x * c + n.z * s, n.y, n.z * c - n.x * s};
        n = (Vec){n.x, n.y * ct - n.z * st, n.y * st + n.z * ct};
        float w = DISTANCE / (DISTANCE - p.z);
        projected[i].x = SAMPLES / 2.f + p.x * w * scale;
        projected[i].y = CUBE_HEIGHT * GRID / 2.f - 8 - p.y * w * scale;
        projected[i].z = (s32)((w - .75f) * (65535 / .6f)) << 12;
        // The light and the eye are close enough to shade flat faces.
        Vec to_eye = unit((Vec){-p.x, -p.y, DISTANCE - p.z});
        float facing = dot(n, to_eye);
        if (facing < -.3f)
            continue; // Only part of hidden triangles
        Vec to_light = unit((Vec){key.x - p.x, key.y - p.y, key.z - p.z});
        float diffuse = dot(n, to_light), side = dot(n, side_light);
        float light = .38f + (diffuse > 0 ? .56f * diffuse : 0) + (side > 0 ? .34f * side : 0);
        float shine = 0;
        if (GLOSSY >> v->material & 1) {
            float h = dot(n, unit((Vec){to_light.x + to_eye.x, to_light.y + to_eye.y,
                                        to_light.z + to_eye.z}));
            if (h > 0) {
                h *= h;
                h *= h;
                h *= h;
                shine = h * h * .55f;
            }
        }
        if (lid) {
            // A softer lamp behind the console, mirrored in the lid
            Vec to_lamp = unit((Vec){lamp.x - p.x, lamp.y - p.y, lamp.z - p.z});
            float h = dot(n, unit((Vec){to_lamp.x + to_eye.x, to_lamp.y + to_eye.y,
                                        to_lamp.z + to_eye.z}));
            h *= h;
            h *= h;
            h *= h;
            h *= h;
            shine += h * h * (v->material == JEWEL ? .55f : .30f);
        }
        // A thin bright rim separates dark shells from the background.
        if (facing < .4f && facing > -.2f)
            shine += (.4f - facing) * .35f;
        light = light * FULL + shine * (LIGHTS - FULL);
        projected[i].light = (s32)((light > LIGHTS - 1 ? LIGHTS - 1 : light) * 65536);
    }
}

void cube_draw(u8 *picture, unsigned stride, float turn)
{
    if (!vertex_count && !load())
        return;
    project(turn);
    // Keep the triangles that face the eye, with the lines they cover.
    static struct {
        u16 number;
        s16 top, bottom;
    } seen[MAX_TRIANGLES];
    unsigned count = 0;
    for (unsigned i = 0; i < triangle_count; ++i) {
        const Projected *a = projected + triangles[i][0], *b = projected + triangles[i][1],
                        *c = projected + triangles[i][2];
        // y points down, so an outside face has a negative area.
        if ((b->x - a->x) * (c->y - a->y) - (b->y - a->y) * (c->x - a->x) > -.01f)
            continue;
        float top = a->y < b->y ? a->y : b->y, bottom = a->y > b->y ? a->y : b->y;
        seen[count].number = i;
        seen[count].top = (s16)(c->y < top ? c->y : top);
        seen[count++].bottom = (s16)(c->y > bottom ? c->y : bottom) + 1;
    }
    for (int first = 0; first < CUBE_HEIGHT * GRID; first += LINES) {
        for (unsigned i = 0; i < count; ++i) {
            if (seen[i].top >= first + LINES || seen[i].bottom <= first)
                continue;
            const u16 *t = triangles[seen[i].number];
            fill(projected + t[0], projected + t[1], projected + t[2],
                 ramp[vertices[t[0]].material], first);
        }
        for (int row = 0; row < BAND; ++row)
            resolve(picture + (first / GRID + row) * stride, color[row * GRID],
                    color[row * GRID + 1], row);
        memset(depth, 0, sizeof(depth));
    }
}
