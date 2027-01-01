// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Markus Sunela
#include "melodee/controller/controller.h"
#include "melodee/controller/launchkey_mk4.h"
#include "melodee/engine/engine_host.h"
#include "melodee/plugin/plugin_panel.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/shell/midi_route.h"
#include "melodee/shell/step_edit.h"
#include "melodee/shell/note_jobs.h" // edit_loop_tap (the Loop button)
#include "melodee/shell/pattern_name.h"
#include "melodee/shell/sequences.h"
#include "melodee/model/scene_links.h"
#include "melodee/ui/tokens.h"
#include <algorithm>
#include <array>
#include <cstdio>

#include "melodee/shell/pad_light.h"
#include "melodee/shell/roll.h"
#include "melodee/shell/step_lane.h"

namespace melodee {
namespace controller {
namespace {
// The MK4's pads as notes: DAW layout session 0x60-0x67 / 0x70-0x77, DAW Drum layout 36-51 on channel 10.
constexpr std::array<uint8_t, 16> pads_daw {0x60, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x70, 0x71, 0x72, 0x73, 0x74, 0x75, 0x76, 0x77};
// Buttons (CC numbers; the same numbers colour their LEDs).
// 0x76 toggles Melodee's edit loop.
constexpr uint8_t cc_play = 0x73, cc_stop = 0x74, cc_rec = 0x75, cc_loop = 0x76, cc_metronome = 0x4C, cc_undo = 0x4D;
constexpr uint8_t cc_capture = 0x4A, cc_quantize = 0x4B;
constexpr uint8_t cc_track_left = mk4::track_prev_cc, cc_track_right = mk4::track_next_cc, cc_shift = mk4::shift_cc;
constexpr uint8_t cc_daw_mode = mk4::daw_mode_cc, cc_func = mk4::func_cc;
constexpr uint8_t cc_page_up = mk4::page_up_cc, cc_page_down = mk4::page_down_cc; // full Shift: faders, Mini Shift: tracks
constexpr uint8_t cc_enc_page_up = 0x34, cc_enc_page_down = 0x33;
// 0x25-0x2C are track buttons; 0x2D cycles their mode.
constexpr uint8_t cc_fader_button_first = 0x25, cc_fader_mode_button = 0x2D;
// The channels and the controls' CCs: launchkey_mk4_rules.h. Encoder/fader touch (channel 15) is not used.
constexpr uint8_t encoder_first = 0x15, fader_first = mk4::fader_cc_first;
constexpr unsigned track_faders_per_page = 8;
constexpr unsigned faders_per_page = track_faders_per_page + 1; // 0x05-0x0C tracks, 0x0D master
constexpr uint8_t cc_encoder_first = mk4::encoder_cc_first; // Encoders in relative mode
constexpr uint8_t cc_pad_mode = mk4::pad_mode_cc, cc_encoder_mode = mk4::encoder_mode_cc, cc_fader_mode = mk4::fader_mode_cc;
constexpr uint8_t drum_first_note = mk4::drum_first_note;
// Launchkey MK4 and Mini SysEx headers.
constexpr uint8_t mk4_sysex_header[] {0xF0, 0x00, 0x20, 0x29, 0x02, 0x14};
constexpr uint8_t mk4_sysex_header_mini[] {0xF0, 0x00, 0x20, 0x29, 0x02, 0x13};
// DAW mode on/off and relative-encoder setup use plain messages, not SysEx;
// queue() preserves the status byte.
constexpr uint8_t daw_mode_on[] {0x9F, 0x0C, 0x7F}, daw_mode_off[] {0x9F, 0x0C, 0x00}, encoders_relative[] {0xB6, 0x45, 0x7F};
constexpr uint8_t drum_pads_daw[] {0xB6, 0x54, 0x01}; // Drum-pad DAW input/colours.
constexpr uint8_t faders_jump[] {0xB6, 0x46, 0x00}; // DAW Fader Pickup off: a fader sets its value where it sits

// LED palette; palette_index() picks the nearest entry.
constexpr std::array<std::array<uint8_t, 3>, 128> palette {{
    {0, 0, 0},
    {187, 190, 187},
    {239, 239, 239},
    {255, 251, 255},
    {255, 182, 215},
    {255, 64, 75},
    {246, 104, 111},
    {251, 149, 154},
    {255, 243, 229},
    {255, 163, 0},
    {255, 184, 79},
    {255, 204, 118},
    {255, 226, 173},
    {255, 241, 42},
    {255, 248, 142},
    {255, 252, 190},
    {217, 240, 203},
    {122, 198, 46},
    {160, 217, 121},
    {179, 225, 147},
    {0, 232, 178},
    {0, 211, 0},
    {0, 191, 39},
    {0, 161, 36},
    {0, 244, 194},
    {0, 240, 75},
    {0, 233, 64},
    {0, 220, 13},
    {44, 255, 219},
    {0, 236, 196},
    {0, 231, 177},
    {0, 244, 194},
    {1, 243, 241},
    {0, 235, 224},
    {0, 236, 215},
    {0, 243, 222},
    {46, 225, 255},
    {2, 223, 255},
    {2, 217, 255},
    {2, 176, 226},
    {81, 206, 255},
    {4, 154, 255},
    {4, 142, 237},
    {3, 115, 212},
    {133, 142, 255},
    {4, 149, 254},
    {64, 100, 255},
    {69, 73, 231},
    {188, 145, 255},
    {144, 67, 255},
    {106, 63, 214},
    {87, 67, 205},
    {255, 176, 255},
    {255, 75, 255},
    {232, 62, 245},
    {232, 49, 246},
    {255, 145, 234},
    {251, 0, 203},
    {250, 1, 193},
    {251, 1, 186},
    {255, 5, 45},
    {255, 162, 0},
    {250, 224, 0},
    {55, 188, 97},
    {0, 215, 0},
    {0, 214, 151},
    {5, 137, 255},
    {42, 100, 255},
    {2, 185, 217},
    {66, 88, 231},
    {179, 186, 208},
    {145, 162, 183},
    {255, 4, 32},
    {206, 236, 103},
    {199, 225, 0},
    {65, 236, 0},
    {0, 208, 0},
    {0, 220, 160},
    {2, 223, 255},
    {4, 152, 255},
    {95, 85, 255},
    {188, 74, 255},
    {237, 120, 227},
    {198, 127, 61},
    {255, 149, 0},
    {157, 226, 0},
    {131, 231, 44},
    {57, 189, 98},
    {0, 225, 8},
    {34, 226, 187},
    {1, 223, 224},
    {145, 202, 255},
    {106, 186, 252},
    {175, 172, 245},
    {229, 120, 245},
    {255, 46, 211},
    {252, 133, 0},
    {220, 220, 0},
    {136, 219, 0},
    {251, 211, 0},
    {211, 174, 28},
    {0, 207, 94},
    {0, 215, 180},
    {114, 123, 194},
    {67, 136, 228},
    {236, 197, 159},
    {255, 17, 45},
    {255, 157, 161},
    {251, 154, 86},
    {235, 202, 100},
    {179, 222, 107},
    {136, 219, 0},
    {99, 107, 195},
    {205, 202, 159},
    {127, 217, 195},
    {203, 223, 255},
    {186, 206, 250},
    {161, 178, 190},
    {187, 193, 215},
    {212, 227, 255},
    {255, 4, 0},
    {223, 3, 11},
    {140, 209, 80},
    {0, 162, 0},
    {253, 255, 0},
    {189, 179, 0},
    {251, 210, 0},
    {245, 115, 0},
}};

constexpr LedColour green {0, 211, 0}, white {255, 251, 255}, red {255, 64, 75}, yellow {255, 241, 42}, off {0, 0, 0};
constexpr std::array<const char*, 4> daw_page_names {"CLIP LAUNCH", "SCENE LAUNCH", "MUTE/SOLO", "STEP EDIT"};
constexpr std::array<LedColour, 4> daw_page_colours {green, yellow, red, white};

uint8_t palette_index(LedColour c) { // the palette entry closest to a colour (0 is off, skipped)
    if (!c.r && !c.g && !c.b) return 0; // off is palette index 0 exactly, not the nearest dark entry
    int best = 0, best_err = 1 << 30;
    for (unsigned i = 1; i < palette.size(); ++i) {
        int dr = int(c.r) - palette[i][0], dg = int(c.g) - palette[i][1], db = int(c.b) - palette[i][2];
        int err = dr * dr + dg * dg + db * db;
        if (err < best_err) { best_err = err; best = int(i); }
    }
    return uint8_t(best);
}

LedColour colour_to_led(uint32_t colour) { // 0xRRGGBB, as ui::track_shades keeps them
    return {uint8_t(colour >> 16), uint8_t(colour >> 8), uint8_t(colour)};
}

// The track a fader of `page` shows: -1 for the dedicated ninth/master fader, else the
// track. The eight track faders are 0x05-0x0C; the master is 0x0D on every page.
int fader_track_of(unsigned page, unsigned index) {
    if (index == track_faders_per_page) return -1;
    if (index > track_faders_per_page) return -2;
    return int(page * track_faders_per_page + index);
}

LedColour track_led(int8_t track) {
    if (track < 0 || unsigned(track) >= track_count)
        return off;
    return colour_to_led(ui::track_shades[ui::track_slot(unsigned(track))][0]);
}

int pad_index_of(int note) {
    for (unsigned i = 0; i < 16; ++i)
        if (pads_daw[i] == note) return int(i);
    return -1;
}

bool any_solo(const Project& p) {
    for (const auto& t : p.tracks) if (t.used() && t.mix.solo) return true;
    return false;
}

// An active edit loop must be a real, nonempty span inside the pattern. The engine treats a
// zero length as no loop and clamps an overlong one, so keep the UI and the command identical.
void normalize_edit_loop(UiState& ui, const Pattern& p) {
    if (!ui.edit_loop) return;
    const uint32_t length = std::max<uint32_t>(p.length, 1);
    const uint32_t minimum = std::min(std::max<uint32_t>(p.q(), 1), length);
    ui.edit_loop_from = std::min(ui.edit_loop_from, length - minimum);
    ui.edit_loop_ticks = std::clamp(ui.edit_loop_ticks, minimum, length - ui.edit_loop_from);
}

// CAPTURE forgets gaps longer than one bar at the current tempo and signature. Round down:
// with the caller's strict >, an integer gap is forgotten exactly when it is longer than one
// bar, and a gap of exactly one bar is retained.
uint32_t capture_gap_limit(Context& c) {
    const uint64_t bar = std::max(c.project.bar_ticks(c.track().pattern), 1u);
    const uint64_t tempo = std::max(c.tempo_now(), 1u); // tenths of a BPM
    const uint64_t numerator = bar * 600000ull;
    const uint64_t denominator = tempo * ticks_per_quarter;
    const uint64_t ms = numerator / denominator;
    return uint32_t(std::min<uint64_t>(std::max<uint64_t>(ms, 1), 0xffffffffull));
}

} // namespace


uint8_t LaunchkeyMk4::channel_for_led_mode(LedMode mode) {
    switch (mode) {
        case LedMode::Static: return 0;
        case LedMode::Flashing: return 1;
        case LedMode::Pulsing: return 2;
        default: return 0;
    }
}

void LaunchkeyMk4::set_pad_led(unsigned pad, LedColour colour, LedMode mode) {
    if (pad >= 16) return;
    uint8_t note = pad_mode == PadMode::Daw ? pads_daw[pad] : static_cast<uint8_t>(36 + pad);
    uint8_t channel = channel_for_led_mode(mode) + (pad_mode == PadMode::Daw ? 0 : 9);
    queue_note_on(channel, note, palette_index(colour));
}

void LaunchkeyMk4::set_button_led(uint8_t id, LedColour colour, LedMode mode) {
    queue_cc(channel_for_led_mode(mode), id, palette_index(colour));
}

void LaunchkeyMk4::clear_button_led(uint8_t id) {
    set_button_led(id, off, LedMode::Flashing);
    set_button_led(id, off, LedMode::Pulsing);
    set_button_led(id, off);
}

void LaunchkeyMk4::set_display_text(uint8_t target, uint8_t field, const std::string& text) {
    // The display's fields hold 16 printable characters; built on the stack - set_display_text
    // runs on the real-time MIDI thread (from midi() and state_changed()), so it must not allocate.
    uint8_t msg[3 + 16] {0x06, target, field};
    unsigned n = 3;
    for (char ch : text) {
        if (n >= sizeof(msg)) break;
        msg[n++] = uint8_t(ch < 32 || ch > 126 ? ' ' : ch);
    }
    queue_sysex(msg, n);
}

void LaunchkeyMk4::set_display_text(uint8_t target, uint8_t field, const char* text) {
    uint8_t msg[3 + 16] {0x06, target, field};
    unsigned n = 3;
    for (const char* ch = text; *ch && n < sizeof(msg); ++ch)
        msg[n++] = uint8_t(*ch < 32 || *ch > 126 ? ' ' : *ch);
    queue_sysex(msg, n);
}

void LaunchkeyMk4::show_display(uint8_t target) {
    config_display(target, DisplayLayout::Show);
}

void LaunchkeyMk4::hide_display(uint8_t target) {
    config_display(target, DisplayLayout::Disable);
}

// The temporary screen and the per-control displays the device pops on its own turns: hide them all so
// the main screen is what shows after a track, pattern or mixer change.
void LaunchkeyMk4::hide_temporary() {
    hide_display(0x21);
    for (uint8_t index = 0; index < 0x1F; ++index)
        hide_display(index);
}

void LaunchkeyMk4::show_temporary_text(const char* line1, const char* line2, const char* line3) {
    config_display(0x21, DisplayLayout::Title_ParamName_TextValue);
    set_display_text(0x21, 0x00, line1);
    set_display_text(0x21, 0x01, line2);
    set_display_text(0x21, 0x02, line3);
    show_display(0x21);
}

void LaunchkeyMk4::attached(const MidiPortInfo& port) {
    pad_mode = PadMode::Daw;
    daw_page = DawPage::Patterns;
    shift_held = false;
    mini_track_flash = false;
    plugin_page_flash = false;
    plugin_page_names_valid = false;
    plugin_page_first[0] = plugin_page_last[0] = '\0';
    encoder_mode = EncoderMode::Plugin;
    encoder_page = 0; encoder_pages = 0;
    fader_mode = FaderMode::Volume;
    fader_page = 0; fader_pages = 0;
    fader_button_mode = FaderButtonMode::Select;
    master_level = context.ui.settings.main_volume;
    metronome_light = 0xff;

    mini = port.name.find("Mini") != std::string::npos;
    sysex_header.clear();
    if (!mini)
        std::copy(mk4_sysex_header, mk4_sysex_header + sizeof(mk4_sysex_header), std::back_inserter(sysex_header));
    else
        std::copy(mk4_sysex_header_mini, mk4_sysex_header_mini + sizeof(mk4_sysex_header_mini), std::back_inserter(sysex_header));

    queue(daw_mode_on, 3);
    queue(drum_pads_daw, 3);
    queue(encoders_relative, 3);
    queue(faders_jump, 3);
    clear_button_led(cc_daw_mode);
    clear_button_led(cc_func);
    if (!mini) clear_button_led(cc_metronome); // no stale device-side flash before the beat-phase draw

    // The main display stays two-line; temporary, fader and encoder displays take three lines
    // (track, parameter, value) - the device shows an encoder's lines itself when it is turned.
    config_display(0x20, DisplayLayout::ParamName_TextValue);
    config_display(0x21, DisplayLayout::Title_ParamName_TextValue);
    for (uint8_t pad = 0x05; pad <= 0x0D; ++pad)
        config_display(pad, DisplayLayout::Title_ParamName_TextValue);
    for (uint8_t pad = 0x15; pad <= 0x1C; ++pad)
        config_display(pad, DisplayLayout::Title_ParamName_TextValue);

    set_display_text(0x22, 0, daw_page_names[unsigned(daw_page)]);
    set_display_text(0x24, 0, "MIXER");
    set_display_text(0x25, 0, "PLUGIN");
    set_display_text(0x26, 0, "SENDS");
    set_display_text(0x27, 0, "TRANSPORT");

    set_display_text(0x20, 0x00, "MELODEE");
    set_display_text(0x20, 0x01, "MPC Sample");
    show_display(0x20);

    update_tracks();
    track_active = from_melodee_index(int8_t(context.ui.track % track_count)); // follow Melodee's active track at once, not at the first ev_track
    state_changed(0, 0);
}

void LaunchkeyMk4::flash(const std::string& line0, const std::string& line1) {
    show_temporary_text(line0.c_str(), line1.c_str(), "");
}

void LaunchkeyMk4::flash(const char* line0, const char* line1) {
    show_temporary_text(line0, line1, "");
}

void LaunchkeyMk4::detach(uint32_t now_ms) {
    (void)now_ms;
    end_replay_notes(); // a take in flight must not leave a note sounding after the port is gone
    clear_out(); // the release must not sit behind stale redraws or fall off the bounded ring
    queue(daw_mode_off, 3);
}

void LaunchkeyMk4::config_display(uint8_t target, DisplayLayout layout) {
    uint8_t layoutByte;
    if (layout != DisplayLayout::Disable && layout != DisplayLayout::Show)
        layoutByte = 0x60 | static_cast<uint8_t>(layout);
    else
        layoutByte = static_cast<uint8_t>(layout);

    uint8_t config[] {0x04, target, layoutByte};
    queue_sysex(config, sizeof(config));
}

void LaunchkeyMk4::lost(uint32_t) {
    end_replay_notes(); // same: no Note Off would ever arrive for a take's open notes
    clear_out(); // the stale LEDs and display text die with the port
    queue(daw_mode_off, 3); // back to standalone MIDI mode, while the port still takes it
}

void LaunchkeyMk4::set_transport() {
    set_button_led(cc_play, playing() || played_song() ? green : dim(green, 0.35f),
        !playing() && played_song() ? LedMode::Pulsing : LedMode::Static); // bright green playing, dim when not
    set_button_led(cc_stop, playing() || played_song() ? white : dim(white, 0.4f),
        !playing() && played_song() ? LedMode::Pulsing : LedMode::Static);
    set_button_led(cc_rec, recording() || armed() ? red : dim(red, 0.4f),
        !recording() && armed() ? LedMode::Pulsing : LedMode::Static);

    // Update the encoders, if they are in the transport mode
    if (encoder_mode == EncoderMode::Transport)
        set_encoders();
    if (fader_button_mode == FaderButtonMode::Arm)
        set_fader_buttons();
}

void LaunchkeyMk4::set_encoders() {
    if (encoder_mode == EncoderMode::Plugin) {
        const auto& p = plugin_params(); // the selected track's, which track_active follows
        const int8_t melodee_track = to_melodee_index(track_active);
        const unsigned parameters = melodee_track >= 0 && unsigned(melodee_track) == p.track ? p.count() : 0;
        encoder_pages = uint16_t(mk4::page_count(parameters, 8));
        if (encoder_page >= encoder_pages)
            encoder_page = uint16_t(std::max(0, int(encoder_pages) - 1)); // the last page, as set_faders clamps

        // The page's endpoint names for the temporary page display (show_plugin_encoder_page).
        const unsigned first_index = mk4::parameter_first(encoder_page, 8);
        const unsigned last_index = mk4::parameter_last(encoder_page, parameters, 8);
        plugin_page_first[0] = plugin_page_last[0] = '\0';
        if (first_index < parameters) std::snprintf(plugin_page_first, sizeof plugin_page_first, "%s", p.names[first_index].c_str());
        if (last_index < parameters) std::snprintf(plugin_page_last, sizeof plugin_page_last, "%s", p.names[last_index].c_str());
        const std::string track = track_name_of(melodee_track);
        for (unsigned encoder = 0; encoder < 8; ++encoder) {
            const unsigned shown = encoder_page * 8 + encoder;
            const bool named = shown < parameters && !p.names[shown].empty();
            set_display_text(encoder_first + encoder, 0, track);
            set_display_text(encoder_first + encoder, 1, named ? p.names[shown] : std::string("NO PARAMETER"));
            set_display_text(encoder_first + encoder, 2, "");
            if (named) value_dirty |= uint8_t(1u << encoder); // its value text: formatted in output()
        }
        plugin_page_names_valid = mk4::parameter_page_valid(encoder_page, encoder_pages, parameters, 8) &&
                                  plugin_page_first[0] && plugin_page_last[0];
    }

    else if (encoder_mode == EncoderMode::Mixer) {
        encoder_pages = 2 * (tracks_used + 1 > 16 ? 3 : tracks_used + 1 > 8 ? 2 : 1);
        if (encoder_page >= encoder_pages)
            encoder_page = uint16_t(std::max(0, int(encoder_pages) - 1)); // the last page, as set_faders clamps

        for (unsigned encoder = 0; encoder < 8; ++encoder) {
            bool volume_page = encoder_page % 2 == 0;
            set_display_text(encoder_first + encoder, 1, volume_page ? "VOLUME" : "PAN");

            // Master volume / pan (the master has no pan, but its volume is always shown).
            if (encoder == 0 && encoder_page < 2) {
                master_level = context.ui.settings.main_volume;
                char value[8];
                if (volume_page) std::snprintf(value, sizeof value, "%u", unsigned(master_level));
                else std::snprintf(value, sizeof value, "no pan");
                set_display_text(encoder_first + encoder, 0, "MASTER");
                set_display_text(encoder_first + encoder, 2, value);
            }
            else {
                int8_t melodee_track = to_melodee_index(encoder_page / 2 * 8 + encoder - 1);
                if (melodee_track >= 0 && unsigned(melodee_track) < track_count) {
                    set_display_text(encoder_first + encoder, 0, track_name_of(melodee_track));
                    if (volume_page) {
                        set_display_text(encoder_first + encoder, 2, level_to_db_text(context.project.tracks[melodee_track].mix.level));
                    } else { // pan, as the turn's own display writes it
                        const int pan = context.project.tracks[melodee_track].mix.pan;
                        char text[8];
                        if (pan == 0) std::snprintf(text, sizeof text, "C");
                        else std::snprintf(text, sizeof text, "%c%d", pan < 0 ? 'L' : 'R', pan < 0 ? -pan : pan);
                        set_display_text(encoder_first + encoder, 2, text);
                    }
                }
                else {
                    set_display_text(encoder_first + encoder, 0, "NO TRACK");
                    set_display_text(encoder_first + encoder, 1, volume_page ? "VOLUME" : "PAN");
                    set_display_text(encoder_first + encoder, 2, "");
                }
            }
        }
    }

    else if (encoder_mode == EncoderMode::Sends) {
        encoder_pages = uint16_t(4 * std::max(1, (int(tracks_used) + 7) / 8)); // a track bank's sends to A-D, then the next bank's
        if (encoder_page >= encoder_pages)
            encoder_page = uint16_t(std::max(0, int(encoder_pages) - 1)); // the last page, as set_faders clamps

        const unsigned bus = encoder_page % 4;
        for (unsigned encoder = 0; encoder < 8; ++encoder) {
            int8_t melodee_track = to_melodee_index(int(encoder_page / 4 * 8 + encoder));
            set_display_text(encoder_first + encoder, 1, std::string("SEND ") + char('A' + bus));
            if (melodee_track >= 0 && unsigned(melodee_track) < track_count) {
                set_display_text(encoder_first + encoder, 0, track_name_of(melodee_track));
                set_display_text(encoder_first + encoder, 2, std::to_string(context.project.tracks[melodee_track].mix.sends[bus]) + "%");
            }
            else {
                set_display_text(encoder_first + encoder, 0, "NO TRACK");
                set_display_text(encoder_first + encoder, 2, "");
            }
        }
    }

    else if (encoder_mode == EncoderMode::Transport) {
        encoder_pages = 1;
        encoder_page = 0;
        for (unsigned encoder = 0; encoder < 4; ++encoder)
            set_transport_encoder(encoder);
        for (unsigned encoder = 4; encoder < 8; ++encoder) {
            set_display_text(encoder_first + encoder, 0, "NOT USED");
            set_display_text(encoder_first + encoder, 1, "");
            set_display_text(encoder_first + encoder, 2, "");
        }
    }

    set_encoder_buttons();
}

// Format one transport encoder in exactly the same way for a turn and for a pending redraw.
// In particular, the redraw caused by ev_editor must not replace a cursor value with ui.locate.
void LaunchkeyMk4::set_transport_encoder(unsigned index) {
    if (index >= 4) return;
    const unsigned track_index = context.ui.track % track_count;
    const auto& t = context.project.tracks[track_index];
    const auto& p = context.patterns.at[track_index][t.pattern % pattern_count];
    const auto& ui = context.ui;
    const unsigned bar = std::max(context.project.bar_ticks(t.pattern), 1u), beat = std::max(context.project.beat_ticks(t.pattern), 1u);
    char track[32], title[64], value[32];
    track_name_of(int8_t(track_index), track, sizeof track);
    std::snprintf(title, sizeof title, "%s %s", track, pattern_name(t.pattern).c_str()); // "T2 A3": the display has no middle dot
    set_display_text(encoder_first + index, 0, title);

    const char* label = "";
    switch (index) {
    case 0:
        if (!context.host.playing() && ui.page == PageId::Roll) {
            label = "Cursor";
            const uint32_t at = uint32_t(std::max<int32_t>(ui.roll_at, 0));
            std::snprintf(value, sizeof value, "%u.%u", unsigned(at / bar + 1), unsigned(at % bar / beat + 1));
        } else if (!context.host.playing() && ui.page == PageId::StepEdit) {
            label = "Step";
            std::snprintf(value, sizeof value, "%u", edit_caret(ui, p) + 1);
        } else {
            label = "Position";
            std::snprintf(value, sizeof value, "%u.%u", unsigned(ui.locate / bar + 1), unsigned(ui.locate % bar / beat + 1));
        }
        break;
    case 1: {
        label = "Row";
        int key = ui.roll_key;
        if (ui.page == PageId::Roll) {
            const int lane = roll_lane(t);
            const bool kit = lane < 0 && (t.engine == EngineKind::Sampler || drum_pads(t));
            if (!kit) key += lane >= 0 ? levels_root_shift(context.project, t) : 0;
        } else key = steps_lane(t);
        key_name(t, key, value, sizeof value);
        break;
    }
    case 2:
        label = "Loop Start";
        std::snprintf(value, sizeof value, "bar %u", unsigned(ui.edit_loop_from / bar + 1));
        break;
    case 3:
        label = "Loop Length";
        std::snprintf(value, sizeof value, "%u ticks", unsigned(ui.edit_loop_ticks));
        break;
    }
    set_display_text(encoder_first + index, 1, label);
    set_display_text(encoder_first + index, 2, value);
}

void LaunchkeyMk4::set_encoder_buttons() {
    // White when there is a page that way (0x34 steps to the next page, 0x33 to the previous, as button() does)
    if (encoder_page + 1 < encoder_pages)
        set_button_led(cc_enc_page_up, white);
    else
        set_button_led(cc_enc_page_up, off);

    if (encoder_page > 0)
        set_button_led(cc_enc_page_down, white);
    else
        set_button_led(cc_enc_page_down, off);
}

void LaunchkeyMk4::set_fader_buttons() {
    update_tracks(); // the used tracks may have changed since the last ev_track
    // Eight track buttons (0x25-0x2C); 0x2D is the mode button, not a master track button.
    for (int index = 0; index < int(track_faders_per_page); ++index) {
        int8_t track_index = int8_t(fader_track_of(fader_page, unsigned(index)));
        int8_t melodee_track = to_melodee_index(track_index);
        if (melodee_track < 0) {
            set_button_led(cc_fader_button_first + index, off);
            continue;
        }

        LedColour colour = track_led(melodee_track);
        if (fader_button_mode == FaderButtonMode::Solo) {
            if (context.project.tracks[melodee_track].mix.solo)
                set_button_led(cc_fader_button_first + index, colour);
            else
                set_button_led(cc_fader_button_first + index, dim(colour, 0.4f));
        }
        else if (fader_button_mode == FaderButtonMode::Mute) {
            if (context.project.tracks[melodee_track].mix.mute)
                set_button_led(cc_fader_button_first + index, colour);
            else
                set_button_led(cc_fader_button_first + index, dim(colour, 0.4f));
        }
        else if (fader_button_mode == FaderButtonMode::Arm) {
            if ((context.ui.rec_armed || context.ui.recording) && context.ui.track % track_count == unsigned(melodee_track))
                set_button_led(cc_fader_button_first + index, colour);
            else
                set_button_led(cc_fader_button_first + index, dim(colour, 0.4f));
        }
        else if (fader_button_mode == FaderButtonMode::Select) {
            if (context.ui.track == melodee_track)
                set_button_led(cc_fader_button_first + index, colour);
            else
                set_button_led(cc_fader_button_first + index, dim(colour, 0.4f));
        }
    }

    set_page_leds(); // shared page LEDs (full-sized Shift: faders; Mini Shift: tracks)
}

// The page up/down buttons are shared: full-sized Shift steps the faders' track pages, Mini Shift
// selects tracks, and without Shift the buttons step the pads' pages. No page that way means all off.
void LaunchkeyMk4::set_page_leds() {
    if (mini && shift_held) { set_tracks(); return; }
    if (!shift_held && pad_mode != PadMode::Daw) { // drum pads have no DAW pad pages
        clear_button_led(cc_page_up);
        clear_button_led(cc_page_down);
        return;
    }
    const unsigned page = shift_held ? fader_page : pad_page;
    const unsigned pages = shift_held ? fader_pages : pad_pages;
    auto available = [&](int way) {
        if (shift_held || daw_page != DawPage::Steps) return mk4::page_available(page, pages, way);
        const auto& p = context.pattern(); // as the buttons step: from the caret, which may sit past the last bar
        return mk4::step_page_target(edit_caret(context.ui, p) / bar_steps, std::max(1u, (p.steps() + bar_steps - 1) / bar_steps), way) >= 0;
    };
    if (available(1)) set_button_led(cc_page_up, white);
    else clear_button_led(cc_page_up);
    if (available(-1)) set_button_led(cc_page_down, white);
    else clear_button_led(cc_page_down);
}


void LaunchkeyMk4::set_pads() {
    uint8_t t = uint8_t(context.ui.track % track_count);
    auto& track = context.project.tracks[t];
    auto& ui = context.ui;
    const unsigned page = unsigned(daw_page) % daw_page_names.size();
    set_display_text(0x22, 0, daw_page_names[page]);
    if (pad_mode == PadMode::Daw && daw_page_names.size() > 1)
        set_button_led(cc_func, daw_page_colours[page]);
    else
        clear_button_led(cc_func); // no alternate DAW pad page in a drum mode
    if (sequences_on(context.ui)) set_button_led(cc_daw_mode, white); // arrow right: launch the current Scene
    else clear_button_led(cc_daw_mode);

    switch (daw_page) {
        case DawPage::Patterns:
        case DawPage::Scenes: {
            pad_pages = uint8_t(pattern_banks); pad_page = uint8_t(ui.pattern_bank % pattern_banks);
            break;
        }
        case DawPage::Steps: { // the sequencer's bars are the pages
            const auto& p = context.pattern();
            pad_pages = uint8_t(std::max(1u, (p.steps() + bar_steps - 1) / bar_steps));
            pad_page = uint8_t(std::clamp(int(edit_caret(ui, p) / bar_steps), 0, int(pad_pages) - 1));
            break;
        }
        case DawPage::MuteSolo: case DawPage::Count: pad_pages = 1; pad_page = 0; break;
    }
    set_page_leds(); // shared page LEDs (full-sized Shift: faders; Mini Shift: tracks)

    // The pads.
    for (unsigned i = 0; i < 16; ++i) {
        LedColour c = off;
        LedMode mode = LedMode::Static;
        if (pad_mode == PadMode::DawDrum) c = track_led(t); // the active drum track's colour
        else switch (daw_page) {
            case DawPage::Patterns: { // green the playing Clip, pulsing green the one launched to play next
                const unsigned p = ui.pad_pattern(i);
                const unsigned heard = playing() ? context.host.pattern_of(t) % pattern_count : track.pattern % pattern_count;
                if (p == heard) c = green;
                else if (p == track.pattern % pattern_count) { c = green; mode = LedMode::Pulsing; }
                else if (!context.patterns.at[t][p].empty()) c = dim(white, 0.4f);
                break;
            }
            case DawPage::Scenes: { // Scene state is global, not the selected track's Clip
                const unsigned p = ui.pad_pattern(i);
                const auto& scene = context.project.scenes[p];
                const bool kept = scene_kept(context.project, p);
                const bool hand = p == context.project.scene % pattern_count;
                bool waiting = false;
                if (hand && context.host.playing()) {
                    // Same launch test as the MPC's Scene pads: the hand Scene pulses until its tracks land.
                    for (unsigned t = 0; t < track_count; ++t) {
                        const auto& tr = context.project.tracks[t];
                        const int target = tr.used() ? scene_target(tr, p) : scene_plays_on;
                        if (target < 0) continue;
                        waiting |= !tr.off && tr.pattern == unsigned(target) &&
                                   (int(context.host.pattern_of(t)) != target ||
                                    (context.host.launches_waiting() >> t & 1));
                    }
                }
                const auto light = mk4::scene_pad_light(hand, waiting, kept, scene.plain(), scene.colour != 0);
                switch (light) { // Scene colours are palette slots, not track assignments
                case mk4::ScenePadLight::GreenPulse: c = green; mode = LedMode::Pulsing; break;
                case mk4::ScenePadLight::Green: c = green; break;
                case mk4::ScenePadLight::Colour:
                    c = colour_to_led(ui::track_shades[(scene.colour - 1) % 16][0]);
                    break;
                case mk4::ScenePadLight::DimWhite: c = dim(white, 0.4f); break;
                case mk4::ScenePadLight::Off: break;
                }
                break;
            }
            case DawPage::MuteSolo: { // the pads are the tracks: their colour; dim when muted or not soloed
                unsigned pt = i % track_count;
                const auto& mix = context.project.tracks[pt].mix;
                c = context.project.tracks[pt].used() ? track_led(pt) : off;
                if (mix.mute || (any_solo(context.project) && !mix.solo)) c = dim(c, 0.3f);
                break;
            }
            case DawPage::Steps: { // the track's colour, bright where the step has a note, dim where not
                auto& p = context.pattern();
                unsigned st = mk4::step_for_pad(edit_caret(ui, p), i, bar_steps);
                c = track_led(t);
                // As a press toggles: on a kit the selected lane's note, else the whole step
                const int lane = steps_lane(context.track());
                const bool there = st < p.steps() && (lane >= 0 ? step_velocity(p, st, lane) != 0 : !p.step(st).empty());
                if (!there) c = dim(c, 0.3f);
                break;
            }
            default: break;
        }
        set_pad_led(i, c, mode);
    }
}

void LaunchkeyMk4::set_faders() {
    update_tracks();
    fader_pages = uint8_t(std::max(1u, (unsigned(tracks_used) + track_faders_per_page - 1) / track_faders_per_page));
    if (fader_page >= fader_pages)
        fader_page = uint8_t(std::max(0, int(fader_pages) - 1));

    const char* title = fader_mode == FaderMode::Volume ? "Volume" : "Pan";
    for (unsigned index = 0; index < faders_per_page; ++index) {
        const int track_index = fader_track_of(fader_page, index);
        if (track_index == -1) { // the dedicated ninth fader: main volume, never a track strip
            master_level = context.ui.settings.main_volume;
            char value[8];
            std::snprintf(value, sizeof value, "%u", unsigned(master_level));
            set_display_text(fader_first + index, 0, "Master");
            set_display_text(fader_first + index, 1, "Volume");
            set_display_text(fader_first + index, 2, value);
            continue;
        }

        set_display_text(fader_first + index, 1, title);
        const int8_t melodee_track = track_index >= 0 ? to_melodee_index(int8_t(track_index)) : -1;
        if (melodee_track >= 0 && unsigned(melodee_track) < track_count) {
            char name[32];
            track_name_of(melodee_track, name, sizeof name);
            set_display_text(fader_first + index, 0, name);
            if (fader_mode == FaderMode::Volume)
                set_display_text(fader_first + index, 2, level_to_db_text(context.project.tracks[melodee_track].mix.level));
            else {
                const int pan = context.project.tracks[melodee_track].mix.pan;
                char value[16];
                if (pan == 0) std::snprintf(value, sizeof value, "C");
                else std::snprintf(value, sizeof value, "%c%d", pan < 0 ? 'L' : 'R', pan < 0 ? -pan : pan);
                set_display_text(fader_first + index, 2, value);
            }
        }
        else {
            set_display_text(fader_first + index, 0, "No track");
            set_display_text(fader_first + index, 2, "");
        }
    }

    set_fader_buttons();
}

void LaunchkeyMk4::update_metronome() {
    if (mini) return; // the Mini has no metronome button: no LED writes or clock work for it
    const auto& ui = context.ui;
    const bool on = ui.settings.click != 0;
    // Same phase as the MPC's Tap Tempo light: bright for the first third of a beat while playing.
    // Sampling host.ticks() on output passes follows tempo changes without a device-side fixed flash rate.
    const bool bright = on && mk4::metronome_beat_lit(context.host.ticks(),
        context.project.beat_ticks(ui.lead_pattern), context.host.playing());
    const uint8_t light = !on ? 0 : bright ? 2 : 1;
    if (light == metronome_light) return; // one packet on a phase/state change, not on every output pass
    metronome_light = light;
    set_button_led(cc_metronome, light == 2 ? white : light == 1 ? dim(white, 0.4f) : off, LedMode::Static);
}

void LaunchkeyMk4::set_metronome() {
    update_metronome();
    set_button_led(cc_quantize, context.ui.settings.rec_quantize ? white : off); // Rec quantize on/off
}

void LaunchkeyMk4::set_tracks() {
    update_tracks();

    const uint8_t selected = uint8_t(context.ui.track % track_count);
    int prev = neighbour_track(selected, -1);
    int next = neighbour_track(selected, 1);
    if (mini && shift_held) {
        if (prev >= 0) set_button_led(cc_page_down, track_led(int8_t(prev)));
        else clear_button_led(cc_page_down);
        if (next >= 0) set_button_led(cc_page_up, track_led(int8_t(next)));
        else clear_button_led(cc_page_up);
        return;
    }
    if (!mini) { // full-sized controllers have dedicated previous/next track buttons
        if (prev >= 0) set_button_led(cc_track_left, track_led(int8_t(prev)));
        else clear_button_led(cc_track_left);
        if (next >= 0) set_button_led(cc_track_right, track_led(int8_t(next)));
        else clear_button_led(cc_track_right);
    }
}

void LaunchkeyMk4::show_track_name(bool temporary) {
    const unsigned selected = context.ui.track % track_count;
    char track[32], active[48];
    track_name_of(int8_t(selected), track, sizeof track);
    if (daw_page == DawPage::Scenes) {
        const unsigned scene = context.project.scene % pattern_count;
        if (context.project.scenes[scene].name[0]) std::snprintf(active, sizeof active, "%s", context.project.scenes[scene].name);
        else std::snprintf(active, sizeof active, "SCENE %u", scene + 1); // scenes are project-wide, no track
    } else std::snprintf(active, sizeof active, "%s", pattern_name(context.project.tracks[selected].pattern).c_str());
    if (temporary) flash(track, active);
    else {
        set_display_text(0x20, 0x00, track);
        set_display_text(0x20, 0x01, active);
        show_display(0x20);
    }
}

// Melodee changed (track, pattern, mixer, colours, transport, metronome, editor): redraw what shows it.
void LaunchkeyMk4::state_changed(uint32_t event, uint32_t time) {
    (void)time;

    if (event == 0) {
        show_track_name(false);
        set_tracks();
        set_encoders();
        set_faders();
        set_pads();
        set_transport();
        set_metronome();
        return;
    }

    // A track or pattern change shows on the main display at once; the per-control displays the device
    // popped on its own turns are hidden so the main screen is what shows.
    if (event & ev_track) {
        update_tracks(); // tracks configured since the last rebuild are in the table for the lookup below
        track_active = from_melodee_index(int8_t(context.ui.track % track_count)); // follow Melodee's active track
        hide_temporary();
        show_track_name(false);
        set_tracks();
        set_encoders(); // the Mixer and Sends pages follow the used tracks
        set_faders();
        set_pads();
    }
    if (event & ev_pattern) {
        hide_temporary();
        show_track_name(false);
        if (encoder_mode == EncoderMode::Plugin || encoder_mode == EncoderMode::Transport) set_encoders();
        set_pads();
    }
    if (event & ev_transport) {
        if (encoder_mode == EncoderMode::Transport) set_encoders();
        set_transport();
        set_metronome();
    }
    if (event & ev_metronome) {
        set_metronome();
    }
    if (event & ev_mixer) { // the temporary screen stays: a fader's or encoder's own move shows there
        if (encoder_mode == EncoderMode::Mixer || encoder_mode == EncoderMode::Sends) set_encoders();
        set_faders();
        if (pad_mode == PadMode::Daw && daw_page == DawPage::MuteSolo) set_pads(); // the pads show the tracks' mute and solo
    }
    if (event & ev_colour) {
        set_faders();
        set_pads();
    }
    if (event & ev_editor) {
        if (encoder_mode == EncoderMode::Plugin || encoder_mode == EncoderMode::Transport) set_encoders();
        set_pads();
    }
    if (plugin_page_flash) { // set_encoders() above captured the names; this pass only formats them
        plugin_page_flash = false;
        if (encoder_mode == EncoderMode::Plugin) show_plugin_encoder_page();
    }
    if (mini_track_flash) { // the pending track redraw must not erase the navigation's temporary name
        mini_track_flash = false;
        show_track_name(true);
    }
}

void LaunchkeyMk4::drum_pad(unsigned index, uint8_t velocity, bool down, uint32_t now_ms) {
    (void)now_ms;
    // DAW Drum: the sixteen pads map 1:1 to the MPC Sample's pads on the selected track - played through the
    // shell's normal MIDI-in (channel 10 is let through, midi() below); here only the display says what sounds.
    if (!down) return;
    const auto& t = context.project.tracks[context.ui.track % track_count];
    int key = pad_key(context.project, t, index);
    if (key < 0) return;
    std::string name = key_label(t, key);
    if (t.engine == EngineKind::Sampler && key >= int(sampler_first_note) && key <= int(sampler_last_key)) {
        unsigned kit = unsigned(key) - sampler_first_note;
        const auto& ref = context.project.samples[t.pads[kit % sampler_pads].sample % sample_slots];
        if (ref.used() && ref.name[0]) name = std::string(ref.name);
    }
    flash("PAD", name);
    (void)velocity;
}

void LaunchkeyMk4::daw_pad(unsigned index, uint8_t velocity, bool down, uint32_t now_ms) {
    (void)now_ms;
    auto& ui = context.ui;
    if (!down) return;
    switch (daw_page) {
    case DawPage::Patterns: // the selected track's Clip, as the MPC's pad picks it: on Launch's bar, kept in the Scene
        context.pick(ui.track, ui.pad_pattern(index));
        break;
    case DawPage::Scenes: { // launch the Scene across its tracks
        const unsigned p = ui.pad_pattern(index);
        context.launch_scene(p);
        break;
    }
    case DawPage::MuteSolo: { // the pads are the sixteen tracks: mute, or solo with Shift held
        unsigned t = index % track_count;
        const auto& mix = context.project.tracks[t].mix;
        if (shift_held) context.set_solo(t, !mix.solo);
        else context.set_mute(t, !mix.mute);
        break;
    }
    case DawPage::Steps: { // step sequencing: toggle the pad's step of the caret's bar on the selected track
        auto& p = context.pattern();
        const unsigned st = mk4::step_for_pad(edit_caret(ui, p), index, bar_steps);
        if (st >= p.steps()) break;
        step_caret_to(context, int(st)); // the represented step is the UI cursor before the edit
        context.surface(controller::ev_editor);
        const int lane = steps_lane(context.track()); // a kit: only the selected lane's note toggles, the others kept
        const bool there = lane >= 0 ? step_velocity(p, st, lane) != 0 : !p.step(st).empty();
        // One undo step per press, as the Step Edit pads have (Context::edit_pattern); a refused
        // edit (the edit gate) changes nothing.
        context.edit_pattern(ui.track, context.track().pattern, "Step pad", [&] {
            if (there) { // let it go: a kit loses only this lane's note
                if (lane >= 0) { if (clear_lane(p, st, lane)) context.sync_pattern(ui.track, context.track().pattern); }
                else context.set_step(ui.track, st, Step {});
            } else if (lane >= 0) { // a kit: the lane's own note
                if (add_lane_note(p, st, uint8_t(lane), std::max<int>(velocity, 64))) context.sync_pattern(ui.track, context.track().pattern);
                else context.notice(ui::Icon::Pattern, "Clip full");
            } else {
                Step step;
                step.notes[0] = {context.track().step_note(), std::max<uint8_t>(velocity, 64)};
                context.set_step(ui.track, st, step);
            }
        });
        set_pads(); // the edited step and caret change their LEDs now, not at the next redraw pass
        break;
    }
    default: break;
    }
}

void LaunchkeyMk4::pad(unsigned index, uint8_t velocity, bool down, uint32_t now_ms) {
    if (pad_mode == PadMode::DawDrum) { drum_pad(index, velocity, down, now_ms); return; }
    daw_pad(index, velocity, down, now_ms);
}

void LaunchkeyMk4::capture_advance(CaptureScan& scan, const CaptureEvent& e) {
    if (e.down) {
        if (scan.held[e.pad]) return; // a repeated Note On does not end the hold or start a new one
        scan.held[e.pad] = true;
        scan.quiet = false;
        return;
    }
    scan.held[e.pad] = false; // an orphan Off is a release too
    if (std::none_of(scan.held.begin(), scan.held.end(), [](bool down) { return down; })) {
        scan.quiet_since = mk4::capture_quiet_since(scan.quiet, scan.quiet_since, e.at);
        scan.quiet = true;
    }
}

void LaunchkeyMk4::button(uint8_t cc, bool down, uint32_t now_ms) {
    auto& ui = context.ui;
    switch (cc) {
    case cc_shift: // 0x3F: the shared page buttons change meaning; Mini also shows the track in hand
        shift_held = down;
        set_page_leds();
        if (mini) {
            // Overlay the current name while held; dismiss the overlay and restore the main display on release.
            if (down) show_track_name(true);
            else {
                hide_display(0x21);
                show_track_name(false);
            }
        }
        return;
    case cc_daw_mode: // 0x68: launch the current Scene
        if (down) {
            const unsigned scene = context.project.scene % pattern_count;
            context.launch_scene(scene);
            set_pads();
        }
        return;
    case cc_func: // 0x69 Func is the only pad-page cycler
        if (down && pad_mode == PadMode::Daw && daw_page_names.size() > 1) {
            daw_page = DawPage(mk4::next_page(unsigned(daw_page), unsigned(DawPage::Count)));
            flash("PAD MODE", daw_page_names[unsigned(daw_page)]);
            set_pads();
        }
        return;
    default: break;
    }
    if (cc == cc_page_up || cc == cc_page_down) { // 0x6A/0x6B: pad pages; Shift: full-sized fader pages, Mini tracks
        if (!down) return;
        int way = cc == cc_page_up ? 1 : -1;
        if (shift_held && mini) {
            update_tracks();
            int n = neighbour_track(uint8_t(ui.track % track_count), int8_t(way));
            if (n < 0) { set_tracks(); return; } // only a real configured track is selectable
            mini_track_flash = true;
            context.select_track(unsigned(n));
            set_tracks();
            show_track_name(true);
        } else if (shift_held) {
            if (!mk4::page_available(fader_page, fader_pages, way)) { set_page_leds(); return; }
            fader_page = uint8_t(int(fader_page) + way); // eight tracks to a page; the ninth fader stays master
            set_faders();
        } else if (pad_mode == PadMode::Daw) {
            if (daw_page == DawPage::Steps) { // the Clip's bars, from the current caret rather than the last redraw
                auto& p = context.pattern();
                const unsigned pages = std::max(1u, (p.steps() + bar_steps - 1) / bar_steps);
                const unsigned caret_page = edit_caret(ui, p) / bar_steps;
                const int target = mk4::step_page_target(caret_page, pages, way);
                if (target < 0) { set_page_leds(); return; }
                step_caret_to(context, target * int(bar_steps));
                context.surface(controller::ev_editor);
            } else if (daw_page == DawPage::Patterns || daw_page == DawPage::Scenes) { // the Clip/Scene bank of 16
                const unsigned page = ui.pattern_bank % pattern_banks;
                if (!mk4::page_available(page, pattern_banks, way)) { set_page_leds(); return; }
                ui.pattern_bank = uint8_t(int(page) + way);
            }
            set_pads();
        }
        return;
    }

    if (cc == cc_enc_page_up || cc == cc_enc_page_down) { // 0x33/0x34: the encoders' pages
        if (down) {
            const int way = cc == cc_enc_page_up ? 1 : -1;
            if (!mk4::page_available(encoder_page, encoder_pages, way)) { set_encoder_buttons(); return; }
            const int page = int(encoder_page) + way;
            encoder_page = uint16_t(page);
            if (encoder_mode == EncoderMode::Plugin) { // coalesce the redraw; the output pass still uses the rack
                plugin_page_flash = true;
                pending_events |= ev_editor;
            } else set_encoders();
        }
        return;
    }

    if (!down) return; // the transport and the page buttons act on the press, not the release (else Play would stop at once)
    switch (cc) { // the transport and the page buttons
    case cc_play: if (!context.host.playing()) context.play_continue(); else context.stop(); break; // a toggle
    case cc_stop:
        if (context.host.playing())
            context.stop();
        else {
            // Stop while stopped returns to the start and disarms recording; tell transport
            // listeners as well as the engine so Play/continue and the LEDs see the same state.
            ui.locate = 0;
            ui.rec_armed = false;
            Command cmd {Command::Type::Locate};
            cmd.position = 0;
            context.send(cmd);
            context.surface(controller::ev_transport);
        }
        break;
    case cc_rec:
        context.seq_record();
        break;
    case cc_loop: // 0x76: the Loop button - the edit loop on/off (the MPC's own Loop job)
        if (!edit_loop_tap(context)) flash("LOOP", "Open Roll first"); // no note editor open
        break;
    case cc_metronome:
        if (mini) break; // no physical metronome button on the Mini
        // the click on/off; the full-sized LED follows the beat while on
        context.set_click(ui.settings.click ? 0 : 1);
        break;
    case cc_track_left: case cc_track_right: {
        if (mini) break; // Mini track navigation is Shift + 0x6A/0x6B only
        update_tracks();
        const int n = neighbour_track(uint8_t(ui.track % track_count), cc == cc_track_left ? -1 : 1);
        if (n < 0) break; // no configured track that way
        context.select_track(unsigned(n));
        show_track_name(false);
        break;
    }
    case cc_fader_button_first + 0:
    case cc_fader_button_first + 1:
    case cc_fader_button_first + 2:
    case cc_fader_button_first + 3:
    case cc_fader_button_first + 4:
    case cc_fader_button_first + 5:
    case cc_fader_button_first + 6:
    case cc_fader_button_first + 7:
    case cc_fader_mode_button: {
        if (cc == cc_fader_mode_button) { // 0x2D: the fader buttons' mode - arm, mute, solo, select
            fader_button_mode = FaderButtonMode((unsigned(fader_button_mode) + 1) % (unsigned(FaderButtonMode::Select) + 1));
            set_fader_buttons();
            break;
        }
        if (shift_held) { // Shift + 0x25 Volume, Shift + 0x26 Pan for the faders
            if (cc == cc_fader_button_first) fader_mode = FaderMode::Volume;
            else if (cc == cc_fader_button_first + 1) fader_mode = FaderMode::Pan;
            else break;
            flash("FADERS", fader_mode == FaderMode::Volume ? "VOLUME" : "PAN");
            set_faders();
            break;
        }
        int8_t track_index = int8_t(fader_track_of(fader_page, unsigned(cc - cc_fader_button_first)));
        int8_t melodee_track = to_melodee_index(track_index);
        if (melodee_track < 0) break; // no such track configured in Melodee
        switch (fader_button_mode) {
        case FaderButtonMode::Mute: context.set_mute(melodee_track, !context.project.tracks[melodee_track].mix.mute); break;
        case FaderButtonMode::Solo: context.set_solo(melodee_track, !context.project.tracks[melodee_track].mix.solo); break;
        case FaderButtonMode::Arm: // Seq Record's arm is the selected track's: another track takes it over, or arms
            if (unsigned(melodee_track) != ui.track % track_count) {
                context.select_track(unsigned(melodee_track));
                if (ui.rec_armed || ui.recording) break;
            }
            context.seq_record();
            break;
        case FaderButtonMode::Select: context.select_track(melodee_track); break;
        default: break;
        }
        break;
    }
    case cc_undo:
        if (shift_held)
            context.redo();
        else
            context.undo();
        break;
    case cc_quantize: // 0x4B: Settings' Rec quantize on/off
        ui.settings.rec_quantize = !ui.settings.rec_quantize;
        context.notice(ui::Icon::Check, ui.settings.rec_quantize ? "Quantize on" : "Quantize off");
        set_button_led(cc_quantize, ui.settings.rec_quantize ? white : off);
        // Coalesce the settings write like the panel's controls; serializing and saving here
        // would do file work on the MIDI input thread.
        context.settings_save_at = std::max<uint32_t>(now_ms, 1) + 1000;
        break;
    case cc_capture: { // 0x4A: send the buffered pad notes to the DAW (the selected track), with their timing
        if (capture_count == 0) { flash("CAPTURE", "nothing buffered"); break; }
        end_replay_notes();
        // Start after the last silent gap longer than one bar. A held note is not
        // silence, and a trim always begins at a Note On, never an orphaned Note Off.
        unsigned first = 0;
        const uint32_t gap_limit = capture_gap_limit(context);
        auto scan = capture_boundary; // includes notes held before the oldest retained event
        for (unsigned i = 0; i < capture_count; ++i) {
            const auto& e = capture[i];
            const bool new_note = e.down && !scan.held[e.pad];
            if (new_note && scan.quiet && uint32_t(e.at - scan.quiet_since) > gap_limit) first = i;
            capture_advance(scan, e);
        }
        const unsigned count = unsigned(capture_count) - first;
        std::copy_n(capture.begin() + first, count, replay.begin());
        replay_count = uint16_t(count);
        replay_head = 0;
        capture_count = 0; // the next take starts fresh
        capture_boundary = {}; // a pad still held now is already sounding at the next buffer's boundary
        for (unsigned pad = 0; pad < capture_hold.size(); ++pad)
            capture_boundary.held[pad] = capture_hold[pad] == CaptureHold::Note;
        replay_first_at = replay[0].at;
        replay_start = now_ms;
        replay_panics = context.midi_panics; // a panic during the take stops it (replay_capture)
        unsigned notes = 0; // a tap is a press and a release, not two notes
        for (unsigned i = 0; i < replay_count; ++i) if (replay[i].down) ++notes;
        char text[32];
        std::snprintf(text, sizeof text, "%u notes to the DAW", notes);
        flash("CAPTURE", text);
        set_button_led(cc_capture, white, LedMode::Pulsing);
        break;
    }
    default:
        break;
    }
}

void LaunchkeyMk4::show_plugin_encoder_page() {
    if (!plugin_page_names_valid || !encoder_pages) return;
    char page[16];
    std::snprintf(page, sizeof page, "%u/%u", unsigned(encoder_page) + 1, unsigned(encoder_pages));
    show_temporary_text(plugin_page_first, plugin_page_last, page);
}

// The plug-in encoders' value texts a turn or a redraw left stale, from the shared list (output pass only:
// the rack's text call takes its lock and builds a string).
void LaunchkeyMk4::show_plugin_values() {
    const auto& p = plugin_params();
    if (encoder_mode == EncoderMode::Plugin && context.plugins)
        for (unsigned encoder = 0; encoder < 8; ++encoder) {
            const unsigned shown = encoder_page * 8 + encoder;
            if (value_dirty >> encoder & 1 && shown < p.count()) {
                values_drawn[encoder] = p.values[shown];
                set_display_text(encoder_first + encoder, 2, context.plugins->parameter_text(p.entry, shown, p.values[shown] / float(plugin_param_max)));
            }
        }
    value_dirty = 0;
}

uint32_t LaunchkeyMk4::launch_state() const {
    const unsigned t = context.ui.track % track_count;
    return (context.host.launches_waiting() & 0xffffu) << 16 | (context.host.playing() ? 0x100u : 0u) | context.host.pattern_of(t) % pattern_count;
}

void LaunchkeyMk4::poll_cache() {
    // Rack::output calls this on the MIDI thread's output pass. A launch lands on the audio side
    // with no surface event: the Clip and Scene pads redraw when it does.
    if (pad_mode == PadMode::Daw && (daw_page == DawPage::Patterns || daw_page == DawPage::Scenes)) {
        const uint32_t now = launch_state();
        if (now != launch_drawn) { launch_drawn = now; set_pads(); }
    }
    const auto& p = plugin_params();
    if (p.serial != params_drawn) { // the shared plug-in list changed: the encoders redraw
        params_drawn = p.serial;
        pending_events |= ev_editor;
    } else if (encoder_mode == EncoderMode::Plugin) { // a value moved elsewhere (the MPC, automation): its text
        const int8_t melodee_track = to_melodee_index(track_active);
        if (melodee_track >= 0 && unsigned(melodee_track) == p.track)
            for (unsigned encoder = 0; encoder < 8; ++encoder) {
                const unsigned shown = encoder_page * 8 + encoder;
                if (shown < p.count() && !p.names[shown].empty() && p.values[shown] != values_drawn[encoder]) value_dirty |= uint8_t(1u << encoder);
            }
    }
}

void LaunchkeyMk4::encoder(unsigned index, int delta, uint32_t now_ms) {
    if (!delta || index >= 8) return;
    auto& ui = context.ui;

    switch (encoder_mode) {
    case EncoderMode::Plugin: // the value text follows in output(), off this input path
        if (turn_plugin_param(unsigned(encoder_page) * 8 + index, delta)) value_dirty |= uint8_t(1u << index);
        break;
    case EncoderMode::Mixer: { // pages: track bank volume, then its pan, then the next bank's (set_encoders' layout)
        bool volume_page = encoder_page % 2 == 0;
        int encoder_track = int(encoder_page / 2) * 8 + int(index) - 1;
        int8_t melodee_track = to_melodee_index(int8_t(encoder_track));

        if (encoder_track == -1) { // the master encoder: the shell's main volume, not a track strip
            if (volume_page) {
                // The panel may have moved main volume since the last redraw.
                master_level = uint8_t(std::clamp(int(context.ui.settings.main_volume) + delta, 0, 127));
                if (context.set_main_volume) context.set_main_volume(master_level, now_ms);
                set_display_text(encoder_first + index, 0, "MASTER");
                set_display_text(encoder_first + index, 1, "VOLUME");
                char text[8];
                std::snprintf(text, sizeof text, "%u", unsigned(master_level));
                set_display_text(encoder_first + index, 2, text);
            }
        }
        else if (melodee_track >= 0 && unsigned(melodee_track) < track_count) {
            const auto& mix = context.project.tracks[melodee_track].mix;
            if (volume_page) { // volume
                context.set_track_mix(unsigned(melodee_track), Binding::Kind::Level, 0, mix.level + delta);
                char text[8];
                std::snprintf(text, sizeof text, "%u", unsigned(mix.level));
                set_display_text(encoder_first + index, 2, text);
            } else { // pan
                context.set_track_mix(unsigned(melodee_track), Binding::Kind::Pan, 0, mix.pan + delta);
                char text[8];
                if (mix.pan == 0) std::snprintf(text, sizeof text, "C");
                else std::snprintf(text, sizeof text, "%c%d", mix.pan < 0 ? 'L' : 'R', mix.pan < 0 ? -int(mix.pan) : int(mix.pan));
                set_display_text(encoder_first + index, 2, text);
            }
        }
        break;
    }
    case EncoderMode::Sends: { // page = the track bank and the bus A-D, the encoders the tracks' send into it
        unsigned bus = encoder_page % 4;
        int8_t melodee_track = to_melodee_index(int8_t(encoder_page / 4 * 8 + index));
        if (melodee_track < 0) break;
        const auto& mix = context.project.tracks[melodee_track].mix;
        context.set_track_mix(unsigned(melodee_track), Binding::Kind::Send, bus, mix.sends[bus] + delta * 2);
        char name[32], text[8];
        track_name_of(melodee_track, name, sizeof name);
        set_display_text(encoder_first + index, 0, name);
        std::snprintf(text, sizeof text, "%u%%", unsigned(mix.sends[bus]));
        set_display_text(encoder_first + index, 2, text);
        break;
    }
    case EncoderMode::Transport: { // playhead/cursor, row, loop start, loop length
        const auto& p = context.pattern();
        const uint32_t length = std::max<uint32_t>(p.length, 1);
        // One detent, one step: the MK4 firmware accelerates held turns (|delta| > 1) and the panel
        // wheel applies only the sign too (roll_step, roll_pitch) - the raw delta would skim over stops.
        const int way = delta > 0 ? 1 : -1;
        switch (index) {
        case 0:
            // The playhead, or the editor's cursor when one is in view and stopped: ui.locate is drawn
            // only on Patterns, so writing it on Roll / Step Edit moved nothing visible. While playing,
            // locate() bases on the live transport tick and sends the Locate command on every page.
            if (!context.host.playing() && ui.page == PageId::Roll)
                roll_step(p, ui, way, roll_lane(context.track()));
            else if (!context.host.playing() && ui.page == PageId::StepEdit)
                entry_move(context, way);
            else
                context.locate(way, p.q());
            break;
        case 1: // the row in view: the Roll's key cursor, as the MPC's own row movement
            if (ui.page != PageId::Roll) return;
            roll_pitch(p, ui, way, roll_lane(context.track()));
            break;
        case 2:
            ui.edit_loop_from = uint32_t(std::clamp<int64_t>(int64_t(ui.edit_loop_from) + int64_t(way) * p.q(), 0, int64_t(length) - 1));
            normalize_edit_loop(ui, p);
            if (ui.edit_loop) { // the playing loop follows the turn, as edit_loop_tap's command
                Command cmd {Command::Type::EditLoop, ui.track, 0, uint16_t(ui.edit_loop_ticks & 0xffff), int16_t(uint16_t(ui.edit_loop_ticks >> 16))};
                cmd.position = ui.edit_loop_from;
                context.send(cmd);
            }
            break;
        case 3:
            ui.edit_loop_ticks = uint32_t(std::clamp<int64_t>(int64_t(ui.edit_loop_ticks) + int64_t(way) * p.q(), 0, int64_t(length)));
            normalize_edit_loop(ui, p);
            if (ui.edit_loop) {
                Command cmd {Command::Type::EditLoop, ui.track, 0, uint16_t(ui.edit_loop_ticks & 0xffff), int16_t(uint16_t(ui.edit_loop_ticks >> 16))};
                cmd.position = ui.edit_loop_from;
                context.send(cmd);
            }
            break;
        default: return;
        }
        // The same formatter is used by set_encoders(), so the ev_editor redraw is idempotent.
        set_transport_encoder(index);
        context.surface(controller::ev_editor); // the cursor or playhead moved: refresh page and labels
        break;
    }
    default: break;
    }
}

void LaunchkeyMk4::fader(unsigned index, uint8_t value, uint32_t now_ms) {
    int fti = fader_track_of(fader_page, index);
    if (fti >= 0) { // a track fader: volume, or pan in Pan mode
        int8_t melodee_track = to_melodee_index(int8_t(fti)); // as set_faders shows it
        if (melodee_track < 0) return; // no such track configured in Melodee
        unsigned ft = unsigned(melodee_track);
        const auto& mix = context.project.tracks[ft].mix;
        if (fader_mode == FaderMode::Pan) {
            context.set_track_mix(ft, Binding::Kind::Pan, 0, int(value) - 64);
            char name[32], text[24]; // the motion path builds its display text on the stack
            track_name_of(ft, name, sizeof name);
            if (mix.pan == 0) std::snprintf(text, sizeof text, "Pan  C");
            else std::snprintf(text, sizeof text, "Pan  %c%d", mix.pan < 0 ? 'L' : 'R', mix.pan < 0 ? -int(mix.pan) : int(mix.pan));
            flash(name, text);
        } else {
            context.set_track_mix(ft, Binding::Kind::Level, 0, value);
            char name[32], text[24];
            track_name_of(ft, name, sizeof name);
            std::snprintf(text, sizeof text, "Volume  %u", unsigned(mix.level));
            flash(name, text);
        }
    } else if (fti == -1) { // the dedicated ninth fader: main volume in every fader mode
        master_level = value; // the master encoder (Mixer mode) starts from the fader's latest position
        if (context.set_main_volume) context.set_main_volume(value, now_ms);
        char text[8];
        std::snprintf(text, sizeof text, "%u", unsigned(value));
        set_display_text(fader_first + index, 0, "Master");
        set_display_text(fader_first + index, 1, "Volume");
        set_display_text(fader_first + index, 2, text);
        show_display(fader_first + index);
    } // else -2: an out-of-range fader: no track to move
}

// Device mode reports on channel 7. Custom modes leave Melodee's layout unchanged.
void LaunchkeyMk4::mode_report(uint8_t cc, uint8_t value) {
    custom = mk4::custom_surfaces(custom, cc, value); // a Custom mode: the surface is the user's (user_controls())
    if (cc == cc_pad_mode) {
        PadMode was = pad_mode;
        if (value == 0x02) pad_mode = PadMode::Daw;
        else if (value == 0x0F || value == 0x01) pad_mode = PadMode::DawDrum; // DAW Drum, or Drum (pads 1:1)
        else return; // chord/arp/custom modes: not ours, keep the current layout
        if (pad_mode != was) {
            flash("PADS", pad_mode == PadMode::Daw ? "DAW PADS" : "DRUMS");
            set_pads();
        }
    }
    else if (cc == cc_encoder_mode) {
        EncoderMode was = encoder_mode;
        if (value == 1) encoder_mode = EncoderMode::Mixer;
        else if (value == 2) encoder_mode = EncoderMode::Plugin;
        else if (value == 4) encoder_mode = EncoderMode::Sends;
        else if (value == 5) encoder_mode = EncoderMode::Transport;
        else return; // custom modes: keep the current one
        if (encoder_mode != was) {
            encoder_page = 0;
            set_encoders(); // the mode's own field texts say what the encoders hold; no temporary banner
        }
    }
    else if (cc == cc_fader_mode) {
        // Pan remains available through Shift + the fader buttons.
        if (value == 0x01 && fader_mode != FaderMode::Volume) {
            fader_mode = FaderMode::Volume;
            set_faders();
        }
    }
    else
        return;
}

// CAPTURE replays buffered DAW Drum notes into the selected track after the last silent gap over one bar.
void LaunchkeyMk4::capture_pad(unsigned pad, bool down, uint8_t velocity, uint32_t now_ms, bool buffer) {
    pad_down[pad] = down;
    if (!down && replay_key[pad] >= 0) { // a replayed note still open: the physical release ends it
        context.midi_key(replay_track[pad], replay_key[pad], 0, false); // (the take may hold no Note Off for it)
        replay_key[pad] = -1;
    }
    auto& hold = capture_hold[pad];
    if (down) {
        if (buffer) hold = CaptureHold::Note;
        else { // a command press is not captured, but must not erase an earlier captured hold
            if (hold != CaptureHold::Note) hold = CaptureHold::Command;
            return;
        }
    } else { // the press's origin, not the mode at release, decides whether its Off is captured
        const CaptureHold was = hold;
        hold = CaptureHold::None;
        if (was == CaptureHold::Command || (was == CaptureHold::None && !buffer)) return;
    }
    if (capture_count == capture.size()) { // full: drop the oldest half, keep the recent playing
        for (unsigned i = 0; i < capture.size() / 2; ++i)
            capture_advance(capture_boundary, capture[i]); // the new boundary follows the dropped prefix
        std::move(capture.begin() + capture.size() / 2, capture.end(), capture.begin());
        capture_count = uint16_t(capture.size() / 2);
    }
    capture[capture_count++] = CaptureEvent {uint8_t(pad), velocity, down, now_ms};
}

void LaunchkeyMk4::replay_capture(uint32_t now_ms) {
    if (!replay_count) return;
    if (context.midi_panics != replay_panics) {
        // A panic since the take started - from the shell or the MIDI Config row alike: the panic
        // released the held notes, so the take stops here and sends no later Note On. Clearing the
        // open keys without Note Offs: the panic already ended them.
        replay_head = replay_count = 0;
        for (auto& k : replay_key) k = -1;
        set_button_led(cc_capture, off);
        return;
    }
    while (replay_head < replay_count) {
        const CaptureEvent& e = replay[replay_head];
        if (now_ms - replay_start < e.at - replay_first_at) break; // not due yet
        if (e.down) { // a Note On: on the track selected now, remembered for its Note Off
            const unsigned t = context.ui.track % track_count;
            const auto& tr = context.project.tracks[t];
            const int key = note_key(tr, int(drum_first_note + e.pad), context.midi_every_key(tr)); // the key MIDI-in played
            if (key >= 0) {
                if (replay_key[e.pad] >= 0) context.midi_key(replay_track[e.pad], replay_key[e.pad], 0, false); // the pad's open note first
                context.midi_key(t, key, e.velocity, true);
                replay_key[e.pad] = key;          // its Note Off goes to the same track and key,
                replay_track[e.pad] = uint8_t(t); // even after a track change
            }
        } else if (replay_key[e.pad] >= 0) { // a Note Off: the pair its Note On went out on
            context.midi_key(replay_track[e.pad], replay_key[e.pad], 0, false);
            replay_key[e.pad] = -1;
        }
        ++replay_head;
    }
    if (replay_head >= replay_count) { // the take is sent
        replay_head = replay_count = 0;
        set_button_led(cc_capture, off);
        // A still-open note whose pad is no longer held ends here; a held pad keeps sounding
        // until its physical release (capture_pad above) - CAPTURE's sustain follows the hold.
        for (unsigned pad = 0; pad < replay_key.size(); ++pad)
            if (replay_key[pad] >= 0 && !pad_down[pad]) {
                context.midi_key(replay_track[pad], replay_key[pad], 0, false);
                replay_key[pad] = -1;
            }
    }
}

// End open replay notes on panic, loss or detach; no later Note Off will arrive.
void LaunchkeyMk4::end_replay_notes() {
    for (unsigned pad = 0; pad < replay_key.size(); ++pad)
        if (replay_key[pad] >= 0) {
            context.midi_key(replay_track[pad], replay_key[pad], 0, false);
            replay_key[pad] = -1;
        }
    replay_head = replay_count = 0;
    set_button_led(cc_capture, off);
}

void LaunchkeyMk4::output(MidiOutput& out, uint32_t now_ms) {
    if (value_dirty) show_plugin_values();
    update_metronome();
    Controller::output(out, now_ms);
    replay_capture(now_ms);
    if (context.ui.edit_loop != loop_led_on) { // follow the MPC's edit-loop state
        loop_led_on = context.ui.edit_loop;
        set_button_led(cc_loop, loop_led_on ? white : off);
    }
}

bool LaunchkeyMk4::midi(const MidiPacket& packet, uint32_t now_ms) {
    // The claimed DAW port owns SysEx and system-common traffic too. Realtime (0xF8+)
    // remains eligible for the normal MIDI clock; everything below it must not leak into MIDI-in.
    if (packet.size && packet.bytes[0] >= 0xF0 && packet.bytes[0] < 0xF8) return true;
    uint8_t status, channel, a, b;
    if (!parse_midi(packet, status, channel, a, b))
        return false;

    switch (mk4::daw_input(status, channel, a)) {
    case mk4::DawInput::Drum: { // shown and buffered here, then to the shell's normal MIDI-in
        const unsigned index = unsigned(a - drum_first_note);
        const bool down = status == 0x90 && b > 0;
        drum_pad(index, down ? b : 0, down, now_ms);
        capture_pad(index, down, down ? b : 0, now_ms);
        return false;
    }
    case mk4::DawInput::MidiIn: return false;
    case mk4::DawInput::Pad: {
        const int index = pad_index_of(int(a));
        if (index >= 0) {
            const bool down = status == 0x90 && b > 0;
            // Pattern, mute and step pads are commands, not performed notes. A Drum press
            // keeps its release after a mode change; command-only pairs stay out of CAPTURE.
            capture_pad(unsigned(index), down, down ? b : 0, now_ms, pad_mode == PadMode::DawDrum);
            pad(unsigned(index), status == 0x90 ? b : 0, down, now_ms);
        }
        return true;
    }
    case mk4::DawInput::ModeReport: mode_report(a, b); return true;
    case mk4::DawInput::Encoder: { // relative around 0x40
        const int delta = int(b) - 0x40;
        if (delta) encoder(unsigned(a - cc_encoder_first), delta, now_ms);
        return true;
    }
    case mk4::DawInput::Fader: fader(unsigned(a - fader_first), b, now_ms); return true;
    case mk4::DawInput::Button: button(a, b > 0, now_ms); return true;
    case mk4::DawInput::Swallowed: return true;
    case mk4::DawInput::Channel1Cc: break;
    }
    // Some firmwares send the buttons on channel 1.
    switch (a) {
        // the buttons
        case cc_shift:
        case cc_play: case cc_stop: case cc_rec: case cc_loop:
        case cc_metronome: case cc_undo: case cc_capture: case cc_quantize:
        case cc_track_left: case cc_track_right: case cc_daw_mode: case cc_func:
        case cc_page_up: case cc_page_down:
        case cc_enc_page_up: case cc_enc_page_down:
        case cc_fader_button_first + 0: case cc_fader_button_first + 1: case cc_fader_button_first + 2:
        case cc_fader_button_first + 3: case cc_fader_button_first + 4: case cc_fader_button_first + 5:
        case cc_fader_button_first + 6: case cc_fader_button_first + 7:
        case cc_fader_mode_button: // 0x2D: the fader buttons' mode
            button(a, b > 0, now_ms);
            return true;
        default:
            return true; // unknown CCs on the DAW port: swallowed
    }
}

} // namespace controller
} // namespace melodee
