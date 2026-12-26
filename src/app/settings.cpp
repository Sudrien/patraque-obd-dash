/* SPDX-License-Identifier: MIT */
#include "settings.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace app {
namespace {
std::string env(const char* k) { const char* v = std::getenv(k); return v ? v : ""; }
std::string home() { return env("HOME").empty() ? "/tmp" : env("HOME"); }
std::filesystem::path file() {
    const std::string x = env("XDG_CONFIG_HOME");
    return std::filesystem::path(x.empty() ? home() + "/.config" : x) / "patraque" / "adapter";
}
} // namespace

std::string saved_adapter() {
    std::ifstream f(file());
    std::string s;
    std::getline(f, s);
    return s.size() == 17 ? s : "";
}

bool save_adapter(const std::string& address) {
    std::error_code e;
    if (address.empty()) return std::filesystem::remove(file(), e) || !e;
    std::filesystem::create_directories(file().parent_path(), e);
    std::ofstream f(file(), std::ios::trunc);
    f << address << "\n";
    f.close();
    return !f.fail();
}

std::string log_folder() { return home() + "/patraque"; }
} // namespace app
