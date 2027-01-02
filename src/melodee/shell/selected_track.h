// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/model/limits.h"
#include "melodee/shell/phantom_ref.h"
#include <cstdint>
#include <cstring>
#include <vector>

// The track and editor modes a Melodee project was saved with, in a section after the project's (model/jam_log.h):
// older builds skip it; stock MPC/XPJ files cannot carry this section. Payload: the track, SEQ open, Phantom on, then
// each track's phantom (track, clip); a missing byte reads off / none.
// Pure, for the shell and the tests.
namespace melodee {

struct SelectedState {
    unsigned track = 0;
    bool seq = false;
    bool phantom = false;
    PhantomRefs phantom_refs {};
};

// The section before Phantom (the track and SEQ alone), for the tests.
inline void write_selected_track(std::vector<uint8_t>& file, unsigned track, bool seq) {
    const uint8_t section[] {'S', 'E', 'L', 'T', 2, 0, 0, 0, uint8_t(track % track_count), uint8_t(seq)};
    file.insert(file.end(), section, section + sizeof(section));
}

inline void write_selected_state(std::vector<uint8_t>& file, const SelectedState& state) {
    uint8_t section[8 + 3 + 2 * track_count] {'S', 'E', 'L', 'T', 3 + 2 * track_count, 0, 0, 0,
                                              uint8_t(state.track % track_count), uint8_t(state.seq), uint8_t(state.phantom)};
    for (unsigned t = 0; t < track_count; ++t) {
        const auto& ref = state.phantom_refs[t];
        section[11 + 2 * t] = ref.track < track_count ? ref.track : 0xff;
        section[12 + 2 * t] = ref.pattern == phantom_follow ? phantom_follow : uint8_t(ref.pattern % pattern_count);
    }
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
    for (unsigned t = 0; t < track_count; ++t) {
        auto& ref = state.phantom_refs[t];
        ref.track = selected_byte_or(file, 3 + 2 * t, 0xff);
        if (ref.track >= track_count) ref.track = 0xff;
        ref.pattern = selected_byte_or(file, 4 + 2 * t, phantom_follow);
        if (ref.pattern != phantom_follow) ref.pattern %= pattern_count;
    }
    return state;
}

// For the tests: the track a project file was saved on (track 1 without it), and whether SEQ was open.
inline unsigned read_selected_track(const std::vector<uint8_t>& file) { return read_selected_state(file).track; }
inline bool read_seq_mode(const std::vector<uint8_t>& file) { return read_selected_state(file).seq; }

} // namespace melodee
