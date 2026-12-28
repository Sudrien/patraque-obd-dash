/* SPDX-License-Identifier: MIT */
#include "scan.h"

#include <algorithm>

namespace obd {
namespace {
constexpr uint32_t kPauseMs = 300;
/* Someone who moves in a parked car can make it say 1 km/h, for as long as they
 * do. From 2 on nothing is asked but the speed, and if it stays there, it ends. */
constexpr int kMovingKmh = 2;
constexpr int kMovingTimes = 3;
constexpr uint32_t kMovingMs = 1000;
/* Current, pending and confirmed ones. All bits would give those that have only
 * not been tested, too. */
constexpr const char* kUds = "19020D";
constexpr const char* kKwp = "13";
} // namespace

/* The first is what fits how the computer answers a 2016 in OBDb: 22 goes with
 * 19, and 21 with 13. 7A1 and 791 are opendbc's, for this Prius. */
Scan::Scan() {
    static const struct { const char *name, *header, *answers, *first, *second; } k[] = {
        {"Engine", "700", "708", kUds, kKwp},          {"Transmission", "701", "709", kUds, kKwp},
        {"Hybrid system", "7D2", "7DA", kUds, kKwp},   {"Brakes, ABS", "7B0", "7B8", kKwp, kUds},
        {"Power steering", "7A1", "7A9", kKwp, kUds},  {"Airbags", "780", "788", kKwp, kUds},
        {"Instruments", "7C0", "7C8", kKwp, kUds},     {"Air conditioning", "7C4", "7CC", kKwp, kUds},
        {"Driving support", "791", "799", kKwp, kUds},
    };
    for (const auto& c : k) computers_.push_back({Computer::Unasked, c.name, c.header, c.answers, c.first, c.second, {}});
}

std::string Scan::start(Session& s) {
    const Health h = s.health();
    if (!h.linked) return "No adapter is connected";
    if (h.car != Car::Answers) return "The car does not answer";
    if (running() || s.waiting()) return "Wait for the last ones";
    for (auto& c : computers_) {
        c.state = Computer::Unasked;
        c.troubles.clear();
    }
    why_.clear();
    at_ = 0;
    moving_ = 0;
    ever_ = true;
    s.send("ATSTFF");           /* a second for those that are slow */
    ask_speed(s);
    return "";
}

void Scan::stop(Session& s, const std::string& why) {
    if (!running()) return;
    if (at_ < computers_.size() && computers_[at_].state == Computer::Asking) computers_[at_].state = Computer::Unasked;
    phase_ = Idle;
    why_ = why;
    for (const char* c : {"ATST32", "ATSH7DF", "ATCRA", "ATAR"}) s.send(c);
}

void Scan::ask_speed(Session& s) {
    phase_ = Speed;
    s.answer("7DF", "010D", before_);
    for (const char* c : {"ATSH7DF", "ATCRA", "ATAR", "010D"}) s.send(c);
}

void Scan::ask(Session& s, const char* command) {
    auto& c = computers_[at_];
    phase_ = Ask;
    c.state = Computer::Asking;
    command_ = command;
    s.answer(c.header, command, before_);
    s.send(std::string("ATSH") + c.header);
    s.send(std::string("ATCRA") + c.answers);
    s.send(command);
}

void Scan::next(uint32_t now) {
    at_++;
    phase_ = Pause;
    until_ = now + kPauseMs;
}

void Scan::judge(Session& s, uint32_t now) {
    auto& c = computers_[at_];
    uint64_t n = 0;
    const auto lines = s.answer(c.header, command_, n);
    if (n <= before_) return stop(s, "The adapter did not answer");
    bool answered = false;
    c.troubles = troubles_of(lines, answered);
    bool refused = false, any = false;
    for (const auto& r : replies(lines)) {
        any = true;
        /* 78: it wants more time, and the adapter did not wait. */
        if (r.bytes.size() >= 3 && r.bytes[0] == 0x7f && r.bytes[2] != 0x78) refused = true;
    }
    if (answered) c.state = c.troubles.empty() ? Computer::None : Computer::Codes;
    else if (refused && command_ == c.first) return ask(s, c.second);
    else if (refused) c.state = Computer::Refused;
    else {
        /* Frames that do not make a whole answer are not silence. */
        for (const auto& l : lines) any |= l.compare(0, 3, c.answers) == 0;
        c.state = any ? Computer::Unclear : Computer::Silent;
    }
    next(now);
}

void Scan::step(Session& s, uint32_t now) {
    if (!running()) return;
    if (!s.health().linked) {
        phase_ = Idle;
        why_ = "The adapter is gone";
        if (at_ < computers_.size()) computers_[at_].state = Computer::Unasked;
        return;
    }
    if (s.waiting()) return;
    if (phase_ == Ask) return judge(s, now);
    if (phase_ == Pause) {
        if (static_cast<int32_t>(now - until_) < 0) return;
        if (at_ >= computers_.size()) return stop(s, "");
        return ask_speed(s);
    }
    uint64_t n = 0;
    bool told = false;
    int kmh = 0;
    for (const auto& r : replies(s.answer("7DF", "010D", n))) {
        if (n <= before_ || r.bytes.size() < 3 || r.bytes[0] != 0x41 || r.bytes[1] != 0x0d) continue;
        told = true;
        kmh = std::max(kmh, static_cast<int>(r.bytes[2]));
    }
    if (!told) return stop(s, "Stopped: the car does not give its speed");
    if (kmh >= kMovingKmh) {
        if (++moving_ >= kMovingTimes) return stop(s, "Stopped: the car is moving");
        phase_ = Pause;
        until_ = now + kMovingMs;
        return;
    }
    moving_ = 0;
    ask(s, computers_[at_].first);
}

} // namespace obd
