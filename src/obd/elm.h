/*
 * elm.h -- what may be sent to an ELM327, and what its answers mean. No
 * I/O, and nothing of the CardputerZero's.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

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

/* Reads to try on a 2016 Prius, and at the end the adapter's own ways again. */
const std::vector<std::string>& prius_reads();

} // namespace obd
