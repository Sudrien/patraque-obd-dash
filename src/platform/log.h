/* log.h -- lines to stderr, with PATRAQUE_LOG set.  SPDX-License-Identifier: MIT */
#pragma once
#include <cstdio>
#include <cstdlib>
#define LOGI(tag, fmt, ...) do { static const bool on_ = std::getenv("PATRAQUE_LOG") != nullptr; \
    if (on_) std::fprintf(stderr, "%s: " fmt "\n", tag __VA_OPT__(,) __VA_ARGS__); } while (0)
