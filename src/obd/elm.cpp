/* SPDX-License-Identifier: MIT */
#include "elm.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace obd {
namespace {

bool hex(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isxdigit(c); });
}

std::string squeezed(const std::string& s) {
    std::string r;
    for (const unsigned char c : s) if (!std::isspace(c)) r += static_cast<char>(std::toupper(c));
    return r;
}

bool allowed_at(const std::string& c) {
    for (const char* k : {"Z", "WS", "D", "I", "@1", "RV", "DP", "DPN", "E0", "E1", "L0", "L1", "S0", "S1", "H0", "H1",
                          "AT0", "AT1", "AT2", "AR", "CRA", "AL", "NL", "PC"}) if (c == k) return true;
    const auto rest = [&](const char* k) { const std::string s = k; return c.rfind(s, 0) == 0 ? c.substr(s.size()) : std::string(); };
    if (const auto r = rest("SH"); hex(r) && (r.size() == 3 || r.size() == 6 || r.size() == 8)) return true;
    if (const auto r = rest("CRA"); hex(r) && (r.size() == 3 || r.size() == 8)) return true;
    if (const auto r = rest("SP"); hex(r) && r.size() <= 2) return true;
    if (const auto r = rest("TP"); hex(r) && r.size() <= 2) return true;
    if (const auto r = rest("ST"); hex(r) && r.size() == 2) return true;
    return false;
}

} // namespace

std::string refusal(const std::string& typed, std::string& out) {
    /* A line end inside would be a second command, unseen. */
    if (std::any_of(typed.begin(), typed.end(), [](unsigned char c) { return c < ' ' || c > '~'; })) return "Not a command";
    const std::string c = squeezed(typed);
    if (c.empty()) return "Nothing to send";
    if (c.rfind("AT", 0) == 0) {
        if (!allowed_at(c.substr(2))) return "That AT command is not on the list";
        out = c;
        return "";
    }
    if (!hex(c)) return "Hex digits, or an AT command";
    if (c.size() < 2 || c.size() > 14) return "One to seven bytes";
    /* 01 now, 02 frozen, 03 07 0A codes, 05 06 tests, 09 vehicle; 19 codes,
     * 21 22 Toyota's. Not 04, which clears codes, nor 08, 2E, 2F, 30, 31. */
    const std::string mode = c.substr(0, 2);
    for (const char* k : {"01", "02", "03", "05", "06", "07", "09", "0A", "19", "21", "22"}) {
        if (mode == k) {
            out = c;
            return "";
        }
    }
    return "Service " + mode + " is not a read. This app only reads";
}

Car car_of(const std::vector<std::string>& lines) {
    Car r = Car::Unknown;
    for (const auto& l : lines) {
        const std::string s = squeezed(l);
        if (s.find("4100") != std::string::npos) return Car::Answers;
        if (s.find("UNABLETOCONNECT") != std::string::npos || s.find("NODATA") != std::string::npos) r = Car::Silent;
        else if (s.find("ERROR") != std::string::npos || s.find("BUSBUSY") != std::string::npos) r = Car::BusError;
    }
    return r;
}

std::string adapter_of(const std::vector<std::string>& lines) {
    for (const auto& l : lines) if (const auto i = l.find("ELM"); i != std::string::npos) return l.substr(i);
    return "";
}

std::optional<double> charge_of(const std::string& line) {
    const std::string s = squeezed(line);
    const auto i = s.find("621F5B");
    if (i == std::string::npos || !hex(s) || s.size() < i + 8) return std::nullopt;
    return static_cast<double>(std::strtoul(s.substr(i + 6, 2).c_str(), nullptr, 16)) * 100.0 / 255.0;
}

std::optional<Battery> battery_of(const std::vector<std::string>& lines) {
    /* <7DA> 10 09 62 1F 9A 07 VV VV, <7DA> 21 VV AA AA: the bytes after the
     * frame's own, of the ECU that began. */
    std::string all, from;
    for (const auto& l : lines) {
        const std::string s = squeezed(l);
        if (!hex(s) || s.size() < 7) continue;
        if (s.compare(3, 2, "10") == 0) {
            from = s.substr(0, 3);
            all = s.substr(7);
        } else if (!from.empty() && s.compare(0, 5, from + "21") == 0) {
            all += s.substr(5);
        }
    }
    /* 62 1F 9A, a byte of flags, a 0, two of volts, two of amps. */
    if (all.compare(0, 6, "621F9A") != 0 || all.size() < 18) return std::nullopt;
    const auto word = [&](size_t at) { return static_cast<int>(std::strtoul(all.substr(at, 4).c_str(), nullptr, 16)); };
    /* The amps have 8000 for none in the 2016 and 2017 cars' answers in OBDb,
     * whose own reading gives those thousands of amps. Later cars, with 0E for
     * 07 in the flags, have a signed number. */
    const int a = word(14);
    const double amps = all.compare(6, 2, "07") == 0 ? a - 0x8000 : static_cast<int16_t>(a);
    return Battery{word(10) / 64.0, amps / 10.0};
}

std::string meaning(const std::vector<std::string>& lines) {
    const auto b = battery_of(lines);
    if (!b) return "";
    char s[64];
    std::snprintf(s, sizeof s, "hybrid battery %.1f V, %.1f A?", b->volts, b->amps);
    return s;
}

std::string meaning(const std::string& line) {
    const std::string s = squeezed(line);
    if (const auto c = charge_of(line)) {
        char b[64];
        std::snprintf(b, sizeof b, "hybrid battery %.1f%%", *c);
        return b;
    }
    if (s == "?") return "the adapter does not know that";
    if (s == "NODATA") return "nothing on the bus answered";
    if (s == "UNABLETOCONNECT") return "no car found: is it in Ready?";
    /* With headers on, a negative answer is <3 digits> 03 7F <service> <why>. */
    if (hex(s) && s.size() >= 11 && s.compare(3, 4, "037F") == 0) {
        const std::string why = s.substr(9, 2);
        const char* w = why == "11" ? "service not supported" : why == "12" ? "not supported" : why == "31" ? "no such value"
                        : why == "22" ? "not under these conditions" : why == "33" ? "locked" : why == "78" ? "wait, more to come" : "";
        return "refused: " + (*w ? std::string(w) : "reason " + why);
    }
    return "";
}

const std::vector<std::string>& prius_reads() {
    static const std::vector<std::string> v = {
        "0100", "0120", "0140", "0160", "010C", "010D", "0105", "015B", "03",
        /* The hybrid control ECU, which has the battery's values, and answers
         * at its own number and 8. Charge, volts and amps, the charge's
         * highest and lowest, temperatures, fan; and ScanGauge's charge. */
        "ATSH7D2", "ATCRA7DA", "221F5B", "221F9A", "22106C", "221814", "221802", "227A76",
        "ATSH7DF", "ATCRA", "ATAR", "0100",
    };
    return v;
}

} // namespace obd
