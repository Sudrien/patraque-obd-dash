/*
 * shell.h -- the screens: the battery, the engine, codes, the console, and
 * whatever Bluetooth asks while pairing, which goes over all of them. A word is
 * over each of keys 4 to 8, as in Defeatist:
 *
 *     4 battery    5 engine    6 codes    7 scan    8 console
 *     4 adapter
 *
 * 3 and 9 are the row of words before and the next, and open nothing: at the
 * edge over them is a mark if there is one.
 *
 * F X Z C, or Fn and an arrow, are up, down, left and right: those that do
 * something are after the title. In the console, and while a PIN is typed, digits
 * and letters are themselves; but no command begins with 3 to 9, so with
 * nothing typed yet those still go to a page.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <array>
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
    enum class Page { Adapters, Device, Console, Battery, Engine, Codes, Scan };
    struct Tab { Page page; const char* word; };
    struct Row { std::string text, value; uint32_t colour; };
    static constexpr int kRows = 6, kConsoleRows = 7, kKeys = 5, kValues = 12, kBars = 64;

    std::vector<Row> rows() const;
    void open(Page p);
    static const std::vector<Tab>& tabs();
    static int tab_of(Page p);
    bool tab_key(uint32_t k);   /* false if it is none of 3 to 9 */
    bool opens() const;         /* right goes into the row */
    bool inside() const { return page_ == Page::Device; }
    int first_device() const { return health_.linked ? 4 : 2; }     /* its row */
    void leave();
    void draw_title(const std::string& t, int rows);
    void enter();
    void draw();
    void draw_header();
    void look_at_device();
    void draw_console();
    void draw_prompt();
    void draw_battery();
    void draw_engine();
    void ask_battery();         /* what the page shows, again */
    void ask_engine();
    enum class Given { NotKnown, No, Yes };
    Given given(uint8_t pid) const;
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
    Page page_ = Page::Battery;
    int row_ = 0;               /* of words */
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
    uint32_t rounds_ = 0;       /* of the battery's or the engine's questions */
    size_t slow_ = 0;           /* the engine's next that is not asked each time */
    uint64_t codes_from_ = 0;   /* answers after this one are the codes page's */
    bool codes_due_ = false;    /* to be asked, once nothing else is */
    obd::Scan scan_;
    std::string command_;
    std::vector<std::string> history_;
    size_t recall_ = 0;

    lv_obj_t *title_, *arrows_[4], *words_[kKeys], *marks_[kKeys], *before_, *after_, *obd_, *ethernet_, *wifi_, *wifi_bars_[4], *time_, *battery_, *said_line_, *input_, *over_, *over_text_;
    lv_obj_t *bar_[kRows], *text_[kRows], *value_[kRows], *line_[kConsoleRows];
    lv_obj_t *charge_, *volts_, *amps_, *chart_, *bars_[kBars], *blocks_, *more_, *more2_;
    lv_obj_t *name_[kValues], *number_[kValues];
};

} // namespace ui
