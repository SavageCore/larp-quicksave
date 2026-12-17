// Quicksave - standalone tick hook.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>

namespace quicksave {

// Installs the tick hook on the title image at `base`: a call site inside the
// script interpreter is redirected through a thunk that runs
// on_game_tick() and then the original callee. Returns true when the hook is
// in place.
bool install_hooks(uint64_t base);

// True once the script tick hook is active.
bool hooks_installed();

} // namespace quicksave
