/*
 * main.cpp -- Patraque on the CardputerZero: LVGL on its framebuffer, or in a
 * window on a PC.
 *
 * For pictures and tests, on either: PATRAQUE_KEYS types, one key every 400 ms
 * from 1 s (\n Enter, \e Esc, \t Tab, \u \d up and down, \w nothing), and
 * PATRAQUE_SHOT_MS=5000 takes a screenshot then, and ends.
 *
 * SPDX-License-Identifier: MIT
 */
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "lvgl.h"
#if USE_DESKTOP
#include "src/drivers/sdl/lv_sdl_keyboard.h"
#include "src/drivers/sdl/lv_sdl_window.h"
#else
#include "src/drivers/display/fb/lv_linux_fbdev.h"
#endif

#include "bluetooth.h"
#include "linux_input.h"
#include "screenshot_service.h"
#include "session.h"
#include "settings.h"
#include "shell.h"

namespace {

volatile sig_atomic_t s_stop;

lv_display_t* open_display() {
#if USE_DESKTOP
    lv_display_t* d = lv_sdl_window_create(320, 170);
    if (!d) return nullptr;
    lv_sdl_window_set_title(d, "Patraque");
    lv_group_t* g = lv_group_create();
    lv_group_set_default(g);
    lv_indev_t* k = lv_sdl_keyboard_create();
    lv_indev_set_group(k, g);
    platform::attach_key_router(k);
    return d;
#else
    lv_display_t* d = lv_linux_fbdev_create();
    if (!d || lv_linux_fbdev_set_file(d, "/dev/fb0") != LV_RESULT_OK) return nullptr;
    platform::init_key_input(d);
    return d;
#endif
}

uint32_t scripted(const std::string& keys, size_t& at) {
    const char c = keys[at++];
    if (c != '\\' || at >= keys.size()) return static_cast<unsigned char>(c);
    switch (keys[at++]) {
    case 'n': return LV_KEY_ENTER;
    case 'e': return LV_KEY_ESC;
    case 't': return LV_KEY_NEXT;
    case 'u': return LV_KEY_UP;
    case 'd': return LV_KEY_DOWN;
    default:  return 0;
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--version") {
        std::printf("patraque %s\n", PATRAQUE_VERSION);
        return 0;
    }
    struct sigaction sa {};
    sa.sa_handler = [](int) { s_stop = 1; };
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);

    lv_init();
    if (!open_display()) {
        std::fprintf(stderr, "no display\n");
        return 1;
    }
    obd::Session session(app::log_folder());
    platform::Bluetooth bt([&](int fd) { session.attach(fd); });
    ui::Shell shell(bt, session);
    platform::set_global_key_listener([](uint32_t k, const char*, bool held, void* u) {
        static_cast<ui::Shell*>(u)->key(k, held);
        return true;
    }, &shell);

    const std::string keys = std::getenv("PATRAQUE_KEYS") ? std::getenv("PATRAQUE_KEYS") : "";
    const char* shot = std::getenv("PATRAQUE_SHOT_MS");
    size_t at = 0;
    const uint32_t t0 = lv_tick_get();
    uint32_t next_key = 1000, next_tick = 0;
    while (!s_stop && !shell.quitting()) {
        const uint32_t wait = lv_timer_handler(), t = lv_tick_elaps(t0);
        if (at < keys.size() && t >= next_key) {
            if (const uint32_t k = scripted(keys, at)) shell.key(k, false);
            next_key = t + 400;
        }
        if (t >= next_tick) {
            shell.tick();
            next_tick = t + 200;
        }
        if (shot && t >= static_cast<uint32_t>(std::atoi(shot))) {
            const auto r = platform::screenshot::capture_active_screen();
            std::printf("%s\n", r.success ? r.path.c_str() : r.error.c_str());
            break;
        }
        lv_delay_ms(wait < 5 ? 5 : wait > 20 ? 20 : wait);
    }
    platform::set_global_key_listener(nullptr, nullptr);
    return 0;
}
