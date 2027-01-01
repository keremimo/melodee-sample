// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Markus Sunela
#pragma once
#include <cstdint>

namespace melodee {
namespace controller {

// Pure mapping and paging rules shared by the driver and its host regression tests.
namespace mk4 {
constexpr uint8_t track_prev_cc = 0x67, track_next_cc = 0x66, shift_cc = 0x3F;
constexpr uint8_t daw_mode_cc = 0x68, func_cc = 0x69;
constexpr uint8_t page_down_cc = 0x6A, page_up_cc = 0x6B;
// Encoders, faders and buttons use channel 16 (some firmwares send the buttons on channel 1); mode reports channel 7;
// the DAW Drum layout's pads (notes 36-51) channel 10. Channels 0-based.
constexpr uint8_t control_channel = 15, mode_channel = 6, drum_channel = 9, drum_first_note = 36;
constexpr uint8_t encoder_cc_first = 0x55, fader_cc_first = 0x05; // eight relative encoders; nine faders, 0x0D the master
constexpr uint8_t pad_mode_cc = 0x1D, encoder_mode_cc = 0x1E, fader_mode_cc = 0x1F;

// What a DAW-port message is for. Drum: a DAW Drum pad (shown, then on to MIDI-in like the rest of channel 10); Pad: a
// DAW pad note (channel 1); Channel1Cc: a button on firmwares that send them on channel 1, else swallowed; Swallowed:
// the port's other traffic, kept from MIDI-in. The Custom modes' controls come on the MIDI port, not here (USER mode).
enum class DawInput : uint8_t { Drum, MidiIn, Pad, ModeReport, Encoder, Fader, Button, Channel1Cc, Swallowed };
constexpr DawInput daw_input(uint8_t status, uint8_t channel, uint8_t number) {
    const bool note = status == 0x90 || status == 0x80;
    if (channel == drum_channel) return note && number >= drum_first_note && number < drum_first_note + 16 ? DawInput::Drum : DawInput::MidiIn;
    if (note) return channel == 0 ? DawInput::Pad : DawInput::Swallowed;
    if (status != 0xB0) return DawInput::Swallowed;
    if (channel == mode_channel)
        return number == pad_mode_cc || number == encoder_mode_cc || number == fader_mode_cc ? DawInput::ModeReport : DawInput::Swallowed;
    if (channel == control_channel) {
        if (number >= encoder_cc_first && number < encoder_cc_first + 8) return DawInput::Encoder;
        if (number >= fader_cc_first && number < fader_cc_first + 9) return DawInput::Fader;
        return DawInput::Button;
    }
    return channel == 0 ? DawInput::Channel1Cc : DawInput::Swallowed;
}

// The surfaces in a Custom mode (USER mode: 1 the pads, 2 the encoders, 4 the faders) after a mode report on
// channel 7: CC 0x1D the pads (Custom 1-4 are 5-8), 0x1E the encoders and 0x1F the faders (6-9).
constexpr uint8_t custom_surfaces(uint8_t now, uint8_t cc, uint8_t value) {
    const uint8_t bit = cc == 0x1D ? 1 : cc == 0x1E ? 2 : cc == 0x1F ? 4 : 0;
    const bool user = cc == 0x1D ? value >= 5 && value <= 8 : value >= 6 && value <= 9;
    return uint8_t(user ? now | bit : now & ~bit);
}

constexpr bool page_available(unsigned page, unsigned pages, int way) {
    if (!pages || page >= pages) return false;
    return way > 0 ? page + 1 < pages : way < 0 ? page > 0 : false;
}
// A spare caret is past the last bar: Previous returns to that bar, Next stays put.
constexpr int step_page_target(unsigned caret_page, unsigned pages, int way) {
    if (!pages) return -1;
    if (caret_page >= pages) return way < 0 ? int(pages - 1) : -1;
    if (!page_available(caret_page, pages, way)) return -1;
    return int(caret_page) + way;
}
constexpr unsigned next_page(unsigned page, unsigned pages) {
    return pages ? (page + 1) % pages : 0;
}
constexpr unsigned page_count(unsigned items, unsigned per_page) {
    return per_page ? items / per_page + (items % per_page != 0) : 0;
}
constexpr bool parameter_page_valid(unsigned page, unsigned pages, unsigned parameters, unsigned per_page) {
    return per_page && page < pages && page < page_count(parameters, per_page);
}
constexpr unsigned parameter_first(unsigned page, unsigned per_page) {
    return page * per_page;
}
constexpr unsigned parameter_last(unsigned page, unsigned parameters, unsigned per_page) {
    if (!per_page || !parameters) return 0;
    const unsigned first = parameter_first(page, per_page);
    if (first >= parameters) return parameters - 1;
    const unsigned end = per_page > parameters - first ? parameters : first + per_page;
    return end - 1;
}
constexpr unsigned step_for_pad(unsigned caret, unsigned pad, unsigned steps_per_page) {
    return steps_per_page ? (caret / steps_per_page) * steps_per_page + pad : pad;
}
// The MPC Tap Tempo light is bright for the first third of each beat while playing.
constexpr bool metronome_beat_lit(uint32_t ticks, unsigned beat, bool playing) {
    return playing && beat && ticks % beat < beat / 3;
}
// An orphan/duplicate Note Off must not move the start of an existing silent interval.
constexpr uint32_t capture_quiet_since(bool already_quiet, uint32_t previous, uint32_t at) {
    return already_quiet ? previous : at;
}
enum class ScenePadLight : uint8_t { Off, DimWhite, Colour, Green, GreenPulse };
constexpr ScenePadLight scene_pad_light(bool hand, bool waiting, bool kept, bool plain, bool coloured) {
    if (hand && waiting) return ScenePadLight::GreenPulse;
    if (hand && kept) return ScenePadLight::Green;
    if (kept || !plain) return coloured ? ScenePadLight::Colour : ScenePadLight::DimWhite;
    return ScenePadLight::Off;
}
} // namespace mk4

} // namespace controller
} // namespace melodee
