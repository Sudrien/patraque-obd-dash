/*
 * fake_elm.h -- an ELM327 v1.5 clone in a car that answers a little as a
 * Prius might, on one end of a socket. The hybrid values are made up.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <cstdio>
#include <map>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

/* An answer as frames, the way the adapter gives them with headers on. */
inline std::string framed(const std::string& from, const std::string& hex) {
    const size_t n = hex.size() / 2;
    char b[24];
    std::string bytes, r;
    if (n < 8) {
        std::snprintf(b, sizeof b, "%02zX", n);
        bytes = b + hex;
    } else {
        std::snprintf(b, sizeof b, "1%03zX", n);
        bytes = b + hex.substr(0, 12);
        for (size_t at = 12, i = 1; at < hex.size(); at += 14, i++) {
            std::snprintf(b, sizeof b, "2%zX", i & 15);
            bytes += b + (hex.substr(at, 14) + "00000000000000").substr(0, 14);
        }
    }
    for (size_t i = 0; i < bytes.size(); i += 2) {
        if (i % 16 == 0) r += (i ? "\r" : "") + from;
        r += " " + bytes.substr(i, 2);
    }
    return r;
}

/* Returns the end for the app. `awake`: the car is on. It says
 * `kmh` the first `times` that it is asked for its speed, then 0. */
inline int fake_elm(bool awake = true, int kmh = 0, int times = 1000) {
    int s[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, s)) return -1;
    std::thread([fd = s[1], awake, kmh, times]() mutable {
        bool echo = true;
        std::string line, header = "7DF";
        const auto say = [&](const std::string& t) { const std::string o = t + "\r\r>"; (void)!::send(fd, o.data(), o.size(), MSG_NOSIGNAL); };
        for (char c; recv(fd, &c, 1, 0) == 1;) {
            if (c != '\r') { line += c; continue; }
            const std::string k = line;
            line.clear();
            if (echo) (void)!::send(fd, (k + "\r").data(), k.size() + 1, MSG_NOSIGNAL);
            static const std::map<std::string, std::string> car = {
                {"7DF 0100", "SEARCHING...\r7E8 06 41 00 BE 3F A8 13"}, {"7DF 0120", "7E8 06 41 20 90 15 F0 15"},
                {"7DF 010C", "7E8 04 41 0C 14 50"}, {"7DF 010D", "7E8 03 41 0D 00"}, {"7DF 0105", "7E8 03 41 05 5A"},
                {"7DF 0140", "7E8 06 41 40 FE D0 84 01"}, {"7DF 0104", "7EA 03 41 04 00\r7E8 03 41 04 66"}, {"7DF 0111", "7E8 03 41 11 2B"},
                {"7DF 0110", "7E8 04 41 10 02 6C"}, {"7DF 010E", "7E8 03 41 0E 9A"}, {"7DF 0106", "7E8 03 41 06 7D"}, {"7DF 0107", "7E8 03 41 07 84"},
                {"7DF 010F", "7E8 03 41 0F 3F"}, {"7DF 0146", "7E8 03 41 46 3A"}, {"7DF 013C", "7E8 04 41 3C 13 EC"}, {"7DF 011F", "7E8 04 41 1F 04 D8"},
                {"7DF 03", "7E8 04 43 01 04 01\r7EA 02 43 00"}, {"7D2 221F5B", "7DA 04 62 1F 5B 99"},
                {"7D2 221F9A", "7DA 10 09 62 1F 9A 07 00 2F\r7DA 21 00 80 2A 00 00 00 00"}, {"7D2 2101", "7DA 03 7F 21 11"},
                {"7D2 221809", framed("7DA", "6218092E1E2E162E252DE02E102E1A2D5A2E122E0F2E1C2E212E172DF82E05")},
                {"7D2 221816", "7DA 03 7F 22 31"}, {"7D2 221814", framed("7DA", "6218144C804DA04B60")},
                {"7D2 22181B", framed("7DA", "62181B1314131313141913131413131414")}, {"7D2 22180D", framed("7DA", "62180D03")},
                {"7D2 221002", framed("7DA", "6210022D6F")}, {"7DF 07", "7E8 02 47 00"},
                {"700 19020D", "708 03 59 02 FF"}, {"701 19020D", "709 03 7F 19 11"}, {"701 13", "709 03 7F 13 11"},
                {"7D2 19020D", framed("7DA", "5902FF0A801D08")}, {"7B0 13", "7B8 06 53 02 52 41 C1 26"},
                {"780 13", "788 03 7F 13 11"}, {"780 19020D", "788 03 7F 19 11"}, {"7C0 13", "7C8 02 53 00"},
                {"7C4 13", "7CC 10 0A 53 04 01 02 03 04"},
                {"7D2 1903", framed("7DA", "59030A801D010A801D02")},
            };
            if (k == "ATZ") { echo = true; header = "7DF"; say(std::string("\0\r\rELM327 v1.5", 14)); }
            else if (k == "ATE0") { echo = false; say("OK"); }
            else if (k == "ATI") say("ELM327 v1.5");
            else if (k == "ATRV") say("14.2V");
            else if (k.rfind("ATSH", 0) == 0) { header = k.substr(4); say("OK"); }
            else if (k.rfind("AT", 0) == 0) say("OK");
            else if (!awake) say("SEARCHING...\rUNABLE TO CONNECT");
            else if (times > 0 && header + " " + k == "7DF 010D") {
                char b[8];
                std::snprintf(b, sizeof b, "410D%02X", kmh & 255);
                times--;
                say(framed("7E8", b));
            }
            else if (const auto a = car.find(header + " " + k); a != car.end()) say(a->second);
            else say("NO DATA");
        }
        close(fd);
    }).detach();
    return s[0];
}
