/* elm_check.cpp -- what may be sent, what answers mean, and a session with a
 * pretend adapter.  SPDX-License-Identifier: MIT */
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "fake_elm.h"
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
    for (const char* c : {"0100", "01 0c", "03", "07", "0A", "0902", "22 7a 76", "2101", "1902FF", "01001", "atz", "AT SH 747", "ATSH18DA10F1", "ATCRA74F", "ATCRA", "AT SP 6", "ATST FF"})
        CHECK(obd::refusal(c, o).empty(), "%s is refused: %s", c, obd::refusal(c, o).c_str());
    CHECK(obd::refusal("at sh 7d2", o).empty() && o == "ATSH7D2", "sent as %s", o.c_str());
    /* Clearing codes, control, sessions, security, writes, routines, resets;
     * ways round the list; and AT commands that send or keep. */
    for (const char* c : {"04", "0 4", "08", "1003", "1101", "14FFFFFF", "2701", "2802", "2E1234", "2F1234", "3000", "3101", "3B01", "3E00", "85",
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
            volts |= l.text == "hybrid battery 188.0 V, 4.2 A?";
            refused |= l.text == "refused: service not supported";
        }
        CHECK(charge && volts && refused, "the hybrid's answers");
        CHECK(s.lines(v).empty(), "lines that have not changed");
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

int main() {
    gate();
    words();
    talk();
    std::printf(s_fail ? "%d FAILED\n" : "all passed\n", s_fail);
    return s_fail != 0;
}
