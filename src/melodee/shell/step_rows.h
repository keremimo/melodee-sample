// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2027 Markus Sunela
#pragma once
#include <algorithm>
#include <cstdint>

// Step Edit's pitch rows (pages/step_edit_page.cpp): which `rows` scale rows the bar's picture shows, as the lowest
// row's index. They centre on the notes in view (lo..hi, row indices) whenever the view or those notes' span changes;
// while neither does they stay, so a pad let go moves nothing (its recorded note counted since the press). The note
// in hand (pull_lo..pull_hi; none when pull_hi < 0) stays inside them: they shift the least that does, a wider span
// centring on it.
namespace melodee {

struct StepRows {
    uint64_t view = ~uint64_t(0); // the last frame's view (track, pattern, scale, root, bar); ~0 none
    int lo = 0, hi = -1, base = 0;
};

inline int step_rows_base(StepRows& last, uint64_t view, int lo, int hi, int pull_lo, int pull_hi, int rows) {
    int base = (lo + hi) / 2 - rows / 2;
    if (view == last.view && lo == last.lo && hi == last.hi) base = last.base;
    if (pull_hi >= 0)
        base = pull_hi - pull_lo < rows ? std::clamp(base, pull_hi - rows + 1, pull_lo)
                                        : (pull_lo + pull_hi) / 2 - rows / 2;
    last = {view, lo, hi, base};
    return base;
}

} // namespace melodee
