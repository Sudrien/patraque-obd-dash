/*
 * session.h -- one ELM327 on a file descriptor: a queue of commands, one at a
 * time, each until the adapter's '>' or too long. Everything sent and got is
 * in a log file too.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "elm.h"

namespace obd {

struct Line {
    enum Kind { Sent, Got, Note } kind;
    std::string text;
};

struct Health {
    bool linked = false;
    bool checked = false;       /* the four questions after connecting are over */
    std::string adapter;        /* "ELM327 v1.5"; "" if it has not said */
    std::string volts;
    Car car = Car::Unknown;
};

class Session {
public:
    explicit Session(std::string log_folder);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    void attach(int fd);        /* takes it, and checks what is there */
    void detach();
    /* "" or why it is not sent. */
    std::string send(const std::string& command);
    void check();               /* the questions again */
    /* The last answer to a command under a header ("7D2"), and which it is of
     * all answers, from 1; 0 if there is none on this connection. */
    std::vector<std::string> answer(const std::string& header, const std::string& command, uint64_t& serial) const;

    Health health() const;
    size_t waiting() const;     /* commands not answered yet */
    /* The last lines, and a number that changes when they do. */
    std::vector<Line> lines(uint64_t& version) const;
    std::string log_path() const;

private:
    void run();
    bool ask(int fd, const std::string& command);
    void add(Line::Kind kind, const std::string& text);
    void take(const std::string& command, const std::vector<std::string>& got);

    const std::string folder_;
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::deque<std::string> queue_;
    std::deque<Line> lines_;
    uint64_t version_ = 0;
    Health health_;
    struct Answer { std::vector<std::string> lines; uint64_t serial; };
    std::map<std::string, Answer> answers_;     /* "7D2 221F5B" */
    std::string header_ = "7DF";
    uint64_t serial_ = 0;
    int next_fd_ = -1;
    bool drop_ = false, quit_ = false, working_ = false;
    std::atomic<bool> stop_{false};     /* the answer being waited for is not wanted */
    std::FILE* log_ = nullptr;
    std::string log_path_;
    std::thread thread_;
};

} // namespace obd
