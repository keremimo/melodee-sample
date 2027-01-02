// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Markus Sunela
#include "melodee/shell/phantom_pick.h"
#include "melodee/shell/context.h"
#include <cstdlib>

namespace melodee {

namespace {

using Choices = std::array<uint8_t, pattern_count + 1>;

// The clip choices on `track`: FOLLOW (another track, its current clip with notes), then its clips with notes but
// the one in view.
unsigned clip_choices(const Context& c, unsigned track, Choices& out) {
    const unsigned own = c.ui.track % track_count;
    unsigned n = 0;
    if (track != own && !c.patterns.at[track][c.project.tracks[track].pattern % pattern_count].empty()) out[n++] = phantom_follow;
    for (unsigned p = 0; p < pattern_count; ++p)
        if (!c.patterns.at[track][p].empty() && !(track == own && p == c.project.tracks[own].pattern % pattern_count)) out[n++] = uint8_t(p);
    return n;
}

bool showable(const Context& c, unsigned track) {
    Choices choices {};
    return c.project.tracks[track].used() && clip_choices(c, track, choices);
}

void set_track(Context& c, unsigned track) {
    Choices choices {};
    auto& ref = c.ui.phantom_ref();
    const PhantomRef was = ref;
    ref.track = uint8_t(track % track_count);
    clip_choices(c, ref.track, choices); // not empty: the callers check showable()
    ref.pattern = choices[0];
    if (ref.track != was.track || ref.pattern != was.pattern) c.dirty = true;
}

void phantom_on(Context& c) {
    if (!c.ui.phantom_notes) c.dirty = true;
    c.ui.phantom_notes = true;
}

} // namespace

void phantom_toggle(Context& c) {
    auto& ui = c.ui;
    if (phantom_clip(c.project, ui) >= 0) { phantom_off(c); return; }
    ui.phantom_pick = 0;
    if (phantom_ref_clip(c.project, ui) < 0) { phantom_pick_open(c); return; } // on only if the picker opens
    phantom_on(c);
    c.notice(ui::Icon::Note, "Phantom " + phantom_name(c.project, ui, true));
}

void phantom_off(Context& c) {
    c.ui.phantom_notes = false;
    c.ui.phantom_pick = 0;
    c.dirty = true;
    c.notice(ui::Icon::Ban, "Phantom off");
}

void phantom_pick_open(Context& c) {
    auto& ui = c.ui;
    const auto track = ui.phantom_ref().track;
    if (track >= track_count || !showable(c, track)) {
        unsigned t = ui.track % track_count, n = 0;
        for (; n < track_count && !showable(c, t); ++n) t = (t + 1) % track_count;
        if (n == track_count) { c.notice(ui::Icon::Ban, "Nothing to show"); return; }
        set_track(c, t);
    }
    phantom_on(c);
    ui.phantom_pick = 1;
    c.notice(ui::Icon::Note, "Phantom: wheel, Push");
}

void phantom_pick_clips(Context& c, unsigned track) {
    track %= track_count;
    if (!c.project.tracks[track].used()) { c.notice(ui::Icon::Ban, "Empty track"); return; }
    if (!showable(c, track)) { c.notice(ui::Icon::Ban, "Nothing to show"); return; }
    phantom_on(c);
    set_track(c, track);
    c.ui.phantom_pick = 2;
    c.notice(ui::Icon::Note, phantom_name(c.project, c.ui, true));
}

void phantom_pick_wheel(Context& c, int delta) {
    auto& ui = c.ui;
    auto& ref = ui.phantom_ref();
    if (!delta) return;
    if (ui.phantom_pick == 1) { // the tracks with a clip to show
        const unsigned way = delta > 0 ? 1 : track_count - 1;
        unsigned t = ref.track % track_count;
        for (int n = 0; n < std::abs(delta); ++n)
            for (unsigned k = 0; k < track_count; ++k) {
                t = (t + way) % track_count;
                if (showable(c, t)) break;
            }
        if (showable(c, t)) set_track(c, t);
        return;
    }
    Choices choices {};
    const int n = int(clip_choices(c, ref.track % track_count, choices));
    if (!n) return;
    int at = 0;
    while (at < n && choices[size_t(at)] != ref.pattern) ++at;
    if (at == n) at = delta > 0 ? -1 : 0; // not listed: the first detent lands on the first or last
    const uint8_t was = ref.pattern;
    ref.pattern = choices[size_t(((at + delta) % n + n) % n)];
    if (ref.pattern != was) c.dirty = true;
}

void phantom_pick_push(Context& c) {
    auto& ui = c.ui;
    Choices choices {};
    if (!clip_choices(c, ui.phantom_ref().track % track_count, choices)) { phantom_clear(c); c.notice(ui::Icon::Ban, "Nothing to show"); return; }
    if (ui.phantom_pick == 1) { ui.phantom_pick = 2; return; }
    ui.phantom_pick = 0;
    c.notice(ui::Icon::Note, phantom_name(c.project, ui, true));
}

void phantom_pick_back(Context& c) {
    if (c.ui.phantom_pick == 2) c.ui.phantom_pick = 1;
    else phantom_clear(c);
}

void phantom_clear(Context& c) {
    auto& ref = c.ui.phantom_ref();
    if (ref.track < track_count) c.dirty = true;
    ref = {};
    c.ui.phantom_pick = 0;
    c.notice(ui::Icon::Ban, "Phantom: none");
}

} // namespace melodee
