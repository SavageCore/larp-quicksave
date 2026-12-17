// Quicksave - toast through the title's own HUD message path.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

namespace quicksave::native_toast {

// Shows a toast with the title's HUD message type 11 (toast). Returns true
// when the title accepted the message.
bool show(const char* text);

} // namespace quicksave::native_toast
