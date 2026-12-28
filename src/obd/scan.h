/*
 * scan.h -- the trouble codes of each computer that a 2016 Prius is known to
 * have, asked one at a time.
 *
 * It does not look for computers. Another project's scan sent something to
 * every address, and the car lit its brake, ABS and oil warnings after it. So:
 * a short list, one request to each and a second only if the first is refused,
 * a pause between them, and none while the car says 2 km/h or more.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "elm.h"
#include "session.h"

namespace obd {

struct Computer {
    enum State { Unasked, Asking, None, Codes, Refused, Silent, Unclear } state = Unasked;
    const char *name, *header, *answers, *first, *second;
    std::vector<Trouble> troubles;
};

class Scan {
public:
    Scan();
    /* "" or why it does not. */
    std::string start(Session& s);
    void stop(Session& s, const std::string& why = "Stopped");
    /* Often; `now` in ms. */
    void step(Session& s, uint32_t now);

    bool running() const { return phase_ != Idle; }
    bool ever() const { return ever_; }
    const std::string& why() const { return why_; }     /* it ended early; else "" */
    const std::vector<Computer>& computers() const { return computers_; }
    int done() const { return static_cast<int>(at_); }

private:
    enum Phase { Idle, Speed, Pause, Ask } phase_ = Idle;
    void ask_speed(Session& s);
    void ask(Session& s, const char* command);
    void judge(Session& s, uint32_t now);
    void next(uint32_t now);

    std::vector<Computer> computers_;
    size_t at_ = 0;
    const char* command_ = "";
    uint64_t before_ = 0;       /* the number of the last answer to it, before */
    uint32_t until_ = 0;
    int moving_ = 0;            /* times in a row that it said it moves */
    bool ever_ = false;
    std::string why_;
};

} // namespace obd
