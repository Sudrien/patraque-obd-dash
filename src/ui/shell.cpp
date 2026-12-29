/* SPDX-License-Identifier: MIT */
#include "shell.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>

#include "arrow.h"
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
constexpr int kRowHeight = 20, kLineHeight = 15;
/* The keys' centres under the screen, in its pixels (the sibling apps'). */
constexpr int kKeyX[] = {54, 109, 162, 213, 266};
constexpr int kChartTop = 48, kChartHeight = 42, kChartWidth = 308;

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
    lv_obj_set_size(o, w, size + size / 3 + 2);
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
bool left(uint32_t k) { return k == LV_KEY_LEFT || k == 'z'; }
bool right(uint32_t k) { return k == LV_KEY_RIGHT || k == 'c'; }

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
    lv_label_set_long_mode(title_, LV_LABEL_LONG_MODE_DOTS);
    for (int i = 0; i < 4; i++) arrows_[i] = arrow(s, static_cast<Arrow>(i));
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
        const int y = kTitleHeight + i * kRowHeight;
        bar_[i] = box(s, 0, y, kWidth, kRowHeight, kChosen);
        text_[i] = label(s, 6, y + 1, 186, 12, kText);
        value_[i] = label(s, 150, y + 1, 164, 12, kDim, LV_TEXT_ALIGN_RIGHT);
    }
    for (int i = 0; i < kConsoleRows; i++) line_[i] = label(s, 6, kTitleHeight + i * kLineHeight, 308, 12, kText);
    charge_ = label(s, 6, 20, 110, 22, kLit);
    volts_ = label(s, 106, 24, 100, 18, kText, LV_TEXT_ALIGN_RIGHT);
    amps_ = label(s, 210, 24, 104, 18, kText, LV_TEXT_ALIGN_RIGHT);
    chart_ = box(s, 6, kChartTop, kChartWidth, kChartHeight, kBlack);
    for (auto& b : bars_) b = box(chart_, 0, 0, 2, 3, kLit);
    blocks_ = label(s, 6, 92, 308, 12, kText);
    more_ = label(s, 6, 109, 308, 12, kDim);
    more2_ = label(s, 6, 125, 308, 12, kDim);
    input_ = label(s, 6, 126, 308, 12, kLit);
    for (int i = 0; i < kValues; i++) {
        const int x = 6 + i % 2 * 160, y = 46 + i / 2 * 16;
        name_[i] = label(s, x, y, 76, 12, kDim);
        number_[i] = label(s, x + 66, y, 82, 12, kText, LV_TEXT_ALIGN_RIGHT);
    }
    for (int i = 0; i < kKeys; i++) {
        words_[i] = label(s, kKeyX[i] - 27, kHeight - kNavHeight + 4, 54, 12, kDim, LV_TEXT_ALIGN_CENTER);
        marks_[i] = box(s, kKeyX[i] - 20, kHeight - 3, 40, 2, kLit);
    }
    before_ = label(s, 3, kHeight - kNavHeight + 4, 16, 12, kText);
    after_ = label(s, kWidth - 19, kHeight - kNavHeight + 4, 16, 12, kText, LV_TEXT_ALIGN_RIGHT);
    set(before_, LV_SYMBOL_LEFT);
    set(after_, LV_SYMBOL_RIGHT);
    said_line_ = label(s, 0, kHeight - kNavHeight - 18, kWidth, 12, kWarn, LV_TEXT_ALIGN_CENTER);
    lv_obj_set_style_bg_color(said_line_, lv_color_hex(kCard), 0);
    lv_obj_set_style_bg_opa(said_line_, LV_OPA_COVER, 0);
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
    open(saved_.empty() ? Page::Adapters : Page::Battery);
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
    if (page_ == Page::Adapters) {
        const auto& h = health_;
        v.push_back({"Bluetooth", !state_.here ? "not there" : !state_.powered ? "off" : h.linked ? "on"
                     : !state_.busy.empty() ? "connecting" : want_ ? "will try again" : "on", state_.powered ? kDim : kWarn});
        if (!state_.powered) return v;
        v.push_back({"Search", state_.searching ? "searching" : LV_SYMBOL_RIGHT, state_.searching ? kLit : kDim});
        /* The first that does not work is where the trouble is. */
        if (h.linked) {
            v.push_back({"ELM327", h.adapter.empty() ? h.checked ? "does not say it is one" : "asking" : h.adapter + (h.volts.empty() ? "" : ", " + h.volts), !h.adapter.empty() ? kLit : kDim});
            v.push_back({"Car", car(h.car, h.checked), h.car == obd::Car::Answers ? kLit : h.checked ? kWarn : kDim});
        }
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
    if (page_ == Page::Codes) {
        v.push_back({"Read again", !health_.linked ? "not connected" : session_.waiting() ? "reading" : LV_SYMBOL_RIGHT, session_.waiting() ? kLit : kDim});
        static const struct { const char *header, *command, *name, *kind; } k[] = {
            {"7DF", "03", "Stored", "stored"}, {"7DF", "07", "Pending", "pending"}, {"7DF", "0A", "Permanent", "permanent"}, {"7D2", "1903", "Hybrid system", "hybrid"}};
        for (const auto& x : k) {
            uint64_t n = 0;
            bool answered = false;
            const auto t = obd::troubles_of(session_.answer(x.header, x.command, n), answered);
            if (n <= codes_from_) v.push_back({x.name, session_.waiting() ? "..." : "not asked", kDim});
            else if (!answered) v.push_back({x.name, "no answer", kWarn});
            else if (t.empty()) v.push_back({x.name, "none", kLit});
            else for (const auto& c : t) v.push_back({c.code + "  " + obd::trouble_name(c.code), x.kind, kWarn});
        }
    }
    if (page_ == Page::Scan) {
        const int count = static_cast<int>(scan_.computers().size());
        v.push_back({scan_.running() ? "Stop" : scan_.ever() ? "Scan again" : "Start", scan_.running() ? std::to_string(scan_.done()) + " of " + std::to_string(count) : LV_SYMBOL_RIGHT,
                     scan_.running() ? kLit : kDim});
        if (!scan_.ever()) {
            for (const char* t : {"Park first, in Ready, with the brake on.", "Asks 9 known computers for their codes,", "one at a time. It clears nothing, and",
                                  "stops if the car moves.", "Not asked: camera, radar, doors, tires."}) v.push_back({t, "", kDim});
            return v;
        }
        if (!scan_.why().empty()) v.push_back({scan_.why(), "", kWarn});
        for (const auto& c : scan_.computers()) {
            using C = obd::Computer;
            const size_t n = c.troubles.size();
            v.push_back({c.name, c.state == C::Asking ? "..." : c.state == C::None ? "none" : c.state == C::Codes ? std::to_string(n) + (n == 1 ? " code" : " codes")
                         : c.state == C::Refused ? "will not say" : c.state == C::Silent ? "no answer" : c.state == C::Unclear ? "unclear, see log" : "not asked",
                         c.state == C::None || c.state == C::Asking ? kLit : c.state == C::Codes || c.state == C::Unclear ? kWarn : kDim});
            for (const auto& t : c.troubles) v.push_back({"   " + t.code + "  " + obd::trouble_name(t.code), "", kWarn});
        }
    }
    return v;
}

void Shell::open(Page p) {
    if (page_ == Page::Adapters && p != Page::Adapters && state_.searching) bt_.search(false);
    if (page_ == Page::Battery && p != Page::Battery) ask_everyone();
    if (page_ == Page::Scan && p != Page::Scan) scan_.stop(session_);
    page_ = p;
    cursor_ = 0;
    row_ = tab_of(p) / kKeys;
    platform::set_text_entry(p == Page::Console);
    draw();
}

const std::vector<Shell::Tab>& Shell::tabs() {
    static const std::vector<Tab> v = {
        {Page::Battery, "battery"}, {Page::Engine, "engine"}, {Page::Codes, "codes"}, {Page::Scan, "scan"}, {Page::Console, "console"},
        {Page::Adapters, "adapter"},
    };
    return v;
}

int Shell::tab_of(Page p) {
    if (p == Page::Device) p = Page::Adapters;
    for (size_t i = 0; i < tabs().size(); i++) if (tabs()[i].page == p) return static_cast<int>(i);
    return 0;
}

bool Shell::tab_key(uint32_t k) {
    if (k < '3' || k > '9') return false;
    const int last = (static_cast<int>(tabs().size()) - 1) / kKeys;
    if (k == '3' || k == '9') {
        row_ = std::clamp(row_ + (k == '9' ? 1 : -1), 0, last);
        return true;
    }
    const size_t i = static_cast<size_t>(row_ * kKeys) + (k - '4');
    if (i >= tabs().size() || tabs()[i].page == page_) return true;
    const Page p = tabs()[i].page;
    if (p == Page::Battery || p == Page::Engine) rounds_ = 0;
    if (p == Page::Codes) codes_due_ = true;
    if (p == Page::Adapters) at_.clear();
    open(p);
    return true;
}

bool Shell::opens() const {
    /* Only one that is paired has a page: right does not pair. */
    const size_t i = static_cast<size_t>(cursor_ - first_device());
    return page_ == Page::Adapters && cursor_ >= first_device() && i < state_.devices.size() && state_.devices[i].paired;
}

/* Out of an adapter to the others, and from any other page to the first. */
void Shell::leave() {
    if (page_ == Page::Battery) return;
    if (page_ == Page::Device) return open(Page::Adapters);
    rounds_ = 0;
    open(Page::Battery);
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
    if (page_ == Page::Codes) {
        if (cursor_ == 0 && !health_.linked) return say("No adapter is connected");
        if (cursor_ == 0 && !session_.waiting()) ask_codes();
    } else if (page_ == Page::Scan) {
        if (cursor_ != 0) return;
        if (scan_.running()) scan_.stop(session_);
        else if (const auto why = scan_.start(session_); !why.empty()) say(why);
    } else if (page_ == Page::Adapters) {
        if (cursor_ == 0) return bt_.power(!state_.powered);
        if (cursor_ == 1) return bt_.search(!state_.searching);
        if (cursor_ < first_device()) return session_.check();
        const size_t i = static_cast<size_t>(cursor_ - first_device());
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

void Shell::ask_everyone() { for (const char* c : {"ATSH7DF", "ATCRA", "ATAR"}) session_.send(c); }

/* Volts, amps and charge each time, and what changes slowly now and then. All
 * of it goes in the log, so a drive with this page open is one to look at. */
void Shell::ask_battery() {
    if (!health_.linked || !health_.checked || session_.waiting()) return;
    if (rounds_ == 0) for (const char* c : {"ATSH7D2", "ATCRA7DA"}) session_.send(c);
    for (const char* c : {"221F9A", "221F5B"}) session_.send(c);
    /* One kind of battery has blocks, the other cells: the one that answered. */
    uint64_t n = 0;
    const bool cells = !obd::cells_of(session_.answer("7D2", "221816", n)).empty();
    const bool blocks = !obd::blocks_of(session_.answer("7D2", "221809", n)).empty();
    if (blocks || rounds_ == 0) session_.send("221809");
    if (!blocks && (cells || rounds_ <= 1)) session_.send("221816");
    if (rounds_ % 10 == 0) for (const char* c : {"221814", "22181B", "22180D", "221002"}) session_.send(c);
    rounds_++;
}

Shell::Given Shell::given(uint8_t pid) const {
    static const char* const kLists[] = {"0100", "0120", "0140"};
    uint64_t n = 0;
    const auto l = session_.answer("7DF", kLists[(pid - 1) / 32], n);
    return !n ? Given::NotKnown : obd::gives(l, pid) ? Given::Yes : Given::No;
}

/* Turns, speed and load each time, and two of the others in turn: only those
 * that the car says it has. */
void Shell::ask_engine() {
    if (!health_.linked || !health_.checked || session_.waiting()) return;
    if (rounds_++ == 0) {
        ask_everyone();
        for (const char* c : {"0100", "0120", "0140"}) session_.send(c);
        return;
    }
    const auto& all = obd::engine_values();
    const auto fast = [](const obd::Value& v) { return v.pid == 0x0c || v.pid == 0x0d || v.pid == 0x04; };
    for (const auto& v : all) if (fast(v) && given(v.pid) == Given::Yes) session_.send(v.command());
    for (size_t tried = 0, sent = 0; tried < all.size() && sent < 2; tried++) {
        const auto& v = all[slow_++ % all.size()];
        if (fast(v) || given(v.pid) != Given::Yes) continue;
        session_.send(v.command());
        sent++;
    }
}

void Shell::ask_codes() {
    codes_due_ = false;
    /* The number of the last answer yet, to know the new ones from old. */
    codes_from_ = 0;
    for (const char* c : {"03", "07", "0A"}) {
        uint64_t n = 0;
        session_.answer("7DF", c, n);
        codes_from_ = std::max(codes_from_, n);
    }
    uint64_t n = 0;
    session_.answer("7D2", "1903", n);
    codes_from_ = std::max(codes_from_, n);
    ask_everyone();
    for (const char* c : {"03", "07", "0A", "ATSH7D2", "ATCRA7DA", "1903"}) session_.send(c);
    ask_everyone();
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
    scan_.step(session_, lv_tick_get());
    if (page_ == Page::Battery) {
        if (!health_.linked) rounds_ = 0;       /* and from the header, when it is back */
        ask_battery();
    }
    if (page_ == Page::Engine) {
        if (!health_.linked) rounds_ = 0;
        ask_engine();
    }
    /* What the page before had asked goes first; and with no adapter, when there is. */
    if (page_ == Page::Codes && codes_due_ && health_.linked && health_.checked && !session_.waiting()) ask_codes();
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
    if (page_ == Page::Adapters && !at_.empty()) {
        for (size_t i = 0; i < state_.devices.size(); i++) if (state_.devices[i].path == at_) cursor_ = static_cast<int>(i) + first_device();
    }
    /* It was on the ELM327's row or the car's, and they are gone: not on a device. */
    if (page_ == Page::Adapters && at_.empty() && cursor_ >= first_device()) cursor_ = 1;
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

/* The title, and after it the arrows that do something. */
void Shell::draw_title(const std::string& t, int rows) {
    constexpr int kGap = 5;
    bool on[4] = {rows > 1, rows > 1, inside(), opens()};
    if (page_ == Page::Console) {
        on[0] = recall_ > 0;
        on[1] = recall_ < history_.size();
        on[2] = back_ < static_cast<int>(lines_.size()) - kConsoleRows;
        on[3] = back_ > 0;
    }
    if (prompt_.kind != BtPrompt::None) std::fill(std::begin(on), std::end(on), false);
    int wide = 0;
    for (int i = 0; i < 4; i++) if (on[i]) wide += arrow_w(static_cast<Arrow>(i)) + kGap;
    lv_point_t size;
    lv_text_get_size(&size, t.c_str(), font(14), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    const int w = std::min<int>(size.x + 1, 140 - wide);
    if (lv_obj_get_style_width(title_, LV_PART_MAIN) != w) lv_obj_set_width(title_, w);
    set(title_, t);
    int x = 6 + w + kGap;
    for (int i = 0; i < 4; i++) {
        show(arrows_[i], on[i]);
        if (!on[i]) continue;
        lv_obj_set_pos(arrows_[i], x, (kTitleHeight - arrow_h(static_cast<Arrow>(i))) / 2);
        x += arrow_w(static_cast<Arrow>(i)) + kGap;
    }
}

void Shell::draw() {
    static const char* const kTitles[] = {"Adapters", "", "Console", "Hybrid battery", "Engine", "Trouble codes", "Full scan"};
    const auto* d = device(at_);
    draw_header();

    const auto v = rows();
    const int count = static_cast<int>(v.size()), pick = page_ == Page::Device ? 2 : count;
    cursor_ = std::clamp(cursor_, 0, std::max(0, pick - 1));
    const int first = std::clamp(cursor_ - kRows + 2, 0, std::max(0, count - kRows));
    for (int i = 0; i < kRows; i++) {
        const bool there = first + i < count;
        show(bar_[i], there && first + i == cursor_);
        show(text_[i], there);
        show(value_[i], there);
        if (!there) continue;
        const Row& r = v[static_cast<size_t>(first + i)];
        lv_obj_set_width(text_[i], page_ == Page::Scan && r.value.empty() ? 308 : page_ == Page::Codes ? 236 : 186);
        set(text_[i], r.text);
        set(value_[i], r.value);
        lv_obj_set_style_text_color(value_[i], lv_color_hex(r.colour), 0);
    }
    draw_console();
    draw_battery();
    draw_engine();
    draw_prompt();
    draw_title(page_ == Page::Device && d ? d->name : kTitles[static_cast<int>(page_)], pick);
    const auto& all = tabs();
    for (int i = 0; i < kKeys; i++) {
        const size_t at = static_cast<size_t>(row_ * kKeys + i);
        const bool here = static_cast<int>(at) == tab_of(page_);
        set(words_[i], at < all.size() ? all[at].word : "");
        lv_obj_set_style_text_color(words_[i], lv_color_hex(here ? kLit : kDim), 0);
        show(marks_[i], here);
    }
    show(before_, row_ > 0);
    show(after_, static_cast<size_t>((row_ + 1) * kKeys) < all.size());
    show(said_line_, !said_.empty());
    set(said_line_, said_);
    /* Not over what is being typed. */
    lv_obj_set_y(said_line_, kHeight - kNavHeight - (page_ == Page::Console ? 36 : 18));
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
    if (on) set(input_, command_.empty() ? "> _   Tab: Prius reads" : "> " + command_ + "_");
}

void Shell::draw_battery() {
    const bool on = page_ == Page::Battery;
    /* The first three, and the words for no adapter, are the engine's too. */
    for (lv_obj_t* o : {charge_, volts_, amps_}) show(o, on || page_ == Page::Engine);
    show(blocks_, on || (page_ == Page::Engine && !health_.linked));
    for (lv_obj_t* o : {chart_, more_, more2_}) show(o, on);
    if (!on) return;
    uint64_t n = 0;
    const auto of = [&](const char* c) { return session_.answer("7D2", c, n); };
    char b[96];
    std::string charge = "--%";
    for (const auto& l : of("221F5B")) if (const auto c = obd::charge_of(l)) {
        std::snprintf(b, sizeof b, "%.1f%%", *c);
        charge = b;
    }
    set(charge_, charge);
    const auto now = obd::battery_of(of("221F9A"));
    std::snprintf(b, sizeof b, now ? "%.1f V" : "-- V", now ? now->volts : 0.0);
    set(volts_, b);
    std::snprintf(b, sizeof b, now ? "%.1f A" : "-- A", now ? now->amps : 0.0);
    set(amps_, b);

    auto v = obd::blocks_of(of("221809"));
    const bool cells = v.empty();
    if (cells) v = obd::cells_of(of("221816"));
    if (v.size() > kBars) v.resize(kBars);
    const int count = static_cast<int>(v.size());
    const auto low = std::min_element(v.begin(), v.end()), high = std::max_element(v.begin(), v.end());
    /* The difference is what matters, so the bars do not begin at 0; and not
     * less than this from top to bottom, or noise would look like a fault. */
    const double least = cells ? 0.1 : 1.0;
    const double range = count ? std::max(least, (*high - *low) * 1.25) : 1, foot = count ? *high - range : 0;
    const int step = count ? kChartWidth / count : 1;
    for (int i = 0; i < kBars; i++) {
        show(bars_[i], i < count);
        if (i >= count) continue;
        const double at = v[static_cast<size_t>(i)];
        const int h = std::clamp(static_cast<int>(std::lround((at - foot) / range * (kChartHeight - 4))) + 3, 3, kChartHeight);
        lv_obj_set_pos(bars_[i], i * step, kChartHeight - h);
        lv_obj_set_size(bars_[i], std::max(2, step - (step > 4 ? 2 : 1)), h);
        lv_obj_set_style_bg_color(bars_[i], lv_color_hex(i == low - v.begin() ? kWarn : kLit), 0);
    }
    if (count) {
        std::snprintf(b, sizeof b, cells ? "%d cells  %.3f to %.3f V  lowest #%d" : "%d blocks  %.2f to %.2f V  lowest #%d", count, *low, *high,
                      static_cast<int>(low - v.begin()) + 1);
        set(blocks_, b);
    } else {
        set(blocks_, !health_.linked ? "Not connected" : rounds_ > 2 ? "The car gives no block or cell voltages" : "Asking");
    }

    std::string s;
    const auto t = obd::temperatures_of(of("221814"));
    for (size_t i = 0; i < t.size() && i < 6; i++) {
        std::snprintf(b, sizeof b, i ? " %.0f" : "%.0f", t[i]);
        s += b;
    }
    if (!s.empty()) s += " \u00b0C";
    if (const auto d = obd::value_of(of("22180D"), 0x180D); !d.empty()) {
        std::snprintf(b, sizeof b, "%scharge spread %.1f%%?", s.empty() ? "" : "   ", d[0] / 2.0);
        s += b;
    }
    set(more_, s);
    s.clear();
    if (const auto r = obd::value_of(of("22181B"), 0x181B); !r.empty()) {
        const auto [least_r, most] = std::minmax_element(r.begin(), r.end());
        std::snprintf(b, sizeof b, "resistance %d to %d, highest #%d   ", *least_r, *most, static_cast<int>(most - r.begin()) + 1);
        s = b;
    }
    if (const auto a = obd::value_of(of("221002"), 0x1002); a.size() >= 2) {
        std::snprintf(b, sizeof b, "12 V: %.1f V", (a[0] << 8 | a[1]) * 0.00122);
        s += b;
    }
    set(more2_, s);
}

void Shell::draw_engine() {
    const bool on = page_ == Page::Engine;
    for (int i = 0; i < kValues; i++) {
        show(name_[i], on && health_.linked);
        show(number_[i], on && health_.linked);
    }
    if (!on) return;
    set(blocks_, "Not connected");
    const auto& all = obd::engine_values();
    for (size_t i = 0; i < all.size() && i < kValues + 3; i++) {
        const auto& v = all[i];
        uint64_t n = 0;
        const auto is = obd::value_of(session_.answer("7DF", v.command(), n), v);
        const bool none = given(v.pid) == Given::No;
        char b[32];
        if (is) std::snprintf(b, sizeof b, "%.*f %s", v.digits, *is, v.unit);
        else std::snprintf(b, sizeof b, i < 3 ? "-- %s" : none ? "not given" : "--", v.unit);
        lv_obj_t* const big[] = {charge_, volts_, amps_};
        set(i < 3 ? big[i] : number_[i - 3], b);
        if (i < 3) continue;
        set(name_[i - 3], v.name);
        lv_obj_set_style_text_color(number_[i - 3], lv_color_hex(is ? kText : kDim), 0);
    }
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
    if (command_.empty() && tab_key(k)) {
        /* It was. */
    } else if (k == LV_KEY_ESC) {
        leave();
    } else if (k == LV_KEY_ENTER) {
        if (command_.empty()) return;
        if (const auto why = session_.send(command_); !why.empty()) return say(why);
        if (history_.empty() || history_.back() != command_) history_.push_back(command_);
        recall_ = history_.size();
        command_.clear();
        back_ = 0;
    } else if (k == LV_KEY_NEXT) {
        if (!health_.linked) return say("No adapter is connected");
        if (session_.waiting()) return say("Wait for the last ones");
        for (const auto& c : obd::prius_reads()) session_.send(c);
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
            const size_t i = static_cast<size_t>(cursor_ - first_device());
            at_ = cursor_ >= first_device() && i < state_.devices.size() ? state_.devices[i].path : "";
        }
    } else if (tab_key(k)) {
        /* It was. */
    } else if (right(k)) {
        if (opens()) enter();
    } else if (left(k)) {
        if (inside()) leave();
    } else if (page_ == Page::Adapters && k == 'r') {
        session_.check();
    } else if (k == LV_KEY_ENTER) {
        enter();
    } else if (k == LV_KEY_ESC || k == LV_KEY_BACKSPACE) {
        leave();
    }
    draw();
}

} // namespace ui
