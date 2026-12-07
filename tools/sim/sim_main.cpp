/*
 * cyd_game_sim - runs the engine and the M1 demo on a Mac.
 *
 *   cyd_game_sim [--scale N] [--hz N] [--calibrate]
 *       window, real time. Arrows = d-pad, Z = A, X = B, Enter = START,
 *       Backspace = SELECT, mouse = touch. Ctrl+1..6 zooms (LovyanGFX).
 *       --calibrate starts in the touch calibration scene (then the demo).
 *
 *   cyd_game_sim --export DIR [--frames 1,30,90] [--input TICK=BUTTONS]...
 *                [--touch TICK=X,Y | TICK=up]... [--calibrate] [--scale N]
 *       no window, no clock: runs ticks one by one and writes
 *       DIR/frame_NNNNN.png after the listed ticks. --input holds BUTTONS
 *       (e.g. START, LEFT+A, or nothing) from TICK on. --touch holds a touch
 *       at screen X,Y from TICK on ("up" releases it). The same arguments
 *       always give the same files, so exports can be compared byte for byte.
 *
 * Touch: the mouse (or --touch) gives a screen point. It is turned into a raw
 * XPT2046 value by inverting the DEFAULT mapping, then mapped back through
 * the CURRENT mapping (default, or what the calibration scene saved; kept in
 * memory only), so a calibration really changes where touches land.
 *
 * See docs/sim.md.
 */
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include <LGFX_AUTODETECT.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include <sys/stat.h>

#include <cmath>

#include "ge_core.h"
#include "ge_touch_cal_scene.h"
#include "ge_touch_map.h"
#include "m1_demo.h"

namespace {

/* Emulated GPIO numbers for keys. 36..39 are LovyanGFX's arrow defaults. */
constexpr uint8_t GPIO_UP = 36;
constexpr uint8_t GPIO_RIGHT = 37;
constexpr uint8_t GPIO_DOWN = 38;
constexpr uint8_t GPIO_LEFT = 39;
constexpr uint8_t GPIO_A = 40;
constexpr uint8_t GPIO_B = 41;
constexpr uint8_t GPIO_START = 42;
constexpr uint8_t GPIO_SELECT = 43;

struct KeyBinding {
    uint8_t gpio;
    uint32_t button;
};

constexpr KeyBinding KEYS[] = {
    { GPIO_UP, GE_BTN_UP }, { GPIO_DOWN, GE_BTN_DOWN }, { GPIO_LEFT, GE_BTN_LEFT },
    { GPIO_RIGHT, GE_BTN_RIGHT }, { GPIO_A, GE_BTN_A }, { GPIO_B, GE_BTN_B },
    { GPIO_START, GE_BTN_START }, { GPIO_SELECT, GE_BTN_SELECT },
};

struct TouchState {
    bool down = false;
    int x = 0;
    int y = 0;
};

struct Options {
    int scale = 2;
    int hz = 30;
    bool calibrate = false;
    std::string export_dir;
    std::set<uint32_t> frames = { 1, 30, 90 };
    std::map<uint32_t, uint32_t> inputs;    /* tick -> buttons held from then on */
    std::map<uint32_t, TouchState> touches; /* tick -> touch state from then on */
};

Options g_options;
ge_engine_t g_engine;
ge_pixel_t g_strip_a[GE_STRIP_PIXELS];
ge_pixel_t g_strip_b[GE_STRIP_PIXELS];

/* ---- touch ------------------------------------------------------------- */

/* The real CYD's geometry. g_map starts as its default range and is replaced by a saved calibration. */
ge_touch_geom_t g_geom;
ge_touch_map_t g_map;

/* screen = M * raw + c, fitted to the default mapping; used to go back from screen to raw. */
struct Affine {
    double a, b, c, d, e, f;
};
Affine g_default_affine;
ge_touch_cal_scene_t g_cal;

void touch_setup()
{
    g_geom = ge_touch_geom_cyd();
    ge_touch_map_init_default(&g_map, &g_geom);
    int32_t x0, y0, x1, y1, x2, y2;
    ge_touch_map_raw(&g_map, 0, 0, &x0, &y0);
    ge_touch_map_raw(&g_map, 4000, 0, &x1, &y1);
    ge_touch_map_raw(&g_map, 0, 4000, &x2, &y2);
    g_default_affine = { (x1 - x0) / 4000.0, (x2 - x0) / 4000.0, static_cast<double>(x0),
                         (y1 - y0) / 4000.0, (y2 - y0) / 4000.0, static_cast<double>(y0) };
}

/* Raw value that the DEFAULT mapping turns into screen (sx, sy). */
void screen_to_raw(int sx, int sy, int16_t *raw_x, int16_t *raw_y)
{
    const Affine &m = g_default_affine;
    double det = m.a * m.e - m.b * m.d;
    double dx = sx - m.c;
    double dy = sy - m.f;
    double rx = (m.e * dx - m.b * dy) / det;
    double ry = (-m.d * dx + m.a * dy) / det;
    int bx = static_cast<int>(std::lround(rx));
    int by = static_cast<int>(std::lround(ry));
    /* The runtime map truncates; take the nearby raw value that lands exactly on the pixel. */
    ge_touch_map_t def;
    ge_touch_map_init_default(&def, &g_geom);
    int best_x = bx, best_y = by, best_err = 1 << 30;
    for (int oy = -2; oy <= 2; ++oy) {
        for (int ox = -2; ox <= 2; ++ox) {
            int32_t x, y;
            ge_touch_map_raw(&def, bx + ox, by + oy, &x, &y);
            int err = std::abs(x - sx) * 8 + std::abs(y - sy) * 8 + std::abs(ox) + std::abs(oy);
            if (err < best_err) {
                best_err = err;
                best_x = bx + ox;
                best_y = by + oy;
            }
        }
    }
    *raw_x = static_cast<int16_t>(std::min(4095, std::max(0, best_x)));
    *raw_y = static_cast<int16_t>(std::min(4095, std::max(0, best_y)));
}

/* Fills the touch part of *out for a touch at screen (sx, sy). */
void set_touch(ge_raw_input_t *out, bool down, int sx, int sy)
{
    out->touching = down;
    out->touch_x = out->touch_y = out->touch_raw_x = out->touch_raw_y = 0;
    if (!down) {
        return;
    }
    screen_to_raw(sx, sy, &out->touch_raw_x, &out->touch_raw_y);
    int32_t x, y;
    ge_touch_map_raw(&g_map, out->touch_raw_x, out->touch_raw_y, &x, &y);
    out->touch_x = static_cast<int16_t>(std::min<int32_t>(GE_SCREEN_W - 1, std::max<int32_t>(0, x)));
    out->touch_y = static_cast<int16_t>(std::min<int32_t>(GE_SCREEN_H - 1, std::max<int32_t>(0, y)));
}

/* The calibration scene's save callback: in memory only. */
void sim_save_calibration(void *, const uint16_t params[TOUCH_CAL_PARAM_COUNT])
{
    ge_touch_map_t map;
    if (ge_touch_map_init(&map, &g_geom, params)) {
        g_map = map;
        std::printf("cyd_game_sim: touch calibration saved (in memory)\n");
    }
}

/* Starts the demo, or the calibration scene (then the demo) with --calibrate. */
void start_game(ge_engine_t *engine, bool calibrate)
{
    m1_demo_setup(engine);
    if (calibrate) {
        ge_touch_cal_config_t config = {};
        config.geom = g_geom;
        config.check_orientation = true;
        config.save = sim_save_calibration;
        config.next = m1_demo_scene();
        ge_touch_cal_scene_init(&g_cal, &config);
        ge_engine_start(engine, &g_cal.scene);
    } else {
        ge_engine_start(engine, m1_demo_scene());
    }
}

/* ---- window mode ------------------------------------------------------- */

struct Window {
    LGFX *lcd;
    std::chrono::steady_clock::time_point start;
};

int64_t win_now_us(void *ctx)
{
    auto *w = static_cast<Window *>(ctx);
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - w->start)
        .count();
}

void win_idle_us(void *ctx, int64_t us)
{
    (void)ctx;
    std::this_thread::sleep_for(std::chrono::microseconds(us));
}

void win_read_input(void *ctx, ge_raw_input_t *out)
{
    auto *w = static_cast<Window *>(ctx);
    out->held = 0;
    for (const KeyBinding &k : KEYS) {
        if (!lgfx::gpio_in(k.gpio)) {
            out->held |= k.button;
        }
    }
    lgfx::touch_point_t tp;
    bool down = w->lcd->getTouch(&tp) > 0;
    set_touch(out, down, tp.x, tp.y);
}

void win_frame_begin(void *ctx)
{
    static_cast<Window *>(ctx)->lcd->startWrite();
}

void win_push_strip(void *ctx, int y, const ge_pixel_t *pixels)
{
    static_cast<Window *>(ctx)->lcd->pushImage(0, y, GE_SCREEN_W, GE_STRIP_H,
                                                reinterpret_cast<const lgfx::swap565_t *>(pixels));
}

void win_frame_end(void *ctx)
{
    static_cast<Window *>(ctx)->lcd->endWrite();
}

int window_main(bool *running)
{
    LGFX lcd(GE_SCREEN_W, GE_SCREEN_H, g_options.scale, g_options.scale);
    lcd.init();
    lgfx::Panel_sdl::addKeyCodeMapping(SDLK_z, GPIO_A);
    lgfx::Panel_sdl::addKeyCodeMapping(SDLK_x, GPIO_B);
    lgfx::Panel_sdl::addKeyCodeMapping(SDLK_RETURN, GPIO_START);
    lgfx::Panel_sdl::addKeyCodeMapping(SDLK_BACKSPACE, GPIO_SELECT);
    auto *panel = static_cast<lgfx::Panel_sdl *>(lcd.getPanel());

    Window win = { &lcd, std::chrono::steady_clock::now() };
    const ge_platform_t platform = {
        &win, win_now_us, win_idle_us, win_read_input, win_frame_begin, win_push_strip, win_frame_end,
    };
    ge_engine_init(&g_engine, &platform, g_strip_a, g_strip_b, static_cast<uint32_t>(g_options.hz));
    start_game(&g_engine, g_options.calibrate);

    std::printf("cyd_game_sim: arrows, Z=A, X=B, Enter=START, Backspace=SELECT, mouse=touch\n");
    uint16_t titled_fps = UINT16_MAX;
    while (*running) {
        ge_engine_step(&g_engine);
        if (g_engine.stats.fps_x10 != titled_fps) {
            titled_fps = g_engine.stats.fps_x10;
            char title[96];
            std::snprintf(title, sizeof(title), "cyd_game_sim  %u.%u fps  (%d ticks/s)", titled_fps / 10,
                          titled_fps % 10, g_options.hz);
            panel->setWindowTitle(title);
        }
    }
    return 0;
}

/* ---- export mode ------------------------------------------------------- */

ge_pixel_t g_framebuffer[GE_SCREEN_W * GE_SCREEN_H];

void fb_frame(void *ctx) { (void)ctx; }

void fb_push_strip(void *ctx, int y, const ge_pixel_t *pixels)
{
    (void)ctx;
    std::memcpy(&g_framebuffer[y * GE_SCREEN_W], pixels, sizeof(ge_pixel_t) * GE_STRIP_PIXELS);
}

bool write_png(const std::string &path, int scale)
{
    LGFX_Sprite sprite;
    sprite.setColorDepth(16);
    if (sprite.createSprite(GE_SCREEN_W * scale, GE_SCREEN_H * scale) == nullptr) {
        return false;
    }
    for (int y = 0; y < GE_SCREEN_H; ++y) {
        for (int x = 0; x < GE_SCREEN_W; ++x) {
            uint16_t p = g_framebuffer[y * GE_SCREEN_W + x];
            uint16_t rgb565 = static_cast<uint16_t>((p >> 8) | (p << 8));
            sprite.fillRect(x * scale, y * scale, scale, scale, rgb565);
        }
    }
    size_t len = 0;
    void *png = sprite.createPng(&len, 0, 0, sprite.width(), sprite.height());
    FILE *f = std::fopen(path.c_str(), "wb");
    bool ok = png != nullptr && f != nullptr && std::fwrite(png, 1, len, f) == len;
    if (f != nullptr) {
        std::fclose(f);
    }
    std::free(png);
    return ok;
}

int run_export(const Options &options)
{
    mkdir(options.export_dir.c_str(), 0755);
    const ge_platform_t platform = {
        nullptr, nullptr, nullptr, nullptr, fb_frame, fb_push_strip, fb_frame,
    };
    ge_engine_init(&g_engine, &platform, g_strip_a, g_strip_b, static_cast<uint32_t>(options.hz));
    start_game(&g_engine, options.calibrate);

    uint32_t last = *options.frames.rbegin();
    ge_raw_input_t raw = {};
    TouchState touch;
    for (uint32_t tick = 1; tick <= last; ++tick) {
        auto in = options.inputs.find(tick);
        if (in != options.inputs.end()) {
            raw.held = in->second;
        }
        auto tc = options.touches.find(tick);
        if (tc != options.touches.end()) {
            touch = tc->second;
        }
        set_touch(&raw, touch.down, touch.x, touch.y);
        ge_engine_tick(&g_engine, &raw);
        ge_engine_render(&g_engine);
        if (options.frames.count(tick) != 0) {
            char name[32];
            std::snprintf(name, sizeof(name), "/frame_%05u.png", tick);
            std::string path = options.export_dir + name;
            if (!write_png(path, options.scale)) {
                std::fprintf(stderr, "cyd_game_sim: cannot write %s\n", path.c_str());
                return 1;
            }
            std::printf("%s\n", path.c_str());
        }
    }
    return 0;
}

/* ---- arguments --------------------------------------------------------- */

bool parse_buttons(const std::string &text, uint32_t *out)
{
    static const std::map<std::string, uint32_t> NAMES = {
        { "UP", GE_BTN_UP }, { "DOWN", GE_BTN_DOWN }, { "LEFT", GE_BTN_LEFT }, { "RIGHT", GE_BTN_RIGHT },
        { "A", GE_BTN_A }, { "B", GE_BTN_B }, { "X", GE_BTN_X }, { "Y", GE_BTN_Y }, { "L", GE_BTN_L },
        { "R", GE_BTN_R }, { "START", GE_BTN_START }, { "SELECT", GE_BTN_SELECT },
    };
    *out = 0;
    std::stringstream ss(text);
    std::string name;
    while (std::getline(ss, name, '+')) {
        if (name.empty()) {
            continue;
        }
        auto it = NAMES.find(name);
        if (it == NAMES.end()) {
            return false;
        }
        *out |= it->second;
    }
    return true;
}

int parse(int argc, char **argv, Options *options)
{
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        bool has_value = i + 1 < argc;
        if (arg == "--scale" && has_value) {
            options->scale = std::atoi(argv[++i]);
        } else if (arg == "--hz" && has_value) {
            options->hz = std::atoi(argv[++i]);
        } else if (arg == "--export" && has_value) {
            options->export_dir = argv[++i];
        } else if (arg == "--frames" && has_value) {
            options->frames.clear();
            std::stringstream ss(argv[++i]);
            std::string n;
            while (std::getline(ss, n, ',')) {
                int v = std::atoi(n.c_str());
                if (v > 0) {
                    options->frames.insert(static_cast<uint32_t>(v));
                }
            }
        } else if (arg == "--calibrate") {
            options->calibrate = true;
        } else if (arg == "--touch" && has_value) {
            std::string spec = argv[++i];
            size_t eq = spec.find('=');
            int tick = std::atoi(spec.substr(0, eq).c_str());
            TouchState state;
            bool ok = eq != std::string::npos && tick > 0;
            if (ok) {
                std::string value = spec.substr(eq + 1);
                size_t comma = value.find(',');
                if (value == "up") {
                    state.down = false;
                } else if (comma != std::string::npos) {
                    state.down = true;
                    state.x = std::atoi(value.substr(0, comma).c_str());
                    state.y = std::atoi(value.substr(comma + 1).c_str());
                    ok = state.x >= 0 && state.x < GE_SCREEN_W && state.y >= 0 && state.y < GE_SCREEN_H;
                } else {
                    ok = false;
                }
            }
            if (!ok) {
                std::fprintf(stderr, "cyd_game_sim: bad --touch %s (want TICK=X,Y or TICK=up)\n", spec.c_str());
                return 1;
            }
            options->touches[static_cast<uint32_t>(tick)] = state;
        } else if (arg == "--input" && has_value) {
            std::string spec = argv[++i];
            size_t eq = spec.find('=');
            uint32_t buttons = 0;
            int tick = std::atoi(spec.substr(0, eq).c_str());
            if (eq == std::string::npos || tick <= 0 || !parse_buttons(spec.substr(eq + 1), &buttons)) {
                std::fprintf(stderr, "cyd_game_sim: bad --input %s (want TICK=BUTTONS)\n", spec.c_str());
                return 1;
            }
            options->inputs[static_cast<uint32_t>(tick)] = buttons;
        } else {
            std::fprintf(stderr,
                         "usage: cyd_game_sim [--scale N] [--hz N] [--calibrate]\n"
                         "       cyd_game_sim --export DIR [--frames 1,30,90] [--input TICK=BUTTONS]...\n"
                         "                    [--touch TICK=X,Y | TICK=up]... [--calibrate] [--scale N]\n");
            return 1;
        }
    }
    if (options->scale < 1 || options->scale > 8 || options->hz < 1 || options->hz > 120 ||
        options->frames.empty()) {
        std::fprintf(stderr, "cyd_game_sim: --scale 1..8, --hz 1..120, --frames needs a tick > 0\n");
        return 1;
    }
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    touch_setup();
    if (parse(argc, argv, &g_options) != 0) {
        return 2;
    }
    if (!g_options.export_dir.empty()) {
        return run_export(g_options);
    }
    return lgfx::Panel_sdl::main(window_main);
}
