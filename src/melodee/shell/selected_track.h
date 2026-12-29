// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/model/limits.h"
#include <cstdint>
#include <cstring>
#include <vector>

// The track and editor modes a Melodee project was saved with, in a section after the project's (model/jam_log.h):
// older builds skip it; stock MPC/XPJ files cannot carry this section. The first two payload bytes are the selected track and whether SEQ was open; the rest
// are the Phantom opt-in and its track/pattern (Audition is not saved: off at start and on opening). Missing bytes mean Off/none.
// Pure, for the shell and the tests.
namespace melodee {

struct SelectedState {
    unsigned track = 0;
    bool seq = false;
    bool phantom = false;
    uint8_t phantom_track = 0xff;
    uint8_t phantom_pattern = 0;
};

inline void write_selected_track(std::vector<uint8_t>& file, unsigned track, bool seq) {
    const uint8_t section[] {'S', 'E', 'L', 'T', 2, 0, 0, 0, uint8_t(track % track_count), uint8_t(seq)};
    file.insert(file.end(), section, section + sizeof(section));
}

inline void write_selected_state(std::vector<uint8_t>& file, const SelectedState& state) {
    const uint8_t phantom_track = state.phantom && state.phantom_track < track_count ? state.phantom_track : 0xff;
    const uint8_t phantom_pattern = state.phantom ? uint8_t(state.phantom_pattern % pattern_count) : 0;
    const uint8_t section[] {'S', 'E', 'L', 'T', 5, 0, 0, 0, uint8_t(state.track % track_count), uint8_t(state.seq),
                             uint8_t(state.phantom), phantom_track, phantom_pattern};
    file.insert(file.end(), section, section + sizeof(section));
}

// Byte `n` of a project file's section, `fallback` for a file without it or without that byte.
inline uint8_t selected_byte_or(const std::vector<uint8_t>& file, size_t n, uint8_t fallback) {
    if (file.size() < 8 || std::memcmp(file.data(), "MELODEE1", 8) != 0) return fallback;
    for (size_t at = 8; at + 8 <= file.size();) {
        const size_t size = size_t(file[at + 4]) | size_t(file[at + 5]) << 8 | size_t(file[at + 6]) << 16 | size_t(file[at + 7]) << 24;
        if (size > file.size() - at - 8) return fallback;
        if (std::memcmp(file.data() + at, "SELT", 4) == 0) return n < size ? file[at + 8 + n] : fallback;
        at += 8 + size;
    }
    return fallback;
}

inline uint8_t selected_byte(const std::vector<uint8_t>& file, size_t n) { return selected_byte_or(file, n, 0); }

inline SelectedState read_selected_state(const std::vector<uint8_t>& file) {
    SelectedState state;
    state.track = selected_byte(file, 0) % track_count;
    state.seq = selected_byte(file, 1) != 0;
    state.phantom = selected_byte(file, 2) != 0;
    state.phantom_track = selected_byte_or(file, 3, 0xff);
    if (state.phantom_track >= track_count) state.phantom_track = 0xff;
    state.phantom_pattern = selected_byte(file, 4) % pattern_count;
    if (!state.phantom) { state.phantom_track = 0xff; state.phantom_pattern = 0; } // Off clears the selection too
    return state;
}

// The track a project file was saved on; track 1 for a file without it.
inline unsigned read_selected_track(const std::vector<uint8_t>& file) { return read_selected_state(file).track; }
// Whether it was saved in SEQ; SAMPLE for a file without it.
inline bool read_seq_mode(const std::vector<uint8_t>& file) { return read_selected_state(file).seq; }

} // namespace melodee
