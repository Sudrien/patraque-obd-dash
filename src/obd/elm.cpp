/* SPDX-License-Identifier: MIT */
#include "elm.h"

#include <algorithm>
#include <cctype>
#include <cmath>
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
    /* Codes, of Toyota's older kind. Nothing else begins with 13. */
    if (c == "13" || c == "1380" || c == "13B0") {
        out = c;
        return "";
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

std::vector<Reply> replies(const std::vector<std::string>& lines) {
    struct Part { Reply r; size_t want; int next; };
    std::vector<Part> parts;
    for (const auto& l : lines) {
        const std::string s = squeezed(l);
        if (!hex(s) || s.size() < 5 || s.size() % 2 == 0) continue;     /* 3 digits, then bytes */
        const std::string from = s.substr(0, 3);
        std::vector<uint8_t> b;
        for (size_t i = 3; i < s.size(); i += 2) b.push_back(static_cast<uint8_t>(std::strtoul(s.substr(i, 2).c_str(), nullptr, 16)));
        const int kind = b[0] >> 4, low = b[0] & 15;
        if (kind == 0) {
            parts.push_back({{from, {b.begin() + 1, b.end()}}, static_cast<size_t>(low), 0});
        } else if (kind == 1 && b.size() > 2) {
            parts.push_back({{from, {b.begin() + 2, b.end()}}, static_cast<size_t>(low << 8 | b[1]), 1});
        } else if (kind == 2) {
            /* The next of that ECU's last. One missing, and the rest would be
             * read in the wrong places. */
            for (auto p = parts.rbegin(); p != parts.rend(); ++p) {
                if (p->r.from != from) continue;
                if (p->next == low) {
                    p->r.bytes.insert(p->r.bytes.end(), b.begin() + 1, b.end());
                    p->next = (low + 1) & 15;
                } else {
                    p->next = -1;
                }
                break;
            }
        }
    }
    std::vector<Reply> v;
    for (auto& p : parts) {
        if (!p.want || p.next < 0 || p.r.bytes.size() < p.want) continue;
        p.r.bytes.resize(p.want);           /* the last frame is filled up */
        v.push_back(std::move(p.r));
    }
    return v;
}

std::vector<uint8_t> value_of(const std::vector<std::string>& lines, uint16_t what) {
    for (const auto& r : replies(lines)) {
        const auto& b = r.bytes;
        if (b.size() > 3 && b[0] == 0x62 && (b[1] << 8 | b[2]) == what) return {b.begin() + 3, b.end()};
    }
    return {};
}

namespace {
std::vector<double> words(const std::vector<uint8_t>& b, double times, double plus = 0) {
    std::vector<double> v;
    for (size_t i = 0; i + 1 < b.size(); i += 2) v.push_back((b[i] << 8 | b[i + 1]) * times + plus);
    return v;
}
} // namespace

std::vector<double> blocks_of(const std::vector<std::string>& lines) { return words(value_of(lines, 0x1809), 0.00122); }
std::vector<double> cells_of(const std::vector<std::string>& lines) { return words(value_of(lines, 0x1816), 0.000076); }
std::vector<double> temperatures_of(const std::vector<std::string>& lines) { return words(value_of(lines, 0x1814), 255.0 / 65535, -50); }

std::optional<Battery> battery_of(const std::vector<std::string>& lines) {
    /* A byte of flags, a 0, two of volts, two of amps. */
    const auto b = value_of(lines, 0x1F9A);
    if (b.size() < 6) return std::nullopt;
    /* 8000 is no amps in the 2016 and 2017 cars' answers in OBDb, and 0 in later
     * cars'. No Prius has 1638 A, so which it is can be seen from the number. */
    int a = b[4] << 8 | b[5];
    if (a > 0x4000 && a < 0xc000) a -= 0x8000;
    else if (a >= 0xc000) a -= 0x10000;
    return Battery{(b[2] << 8 | b[3]) / 64.0, a / 10.0};
}

std::string Value::command() const {
    char s[8];
    std::snprintf(s, sizeof s, "01%02X", pid);
    return s;
}

const std::vector<Value>& engine_values() {
    static const std::vector<Value> v = {
        {0x0c, "Engine", "rpm", 0},       {0x0d, "Speed", "km/h", 0},         {0x05, "Coolant", "\u00b0C", 0},
        {0x04, "Load", "%", 0},           {0x11, "Throttle", "%", 0},
        {0x10, "Air flow", "g/s", 1},     {0x0e, "Timing", "\u00b0", 1},
        {0x06, "Short trim", "%", 1},     {0x07, "Long trim", "%", 1},
        {0x0f, "Intake air", "\u00b0C", 0}, {0x46, "Outside", "\u00b0C", 0},
        {0x3c, "Catalyst", "\u00b0C", 0},  {0x5c, "Oil", "\u00b0C", 0},
        {0x2f, "Fuel level", "%", 0},     {0x1f, "Run time", "min", 0},
    };
    return v;
}

std::optional<double> value_of(const std::vector<std::string>& lines, const Value& v) {
    std::optional<double> r;
    for (const auto& x : replies(lines)) {
        const auto& b = x.bytes;
        if (b.size() < 3 || b[0] != 0x41 || b[1] != v.pid) continue;
        const double a = b[2];
        const bool two = b.size() >= 4;
        const double w = two ? b[2] << 8 | b[3] : 0;
        std::optional<double> n;
        /* SAE J1979's. */
        switch (v.pid) {
        case 0x04: case 0x11: case 0x2f: n = a * 100 / 255; break;
        case 0x05: case 0x0f: case 0x46: case 0x5c: n = a - 40; break;
        case 0x06: case 0x07: n = (a - 128) * 100 / 128; break;
        case 0x0d: n = a; break;
        case 0x0e: n = a / 2 - 64; break;
        case 0x0c: if (two) n = w / 4; break;
        case 0x10: if (two) n = w / 100; break;
        case 0x1f: if (two) n = std::floor(w / 60); break;
        case 0x3c: if (two) n = w / 10 - 40; break;
        default: break;
        }
        if (n && (!r || x.from == "7E8")) r = n;
    }
    return r;
}

bool gives(const std::vector<std::string>& lines, uint8_t pid) {
    const int from = (pid - 1) / 32 * 32, bit = (pid - 1) % 32;
    for (const auto& r : replies(lines)) {
        const auto& b = r.bytes;
        if (b.size() >= 6 && b[0] == 0x41 && b[1] == from && b[static_cast<size_t>(2 + bit / 8)] >> (7 - bit % 8) & 1) return true;
    }
    return false;
}

std::vector<Trouble> troubles_of(const std::vector<std::string>& lines, bool& answered) {
    std::vector<Trouble> v;
    answered = false;
    const auto add = [&](const Reply& r, size_t at, bool how) {
        const uint8_t hi = r.bytes[at], lo = r.bytes[at + 1];
        if (!hi && !lo) return;
        char s[16];
        std::snprintf(s, sizeof s, "%c%d%X%02X", "PCBU"[hi >> 6], hi >> 4 & 3, hi & 15, lo);
        std::string code = s;
        if (how && r.bytes[at + 2]) {
            std::snprintf(s, sizeof s, "-%02X", r.bytes[at + 2]);
            code += s;
        }
        /* 1903 has one for each time that it was recorded. */
        if (std::none_of(v.begin(), v.end(), [&](const Trouble& t) { return t.code == code && t.from == r.from; })) v.push_back({code, r.from});
    };
    for (const auto& r : replies(lines)) {
        const auto& b = r.bytes;
        if (b[0] == 0x43 || b[0] == 0x47 || b[0] == 0x4a) {
            /* How many, then two bytes each. */
            answered = true;
            for (size_t i = 2; i + 1 < b.size(); i += 2) add(r, i, false);
        } else if (b[0] == 0x53) {
            /* The same, and it may leave out how many. */
            answered = true;
            for (size_t i = b.size() % 2 ? 1 : 2; i + 1 < b.size(); i += 2) add(r, i, false);
        } else if (b.size() >= 2 && b[0] == 0x59 && b[1] == 0x02) {
            /* A byte of what it can tell; three of code and one of status each. */
            answered = true;
            for (size_t i = 3; i + 3 < b.size(); i += 4) if (b[i + 3] & 0x0d) add(r, i, true);
        } else if (b.size() >= 2 && b[0] == 0x59 && b[1] == 0x03) {
            /* Three bytes of code and one of record each (ISO 14229). */
            answered = true;
            for (size_t i = 2; i + 3 < b.size(); i += 4) add(r, i, true);
        }
    }
    return v;
}

std::string trouble_name(const std::string& code) {
    static const struct { const char *code, *name; } k[] = {
        {"P0A80", "replace hybrid battery"}, {"P0A7F", "hybrid battery worn"}, {"P0A0F", "engine did not start"},
        {"P0A1F", "battery energy control"}, {"P0A93", "inverter cooling"}, {"P0A94", "DC/DC converter"},
        {"P0A82", "battery cooling fan"}, {"P0AA6", "high voltage isolation"}, {"P0300", "misfire"}, {"P0301", "misfire, cylinder 1"},
        {"P0302", "misfire, cylinder 2"}, {"P0303", "misfire, cylinder 3"}, {"P0304", "misfire, cylinder 4"},
        {"P0401", "EGR flow too low"}, {"P0420", "catalyst"}, {"P0171", "mixture too lean"}, {"P0128", "thermostat"},
        {"C1241", "low voltage"}, {"U0100", "lost the engine"}, {"U0126", "lost steering angle"}, {"U0129", "lost the brakes"},
        {"U0131", "lost power steering"}, {"U0293", "lost the hybrid system"},
    };
    for (const auto& x : k) if (code.compare(0, 5, x.code) == 0) return x.name;
    return "";
}

std::string meaning(const std::vector<std::string>& lines) {
    const auto b = battery_of(lines);
    if (!b) return "";
    char s[64];
    std::snprintf(s, sizeof s, "hybrid battery %.1f V, %.1f A", b->volts, b->amps);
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
        /* Dr. Prius's: blocks, or cells, their resistance, spread, limits, 12 V. */
        "221809", "221816", "22181B", "22180D", "221807", "221002", "1903",
        "ATSH7DF", "ATCRA", "ATAR", "0100",
    };
    return v;
}

} // namespace obd
