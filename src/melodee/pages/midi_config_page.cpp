// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// MIDI CONFIG (Shift + Pad 8, parity phase 9), the MPC's rows: the wheel runs
// down them, K1 sets the one under the cursor (its card), Minus / Plus step
// it. MIDI Port
// (External jacks or USB), In channel (All or 1-16: what plays the selected
// track), Out channel, Melodee's Track Channel (the selected track's own:
// notes on it play that track wherever you are, and its notes go out on it),
// Track MIDI In (where that channel is heard: Any port, External, USB), Pad MIDI In, Scale on white keys (on the
// Scale and Chords layouts a keyboard's white keys play the scale, shell/scale_keys.h), Pad MIDI Out (Never, Always,
// Empty), Sync In and Out (Off, MIDI Clock, MTC), Thru, Receive Program Change (Off, Sequence, Plug-in), the Remote
// rows (a channel, the CCs that select a track, launch a pattern or a scene by their value, and the preset knob with
// how it sends; Push on a CC row learns it from the control moved), CV/Sync Out with
// its Base and Division (pulses a quarter: base x division), the takeover modes (Settings > KNOBS has them too),
// Controller (which external MIDI controller drives Melodee: Auto, None, a registered one, or Generic,
// docs/CONTROLLERS.md), Map param (Push: MIDI-learn the plug-in parameter in hand on the selected track's plug-in page
// to the next control motion on the attached controller; Push again when one is mapped: unmap it), MIDI Panic (Push:
// every note off, everywhere) and Reset Factory Settings (Settings > SYSTEM's). B1 goes back. The pads play, so what
// they send can be tried; IN and OUT in the header light as MIDI passes.
#include "melodee/pages/common.h"
#include "melodee/ui/widgets.h"
#include "melodee/pages/pages.h"
#include "melodee/shell/midi_config_rows.h"
#include "melodee/shell/program_in.h" // learn_ms
#include "melodee/shell/ask.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/controller/controller.h"
#include <algorithm>

namespace melodee {
namespace {
using namespace ui;

constexpr unsigned shown_rows = list_rows; // Settings' rows: the same height and type

void draw(Paint& p, const Snapshot& s) {
    auto c = colour_of(s);
    Header h = header_of(s);
    h.left.push_back(pill("MIDI CONFIG"));
    bool in = s.ui.midi_in_at && s.now - s.ui.midi_in_at < 150, out = s.ui.midi_out_at && s.now - s.ui.midi_out_at < 150;
    h.right.push_back(pill("IN", in ? colour::text : colour::dim));
    h.right.push_back(pill("OUT", out ? colour::text : colour::dim));
    h.right.push_back(tag_of(s, s.ui.track));
    if (s.ui.mappings_open) h.left.push_back(pill("MAPPINGS"));
    frame(p, s, {{"BACK", "", ""}, -1, c, {KeyIcon::Back, KeyIcon::None, KeyIcon::None}}, h);

    constexpr float rh = list_row_h + list_row_gap;
    if (s.ui.mappings_open) { // Mappings: one row each, then Clear all; the current one whole beneath
        constexpr unsigned rows = shown_rows - 2;
        MappingRows slots {};
        const unsigned count = midi_mapping_rows(s.mappings.get(), s.ui.settings, slots), at = s.ui.mappings_row % count;
        const unsigned first = at < rows / 2 || count <= rows ? 0 : std::min(at - rows / 2 + 1, count - rows);
        float x = zone::pad, w = zone::width - 2 * zone::pad, y = zone::picture_y + 1;
        if (slots[at] >= 0) { // its control and device, plug-in and parameter, a line each
            const auto& m = *midi_mapping_at(s.mappings.get(), s.ui.settings, slots[at]);
            const std::string lines[3] {m.label() + " \xc2\xb7 " + (m.device[0] ? m.device : "any device"), m.plugin, m.param};
            auto style = plain(colour::mid, type::small);
            for (unsigned k = 0; k < 3; ++k) {
                const auto text = juce::String::fromUTF8(lines[k].c_str());
                p.text(text, x + 4, y + rows * rh + 2 + k * 15.0f, w - 8, 15, p.fit(text, style, w - 8, type::floor));
            }
        }
        for (unsigned n = first; n < first + rows && n < count; ++n, y += rh) {
            ListRow r;
            r.current = n == at; r.accent = c;
            if (slots[n] < 0) { r.name = "Clear all"; r.icon = Icon::Trash; }
            else {
                const auto* m = midi_mapping_at(s.mappings.get(), s.ui.settings, slots[n]);
                r.name = juce::String::fromUTF8(midi_mapping_text(*m, slots[n] < int(controller::mappings_capacity)).c_str());
                r.dim = s.ui.mappings_absent >> slots[n] & 1; // it acts on nothing now
            }
            list_row(p, x, y, w, r);
        }
        return;
    }
    const unsigned cursor = midi_shown_index(s.ui.midi_cursor % MidiRows); // places in the list, not rows
    unsigned first = cursor < shown_rows / 2 ? 0 : std::min(cursor - shown_rows / 2 + 1, midi_rows_shown - shown_rows);
    float x = zone::pad, w = zone::width - 2 * zone::pad - 6, y = zone::picture_y + 1;
    const auto& track = s.track();
    for (unsigned n = first; n < first + shown_rows && n < midi_rows_shown; ++n, y += rh) {
        const unsigned row = midi_shown_row(n);
        ListRow r;
        r.current = n == cursor; r.accent = c;
        r.name = midi_row_name(row);
        juce::String value = midi_row_value(s.ui.settings, track, row);
        if (row == TrackChannelRow || row == TrackInRow) value = "T" + juce::String(s.ui.track + 1) + "  " + value;
        if (row == CvDivisionRow && s.ui.settings.midi.cv_out) value += "  (" + juce::String(s.ui.settings.midi.cv_ppqn()) + " PPQN)";
        if (row == PanicRow || row == MapRow || row == MappingsRow) value = r.current ? "PUSH" : "";
        if (row == MapRow && s.ui.ctrl_learn_until && s.now < s.ui.ctrl_learn_until) value = "Learning";
        if (midi_row_learns(row) && s.ui.midi_learn_until && s.now < s.ui.midi_learn_until && s.ui.midi_learn_row == row) value = "Learning";
        r.value = value;
        list_row(p, x, y, w, r);
    }
    // Where the rows in view sit in the list.
    float bar_x = zone::width - zone::pad - 3, top = zone::picture_y + 1, height = shown_rows * rh - 2;
    p.fill(bar_x, top, 2, height, colour::quiet, 1);
    p.fill(bar_x, top + height * first / midi_rows_shown, 2, height * shown_rows / midi_rows_shown, colour::mid, 1);
}

// Which mappings act on nothing now (a global one: not on the selected track), for the list's dim rows.
void find_absent(Context& c) {
    c.ui.mappings_absent = 0;
    for (unsigned slot = 0; slot < 2 * controller::mappings_capacity && slot < 64; ++slot) {
        const auto* m = midi_mapping_at(&c.mappings, c.ui.settings, int(slot));
        if (PluginParamTarget found; !m->empty() && !c.mapped_target(*m, slot < controller::mappings_capacity, found))
            c.ui.mappings_absent |= uint64_t(1) << slot;
    }
}

void wheel(Context& c, int delta) {
    if (c.ui.mappings_open) {
        MappingRows slots {};
        const int count = int(midi_mapping_rows(&c.mappings, c.ui.settings, slots));
        c.ui.mappings_row = uint8_t(std::clamp(int(c.ui.mappings_row % count) + delta, 0, count - 1));
        find_absent(c);
        return;
    }
    const int n = std::clamp(int(midi_shown_index(c.ui.midi_cursor % MidiRows)) + delta, 0, int(midi_rows_shown) - 1);
    c.ui.midi_cursor = uint8_t(midi_shown_row(unsigned(n)));
}
void push(Context& c) { // MIDI Panic, Map param, Mappings, and Learn on the Remote CC rows; the others are K1's
    if (c.ui.mappings_open) { // Erase + Push: the mapping in hand goes; Shift + Push: project <-> global; Push on Clear all asks
        MappingRows slots {};
        const unsigned count = midi_mapping_rows(&c.mappings, c.ui.settings, slots), at = c.ui.mappings_row % count;
        if (slots[at] < 0) { if (count > 1) ask(c, UiState::Ask::ClearMappings, 0); return; }
        if (c.ui.shift) {
            c.ui.shift_used = true;
            c.switch_mapping_level(slots[at]);
            find_absent(c);
            return;
        }
        if (!c.ui.erase) { c.notice(ui::Icon::Trash, "Erase + Push"); return; }
        c.ui.erase_used = true;
        const std::string param = midi_mapping_at(&c.mappings, c.ui.settings, slots[at])->param;
        c.remove_mapping(slots[at]);
        c.notice(ui::Icon::Check, "Unmapped " + param);
        return;
    }
    if (c.ui.midi_cursor == MappingsRow) { c.ui.mappings_open = true; c.ui.mappings_row = 0; find_absent(c); return; }
    if (c.ui.midi_cursor == PanicRow) c.midi_panic();
    else if (c.ui.midi_cursor == MapRow) {
        std::string plugin;
        PluginParamTarget param;
        if (!c.plugin_param_in_hand(plugin, param)) { c.notice(ui::Icon::Ban, "No parameter"); return; }
        if (param.id.size() >= controller::mapping_id_cap) { c.notice(ui::Icon::Ban, "Id too long"); return; }
        // Push again when the parameter is mapped already: unmap it (its project mapping first, else a global one).
        if (c.unmap_param(plugin, param)) {
            c.ui.ctrl_learn_until = 0;
            if (c.controller_learn_cancel) c.controller_learn_cancel(); // no motion maps the old target now
            c.notice(ui::Icon::Check, "Unmapped " + param.name);
            return;
        }
        if (c.controller_learn && c.controller_learn(plugin, param)) {
            c.ui.ctrl_learn_until = c.now + learn_ms;
            c.notice(ui::Icon::Knob, "Learning " + param.name);
        } else c.notice(ui::Icon::Ban, "No controller");
    }
    else if (midi_row_learns(c.ui.midi_cursor)) c.midi_learn(c.ui.midi_cursor);
}
void nudge(Context& c, int way) { if (c.ui.midi_cursor < MapRow && !c.ui.mappings_open) c.change_midi(c.ui.midi_cursor, way); }
void soft(Context& c, int key) {
    if (key == 0 && c.ui.mappings_open) c.ui.mappings_open = false; // BACK: MIDI Config's rows
    else if (key == 0) c.back();
}
} // namespace

const PageSpec midi_config_page {draw, play_pad, wheel, push, soft, nudge};

} // namespace melodee
