// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/step_edit.h"
#include "melodee/engine/engine_host.h"
#include "melodee/model/scales.h"
#include "melodee/shell/context.h"
#include "melodee/shell/roll.h"
#include "melodee/shell/bindings.h"
#include "melodee/shell/step_lane.h"
#include "melodee/shell/step_sounds.h"
#include "melodee/shell/undo_scope.h"
#include "melodee/shell/pattern_name.h"
#include <string>
#include <algorithm>

namespace melodee {
namespace {
// The step under the cursor, inside the pattern.
unsigned cursor_step(const Pattern& pattern, const UiState& ui) {
    return unsigned(std::max<int>(ui.step_cursor, 0)) % pattern.steps();
}

// The cursor onto `tick`, selecting the event of `key` there (Steps and Roll follow the same cursor).
void follow(Context& c, uint32_t tick, int key) {
    auto& pattern = c.pattern();
    unsigned step = tick / pattern.q();
    c.ui.step_cursor = int16_t(std::min<unsigned>(step, 0x7fff));
    c.ui.steps_bar = uint8_t(std::min<unsigned>(step / bar_steps, 255));
    c.ui.roll_at = int32_t(tick); // Roll's cursor on the note's own tick
    auto in = step_events(pattern, step);
    c.ui.step_event = 0;
    for (unsigned n = 0; n < in.count; ++n) {
        const auto& e = pattern.events[in.first + n];
        if (e.tick == tick && e.key == key) { c.ui.step_event = uint8_t(std::min(n, 255u)); break; }
    }
}
} // namespace

bool key_is_pad(const Track& t, int key) {
    if (t.engine == EngineKind::Sampler) return key >= int(sampler_first_note) && key <= int(sampler_last_key);
    return drum_pads(t) && drum_pad_of(key) >= 0;
}

std::string key_label(const Track& t, int key) {
    if (t.engine == EngineKind::Sampler && key >= int(sampler_first_note) && key <= int(sampler_last_key)) {
        char label[4];
        pad_label(unsigned(key) - sampler_first_note, label);
        return label;
    }
    if (drum_pads(t) && drum_pad_of(key) >= 0) { // Drums pads: the pad as a kit's (A01 is 36)
        char label[4];
        pad_label(unsigned(drum_pad_of(key)), label);
        return label;
    }
    return note_name(key);
}

bool select_key(Context& c, int key) {
    const auto& pattern = c.pattern();
    auto in = step_events(pattern, cursor_step(pattern, c.ui), stock_sequencer());
    for (unsigned n = 0; n < in.count; ++n)
        if (pattern.events[in.first + n].key == key) { c.ui.step_event = uint8_t(std::min(n, 255u)); return true; }
    return false;
}

bool seq_following(const Context& c) {
    const auto& ui = c.ui;
    return ui.settings.seq_follow % 3 && (ui.page == PageId::Roll || ui.page == PageId::StepEdit) && c.host.playing() &&
           c.host.position_of(ui.track) >= 0;
}

void seq_follow(Context& c) {
    auto& ui = c.ui;
    unsigned mode = ui.settings.seq_follow % 3;
    bool roll = ui.page == PageId::Roll;
    int position = c.host.position_of(ui.track);
    if (!seq_following(c)) { ui.follow_step = -1; return; }
    const auto& pattern = c.pattern();
    unsigned steps = pattern.steps();
    int lane = steps_lane(c.track());
    uint32_t loop = std::max<uint32_t>(lane >= 0 ? pattern.lane_length(unsigned(lane)) : pattern.length, 1);
    uint64_t elapsed = uint64_t(c.host.pass_of(ui.track)) * std::max<uint32_t>(pattern.length, 1) + uint32_t(position);
    unsigned at = unsigned(elapsed % loop / pattern.q()); // the step that plays, on a kit lane of its own length too
    if (at >= steps) return;
    // Roll zoomed in under a bar (Shift + K3) pages a view at a time, so it marks each view's worth.
    const unsigned page = roll ? std::min<unsigned>(roll_view_steps(pattern, ui), bar_steps) : bar_steps;
    int mark = int(mode == 2 ? at : at / page);
    if (mark == ui.follow_step) return;
    ui.follow_step = int16_t(mark);
    if (ui.held_step >= 0 || ui.held_note >= 0 || ui.entry_held != 0 || ui.sheet_open) return; // in the middle of an edit: it stays
    unsigned caret = cursor_step(pattern, ui), to = at;
    if (mode == 1 && roll) { // the playing bar in view, the cursor where it sat in the view
        unsigned first = roll_first(pattern, ui), view = roll_view_steps(pattern, ui), margin = roll_view_margin(view);
        if (at >= first && at < first + view) return;
        int offset = std::clamp(int(caret) - int(first), int(margin), std::max(int(margin), int(view) - 1 - int(margin)));
        ui.roll_view = int16_t(at / page * page);
        to = std::min(roll_first(pattern, ui) + unsigned(offset), steps - 1);
    } else if (mode == 1) { // the same step of the playing bar
        if (caret / bar_steps == at / bar_steps) return;
        to = std::min(at / bar_steps * bar_steps + caret % bar_steps, steps - 1);
    }
    ui.step_cursor = int16_t(std::min(to, 0x7fffu));
    ui.steps_bar = uint8_t(std::min(to / bar_steps, 255u));
    ui.step_event = 0;
    ui.spare_step = -1;
    ui.roll_spare = -1; // Follow takes the caret out of the spare steps too
    if (roll) { roll_follow(pattern, ui, roll_lane(c.track())); roll_select(pattern, ui, roll_lane(c.track())); }
}

void step_move(Context& c, int way) {
    const auto& pattern = c.pattern();
    int step = std::clamp<int>(int(cursor_step(pattern, c.ui)) + way, 0, int(pattern.steps()) - 1);
    c.ui.step_cursor = int16_t(std::min(step, 0x7fff));
    c.ui.steps_bar = uint8_t(std::min(step / int(bar_steps), 255));
    c.ui.step_event = 0;
}

void event_move(Context& c, int way) {
    const auto& pattern = c.pattern();
    auto in = step_events(pattern, cursor_step(pattern, c.ui), stock_sequencer());
    if (!in.count) return;
    c.ui.step_event = uint8_t(std::clamp<int>(int(std::min<unsigned>(c.ui.step_event, in.count - 1)) + way, 0, int(in.count) - 1));
}

void nudge_event(Context& c, int ticks) {
    auto& pattern = c.pattern();
    int at = selected_event(pattern, c.ui);
    if (at < 0 || !ticks) return;
    Event e = pattern.events[size_t(at)];
    int64_t tick = std::clamp<int64_t>(int64_t(e.tick) + ticks, 0, int64_t(pattern.length) - 1);
    if (uint32_t(tick) == e.tick) return;
    pattern.events.erase(pattern.events.begin() + at);
    e.tick = uint32_t(tick);
    pattern.add(e); // add() replaces by the full identity (tick, key, pitch, slice), as when recording onto it
    c.sync_pattern(c.ui.track, c.track().pattern);
    follow(c, e.tick, e.key);
}

namespace {
// The selected event through `edit`, and the pattern to the audio thread. On Roll the marked notes (shell/roll.h),
// else the note in focus.
template <class Edit> void edit_selected(Context& c, Edit&& edit) {
    auto& pattern = c.pattern();
    if (c.ui.page == PageId::Roll) {
        if (roll_selected(c.ui, c.track().pattern)) {
            auto marked = roll_marked_events(pattern, c.ui);
            for (auto n : marked) edit(pattern.events[n]);
            if (!marked.empty()) { c.sync_pattern(c.ui.track, c.track().pattern); return; }
        }
        roll_select(pattern, c.ui, roll_lane(c.track())); // Roll's cards: the note in focus
    }
    int at = selected_event(pattern, c.ui);
    if (at < 0) return;
    edit(pattern.events[size_t(at)]);
    c.sync_pattern(c.ui.track, c.track().pattern);
}
} // namespace

void set_event_velocity(Context& c, int velocity) {
    edit_selected(c, [&](Event& e) { e.velocity = uint8_t(std::clamp(velocity, 1, 127)); });
}

void set_event_length(Context& c, int steps) {
    const int64_t q = c.pattern().q();
    edit_selected(c, [&](Event& e) { e.length = note_ticks(uint64_t(std::max(steps, 1)) * q); });
}

void set_event_chance(Context& c, int chance) {
    edit_selected(c, [&](Event& e) { e.chance = uint8_t(std::clamp(chance, 0, 100)); });
}

void set_event_ratchet(Context& c, int hits) {
    edit_selected(c, [&](Event& e) { e.ratchet = uint8_t(std::clamp<int>(hits, 1, int(max_ratchet))); });
}

void set_event_ramp(Context& c, int ramp) {
    edit_selected(c, [&](Event& e) { e.ramp = int8_t(std::clamp(ramp, -100, 100)); });
}

void set_event_pitch_ramp(Context& c, int semitones) {
    edit_selected(c, [&](Event& e) { e.pitch_ramp = int8_t(std::clamp(semitones, -max_pitch_ramp, max_pitch_ramp)); });
}

void set_event_condition(Context& c, int condition) {
    edit_selected(c, [&](Event& e) { e.condition = uint8_t(std::clamp(condition, 0, int(trig_count) - 1)); });
}

void erase_event(Context& c) {
    auto& pattern = c.pattern();
    int at = selected_event(pattern, c.ui);
    if (at < 0) { c.notice(ui::Icon::Ban, "No event here"); return; }
    const std::string name = key_label(c.track(), pattern.events[size_t(at)].key), what = "Erase " + name;
    c.edit_pattern(c.ui.track, c.track().pattern, what.c_str(), [&] {
        pattern.events.erase(pattern.events.begin() + at);
        c.sync_pattern(c.ui.track, c.track().pattern);
    });
    event_move(c, 0); // the selection stays inside the step
    c.notice(ui::Icon::Trash, name);
}

bool grow_to_step(Context& c, unsigned step) {
    auto& ui = c.ui;
    auto& p = c.pattern();
    uint32_t length = spare_length(c.project, p, step, c.track().pattern);
    if (!length) return false;
    c.stop_growing(ui.track, c.track().pattern); // a Free take's growing ends with a length set by hand
    p.length = length;
    p.free = false;
    p.fit_lanes();
    c.sync_pattern(ui.track, c.track().pattern);
    ui.spare_step = -1;
    ui.step_cursor = int16_t(std::min(step, 0x7fffu));
    ui.steps_bar = uint8_t(std::min(step / bar_steps, 255u));
    unsigned bars = pattern_bars(c.project, p, c.track().pattern);
    c.notice(ui::Icon::Pattern, pattern_name(c.track().pattern) + " \xc2\xb7 " + std::to_string(bars) + (bars == 1 ? " bar" : " bars"));
    return true;
}

namespace {
unsigned caret_of(const Pattern& p, const UiState& ui) { return edit_caret(ui, p); }
// The caret onto `step`: past the last step into the spare steps while the pattern can grow (shell/spare_bar.h),
// else round the pattern either way.
void caret_to(Context& c, int step) {
    const auto& p = c.pattern();
    int steps = int(p.steps()), end = int(spare_end(c.project, p, c.track().pattern));
    auto& ui = c.ui;
    ui.spare_step = -1;
    ui.step_event = 0;
    if (step >= steps && step < end && ui.page == PageId::StepEdit) {
        ui.spare_step = int16_t(step);
        ui.step_cursor = int16_t(std::min(steps - 1, 0x7fff));
        ui.steps_bar = uint8_t(std::min(step / int(bar_steps), 255));
        return;
    }
    if (step >= end) step = 0; // past the spare steps: the start
    step = ((step % steps) + steps) % steps;
    ui.step_cursor = int16_t(std::min(step, 0x7fff));
    ui.steps_bar = uint8_t(std::min(step / int(bar_steps), 255));
}
constexpr uint32_t entry_gesture = 0xE7700000u; // a step's entry, one undo however many pads it writes (| the step)
constexpr uint32_t roll_midi_gesture = 0x3D1D0000u; // a key played into Roll: one undo (| the key)

// Remembers the entry in hand: the step it began on, the tick its notes sit at and their keys and pitches, so the
// wheel can reshape the notes being added while the pads are held. The track and pattern are recorded too: a
// selection change (MIDI Remote, say) invalidates the gesture rather than reshaping a note on the new pattern.
void remember_entry(UiState& ui, unsigned caret, uint32_t tick, uint8_t key, int8_t pitch, uint8_t track, uint8_t pattern) {
    if (ui.entry_caret < 0) ui.entry_caret = int16_t(std::min<unsigned>(caret, 0x7fffu));
    if (ui.entry_tick != tick || ui.entry_track != track || ui.entry_pattern != pattern) { // a new start tick or owner: an earlier move shaped another note
        ui.entry_moved = false;
        ui.entry_keys.reset();
        ui.entry_pitches.reset();
    }
    ui.entry_tick = tick;
    ui.entry_keys.set(key); // every key and pitch the entry writes is tracked, so the wheel reshapes them all
    ui.entry_pitches.set(size_t(std::clamp<int>(pitch, -48, 48) + 48));
    ui.entry_track = track;
    ui.entry_pattern = pattern;
}

// The note a step's entry writes at the caret: `key` (a kit under 16 Levels: its pad's, `level` over it). An event
// of that key already in the caret's step is selected, not rewritten.
void entry_write(Context& c, int key, const Level& level, uint8_t velocity) {
    auto& ui = c.ui;
    auto& p = c.pattern();
    unsigned q = p.q(), caret = caret_of(p, ui);
    c.touch_scope(pattern_scope(c.project, ui), entry_gesture | caret);
    const int8_t pitch = int8_t(std::clamp(level.semitones, -48, 48)); // the note below is written with these
    if (caret >= p.steps()) { // a spare step: the pattern grows to hold it, in this undo — unless the clip is full
        bool replaces = false; // add() replaces a note of the same tick, key, pitch and slice (0 here) even when full
        for (size_t n = p.lower(caret * q); n < p.events.size() && p.events[n].tick == caret * q; ++n)
            if (same_note(p.events[n], uint8_t(key), pitch, 0)) { replaces = true; break; }
        if (!replaces && p.events.size() >= max_pattern_events) { c.notice(ui::Icon::Pattern, "Clip full"); return; }
        if (!grow_to_step(c, caret)) return;
    }
    auto in = step_events(p, caret);
    for (unsigned n = 0; n < in.count; ++n) { // already there: select it - the same identity the write below uses
        const auto& e = p.events[in.first + n];
        if (same_note(e, uint8_t(key), pitch, 0)) {
            ui.step_event = uint8_t(std::min(n, 255u)); // selected: K1-K3 edit it (the NOTE cards), entry_length stays as set
            ui.entry_note = {int32_t(e.tick), uint8_t(ui.track), uint8_t(c.track().pattern), e.key, e.pitch, e.slice}; // the NOTE cards target this note
            remember_entry(ui, caret, e.tick, e.key, e.pitch, uint8_t(ui.track), uint8_t(c.track().pattern));
            return;
        }
    }
    Event e;
    e.tick = caret * q;
    e.key = uint8_t(key);
    e.pitch = pitch;
    if (level.cutoff >= 0) e.cutoff = uint8_t(std::min(level.cutoff, 100) + 1);
    e.velocity = ui.entry_velocity ? ui.entry_velocity : level.velocity ? uint8_t(level.velocity) : std::max<uint8_t>(velocity, 1);
    e.length = note_ticks(std::min<uint32_t>(uint32_t(ui.entry_length) * q, p.length));
    e.chance = ui.entry_chance;
    if (!p.add(e)) { c.notice(ui::Icon::Pattern, "Clip full"); return; } // full: nothing written, the caret stays
    ui.entry_note = {int32_t(e.tick), uint8_t(ui.track), uint8_t(c.track().pattern), e.key, e.pitch, e.slice}; // the NOTE cards' now
    const auto written = step_events(p, caret); // recomputed: add() may have inserted into the step
    for (unsigned n = 0; n < written.count && n < 256; ++n) // the written note takes the cards (K1-K3), as a selected one does
        if (p.events[written.first + n].tick == e.tick && same_note(p.events[written.first + n], e.key, e.pitch, e.slice)) { ui.step_event = uint8_t(n); break; }
    c.sync_pattern(ui.track, c.track().pattern);
    ui.entry_wrote = true;
    remember_entry(ui, caret, e.tick, e.key, e.pitch, uint8_t(ui.track), uint8_t(c.track().pattern));
}

// A key played with a step held on Step Edit's pads: into that step (a synth: the step's notes are the keys played
// while it is held; a kit: that pad's note added).
void held_step_key(Context& c, int key, uint8_t velocity) {
    auto& ui = c.ui;
    auto& pattern = c.pattern();
    auto& t = c.track();
    unsigned st = unsigned(ui.held_step) % pattern.steps();
    uint8_t v = ui.entry_velocity ? ui.entry_velocity : std::max<uint8_t>(velocity, 1);
    if (steps_lane(t) >= 0) {
        if (key < 0 || key > 255) return;
        if (!step_velocity(pattern, st, key)) {
            if (add_lane_note(pattern, st, uint8_t(key), v)) c.sync_pattern(ui.track, t.pattern);
            else c.notice(ui::Icon::Pattern, "Clip full");
        }
    } else {
        Step step = pattern.step(st);
        if (!ui.held_edited) step.notes = {}; // the first key replaces what the step had
        bool there = false;
        for (auto& n : step.notes) if (n.velocity && n.key == key) { n.velocity = v; there = true; }
        if (!there)
            for (auto& n : step.notes) if (!n.velocity) { n = {uint8_t(std::clamp(key, 0, 127)), v}; there = true; break; }
        if (!there) return; // a full chord
        t.last_note = uint8_t(std::clamp(key, 0, 127));
        c.set_step(ui.track, st, step);
    }
    ui.held_edited = true;
}
} // namespace

// Nothing held writes any more (pads or MIDI keys): the caret moves on past what the entry wrote - by the written
// notes' length in steps (a three-step note leaves the caret three steps on), unless the wheel already moved it
// with the note's end while the pad was held; held to the spare steps' end, not round the pattern.
void entry_let_go(Context& c) {
    auto& ui = c.ui;
    if (ui.entry_caret >= 0 && (ui.entry_track != ui.track || ui.entry_pattern != c.track().pattern)) {
        // the entry's track or pattern changed under it: drop the gesture without moving the caret
        ui.entry_wrote = false;
        entry_forget(ui);
        return;
    }
    bool held = ui.entry_held || c.midi_held[ui.track % track_count].any();
    if (held || !ui.entry_wrote) {
        if (!held) entry_forget(ui);
        return;
    }
    ui.entry_wrote = false;
    const auto& p = c.pattern();
    const unsigned step = entry_release_step(p, ui, caret_of(p, ui), spare_end(c.project, p, c.track().pattern));
    entry_forget(ui);
    caret_to(c, int(step));
}

bool entry_wheel(Context& c, int delta) {
    auto& ui = c.ui;
    if (!delta || ui.entry_held == 0 || ui.step_pads() || ui.entry_caret < 0) return false; // no pad held: the wheel keeps its own job
    // The entry belongs to the track and pattern it began on: a selection change invalidates the gesture rather
    // than reshaping a note on the new pattern (whose undo snapshot would not capture the write).
    if (ui.entry_track != ui.track || ui.entry_pattern != c.track().pattern) {
        ui.entry_wrote = false;
        entry_forget(ui);
        return false;
    }
    auto& p = c.pattern();
    unsigned q = p.q();
    bool found = false;
    for (const auto& e : p.events) found = found || entry_owns(ui, e, ui.entry_tick);
    if (!found) return false;
    int want = int(entry_steps(p, ui)) + delta;
    const uint32_t was = ui.entry_tick; // the tick the notes sit at, before a start moved a step earlier
    if (want < 1) { // below one step: the note's start moves a step earlier, its length one step (never negative)
        if (ui.entry_tick < q) return true; // not enough room to move back a full step without going negative
        for (const Event& other : p.events) // don't stack on an existing note at the target tick with the same identity
            if (entry_owns(ui, other, ui.entry_tick - q)) return true;
        ui.entry_tick -= q;
        want = 1;
    }
    // room to the spare steps' end while the pattern can grow (shell/spare_bar.h), so the wheel can shape the
    // note past the pattern's end and the caret walks on into the spare page, scrolling the view
    const unsigned spare = spare_end(c.project, p, c.track().pattern);
    unsigned room = uint64_t(spare) * q > ui.entry_tick ? unsigned((uint64_t(spare) * q - ui.entry_tick + q - 1) / q) : 1;
    want = std::clamp(want, 1, int(std::min<unsigned>(room, 64u)));
    const bool moved_back = ui.entry_tick < was;
    for (auto& e : p.events)
        if (entry_owns(ui, e, was)) {
            e.tick = ui.entry_tick;
            e.length = uint16_t(std::min<uint32_t>(uint32_t(want) * q, 0xffff));
        }
    // a start moved back: re-sort
    if (moved_back)
        p.sort();
    // Refresh entry_note so the NOTE cards target the note at its new tick.
    if (ui.entry_note.tick >= 0 && uint32_t(ui.entry_note.tick) == was)
        ui.entry_note.tick = int32_t(ui.entry_tick);
    c.sync_pattern(ui.track, c.track().pattern);
    ui.entry_moved = true;
    caret_to(c, std::min<int>(int((ui.entry_tick + uint32_t(want) * q + q - 1) / q), int(spare) - 1)); // the caret past the note's absolute end, rounded up to a step
    return true;
}

void entry_pad(Context& c, unsigned pad, uint8_t velocity, bool down) {
    auto& ui = c.ui;
    uint16_t bit = uint16_t(1u << (pad % 16));
    c.play_pad(pad, velocity, down); // heard as it goes in
    if (!down) {
        ui.entry_held = uint16_t(ui.entry_held & ~bit);
        entry_let_go(c); // the last pad of the step let go: on to the next
        return;
    }
    const auto& t = c.track();
    int key = pad_key(c.project, t, pad);
    if (key < 0 || !t.used()) return;
    if (t.engine == EngineKind::Sampler && t.levels) { // 16 Levels on a kit: its pad at this pad's pitch, velocity and cutoff, as Seq Record keeps it
        Level level = levels_of(c.project, t, pad);
        if (level.none) return; // Zones: a pad past the instrument's last key
        ui.entry_held = uint16_t(ui.entry_held | bit);
        entry_write(c, int(sampler_first_note + t.levels_pad % sampler_pads), level, velocity);
        return;
    }
    // Any other track: the keys the pad played (a chord's, 16 Levels' on a synth), at the velocity heard.
    Level level;
    if (t.engine != EngineKind::Sampler && t.levels) level.velocity = levels_of(c.project, t, pad).velocity;
    else if (t.engine != EngineKind::Sampler && t.layout == PadLayout::Levels) level.velocity = level_velocity(pad);
    bool wrote = false;
    for (auto k : c.pad_keys[pad % 16])
        if (k >= 0 && k <= 127) { entry_write(c, k, level, velocity); wrote = true; }
    if (!wrote) entry_write(c, key, level, velocity);
    ui.entry_held = uint16_t(ui.entry_held | bit);
}

void midi_entry(Context& c, int key, int pitch, uint8_t velocity, bool down) {
    auto& ui = c.ui;
    if (ui.page != PageId::StepEdit && ui.page != PageId::Roll) return;
    if (ui.page == PageId::StepEdit && !down) { entry_let_go(c); return; }
    const auto& t = c.track();
    if (!down || !t.used() || key < 0) return;
    if (ui.exit_open || ui.ask != UiState::Ask::None || ui.name.open() || ui.erase || ui.seq_held || ui.copying != UiState::Copying::Off) return;
    if (ui.recording && c.host.playing()) return; // played in live by Seq Record
    if (ui.page == PageId::Roll) {
        ui.sheet_open = false; // a key leaves the sheet and does as a pad does: writes with Seq Record armed
        const int lane = roll_lane(t);
        if (ui.rec_armed) c.touch_scope(pattern_scope(c.project, ui), roll_midi_gesture | uint32_t(key & 0xffff));
        if (lane >= 0) roll_play(c, lane, velocity, pitch);
        else roll_play(c, key, velocity);
        return;
    }
    if (ui.step_pads() && ui.held_step >= 0) { held_step_key(c, key, velocity); return; }
    Level level;
    level.semitones = pitch;
    entry_write(c, key, level, velocity);
}

void entry_rest(Context& c) {
    entry_by_hand(c.ui);
    caret_to(c, int(caret_of(c.pattern(), c.ui)) + 1);
}

void entry_back(Context& c) {
    entry_by_hand(c.ui);
    auto& p = c.pattern();
    int step = int(caret_of(p, c.ui)) - 1;
    caret_to(c, step);
    unsigned at = caret_of(p, c.ui), q = p.q();
    auto in = step_events(p, at);
    if (!in.count) return;
    const std::string name = "Step " + std::to_string(at + 1), what = "Erase " + name;
    c.edit_pattern(c.ui.track, c.track().pattern, what.c_str(), [&] {
        auto& pattern = c.pattern();
        pattern.events.erase(std::remove_if(pattern.events.begin(), pattern.events.end(),
                                            [&](const Event& e) { return e.tick >= at * q && e.tick < (at + 1) * q; }),
                             pattern.events.end());
        c.sync_pattern(c.ui.track, c.track().pattern);
    });
    c.notice(ui::Icon::Trash, name);
}

void entry_move(Context& c, int way) {
    entry_by_hand(c.ui);
    caret_to(c, int(caret_of(c.pattern(), c.ui)) + way);
}

bool entry_select(Context& c, int way) {
    auto& p = c.pattern();
    auto in = step_events(p, caret_of(p, c.ui));
    const int next = int(std::min<unsigned>(c.ui.step_event, in.count ? in.count - 1 : 0)) + (way > 0 ? 1 : -1);
    if (in_spare(c.ui, p) || next < 0 || next >= int(in.count)) return false; // past the step's events: the jump
    c.ui.step_event = uint8_t(std::min(next, 255));
    c.ui.entry_note = {}; // the selected event takes the cards
    return true;
}

void entry_jump(Context& c, int way) {
    auto& p = c.pattern();
    unsigned q = p.q(), caret = caret_of(p, c.ui);
    unsigned beat = std::max(1u, c.project.beat_ticks(c.track().pattern));
    unsigned bar = std::max(1u, c.project.bar_ticks(c.track().pattern));
    uint32_t jump = q < beat ? beat : bar; // a beat while Q is finer than a quarter, else a bar
    int64_t from = int64_t(caret) * q, target = from + way * int64_t(jump);
    for (const auto& e : p.events) { // the first event's step before the jump's end, if any (never the caret's own)
        if (e.tick >= p.length) break; // past the end: retained, not a stop
        int64_t t = int64_t(e.tick) / q * q;
        if (way > 0 && t > from && t < target) target = t;
        if (way < 0 && t < from && t > target) target = t;
    }
    entry_by_hand(c.ui);
    caret_to(c, int(target / q));
    const unsigned count = in_spare(c.ui, p) ? 0 : step_events(p, caret_of(p, c.ui)).count;
    if (way < 0 && count) c.ui.step_event = uint8_t(std::min(count - 1, 255u)); // back: onto the step's last event
}

void caret_bar(Context& c, int way, bool ends) {
    if (c.ui.page == PageId::Roll && roll_marks_bar(c, way)) return;
    if (seq_following(c)) return;
    const auto& p = c.pattern();
    const int64_t q = p.q(), bar = std::max(1u, c.project.bar_ticks(c.track().pattern));
    const unsigned end = spare_end(c.project, p, c.track().pattern);
    if (c.ui.page == PageId::Roll) {
        const int lane = roll_lane(c.track());
        const int64_t tick = roll_tick(p, c.ui, lane), last = (int64_t(end) - 1) * q;
        int64_t to = bar_stop(tick, bar, q, ends, way);
        if (ends && to > last && tick < last) to = last; // a short last bar: its last step
        if (to < 0 || to > last) return;
        roll_put_caret(p, c.ui, uint32_t(to), end);
        roll_follow(p, c.ui, lane, end);
        roll_select(p, c.ui, lane);
        return;
    }
    const int64_t tick = int64_t(caret_of(p, c.ui)) * q, last = (int64_t(end) - 1) * q;
    int64_t to = bar_stop(tick, bar, q, ends, way, q);
    if (ends && to > last && tick < last) to = last; // a short last bar: its last step
    else if (to > last) to = ends ? std::min(bar_stop(-1, bar, q, true, 1, q), last) : 0; // on from the last: the first
    else if (to < 0) to = ends ? last : bar_stop(last + 1, bar, q, false, -1, q); // back from the first: the last, spare steps too
    entry_by_hand(c.ui);
    caret_to(c, int(to / q));
}

void set_event_nudge(Context& c, int offset) {
    auto& pattern = c.pattern();
    if (c.ui.page == PageId::Roll && roll_selected(c.ui, c.track().pattern)) { // the marked notes, by the lead's ticks
        const int lane = roll_lane(c.track()), lead = roll_marks_lead(pattern, c.ui, lane);
        if (lead < 0) return;
        const auto& e = pattern.events[size_t(lead)];
        const int64_t to = std::clamp<int64_t>(int64_t(nudge_base(pattern, e)) + offset, 0, int64_t(pattern.length) - 1);
        if (to == int64_t(e.tick)) return;
        if (!roll_marks_shift(pattern, c.ui, to - int64_t(e.tick))) { c.notice(ui::Icon::Ban, "No room here"); return; }
        c.sync_pattern(c.ui.track, c.track().pattern);
        roll_follow(pattern, c.ui, lane);
        roll_select(pattern, c.ui, lane);
        return;
    }
    if (c.ui.page == PageId::Roll) roll_select(pattern, c.ui, roll_lane(c.track())); // the note in focus
    int at = selected_event(pattern, c.ui);
    if (at < 0) return;
    const auto& e = pattern.events[size_t(at)];
    int64_t to = int64_t(nudge_base(pattern, e)) + offset;
    nudge_event(c, int(std::clamp<int64_t>(to, 0, int64_t(pattern.length) - 1) - int64_t(e.tick)));
    if (c.ui.page == PageId::Roll) roll_follow(c.pattern(), c.ui, roll_lane(c.track())); // the view onto it, so it stays in focus
}

void erase_key_events(Context& c, int key) {
    std::string name = key_label(c.track(), key), what = "Erase " + name + " events";
    bool found = false;
    c.edit_pattern(c.ui.track, c.track().pattern, what.c_str(), [&] { // inside a take, part of it
        auto& p = c.pattern();
        auto before = p.events.size();
        p.events.erase(std::remove_if(p.events.begin(), p.events.end(), [&](const Event& e) { return e.key == key; }), p.events.end());
        if (p.events.size() == before) return;
        c.sync_pattern(c.ui.track, c.track().pattern);
        found = true;
    });
    c.ui.step_event = 0;
    // "A01 events" with the bin, "No A01 events"; on a pad, the stock MPC's words under the stock profile.
    const bool pad = key_is_pad(c.track(), key);
    if (found) c.notice(ui::Icon::Trash, name + " events", pad ? "Cleared all events from Pad " + name : name + " events");
    else c.notice(ui::Icon::Ban, "No " + name + " events", pad ? std::string("No events in this pad") : "No " + name + " events");
}

// ---- Step SOUND's sounds on the pads
namespace {
// The step's notes (on a kit its lane's) changed by `change`, as one undo step, the audio thread told.
template <class Change> bool edit_sound(Context& c, const char* what, Change&& change) {
    auto& ui = c.ui;
    const unsigned st = sound_step(ui, c.pattern());
    const int lane = steps_lane(c.track());
    bool any = false;
    c.edit_pattern(ui.track, c.track().pattern, what, [&] {
        any = edit_lane(c.pattern(), st, lane, change);
        if (any) c.pattern().sort(); // a note's slice is part of where it sorts
    });
    if (any) c.sync_pattern(ui.track, c.track().pattern);
    return any;
}
// The step's first note (its lane's on a kit), or none.
const Event* sound_note(Context& c) {
    const int n = lane_event(c.pattern(), sound_step(c.ui, c.pattern()), steps_lane(c.track()));
    return n < 0 ? nullptr : &c.pattern().events[size_t(n)];
}
// The step's pad's own sample (a kit's lane, a keygroup's one), no_sample none.
uint16_t own_sample(const Track& t, const Event& e) {
    if (t.engine == EngineKind::Keygroup) return t.pads[0].sample;
    if (t.engine == EngineKind::Sampler && e.key >= sampler_first_note && e.key - sampler_first_note < sampler_pads) return t.pads[e.key - sampler_first_note].sample;
    return no_sample;
}
// What the step plays now heard once: its sample (or `slot`), the slice it has, the way it plays.
void hear_sound(Context& c, const Event& e) {
    const auto& t = c.track();
    const unsigned slot = e.sample ? e.sample - 1u : own_sample(t, e);
    if (slot >= sample_slots) return;
    Command a {Command::Type::Audition, c.ui.track, 0, 0, int16_t(c.ui.audition_velocity)};
    a.pad.sample = uint16_t(slot);
    const auto& chop = c.project.chops[slot].slices;
    if (e.slice && e.slice != slice_random && e.slice <= chop.count) { a.pad.start = chop.start[e.slice - 1u]; a.pad.end = chop.stop[e.slice - 1u]; }
    const auto play = step_play(e.flags);
    const bool pad_reverse = t.engine == EngineKind::Sampler && e.key >= sampler_first_note && t.pads[(e.key - sampler_first_note) % sampler_pads].reverse;
    a.pad.reverse = play == StepPlay::Reverse || (play == StepPlay::Pad && pad_reverse);
    c.send(a);
}
// The track and bank the pads show: where `sample` (Event::sample) sits, else the step's own pad.
void show_sound(Context& c, const Event& e) {
    auto& ui = c.ui;
    const auto choices = step_sound_choices(c.project);
    const int k = step_sound_index(choices, e.sample);
    if (k > 0) { ui.sounds_track = choices[size_t(k - 1)].track; ui.sounds_bank = uint8_t(choices[size_t(k - 1)].pad / 16); return; }
    ui.sounds_track = ui.track;
    ui.sounds_bank = c.track().engine == EngineKind::Sampler && e.key >= sampler_first_note ? uint8_t((e.key - sampler_first_note) / 16 % sampler_banks) : 0;
}
// `sample` for the step (its own pad's: none of its own); a slice past the new chop's end back to the pad's region.
void give_sample(Context& c, uint16_t slot) {
    const auto& t = c.track();
    edit_sound(c, "Step sound", [&](Event& e) {
        const uint16_t sample = slot == own_sample(t, e) ? uint16_t(0) : uint16_t(slot + 1);
        if (e.sample != sample && e.slice != slice_random && e.slice > step_sound_slices(c.project, t, e.key, sample)) e.slice = 0;
        e.sample = sample;
    });
}
} // namespace

bool sounds_select(Context& c) {
    auto& ui = c.ui;
    if (ui.page != PageId::StepEdit) return false;
    if (sounds_open(ui)) { sounds_close(c); return true; }
    const auto& t = c.track();
    if (!sound_steps(t)) return false;
    const bool held = ui.held_step >= 0;
    if (!held && step_set(t, ui.step_cards) != cards_sound) return false; // the sample browser, as ever
    const auto& p = c.pattern();
    const unsigned st = unsigned(held ? ui.held_step : std::max<int>(ui.step_cursor, 0)) % p.steps();
    const int n = lane_event(p, st, steps_lane(t));
    if (n < 0) { c.notice(ui::Icon::Ban, "Step " + std::to_string(st + 1) + " empty"); return true; }
    ui.sounds_step = int16_t(st); ui.sounds_for = ui.track; ui.sounds_slices = false;
    ui.step_cards = cards_sound;
    ui.held_step = -1; // the pads are the sounds now: letting the step's pad go keeps the step as it is
    show_sound(c, p.events[size_t(n)]);
    return true;
}

void sounds_close(Context& c) { c.ui.sounds_step = -1; c.ui.sounds_slices = false; }

void sounds_pad(Context& c, unsigned pad) {
    auto& ui = c.ui;
    const Event* e = sound_note(c);
    if (!e) return;
    const auto& t = c.track();
    if (ui.sounds_slices) { // SLICES: the step's sample's slice on that pad
        const unsigned slices = step_sound_slices(c.project, t, e->key, e->sample), n = ui.sounds_bank % sampler_banks * 16u + pad % 16;
        if (n >= slices) return;
        edit_sound(c, "Step slice", [&](Event& x) { x.slice = uint8_t(n + 1); });
        if (const Event* now = sound_note(c)) hear_sound(c, *now);
        return;
    }
    const auto& source = c.project.tracks[ui.sounds_track % track_count];
    if (source.engine != EngineKind::Sampler && source.engine != EngineKind::Keygroup) return;
    if (source.engine == EngineKind::Keygroup && (pad % 16 || ui.sounds_bank)) return; // a keygroup's one sample: pad 1
    const auto& sound = source.pads[source.engine == EngineKind::Keygroup ? 0 : ui.sounds_bank % sampler_banks * 16u + pad % 16];
    if (!sound.used() || sound.sample >= sample_slots) return;
    give_sample(c, sound.sample);
    if (const Event* now = sound_note(c)) hear_sound(c, *now);
}

void sounds_track_step(Context& c, int way) {
    auto& ui = c.ui;
    for (unsigned k = 1; k <= track_count; ++k) { // the next track with a sample on a pad
        const unsigned t = unsigned((int(ui.sounds_track) + (way > 0 ? int(k) : -int(k)) + 2 * int(track_count)) % int(track_count));
        const auto& tr = c.project.tracks[t];
        if (tr.engine != EngineKind::Sampler && tr.engine != EngineKind::Keygroup) continue;
        bool any = false;
        for (const auto& pad : tr.pads) any |= pad.used();
        if (!any) continue;
        ui.sounds_track = uint8_t(t); ui.sounds_bank = 0; ui.sounds_slices = false;
        return;
    }
}

void sounds_bank_step(Context& c, int way) {
    auto& ui = c.ui;
    unsigned banks = sampler_banks;
    if (ui.sounds_slices) {
        const Event* e = sound_note(c);
        const unsigned slices = e ? step_sound_slices(c.project, c.track(), e->key, e->sample) : 0;
        banks = std::clamp((slices + 15) / 16, 1u, sampler_banks);
    } else if (c.project.tracks[ui.sounds_track % track_count].engine == EngineKind::Keygroup) banks = 1;
    ui.sounds_bank = uint8_t((ui.sounds_bank % banks + banks + unsigned(way % int(banks))) % banks);
}

void sounds_walk(Context& c, int way) {
    const Event* e = sound_note(c);
    if (!e || !way) return;
    const auto choices = step_sound_choices(c.project);
    const auto& t = c.track();
    int at = step_sound_index(choices, e->sample);
    if (at == 0) at = step_sound_index(choices, uint16_t(own_sample(t, *e) + 1)); // the pad's own sample's place
    const int next = std::clamp(std::max(at, 0) + way, 1, int(choices.size()));
    if (next < 1 || next == at) return;
    give_sample(c, choices[size_t(next - 1)].slot);
    if (const Event* now = sound_note(c)) { show_sound(c, *now); hear_sound(c, *now); }
}

void sounds_clear(Context& c) {
    if (edit_sound(c, "Step sound", [](Event& e) { e.sample = 0; e.slice = 0; e.flags = with_play(e.flags, StepPlay::Pad); }))
        c.notice(ui::Icon::Trash, "Step sound"); // the step plays its pad again
    if (const Event* e = sound_note(c)) show_sound(c, *e);
}

void sounds_slices(Context& c) {
    auto& ui = c.ui;
    const Event* e = sound_note(c);
    if (!e) return;
    if (!ui.sounds_slices && !step_sound_slices(c.project, c.track(), e->key, e->sample)) { c.notice(ui::Icon::Ban, "No slices"); return; }
    ui.sounds_slices = !ui.sounds_slices;
    ui.sounds_bank = 0;
    if (!ui.sounds_slices) show_sound(c, *e);
}

} // namespace melodee
