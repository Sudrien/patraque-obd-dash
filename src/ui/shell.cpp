/* SPDX-License-Identifier: MIT */
#include "shell.h"

#include <algorithm>
#include <cstdio>
#include <ctime>

#include "device_status.h"
#include "fonts.h"
#include "linux_input.h"
#include "settings.h"
#include "store_status_assets.h"
#include "style.h"

namespace ui {
namespace {

using platform::BtNote;
using platform::BtPrompt;

constexpr uint32_t kRetryMs = 10000, kSaidMs = 5000, kLookMs = 2000;
constexpr int kRowHeight = 18, kLineHeight = 15;

lv_obj_t* box(lv_obj_t* on, int x, int y, int w, int h, uint32_t colour) {
    lv_obj_t* o = lv_obj_create(on);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(colour), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}

lv_obj_t* label(lv_obj_t* on, int x, int y, int w, int size, uint32_t colour, lv_text_align_t align = LV_TEXT_ALIGN_LEFT) {
    lv_obj_t* o = lv_label_create(on);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, size + 4);
    lv_label_set_long_mode(o, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_font(o, font(size), 0);
    lv_obj_set_style_text_color(o, lv_color_hex(colour), 0);
    lv_obj_set_style_text_align(o, align, 0);
    lv_label_set_text(o, "");
    return o;
}

/* LVGL draws again whatever is set, the same or not. */
void set(lv_obj_t* o, const std::string& s) { if (s != lv_label_get_text(o)) lv_label_set_text(o, s.c_str()); }
void show(lv_obj_t* o, bool on) { if (on == lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) lv_obj_set_flag(o, LV_OBJ_FLAG_HIDDEN, !on); }

bool up(uint32_t k) { return k == LV_KEY_UP || k == 'f'; }
bool down(uint32_t k) { return k == LV_KEY_DOWN || k == 'x'; }

const char* car(obd::Car c, bool checked) {
    switch (c) {
    case obd::Car::Answers:  return "answers";
    case obd::Car::Silent:   return "silent: is it in Ready?";
    case obd::Car::BusError: return "bus error: is the plug in?";
    default:                 return checked ? "no answer" : "asking";
    }
}

} // namespace

Shell::Shell(platform::Bluetooth& bt, obd::Session& session) : bt_(bt), session_(session) {
    saved_ = app::saved_adapter();
    want_ = !saved_.empty();
    lv_obj_t* s = lv_screen_active();
    lv_obj_set_style_bg_color(s, lv_color_hex(kBlack), 0);
    lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    /* The launcher's header, as Defeatist has it: the network, the time and
     * the battery; and before them whether the car is there. */
    title_ = label(s, 6, 1, 138, 14, kGold);
    obd_ = label(s, 146, 2, 30, 12, kDim, LV_TEXT_ALIGN_RIGHT);
    ethernet_ = lv_image_create(s);
    lv_image_set_src(ethernet_, &cp0_status_ethernet);
    lv_obj_align(ethernet_, LV_ALIGN_TOP_RIGHT, -113, 2);
    wifi_ = box(s, kWidth - 109, 2, 22, 15, kBlack);
    for (int i = 0; i < 4; i++) {
        const int h = 6 + i * 3;
        wifi_bars_[i] = box(wifi_, i * 6, 15 - h, 4, h, kBorder);
    }
    const auto tab = [&](const lv_image_dsc_t* behind, int x, int w) {
        lv_obj_t* t = box(s, x, 0, w, kTitleHeight, kBlack);
        lv_obj_set_style_bg_image_src(t, behind, 0);
        lv_obj_set_style_bg_image_opa(t, 140, 0);
        lv_obj_t* l = lv_label_create(t);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(0xffffff), 0);
        lv_label_set_text(l, "");
        lv_obj_center(l);
        return l;
    };
    time_ = tab(&cp0_status_time_background, kWidth - 81, 40);
    battery_ = tab(&cp0_status_battery_background, kWidth - 37, 36);
    look_at_device();
    for (int i = 0; i < kRows; i++) {
        const int y = kTitleHeight + 1 + i * kRowHeight;
        bar_[i] = box(s, 0, y, kWidth, kRowHeight, kChosen);
        text_[i] = label(s, 6, y + 1, 186, 12, kText);
        value_[i] = label(s, 150, y + 1, 164, 12, kDim, LV_TEXT_ALIGN_RIGHT);
    }
    for (int i = 0; i < kConsoleRows; i++) line_[i] = label(s, 6, kTitleHeight + i * kLineHeight, 308, 12, kText);
    input_ = label(s, 6, 141, 308, 12, kLit);
    hint_ = label(s, 6, 156, 308, 10, kDim);
    over_ = box(s, 10, 22, 300, 126, kCard);
    lv_obj_set_style_border_width(over_, 1, 0);
    lv_obj_set_style_border_color(over_, lv_color_hex(kLit), 0);
    over_text_ = lv_label_create(over_);
    lv_obj_set_width(over_text_, 280);
    lv_obj_center(over_text_);
    lv_obj_set_style_text_font(over_text_, font(14), 0);
    lv_obj_set_style_text_color(over_text_, lv_color_hex(kText), 0);
    lv_obj_set_style_text_align(over_text_, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(over_text_, "");
    draw();
}

const platform::BtDevice* Shell::device(const std::string& path) const {
    for (const auto& d : state_.devices) if (d.path == path) return &d;
    return nullptr;
}

void Shell::say(const std::string& s) {
    said_ = s;
    said_at_ = lv_tick_get();
}

std::vector<Shell::Row> Shell::rows() const {
    std::vector<Row> v;
    if (page_ == Page::Home) {
        std::string name = saved_.empty() ? "choose one" : saved_;
        for (const auto& d : state_.devices) if (!saved_.empty() && d.address == saved_) name = d.name;
        v.push_back({"Adapter", name, kDim});
        v.push_back({"Console", session_.waiting() ? std::to_string(session_.waiting()) + " waiting" : "", kDim});
        v.push_back({"Try the 2016 Prius reads", "", kDim});
        v.push_back({"Check again", "", kDim});
        /* What works, in the order that it has to: the first that does not is
         * where the trouble is. */
        const auto& h = health_;
        v.push_back({"  Bluetooth", !state_.here ? "not there" : !state_.powered ? "off" : h.linked ? "connected"
                     : !state_.busy.empty() ? "connecting" : want_ ? "will try again" : "not connected", h.linked ? kLit : kWarn});
        v.push_back({"  ELM327", !h.linked ? "-" : h.adapter.empty() ? h.checked ? "does not say it is one" : "asking"
                     : h.adapter + (h.volts.empty() ? "" : ", " + h.volts), !h.adapter.empty() ? kLit : kDim});
        v.push_back({"  Car", !h.linked ? "-" : car(h.car, h.checked), h.car == obd::Car::Answers ? kLit : h.checked ? kWarn : kDim});
    } else if (page_ == Page::Adapters) {
        v.push_back({"Bluetooth", !state_.here ? "not there" : state_.powered ? "on" : "off", kDim});
        if (!state_.powered) return v;
        v.push_back({"Search", state_.searching ? "searching" : LV_SYMBOL_RIGHT, state_.searching ? kLit : kDim});
        for (const auto& d : state_.devices) {
            const bool busy = d.path == state_.busy;
            const std::string signal = d.rssi > -999 ? std::to_string(d.rssi) + " dBm  " : "";
            v.push_back({(d.likely ? LV_SYMBOL_OK " " : "") + d.name,
                         busy ? d.paired ? "connecting" : "pairing" : d.address == saved_ && health_.linked ? "connected"
                         : d.paired ? "paired " LV_SYMBOL_RIGHT : signal + "pair", busy || (d.address == saved_ && health_.linked) ? kLit : kDim});
        }
    } else if (page_ == Page::Device) {
        const auto* d = device(at_);
        const bool on = d && d->address == saved_ && health_.linked;
        v.push_back({on ? "Disconnect" : "Connect", at_ == state_.busy ? "connecting" : "", kDim});
        v.push_back({"Forget", "", kDim});
        v.push_back({"  Address", d ? d->address : "", kDim});
        v.push_back({"  Serial port", d && d->serial ? "yes" : "has not said", kDim});
    }
    return v;
}

void Shell::open(Page p) {
    if (page_ == Page::Adapters && p != Page::Adapters && state_.searching) bt_.search(false);
    page_ = p;
    cursor_ = 0;
    platform::set_text_entry(p == Page::Console);
    draw();
}

void Shell::go(const std::string& path, bool pair) {
    const auto* d = device(path);
    if (!d || !state_.busy.empty()) return;
    trying_ = path;
    by_itself_ = false;
    if (pair) bt_.pair(path);
    else bt_.connect(path);
}

void Shell::enter() {
    if (page_ == Page::Home) {
        if (cursor_ == 0) return open(Page::Adapters);
        if (cursor_ == 1) return open(Page::Console);
        if (!health_.linked) return say("No adapter is connected");
        if (cursor_ == 2) {
            if (session_.waiting()) return say("Wait for the last ones");
            for (const auto& c : obd::prius_reads()) session_.send(c);
            open(Page::Console);
        } else if (cursor_ == 3) {
            session_.check();
        }
    } else if (page_ == Page::Adapters) {
        if (cursor_ == 0) return bt_.power(!state_.powered);
        if (cursor_ == 1) return bt_.search(!state_.searching);
        const size_t i = static_cast<size_t>(cursor_ - 2);
        if (i >= state_.devices.size()) return;
        const auto d = state_.devices[i];
        if (!d.paired) return go(d.path, true);
        open(Page::Device);
        at_ = d.path;
    } else if (page_ == Page::Device) {
        const auto* d = device(at_);
        if (!d) return open(Page::Adapters);
        const bool ours = d->address == saved_;
        if (cursor_ == 0 && !(ours && health_.linked)) return go(at_, false);
        if (cursor_ > 1) return;
        if (ours) {
            want_ = false;
            session_.detach();
        }
        if (cursor_ == 0) return bt_.disconnect(at_);
        if (ours) {
            saved_.clear();
            app::save_adapter("");
        }
        bt_.forget(at_);
        open(Page::Adapters);
    }
}

/* The car's plug has no power until the car is on, or the adapter was left at
 * home: one try in ten seconds, and nothing said of those that fail. */
void Shell::keep_connected() {
    if (!want_ || health_.linked || !state_.powered || state_.searching || !state_.busy.empty() || state_.prompt.kind != BtPrompt::None) return;
    if (lv_tick_get() < next_try_) return;
    next_try_ = lv_tick_get() + kRetryMs;
    for (const auto& d : state_.devices) {
        if (d.address != saved_ || !d.paired) continue;
        by_itself_ = true;
        bt_.connect(d.path);
    }
}

void Shell::tick() {
    state_ = bt_.state();
    health_ = session_.health();
    if (lv_tick_get() >= next_look_) look_at_device();
    std::string why;
    const BtNote n = bt_.take_note(why);
    if (n == BtNote::Connected && !by_itself_) {
        if (const auto* d = device(trying_)) {
            saved_ = d->address;
            want_ = true;
            if (!app::save_adapter(saved_)) say("The adapter cannot be remembered");
        }
    } else if (n != BtNote::None && n != BtNote::Connected && !by_itself_) {
        say(n == BtNote::NoAnswer ? "It does not answer. Is it plugged in, and no phone on it?"
            : n == BtNote::Refused ? "It refused. Another PIN, perhaps?"
            : n == BtNote::NoSerial ? "It has no serial port" : "Bluetooth: " + why);
    }
    if (n != BtNote::None) next_try_ = lv_tick_get() + kRetryMs;
    keep_connected();

    if (state_.prompt.id != prompt_.id || state_.prompt.kind != prompt_.kind) {
        prompt_ = state_.prompt;
        typed_ = prompt_.kind == BtPrompt::Type ? "1234" : "";
        platform::set_text_entry(prompt_.kind == BtPrompt::Type || (prompt_.kind == BtPrompt::None && page_ == Page::Console));
    }
    /* A list that grows keeps the cursor on the same one. */
    if (page_ == Page::Adapters && cursor_ >= 2 && !at_.empty()) {
        for (size_t i = 0; i < state_.devices.size(); i++) if (state_.devices[i].path == at_) cursor_ = static_cast<int>(i) + 2;
    }
    if (!said_.empty() && lv_tick_elaps(said_at_) > kSaidMs) said_.clear();
    draw();
}

/* Grey with no adapter, amber with one and no car, green with both. */
void Shell::draw_header() {
    set(obd_, "OBD");
    lv_obj_set_style_text_color(obd_, lv_color_hex(!health_.linked ? kBorder : health_.car == obd::Car::Answers ? kLit : kWarn), 0);
}

void Shell::look_at_device() {
    next_look_ = lv_tick_get() + kLookMs;
    char b[16];
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    std::strftime(b, sizeof b, "%H:%M", &tm);
    set(time_, b);
    const platform::DeviceStatus d = platform::read_device_status();
    show(ethernet_, d.ethernet_connected);
    show(wifi_, d.wifi_connected);
    static const int from[4] = {1, 30, 60, 80};
    for (int i = 0; i < 4; i++)
        lv_obj_set_style_bg_color(wifi_bars_[i], lv_color_hex(d.wifi_strength_percent >= from[i] ? 0x33cc33 : kBorder), 0);
    std::snprintf(b, sizeof b, "%d%%", std::clamp<int>(d.battery_percent, 0, 100));
    set(battery_, d.battery_present ? b : "--");
    lv_obj_set_style_text_color(battery_, lv_color_hex(d.battery_present && d.battery_charging ? 0xfff2a8 : 0xffffff), 0);
}

void Shell::draw() {
    static const char* const kTitles[] = {"Patraque", "Adapters", "", "Console"};
    const auto* d = device(at_);
    set(title_, page_ == Page::Device && d ? d->name : kTitles[static_cast<int>(page_)]);
    draw_header();

    const auto v = rows();
    const int count = static_cast<int>(v.size()), pick = page_ == Page::Home ? 4 : page_ == Page::Device ? 2 : count;
    cursor_ = std::clamp(cursor_, 0, std::max(0, pick - 1));
    const int first = std::clamp(cursor_ - kRows + 2, 0, std::max(0, count - kRows));
    for (int i = 0; i < kRows; i++) {
        const bool there = page_ != Page::Console && first + i < count;
        show(bar_[i], there && first + i == cursor_);
        show(text_[i], there);
        show(value_[i], there);
        if (!there) continue;
        const Row& r = v[static_cast<size_t>(first + i)];
        set(text_[i], r.text);
        set(value_[i], r.value);
        lv_obj_set_style_text_color(value_[i], lv_color_hex(r.colour), 0);
    }
    draw_console();
    draw_prompt();
    set(hint_, !said_.empty() ? said_ : page_ == Page::Console ? "Enter send   Fn+arrows history, scroll   Esc back"
               : page_ == Page::Home ? "F X move   Enter open   hold Esc to quit" : "F X move   Enter choose   Esc back");
    lv_obj_set_style_text_color(hint_, lv_color_hex(said_.empty() ? kDim : kWarn), 0);
}

void Shell::draw_console() {
    const bool on = page_ == Page::Console;
    show(input_, on);
    const uint64_t before = version_;
    if (auto l = session_.lines(version_); version_ != before) {
        if (back_) back_ += static_cast<int>(l.size()) - static_cast<int>(lines_.size());
        lines_ = std::move(l);
    }
    const int count = static_cast<int>(lines_.size());
    back_ = std::clamp(back_, 0, std::max(0, count - kConsoleRows));
    const int first = std::max(0, count - kConsoleRows - back_);
    for (int i = 0; i < kConsoleRows; i++) {
        const bool there = on && first + i < count;
        show(line_[i], there);
        if (!there) continue;
        const auto& l = lines_[static_cast<size_t>(first + i)];
        set(line_[i], (l.kind == obd::Line::Sent ? "> " : l.kind == obd::Line::Note ? "    " : "  ") + l.text);
        lv_obj_set_style_text_color(line_[i], lv_color_hex(l.kind == obd::Line::Sent ? kLit : l.kind == obd::Line::Note ? kWarn : kText), 0);
    }
    if (on) set(input_, "> " + command_ + "_");
}

void Shell::draw_prompt() {
    show(over_, prompt_.kind != BtPrompt::None);
    std::string s;
    switch (prompt_.kind) {
    case BtPrompt::Type:
        s = "PIN for " + prompt_.name + "\n\n" + typed_ + "_\n\nEnter: pair    Esc: no\nTab: 1234, 0000, 6789";
        break;
    case BtPrompt::Confirm: s = "Does " + prompt_.name + " show this?\n\n" + prompt_.number + "\n\nEnter: yes    Esc: no"; break;
    case BtPrompt::Allow:   s = prompt_.name + " wants to be paired.\n\nEnter: yes    Esc: no"; break;
    case BtPrompt::Show:    s = "Enter this on " + prompt_.name + ":\n\n" + prompt_.number; break;
    default: return;
    }
    set(over_text_, s);
}

void Shell::prompt_key(uint32_t k) {
    const bool type = prompt_.kind == BtPrompt::Type;
    if (k == LV_KEY_ESC) {
        bt_.answer(prompt_.id, false);
    } else if (k == LV_KEY_ENTER) {
        if (!type || !typed_.empty()) bt_.answer(prompt_.id, true, typed_);
    } else if (type && k == LV_KEY_NEXT) {
        typed_ = typed_ == "1234" ? "0000" : typed_ == "0000" ? "6789" : "1234";
    } else if (type && k == LV_KEY_BACKSPACE) {
        if (!typed_.empty()) typed_.pop_back();
    } else if (type && k > ' ' && k < 0x7f && typed_.size() < 16) {
        typed_ += static_cast<char>(k);
    }
}

void Shell::console_key(uint32_t k) {
    if (k == LV_KEY_ESC) {
        open(Page::Home);
        cursor_ = 1;
    } else if (k == LV_KEY_ENTER) {
        if (command_.empty()) return;
        if (const auto why = session_.send(command_); !why.empty()) return say(why);
        if (history_.empty() || history_.back() != command_) history_.push_back(command_);
        recall_ = history_.size();
        command_.clear();
        back_ = 0;
    } else if (k == LV_KEY_BACKSPACE) {
        if (!command_.empty()) command_.pop_back();
    } else if (k == LV_KEY_UP) {
        if (recall_ > 0) command_ = history_[--recall_];
    } else if (k == LV_KEY_DOWN) {
        if (recall_ < history_.size()) recall_++;
        command_ = recall_ < history_.size() ? history_[recall_] : "";
    } else if (k == LV_KEY_LEFT) {
        back_ += kConsoleRows - 1;
    } else if (k == LV_KEY_RIGHT) {
        back_ = std::max(0, back_ - (kConsoleRows - 1));
    } else if (k >= ' ' && k < 0x7f && command_.size() < 32) {
        command_ += static_cast<char>(k);
    }
}

void Shell::key(uint32_t k, bool held) {
    if (held) {
        if (k == LV_KEY_ESC) quit_ = true;
        return;
    }
    if (prompt_.kind != BtPrompt::None) {
        prompt_key(k);
    } else if (page_ == Page::Console) {
        console_key(k);
    } else if (up(k) || down(k)) {
        cursor_ += up(k) ? -1 : 1;
        if (page_ == Page::Adapters) {
            const size_t i = static_cast<size_t>(cursor_ - 2);
            at_ = cursor_ >= 2 && i < state_.devices.size() ? state_.devices[i].path : "";
        }
    } else if (k == LV_KEY_ENTER) {
        enter();
    } else if (k == LV_KEY_ESC || k == LV_KEY_BACKSPACE) {
        if (page_ != Page::Home) open(page_ == Page::Device ? Page::Adapters : Page::Home);
    }
    draw();
}

} // namespace ui
