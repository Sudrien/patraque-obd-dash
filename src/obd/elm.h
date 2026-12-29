/*
 * elm.h -- what may be sent to an ELM327, and what its answers mean. No
 * I/O, and nothing of the CardputerZero's.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace obd {

/* Every command goes through here, the app's own too. It is a list of what
 * is allowed, not of what is not: OBD and Toyota's services that read, and
 * the AT commands that do not change what the adapter puts on the bus around
 * them. On success `out` is the command as sent: capitals, no spaces.
 * Otherwise the reason, for the screen. */
std::string refusal(const std::string& typed, std::string& out);

enum class Car { Unknown, Answers, Silent, BusError };
/* From the answer to 0100. */
Car car_of(const std::vector<std::string>& lines);

/* "ELM327 v1.5" among what ATZ or ATI gave, or "". */
std::string adapter_of(const std::vector<std::string>& lines);

/* What a line says, in words, where that is known; else "". */
std::string meaning(const std::string& line);

/* Hybrid battery charge in %, from an answer to 221F5B. */
std::optional<double> charge_of(const std::string& line);

/* The hybrid battery's volts and amps, from an answer to 221F9A, which takes
 * two frames. */
struct Battery { double volts, amps; };
std::optional<Battery> battery_of(const std::vector<std::string>& lines);
/* What a whole answer says, where a line of it does not; else "". */
std::string meaning(const std::vector<std::string>& lines);

/* An answer's bytes, put together from its frames, by the ECU that sent them;
 * headers are on (ATH1). One that is not whole is left out. */
struct Reply {
    std::string from;               /* "7DA" */
    std::vector<uint8_t> bytes;     /* from the service on: 62 1F 5B ... */
};
std::vector<Reply> replies(const std::vector<std::string>& lines);

/* What follows 62 and the two bytes asked for; empty if it is not there. */
std::vector<uint8_t> value_of(const std::vector<std::string>& lines, uint16_t what);
/* 221809, in V: the blocks of a NiMH battery. 221816, in V: a lithium one's
 * cells. 221814, in C. */
std::vector<double> blocks_of(const std::vector<std::string>& lines);
std::vector<double> cells_of(const std::vector<std::string>& lines);
std::vector<double> temperatures_of(const std::vector<std::string>& lines);

/* Values of service 01, which any car since 2008 has some of. */
struct Value {
    uint8_t pid;
    const char *name, *unit;
    int digits;             /* after the point */
    std::string command() const;
};
/* The engine page's: speed, turns and coolant, and then the rest. */
const std::vector<Value>& engine_values();
/* The engine's own answer (7E8) if there is one, else another computer's. */
std::optional<double> value_of(const std::vector<std::string>& lines, const Value& v);
/* From the answer to 0100, 0120 or 0140, whichever has `pid`: does any computer
 * give it? */
bool gives(const std::vector<std::string>& lines, uint8_t pid);

struct Trouble {
    std::string code;       /* "P0A80", and "-1D" where the ECU says how it failed */
    std::string from;
};
/* From 03, 07, 0A, 13, 1902 or 1903. `answered`: an ECU did, if only with none. */
std::vector<Trouble> troubles_of(const std::vector<std::string>& lines, bool& answered);
/* A few that a Prius is known for; else "". */
std::string trouble_name(const std::string& code);

/* Reads to try on a 2016 Prius, and at the end the adapter's own ways again. */
const std::vector<std::string>& prius_reads();

} // namespace obd
