/*
 * fake_elm.h -- an ELM327 v1.5 clone in a car that answers a little as a
 * Prius might, on one end of a socket. The hybrid values are made up.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <map>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

/* Returns the end for the app. `awake`: the car is on. */
inline int fake_elm(bool awake = true) {
    int s[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, s)) return -1;
    std::thread([fd = s[1], awake] {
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
                {"7DF 010C", "7E8 04 41 0C 00 00"}, {"7DF 010D", "7E8 03 41 0D 00"}, {"7DF 0105", "7E8 03 41 05 5A"},
                {"7DF 03", "7E8 02 43 00"}, {"7D2 221F5B", "7DA 04 62 1F 5B 99"},
                {"7D2 221F9A", "7DA 10 09 62 1F 9A 07 00 2F\r7DA 21 00 80 2A 00 00 00 00"}, {"7D2 2101", "7DA 03 7F 21 11"},
            };
            if (k == "ATZ") { echo = true; header = "7DF"; say(std::string("\0\r\rELM327 v1.5", 14)); }
            else if (k == "ATE0") { echo = false; say("OK"); }
            else if (k == "ATI") say("ELM327 v1.5");
            else if (k == "ATRV") say("14.2V");
            else if (k.rfind("ATSH", 0) == 0) { header = k.substr(4); say("OK"); }
            else if (k.rfind("AT", 0) == 0) say("OK");
            else if (!awake) say("SEARCHING...\rUNABLE TO CONNECT");
            else if (const auto a = car.find(header + " " + k); a != car.end()) say(a->second);
            else say("NO DATA");
        }
        close(fd);
    }).detach();
    return s[0];
}
