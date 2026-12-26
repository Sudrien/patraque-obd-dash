/* settings.h -- the adapter to go back to.  SPDX-License-Identifier: MIT */
#pragma once
#include <string>

namespace app {
/* $XDG_CONFIG_HOME/patraque/adapter: one line, its address. */
std::string saved_adapter();
bool save_adapter(const std::string& address);      /* "" forgets */
/* ~/patraque */
std::string log_folder();
} // namespace app
