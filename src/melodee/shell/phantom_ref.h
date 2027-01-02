// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Markus Sunela
#pragma once
#include "melodee/model/limits.h"
#include <array>
#include <cstdint>

namespace melodee {

// A track's phantom: the track (0xff none) and clip its notes ghost while it is edited (shell/phantom_pick.h).
inline constexpr uint8_t phantom_follow = 0xff; // the clip: the reference track's current one
struct PhantomRef { uint8_t track = 0xff; uint8_t pattern = phantom_follow; };
using PhantomRefs = std::array<PhantomRef, track_count>;

} // namespace melodee
