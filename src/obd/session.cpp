/* SPDX-License-Identifier: MIT */
#include "session.h"

#include <cerrno>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace obd {
namespace {

using Clock = std::chrono::steady_clock;
constexpr size_t kLines = 400;
/* No linefeeds or echo, and headers, which say which ECU it was. ATSP0 finds
 * the car's protocol by itself. */
const char* const kCheck[] = {"ATZ", "ATE0", "ATL0", "ATS1", "ATH1", "ATI", "ATRV", "ATSP0", "0100"};

int patience_ms(const std::string& c) {
    if (c.rfind("AT", 0) == 0) return 4000;
    return 15000;       /* a first request looks through every protocol */
}

std::string now(const char* form) {
    const std::time_t t = std::time(nullptr);
    std::tm b{};
    localtime_r(&t, &b);
    char s[40];
    std::strftime(s, sizeof s, form, &b);
    return s;
}

} // namespace

Session::Session(std::string log_folder) : folder_(std::move(log_folder)) { thread_ = std::thread([this] { run(); }); }

Session::~Session() {
    {
        std::lock_guard<std::mutex> l(m_);
        quit_ = true;
        stop_ = true;
    }
    cv_.notify_all();
    thread_.join();
    if (next_fd_ >= 0) ::close(next_fd_);
    if (log_) std::fclose(log_);
}

void Session::attach(int fd) {
    {
        std::lock_guard<std::mutex> l(m_);
        if (next_fd_ >= 0) ::close(next_fd_);
        next_fd_ = fd;
        stop_ = true;
    }
    cv_.notify_all();
}

void Session::detach() {
    {
        std::lock_guard<std::mutex> l(m_);
        drop_ = true;
        stop_ = true;
    }
    cv_.notify_all();
}

std::string Session::send(const std::string& command) {
    std::string c;
    if (std::string why = refusal(command, c); !why.empty()) return why;
    {
        std::lock_guard<std::mutex> l(m_);
        if (!health_.linked) return "No adapter is connected";
        if (queue_.size() >= 64) return "Too many are waiting";
        queue_.push_back(c);
    }
    cv_.notify_all();
    return "";
}

void Session::check() {
    {
        std::lock_guard<std::mutex> l(m_);
        if (!health_.linked) return;
        health_ = {};
        health_.linked = true;
        queue_.assign(std::begin(kCheck), std::end(kCheck));
    }
    cv_.notify_all();
}

Health Session::health() const { std::lock_guard<std::mutex> l(m_); return health_; }
size_t Session::waiting() const { std::lock_guard<std::mutex> l(m_); return queue_.size() + working_; }
std::string Session::log_path() const { std::lock_guard<std::mutex> l(m_); return log_path_; }

std::vector<std::string> Session::answer(const std::string& header, const std::string& command, uint64_t& serial) const {
    std::lock_guard<std::mutex> l(m_);
    const auto a = answers_.find(header + " " + command);
    serial = a == answers_.end() ? 0 : a->second.serial;
    return a == answers_.end() ? std::vector<std::string>() : a->second.lines;
}

std::vector<Line> Session::lines(uint64_t& version) const {
    std::lock_guard<std::mutex> l(m_);
    if (version == version_) return {};
    version = version_;
    return {lines_.begin(), lines_.end()};
}

void Session::add(Line::Kind kind, const std::string& text) {
    std::lock_guard<std::mutex> l(m_);
    if (!log_ && kind != Line::Note) {
        std::error_code e;
        std::filesystem::create_directories(folder_, e);
        log_path_ = folder_ + "/" + now("%Y%m%d-%H%M%S") + ".log";
        log_ = std::fopen(log_path_.c_str(), "a");
        if (!log_) log_path_.clear();
    }
    if (log_) {
        std::fprintf(log_, "%s %s %s\n", now("%H:%M:%S").c_str(), kind == Line::Sent ? ">" : kind == Line::Got ? "<" : "#", text.c_str());
        std::fflush(log_);
    }
    lines_.push_back({kind, text});
    if (lines_.size() > kLines) lines_.pop_front();
    version_++;
}

/* false: the link is gone. */
bool Session::ask(int fd, const std::string& command) {
    char b[256];
    /* What came late, for the one before. */
    while (true) {
        const ssize_t n = recv(fd, b, sizeof b, MSG_DONTWAIT);
        if (n == 0) return false;
        if (n < 0) break;
    }
    add(Line::Sent, command);
    const std::string out = command + "\r";
    for (size_t at = 0; at < out.size();) {
        const ssize_t n = ::send(fd, out.data() + at, out.size() - at, MSG_NOSIGNAL);
        if (n > 0) { at += static_cast<size_t>(n); continue; }
        if (n < 0 && errno == EINTR) continue;
        pollfd p = {fd, POLLOUT, 0};
        if (n < 0 && errno == EAGAIN && poll(&p, 1, 2000) > 0) continue;
        return false;
    }
    std::vector<std::string> got;
    std::string line;
    const auto end_line = [&] {
        while (!line.empty() && line.back() == ' ') line.pop_back();
        if (!line.empty() && line != command) {         /* its echo, until ATE0 */
            add(Line::Got, line);
            if (const auto w = meaning(line); !w.empty()) add(Line::Note, w);
            got.push_back(line);
        }
        line.clear();
    };
    const auto until = Clock::now() + std::chrono::milliseconds(patience_ms(command));
    while (!stop_) {
        if (Clock::now() >= until) {
            end_line();
            add(Line::Note, "no answer in time");
            take(command, got);
            return true;
        }
        pollfd p = {fd, POLLIN, 0};
        const int r = poll(&p, 1, 100);
        if (r < 0 && errno != EINTR) return false;
        if (r <= 0) continue;
        const ssize_t n = recv(fd, b, sizeof b, MSG_DONTWAIT);
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) return false;
        for (ssize_t i = 0; i < n; i++) {
            const char c = b[i];
            if (c == '>') {
                end_line();
                if (const auto w = meaning(got); !w.empty()) add(Line::Note, w);
                take(command, got);
                return true;
            }
            if (c == '\r' || c == '\n') end_line();
            /* Some send a 0 now and then; the data sheet says to pass over it. */
            else if (c >= ' ' && c <= '~' && line.size() < 200) line += c;
        }
    }
    return true;
}

void Session::take(const std::string& command, const std::vector<std::string>& got) {
    std::lock_guard<std::mutex> l(m_);
    if (command == "ATZ" || command == "ATD" || command == "ATWS") header_ = "7DF";
    else if (command.rfind("ATSH", 0) == 0) header_ = command.substr(4);
    else if (command.rfind("AT", 0) != 0) answers_[header_ + " " + command] = {got, ++serial_};
    if (command == "ATZ" || command == "ATI") {
        if (const auto a = adapter_of(got); !a.empty()) health_.adapter = a;
    } else if (command == "ATRV") {
        if (!got.empty() && got.back().find_first_of("0123456789") == 0) health_.volts = got.back();
    } else if (command == "0100") {
        health_.car = car_of(got);
        health_.checked = true;
    }
}

void Session::run() {
    int fd = -1;
    std::unique_lock<std::mutex> l(m_);
    while (!quit_) {
        if (drop_ || next_fd_ >= 0) {
            const bool had = fd >= 0;
            if (had) ::close(fd);
            fd = -1;
            if (drop_ && next_fd_ >= 0) { ::close(next_fd_); next_fd_ = -1; }
            drop_ = false;
            std::swap(fd, next_fd_);
            stop_ = false;
            queue_.clear();
            answers_.clear();
            health_ = {};
            health_.linked = fd >= 0;
            if (fd >= 0) queue_.assign(std::begin(kCheck), std::end(kCheck));
            l.unlock();
            if (fd >= 0 || had) add(Line::Note, fd >= 0 ? "connected" : "disconnected");
            l.lock();
            continue;
        }
        bool alive = true;
        if (fd >= 0 && !queue_.empty()) {
            const std::string c = queue_.front();
            queue_.pop_front();
            working_ = true;
            l.unlock();
            alive = ask(fd, c);
            l.lock();
            working_ = false;
        } else {
            /* Idle, it still has to see the other end go. */
            cv_.wait_for(l, std::chrono::milliseconds(fd >= 0 ? 500 : 60000));
            char b;
            if (fd >= 0) {
                const ssize_t n = recv(fd, &b, 1, MSG_DONTWAIT | MSG_PEEK);
                alive = n > 0 || (n < 0 && (errno == EAGAIN || errno == EINTR));
            }
        }
        if (!alive) {
            ::close(fd);
            fd = -1;
            queue_.clear();
            answers_.clear();
            health_ = {};
            l.unlock();
            add(Line::Note, "the adapter is gone");
            l.lock();
        }
    }
    l.unlock();
    if (fd >= 0) ::close(fd);
}

} // namespace obd
