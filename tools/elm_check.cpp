/* elm_check.cpp -- what may be sent, what answers mean, and a session with a
 * pretend adapter.  SPDX-License-Identifier: MIT */
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "fake_elm.h"
#include "scan.h"
#include "session.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { s_fail++; std::printf("FAIL %d: ", __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

template <class F> static bool until(F f, int ms = 8000) {
    for (int i = 0; i < ms / 10; i++) {
        if (f()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

static void gate() {
    std::string o;
    for (const char* c : {"0100", "01 0c", "03", "07", "0A", "0902", "22 7a 76", "2101", "1902FF", "19020D", "13", "13 80", "13B0", "01001", "atz", "AT SH 747", "ATSH18DA10F1", "ATCRA74F", "ATCRA", "AT SP 6", "ATST FF"})
        CHECK(obd::refusal(c, o).empty(), "%s is refused: %s", c, obd::refusal(c, o).c_str());
    CHECK(obd::refusal("at sh 7d2", o).empty() && o == "ATSH7D2", "sent as %s", o.c_str());
    /* Clearing codes, control, sessions, security, writes, routines, resets;
     * ways round the list; and AT commands that send or keep. */
    for (const char* c : {"04", "0 4", "1300", "13FF00", "14", "08", "1003", "1101", "14FFFFFF", "2701", "2802", "2E1234", "2F1234", "3000", "3101", "3B01", "3E00", "85",
                          "", " ", "0", "ZZ", "0100\r04", "0100\n04", "0100;04", "ATCAF0", "AT CAF 0", "ATPP0CSVFF", "ATMA", "ATFCSD300000", "ATBRD23", "ATSH", "ATSH7", "ATSHXYZ", "ATLP", "STP33", "AT", "221234567890123456"})
        CHECK(!obd::refusal(c, o).empty(), "'%s' would be sent", c);
    for (const auto& c : obd::prius_reads()) CHECK(obd::refusal(c, o).empty() && o == c, "the app's own %s", c.c_str());
}

static void words() {
    using obd::Car;
    CHECK(obd::car_of({"SEARCHING...", "7E8 06 41 00 BE 3F A8 13"}) == Car::Answers, "answers");
    CHECK(obd::car_of({"SEARCHING...7E8064100BE3FA813"}) == Car::Answers, "on one line");
    CHECK(obd::car_of({"SEARCHING...", "UNABLE TO CONNECT"}) == Car::Silent && obd::car_of({"NO DATA"}) == Car::Silent, "silent");
    CHECK(obd::car_of({"CAN ERROR"}) == Car::BusError && obd::car_of({"BUS INIT: ...ERROR"}) == Car::BusError && obd::car_of({}) == Car::Unknown, "errors");
    CHECK(obd::adapter_of({"ATZ", "ELM327 v1.5"}) == "ELM327 v1.5" && obd::adapter_of({"OK"}).empty(), "its name");
    const auto c = obd::charge_of("7DA04621F5B53");
    CHECK(c && std::fabs(*c - 32.549) < 0.01, "charge");
    CHECK(obd::charge_of("7DA 04 62 1F 5B FF").value_or(0) == 100.0 && !obd::charge_of("7DA 03 62 1F 5B") && !obd::charge_of("NO DATA"), "charge's ends");
    /* Answers in OBDb: a 2016's, both of a 2017's, and a 2020's. */
    const auto is = [](std::vector<std::string> l, double v, double a) {
        const auto b = obd::battery_of(l);
        return b && std::fabs(b->volts - v) < 0.01 && std::fabs(b->amps - a) < 0.01;
    };
    CHECK(is({"7DA1009621F9A07002D", "7DA2180845F00000000"}, 182, 111.9), "a 2016's battery");
    CHECK(is({"7DA 10 09 62 1F 9A 07 00 31", "7DA 21 80 80 0E 00 00 00 00"}, 198, 1.4) && is({"7DA1009621F9A070031", "7DA21C07FF000000000"}, 199, -1.6), "a 2017's");
    CHECK(is({"7DA1009621F9A0E002E", "7DA2180015600000000"}, 186, 34.2), "a 2020's");
    CHECK(!obd::battery_of({"7DA1009621F9A07002D"}) && !obd::battery_of({"7DA1009621F9A07002D", "7EB2180845F00000000"}) && !obd::battery_of({"NO DATA"}), "half an answer");
    /* The temperatures of a 2016 in OBDb, there 34.8 and 37.8 F at the ends. */
    const auto t = obd::temperatures_of({"7DA100962181433E137", "7DA21F3358C00000000"});
    CHECK(t.size() == 3 && std::fabs(t[0] * 1.8 + 32 - 34.816) < 0.3 && std::fabs(t[2] * 1.8 + 32 - 37.8) < 1.5, "temperatures: %zu, %.2f %.2f", t.size(), t.empty() ? 0 : t[0], t.empty() ? 0 : t.back());
    CHECK(obd::replies({"7DA 10 0A 62 18 09 01 02 03", "7DA 22 04 05 06 07 08 09 0A"}).empty(), "a frame is missing, and it is read");
    /* More than 15 frames, so that their number goes round. */
    std::string cells = "621816";
    for (int i = 0; i < 56; i++) cells += "C03" + std::string(1, "0123456789ABCDEF"[i % 16]);
    std::vector<std::string> l;
    for (std::string f = framed("7DA", cells); !f.empty();) { const auto e = f.find('\r'); l.push_back(f.substr(0, e)); f = e == std::string::npos ? "" : f.substr(e + 1); }
    const auto c56 = obd::cells_of(l);
    CHECK(c56.size() == 56 && std::fabs(c56[55] - 0xC037 * 0.000076) < 1e-9, "%zu cells", c56.size());

    /* A value of each kind, and which there are. */
    const auto now = [](const char* name, std::vector<std::string> l) {
        for (const auto& v : obd::engine_values()) if (std::string(name) == v.name) return obd::value_of(l, v).value_or(-999);
        return -998.0;
    };
    CHECK(now("Engine", {"7E8 04 41 0C 14 50"}) == 1300 && now("Speed", {"7E8 03 41 0D 1E"}) == 30 && now("Coolant", {"7E8 03 41 05 00"}) == -40, "turns, speed, coolant");
    CHECK(now("Load", {"7E8 03 41 04 FF"}) == 100 && now("Timing", {"7E8 03 41 0E 9A"}) == 13 && now("Short trim", {"7E8 03 41 06 00"}) == -100 && now("Long trim", {"7E8 03 41 07 80"}) == 0, "load, timing, trims");
    CHECK(now("Air flow", {"7E8 04 41 10 02 6C"}) == 6.2 && now("Catalyst", {"7E8 04 41 3C 13 EC"}) == 470 && now("Run time", {"7E8 04 41 1F 04 D8"}) == 20, "air, catalyst, time");
    CHECK(now("Load", {"7EA 03 41 04 00", "7E8 03 41 04 FF"}) == 100 && now("Load", {"7E8 03 41 04 FF", "7EA 03 41 04 00"}) == 100 && now("Load", {"7EA 03 41 04 FF"}) == 100, "the engine's comes first");
    CHECK(now("Engine", {"7E8 03 41 0C 14"}) == -999 && now("Engine", {"NO DATA"}) == -999 && now("Engine", {"7E8 03 41 0D 1E"}) == -999, "what is no answer");
    CHECK(obd::gives({"7E8 06 41 00 BE 3F A8 13"}, 0x0c) && !obd::gives({"7E8 06 41 00 BE 3F A8 13"}, 0x02) && obd::gives({"7E8 06 41 00 BE 3F A8 13"}, 0x20), "0100");
    CHECK(!obd::gives({"7E8 06 41 20 90 15 F0 15"}, 0x2f) && obd::gives({"7E8 06 41 20 90 15 F0 15"}, 0x3c) && !obd::gives({"7E8 06 41 00 FF FF FF FF"}, 0x2f) && !obd::gives({"NO DATA"}, 0x0c), "0120");
    CHECK(obd::gives({"7EA 06 41 00 00 00 00 00", "7E8 06 41 00 80 00 00 00"}, 0x01), "of two computers");
    for (const auto& v : obd::engine_values()) { std::string o; CHECK(obd::refusal(v.command(), o).empty() && o == v.command(), "%s", v.name); }

    bool there = false;
    auto d = obd::troubles_of({"7E8 04 43 01 04 01", "7EA 02 43 00"}, there);
    CHECK(there && d.size() == 1 && d[0].code == "P0401" && d[0].from == "7E8", "a stored code");
    d = obd::troubles_of({"7E8 10 08 43 03 01 71 C1 00", "7E8 21 9A 13 00 00 00 00 00"}, there);
    CHECK(d.size() == 3 && d[0].code == "P0171" && d[1].code == "U0100" && d[2].code == "B1A13", "of three kinds");
    d = obd::troubles_of({"7DA 10 0A 59 03 0A 80 1D 01", "7DA 21 0A 80 1D 02 00 00 00"}, there);
    CHECK(there && d.size() == 1 && d[0].code == "P0A80-1D" && !obd::trouble_name(d[0].code).empty(), "the hybrid's");
    CHECK(obd::troubles_of({"7DA 02 59 03"}, there).empty() && there, "none, and said so");
    d = obd::troubles_of({"7B8 06 53 02 52 41 C1 26"}, there);
    CHECK(there && d.size() == 2 && d[0].code == "C1241" && d[1].code == "U0126", "13's");
    CHECK(obd::troubles_of({"7B8 05 53 52 41 C1 26"}, there).size() == 2 && obd::troubles_of({"7B8 02 53 00"}, there).empty() && there, "13's, not counted, and none");
    /* The second has only not been tested yet. */
    d = obd::troubles_of({"7DA 10 0B 59 02 FF 0A 80 1D", "7DA 21 08 0A 93 00 50 00 00"}, there);
    CHECK(there && d.size() == 1 && d[0].code == "P0A80-1D", "1902's: %zu", d.size());
    CHECK(obd::troubles_of({"NO DATA"}, there).empty() && !there && obd::troubles_of({"7DA 03 7F 19 11"}, there).empty() && !there, "no answer is taken for none");
    CHECK(obd::meaning("7DA 03 7F 21 11") == "refused: service not supported" && obd::meaning("7DA037F2111") == obd::meaning("7DA 03 7F 21 11"), "%s", obd::meaning("7DA 03 7F 21 11").c_str());
    CHECK(obd::meaning("7E8 03 41 05 7F").empty(), "a value of 7F");
}

static void talk() {
    char made[] = "/tmp/elm_check.XXXXXX";
    if (!mkdtemp(made)) { CHECK(false, "no folder"); return; }
    {
        obd::Session s(made);
        CHECK(!s.send("0100").empty(), "sent to nothing");
        s.attach(fake_elm());
        CHECK(until([&] { return s.health().checked; }), "not checked");
        const auto h = s.health();
        CHECK(h.linked && h.adapter == "ELM327 v1.5" && h.volts == "14.2V" && h.car == obd::Car::Answers, "%s, %s", h.adapter.c_str(), h.volts.c_str());
        CHECK(s.send("04") != "", "cleared the codes");
        for (const auto& c : obd::prius_reads()) CHECK(s.send(c).empty(), "%s", c.c_str());
        s.send("ATSH7D2");
        s.send("2101");
        CHECK(until([&] { return !s.waiting(); }), "%zu left", s.waiting());
        uint64_t v = 0;
        bool charge = false, volts = false, refused = false;
        for (const auto& l : s.lines(v)) {
            charge |= l.text.find("60.0%") != std::string::npos;
            volts |= l.text == "hybrid battery 188.0 V, 4.2 A";
            refused |= l.text == "refused: service not supported";
        }
        CHECK(charge && volts && refused, "the hybrid's answers");
        CHECK(s.lines(v).empty(), "lines that have not changed");
        uint64_t n = 0;
        CHECK(obd::blocks_of(s.answer("7D2", "221809", n)).size() == 14 && n, "blocks");
        CHECK(s.answer("7DF", "221809", n).empty() && !n, "an answer under another header");
        std::ifstream f(s.log_path());
        std::stringstream all;
        all << f.rdbuf();
        CHECK(all.str().find(" > 221F5B\n") != std::string::npos && all.str().find(" < 7DA 04 62 1F 5B 99\n") != std::string::npos, "the log");
        CHECK(all.str().find(" > 04\n") == std::string::npos, "the log has 04 sent");

        s.attach(fake_elm(false));
        CHECK(until([&] { const auto x = s.health(); return x.checked && x.car == obd::Car::Silent; }), "a car that is off");
        /* One that takes everything and says nothing, let go in the middle. */
        int mute[2];
        CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, mute), "no pair");
        s.attach(mute[0]);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        s.detach();
        CHECK(until([&] { return !s.health().linked; }, 1000), "it holds on");
        close(mute[1]);
        CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, mute), "no pair");
        s.attach(mute[0]);
        CHECK(until([&] { return s.health().linked; }), "not linked");
        close(mute[1]);
        CHECK(until([&] { return !s.health().linked; }, 2000), "gone, and not seen");
    }
    std::filesystem::remove_all(made);
}

static std::string log_of(const obd::Session& s) {
    std::ifstream f(s.log_path());
    std::stringstream all;
    all << f.rdbuf();
    return all.str();
}

static void scan() {
    using C = obd::Computer;
    char made[] = "/tmp/elm_check.XXXXXX";
    if (!mkdtemp(made)) { CHECK(false, "no folder"); return; }
    const auto run = [&](int kmh, int times, auto check) {
        obd::Session s(std::string(made) + "/" + std::to_string(kmh) + "-" + std::to_string(times));
        obd::Scan scan;
        CHECK(!scan.start(s).empty(), "it starts with no adapter");
        s.attach(fake_elm(true, kmh, times));
        CHECK(until([&] { return s.health().checked && !s.waiting(); }), "not checked");
        CHECK(scan.start(s).empty() && !scan.start(s).empty(), "it does not start, or does twice");
        uint32_t now = 0;
        CHECK(until([&] { scan.step(s, now += 10); return !scan.running(); }), "it does not end");
        CHECK(until([&] { return !s.waiting(); }), "something is left");
        check(scan, log_of(s));
    };
    run(0, 1000, [](const obd::Scan& scan, const std::string& log) {
        const auto& c = scan.computers();
        CHECK(scan.why().empty() && scan.done() == 9 && c.size() == 9, "%s", scan.why().c_str());
        const C::State want[] = {C::None, C::Refused, C::Codes, C::Codes, C::Silent, C::Refused, C::None, C::Unclear, C::Silent};
        for (size_t i = 0; i < 9; i++) CHECK(c[i].state == want[i], "%s is %d", c[i].name, c[i].state);
        CHECK(c[3].troubles.size() == 2 && c[3].troubles[0].code == "C1241", "the brakes'");
        /* No more than is needed: silence is not asked again. */
        const auto times = [&](const std::string& t) { int n = 0; for (size_t i = 0; (i = log.find(t, i)) != std::string::npos; i++) n++; return n; };
        CHECK(times(" > 13\n") + times(" > 19020D\n") == 11, "%d and %d asked", times(" > 13\n"), times(" > 19020D\n"));
        CHECK(times(" > 010D\n") == 9, "the speed, %d times", times(" > 010D\n"));
        CHECK(log.find("> ATST32", log.rfind("> 13\n")) != std::string::npos && log.rfind("> ATSH7DF") > log.rfind("> 13\n"), "the adapter is not put back");
    });
    const auto speeds = [](const std::string& log) { int n = 0; for (size_t i = 0; (i = log.find(" > 010D\n", i)) != std::string::npos; i++) n++; return n; };
    /* Someone moves in the car, all the time. */
    run(1, 1000, [&](const obd::Scan& scan, const std::string& log) {
        CHECK(scan.why().empty() && scan.done() == 9, "%s", scan.why().c_str());
        CHECK(speeds(log) == 9, "the speed, %d times", speeds(log));
    });
    /* 2 km/h, but not for long. */
    run(2, 2, [&](const obd::Scan& scan, const std::string& log) {
        CHECK(scan.why().empty() && scan.done() == 9, "%s", scan.why().c_str());
        CHECK(speeds(log) == 11, "the speed, %d times", speeds(log));
    });
    for (const int kmh : {2, 30}) run(kmh, 1000, [&](const obd::Scan& scan, const std::string& log) {
        CHECK(speeds(log) == 3, "the speed, %d times", speeds(log));
        CHECK(!scan.why().empty() && scan.computers()[0].state == C::Unasked, "it asks a car that moves");
        CHECK(log.find("> 13\n") == std::string::npos && log.find("> 19") == std::string::npos, "it asked");
    });
    std::filesystem::remove_all(made);
}

int main() {
    gate();
    words();
    talk();
    scan();
    std::printf(s_fail ? "%d FAILED\n" : "all passed\n", s_fail);
    return s_fail != 0;
}
