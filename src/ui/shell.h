/*
 * shell.h -- the screens: home, the adapters, one adapter, the console, and
 * whatever Bluetooth asks while pairing, which goes over all of them.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "bluetooth.h"
#include "lvgl.h"
#include "scan.h"
#include "session.h"

namespace ui {

class Shell {
public:
    Shell(platform::Bluetooth& bt, obd::Session& session);
    void key(uint32_t k, bool held);
    void tick();                /* some five times a second */
    bool quitting() const { return quit_; }

private:
    enum class Page { Home, Adapters, Device, Console, Battery, Codes, Scan };
    struct Row { std::string text, value; uint32_t colour; };
    static constexpr int kRows = 7, kConsoleRows = 8, kBars = 64;

    std::vector<Row> rows() const;
    void open(Page p);
    void enter();
    void draw();
    void draw_header();
    void look_at_device();
    void draw_console();
    void draw_prompt();
    void draw_battery();
    void ask_battery();         /* what the page shows, again */
    void ask_codes();
    void ask_everyone();        /* the adapter back from one ECU to all */
    void prompt_key(uint32_t k);
    void console_key(uint32_t k);
    void say(const std::string& s);
    void go(const std::string& path, bool pair);
    void keep_connected();
    const platform::BtDevice* device(const std::string& path) const;

    platform::Bluetooth& bt_;
    obd::Session& session_;
    platform::BtState state_;
    obd::Health health_;
    Page page_ = Page::Home;
    int cursor_ = 0;
    std::string at_;            /* the device under the cursor, or open */
    std::string saved_;         /* the address to go back to */
    std::string trying_;        /* the path asked for by hand */
    bool want_ = false;         /* to be connected to saved_ */
    bool by_itself_ = false;    /* the last try was ours: nothing is said of it */
    bool quit_ = false;
    uint32_t next_look_ = 0;    /* at the clock, the network, the battery */
    uint32_t next_try_ = 0, said_at_ = 0;
    platform::BtPrompt prompt_;
    std::string typed_, said_;

    std::vector<obd::Line> lines_;
    uint64_t version_ = 0;
    int back_ = 0;              /* lines up from the last */
    uint32_t rounds_ = 0;       /* of the battery page's questions */
    uint64_t codes_from_ = 0;   /* answers after this one are the codes page's */
    obd::Scan scan_;
    std::string command_;
    std::vector<std::string> history_;
    size_t recall_ = 0;

    lv_obj_t *title_, *obd_, *ethernet_, *wifi_, *wifi_bars_[4], *time_, *battery_, *hint_, *input_, *over_, *over_text_;
    lv_obj_t *bar_[kRows], *text_[kRows], *value_[kRows], *line_[kConsoleRows];
    lv_obj_t *charge_, *volts_, *amps_, *chart_, *bars_[kBars], *blocks_, *more_, *more2_;
};

} // namespace ui
