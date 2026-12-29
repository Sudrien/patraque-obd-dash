/*
 * arrow.h -- the keyboard's four arrows as they are printed on it, filled and
 * red: in the title, for those that do something on a page. Defeatist's.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "lvgl.h"

namespace ui {

enum class Arrow { Up, Down, Left, Right };
lv_obj_t* arrow(lv_obj_t* parent, Arrow which);     /* hidden at first */
int arrow_w(Arrow which);
int arrow_h(Arrow which);

} // namespace ui
