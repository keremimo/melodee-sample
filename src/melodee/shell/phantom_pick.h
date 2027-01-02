// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Markus Sunela
// Phantom notes on Roll and Step Edit: each track's reference, another clip ghosted while the track is edited
// (UiState::phantom_refs). The picker sets the edited track's: the wheel picks the track, Push (or its pad, lit as the
// tracks), the wheel picks FOLLOW (the track's current clip) or one of its clips, Push; B1 back, at the track: none.
// A pad at the clips, or another button, leaves the picker with what it shows.
// Shift + Pad Bank + pad starts it on that track's clips (shell/pad_bank.cpp).
#pragma once
#include "melodee/shell/pattern_name.h"
#include "melodee/shell/ui_state.h"
#include <string>

namespace melodee {

class Context;

inline bool phantom_picking(const UiState& ui) { return ui.phantom_pick && (ui.page == PageId::Roll || ui.page == PageId::StepEdit); }

// The clip the edited track's reference shows with Phantom on, -1 none: no used reference track, or the clip in view.
inline int phantom_ref_clip(const Project& project, const UiState& ui) {
    const auto& ref = ui.phantom_ref();
    if (ref.track >= track_count || !project.tracks[ref.track].used()) return -1;
    const unsigned own = ui.track % track_count;
    const unsigned p = (ref.pattern == phantom_follow ? project.tracks[ref.track].pattern : ref.pattern) % pattern_count;
    return ref.track == own && p == project.tracks[own].pattern % pattern_count ? -1 : int(p);
}
// The clip the edited track's phantom shows, -1 none (Phantom off too).
inline int phantom_clip(const Project& project, const UiState& ui) { return ui.phantom_notes ? phantom_ref_clip(project, ui) : -1; }

inline bool phantom_follows(const UiState& ui) { return ui.phantom_ref().pattern == phantom_follow; }
// "T2·A3": the track and the clip shown (FOLLOW: its current one); `follow_word`: "T2·FOLLOW" instead.
inline std::string phantom_name(const Project& project, const UiState& ui, bool follow_word = false) {
    const auto& ref = ui.phantom_ref();
    const unsigned track = ref.track % track_count;
    const bool follow = ref.pattern == phantom_follow;
    return "T" + std::to_string(track + 1) + "\xc2\xb7"
           + (follow && follow_word ? std::string("FOLLOW") : pattern_name((follow ? project.tracks[track].pattern : ref.pattern) % pattern_count));
}
void phantom_toggle(Context& c);   // Roll's Shift + B1: off while this track shows a phantom, else on (the picker for none)
void phantom_off(Context& c);      // on every track; the references kept
void phantom_pick_open(Context& c);
void phantom_pick_clips(Context& c, unsigned track); // the reference on `track`, the picker on its clips
void phantom_pick_wheel(Context& c, int delta);
void phantom_pick_push(Context& c);
void phantom_pick_back(Context& c); // B1
void phantom_clear(Context& c);     // the edited track's reference: none

} // namespace melodee
