// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// What Roll writes (shell/roll.h). A pad's note is one undo from press to
// release (Context::open_hold); erasing keeps its own (Step Edit's
// erase_event); the sheet's flags are a press on the page (PageEdit).
#include "melodee/shell/roll.h"
#include "melodee/shell/note_jobs.h"
#include "melodee/shell/context.h"
#include "melodee/shell/step_edit.h"
#include "melodee/shell/undo_scope.h"
#include "melodee/shell/zoom_view.h"
#include <algorithm>
#include <string>

namespace melodee {

namespace {
WheelPace pace; // MIDI thread: how fast Roll's wheel turns
} // namespace

unsigned roll_wheel_gain(Context& c, int way) { return way ? wheel_gain(pace, c.now, way) : 1; }

namespace {
// The cursor onto the row of `key` at `pitch`, as `e` has them; false when it has no row.
bool to_row(Context& c, int key, int pitch, Event& e) {
    if (key < 0 || key > int(sampler_last_key)) return false; // a kit's keys run past 127
    e.key = uint8_t(key);
    e.pitch = int8_t(std::clamp(pitch, -48, 48));
    const int row = roll_row(e, roll_lane(c.track()));
    if (row < 0 || row > 255) return false;
    c.ui.roll_key = uint8_t(row);
    return true;
}
} // namespace

void roll_play(Context& c, int key, uint8_t velocity, int pitch, int cutoff) {
    auto& ui = c.ui;
    if (ui.rec_armed) { roll_write(c, key, velocity, pitch, cutoff); return; }
    Event e;
    if (!to_row(c, key, pitch, e)) return;
    const auto& pattern = c.pattern();
    const int lane = roll_lane(c.track());
    roll_follow(pattern, ui, lane);
    roll_select(pattern, ui, lane);
    if (ui.roll_arm_told || roll_focus(pattern, ui, lane) >= 0) return; // on a note: picked
    ui.roll_arm_told = true;
    c.notice(ui::Icon::Rec, "Arm to write");
}

// The note the held pad wrote or focused, by its full identity (UiState::held_tick, held_row, held_key, held_pitch,
// held_slice) - not whatever the cursor, moved along with the note's end, now sits on. (Defined in roll.cpp, with the other lookups.)

bool roll_entry_wheel(Context& c, int delta) {
    auto& ui = c.ui;
    if (ui.held_note < 0 || !delta) return false; // no pad held: the wheel keeps its own job
    // The held note belongs to the track and pattern the pad went down on: a selection change (MIDI Remote, say)
    // invalidates the gesture rather than reshaping a note on the new pattern, whose undo snapshot would not
    // capture the write.
    if (ui.held_track != ui.track || ui.held_pattern != c.track().pattern) {
        ui.held_note = -1; ui.held_tick = -1; ui.held_row = -1;
        return false;
    }
    const int lane = roll_lane(c.track());
    auto& p = c.pattern();
    int at = roll_held_event(p, ui, lane, c.track().pattern);
    if (at < 0) return false;
    auto& e = p.events[size_t(at)];
    unsigned q = p.q();
    int len = std::max(1, int((e.length + q - 1) / q)), want = len + delta;
    int64_t tick = int64_t(e.tick);
    if (want < 1) { // below one step: the note's start moves a step earlier, its length one step (never negative)
        if (tick < q) return true; // not enough room to move back a full step without going negative
        // Don't stack on an existing note at the target tick with the same pitch and slice (16 Levels: same
        // key, different pitches - they share the key, not the row).
        for (const Event& other : p.events)
            if (other.tick == uint32_t(tick - q) && other.key == e.key && other.pitch == e.pitch && other.slice == e.slice && &other != &e) return true;
        tick -= q;
        want = 1;
        ui.held_tick = int32_t(tick); // the note moved: keep its identity
        // Keep the cancellation record in sync: Shift with the pad held looks the note up at roll_wrote.tick.
        if (ui.roll_pad_wrote >= 0 && ui.roll_wrote.tick == uint32_t(tick + q)) ui.roll_wrote.tick = uint32_t(tick);
    }
    // room to the spare steps' end while the pattern can grow (shell/spare_bar.h), so the wheel can shape the
    // note past the pattern's end and the view scrolls on into the spare page
    const unsigned spare = spare_end(c.project, p, c.track().pattern);
    unsigned room = uint64_t(spare) * q > uint64_t(tick) ? unsigned((uint64_t(spare) * q - tick + q - 1) / q) : 1;
    want = std::clamp(want, 1, int(std::min<unsigned>(room, 64)));
    const uint32_t old_tick = e.tick;
    e.tick = uint32_t(tick);
    e.length = uint16_t(std::min<uint32_t>(uint32_t(want) * q, 0xffff));
    // A backward start move can put the event out of tick order: re-sort before sync_pattern, by
    // the full identity Pattern::add's binary search uses (tick, key, pitch, slice). Nothing
    // below reads the event reference again, so no re-find is needed.
    if (tick < old_tick)
        p.sort();
    c.sync_pattern(ui.track, c.track().pattern);
    roll_put_caret(p, ui, uint32_t(tick) + uint32_t(want) * q, spare); // the cursor at the note's end
    roll_follow(p, ui, lane, spare);
    roll_select(p, ui, lane);
    return true;
}

// The wheel with the caret in the spare steps (UiState::roll_spare >= 0: past the pattern's end, where a note grew
// or was written): whole steps of Q within the room the pattern can grow to, back into the pattern's own walk at
// its last step. Without this, roll_step's first roll_put_tick would clamp the caret back into the pattern and the
// view would jump back on the first wheel turn after a note grew past the end.
void roll_spare_wheel(Context& c, int delta) {
    auto& ui = c.ui;
    auto& p = c.pattern();
    const unsigned q = p.q();
    const unsigned spare = spare_end(c.project, p, c.track().pattern);
    const int lane = roll_lane(c.track());
    const int to = std::clamp(int(roll_caret(p, ui)) + delta, 0, int(spare) - 1);
    roll_put_caret(p, ui, uint32_t(to) * q, spare);
    roll_follow(p, ui, lane, spare);
    roll_select(p, ui, lane);
}

void roll_after_note(Context& c) {
    auto& ui = c.ui;
    const int lane = roll_lane(c.track());
    auto& p = c.pattern();
    int at = roll_held_event(p, ui, lane, c.track().pattern);
    if (at < 0 && ui.held_note >= 0 && (ui.held_track != ui.track || ui.held_pattern != c.track().pattern)) return; // the owner changed under the held pad: leave the cursor
    if (at < 0) at = roll_focus(p, ui, lane);
    if (at < 0) return;
    const auto& e = p.events[size_t(at)];
    unsigned q = p.q();
    uint32_t end = e.tick + std::max<uint32_t>(e.length, q);
    const unsigned spare = spare_end(c.project, p, c.track().pattern);
    roll_put_caret(p, ui, end, spare); // the cursor past the note's end, into the spare steps when it grew past them
    roll_follow(p, ui, lane, spare);
    roll_select(p, ui, lane);
}

void roll_write(Context& c, int key, uint8_t velocity, int pitch, int cutoff) {
    auto& ui = c.ui;
    auto& pattern = c.pattern();
    const int lane = roll_lane(c.track());
    Event e;
    if (!to_row(c, key, pitch, e)) return;
    if (roll_focus(pattern, ui, lane) < 0) { // not there yet: written on the cursor's tick
        e.tick = roll_tick(pattern, ui, lane);
        if (e.tick >= pattern.length) { // past the end: the pattern grows to hold it — unless the clip is full
            bool replaces = false; // add() replaces a note of the same tick, key, pitch and slice even when full
            for (size_t n = pattern.lower(e.tick); n < pattern.events.size() && pattern.events[n].tick == e.tick; ++n)
                if (pattern.events[n].key == e.key && pattern.events[n].pitch == e.pitch && pattern.events[n].slice == e.slice) { replaces = true; break; }
            if (!replaces && pattern.events.size() >= max_pattern_events) { c.notice(ui::Icon::Pattern, "Clip full"); return; }
            if (!grow_to_step(c, e.tick / pattern.q())) return;
        }
        roll_put_caret(pattern, ui, e.tick, spare_end(c.project, pattern, c.track().pattern));
        uint32_t length = ui.roll_new ? ui.roll_new : pattern.q();
        e.length = note_ticks(std::min(length, pattern.length - e.tick));
        // Velocity: roll_new_velocity 0 is "as played" (the pad's own); a fixed value overrides the pad's.
        e.velocity = ui.roll_new_velocity ? ui.roll_new_velocity : std::max<uint8_t>(velocity, 1);
        e.chance = ui.roll_new_chance;
        if (cutoff >= 0 && c.track().engine == EngineKind::Sampler) e.cutoff = uint8_t(std::min(cutoff, 100) + 1); // as Seq Record keeps it
        if (!pattern.add(e)) { c.notice(ui::Icon::Pattern, "Clip full"); return; }
        c.sync_pattern(ui.track, c.track().pattern);
    }
    int at = roll_focus(pattern, ui, lane);
    if (at >= 0) { // a (re-)focused note's length and chance are the next new note's
        ui.roll_new = uint16_t(std::min<uint32_t>(pattern.events[size_t(at)].length, 0xffff));
        ui.roll_new_chance = pattern.events[size_t(at)].chance;
        // Velocity is not taken from the note: roll_new_velocity is the user's own setting (0: as played), and
        // overwriting it here would discard a value set on the K2 card.
    }
    roll_follow(pattern, ui, lane);
    roll_select(pattern, ui, lane);
}

bool roll_erase(Context& c) {
    const int lane = roll_lane(c.track());
    if (roll_selected(c.ui, c.track().pattern)) { // the marked notes, one undo
        unsigned gone = 0;
        c.edit_pattern(c.ui.track, c.track().pattern, "Erase notes", [&] {
            gone = roll_marks_erase(c.pattern(), c.ui);
            c.sync_pattern(c.ui.track, c.track().pattern);
        });
        roll_select(c.pattern(), c.ui, lane);
        c.notice(ui::Icon::Trash, std::to_string(gone) + (gone == 1 ? " note" : " notes"));
        return true;
    }
    roll_select(c.pattern(), c.ui, lane);
    if (roll_focus(c.pattern(), c.ui, lane) < 0) return false;
    erase_event(c); // one undo, or part of a take; it says what went
    roll_select(c.pattern(), c.ui, lane);
    return true;
}

void roll_flag(Context& c, uint8_t flag) {
    auto& pattern = c.pattern();
    int at = roll_focus(pattern, c.ui, roll_lane(c.track()));
    if (at < 0) return;
    pattern.events[size_t(at)].flags ^= flag;
    c.sync_pattern(c.ui.track, c.track().pattern);
}

namespace {
constexpr uint32_t marks_gesture = 0x5E1EC700u; // the wheel's moves of the marks: one undo until another control

bool selected(Context& c) { return c.ui.page == PageId::Roll && roll_selected(c.ui, c.track().pattern); }
} // namespace

bool roll_selection_wheel(Context& c, int way) {
    auto& ui = c.ui;
    const int lane = roll_lane(c.track());
    if (selected(c) && ui.erase) return roll_marks_quantize(c, way); // Erase + wheel: toward the grid
    // Copied (Shift + Erase): the wheel walks the cursor to where Push pastes, and the marked notes stay (issue 137).
    if (selected(c) && ui.copying == UiState::Copying::Notes && !ui.shift) return false;
    if (selected(c) && !ui.roll_select) { // SELECT: the encoder walks, the marks stay
        if (ui.shift) ui.shift_used = true;
        c.touch_scope(pattern_scope(c.project, ui), marks_gesture | (ui.shift ? 1u : 0u));
        bool moved = ui.shift ? roll_marks_pitch(c.pattern(), ui, way, lane, roll_key_limit(c.track())) : roll_marks_move(c.pattern(), ui, way);
        if (!moved) { c.notice(ui::Icon::Ban, ui.shift ? "Out of range" : "At clip edge"); return true; } // no room to move them
        c.sync_pattern(ui.track, c.track().pattern);
        roll_select(c.pattern(), ui, lane);
        if (ui.shift) roll_hear_marks(c, true); // at their new pitch, once the wheel rests
        return true;
    }
    if (!ui.shift) return false;
    ui.shift_used = true;
    return roll_shift_wheel(c, way); // on an event: select it; else jump a beat (or bar), stopping at the next event
}

// Shift + wheel on Roll, no selection yet: an event in focus is selected (the marks become just it, as on
// Step Edit); else the cursor jumps a beat (a bar when Q is a quarter or longer), stopping at the next
// event's tick when one comes before the jump's end.
bool roll_shift_wheel(Context& c, int way) {
    auto& ui = c.ui;
    const int lane = roll_lane(c.track());
    auto& p = c.pattern();
    int at = roll_focus(p, ui, lane);
    if (at >= 0) { // on an event: select it
        roll_unmark(ui);
        ui.roll_mark_track = ui.track; ui.roll_mark_pattern = c.track().pattern;
        const auto& e = p.events[size_t(at)];
        ui.roll_marks[0] = {e.tick, e.key, e.pitch};
        ui.roll_marked = 1;
        c.notice(ui::Icon::Note, "1 note selected");
        return true;
    }
    unsigned q = p.q();
    unsigned beat = std::max(1u, c.project.beat_ticks(c.track().pattern));
    unsigned bar = std::max(1u, c.project.bar_ticks(c.track().pattern));
    uint32_t jump = q < ticks_per_quarter ? beat : bar; // a beat while Q is finer than a quarter, else a bar
    uint32_t from = roll_tick(p, ui, lane);
    int64_t target = int64_t(from) + way * int64_t(jump);
    for (const auto& e : p.events) { // the first event before the jump's end, if any
        if (e.tick >= p.length) break; // past the end: retained, not drawn, not a stop
        if (roll_row(e, lane) < 0) continue;
        int64_t t = int64_t(e.tick);
        if (way > 0 && t > int64_t(from) && t < target) target = t;
        if (way < 0 && t < int64_t(from) && t > target) target = t;
    }
    const unsigned spare = spare_end(c.project, p, c.track().pattern);
    roll_put_caret(p, ui, uint32_t(std::clamp<int64_t>(target, 0, int64_t(spare) * q - 1)), spare);
    roll_follow(p, ui, lane, spare);
    roll_select(p, ui, lane);
    return true;
}

void roll_shift_up(Context& c) {
    auto& ui = c.ui;
    if (ui.roll_marking) { // the marking done: the marks act now
        ui.roll_marking = false;
        unsigned n = unsigned(roll_marked_events(c.pattern(), ui).size());
        if (!n) roll_unmark(ui);
        else c.notice(ui::Icon::Note, std::to_string(n) + (n == 1 ? " note selected" : " notes selected"));
        return;
    }
    if (ui.shift_used) return;
    switch (roll_shift_tap(ui, c.track().pattern, c.now)) { // a Shift tap; two: SELECT
    case RollShiftTap::Cleared: c.notice(ui::Icon::Note, "Selection off"); break;
    case RollShiftTap::SelectOn: c.notice(ui::Icon::Note, "Push marks notes"); break;
    case RollShiftTap::SelectOff: {
        unsigned n = selected(c) ? unsigned(roll_marked_events(c.pattern(), ui).size()) : 0;
        c.notice(ui::Icon::Note, n ? std::to_string(n) + (n == 1 ? " note selected" : " notes selected") : std::string("Select off"));
        break;
    }
    case RollShiftTap::None: break;
    }
}

bool roll_pick(Context& c) {
    auto& ui = c.ui;
    if (ui.page != PageId::Roll || !ui.roll_select) return false;
    const int lane = roll_lane(c.track());
    int done = roll_toggle_mark(c.pattern(), ui, c.track().pattern, lane);
    if (!done) { c.notice(ui::Icon::Ban, roll_focus(c.pattern(), ui, lane) < 0 ? "No note here" : "128 notes max"); return true; }
    unsigned n = unsigned(roll_marked_events(c.pattern(), ui).size());
    c.notice(ui::Icon::Note, std::string(done > 0 ? "Marked" : "Unmarked") + ": " + std::to_string(n) + " SEL");
    return true;
}

bool roll_shift_down(Context& c) {
    auto& ui = c.ui;
    if (ui.page != PageId::Roll || !(ui.held_pads & 0xffffu) || !c.track().used()) return false;
    if (ui.sheet_open || ui.erase || ui.pad_bank || ui.mute || ui.seq_held || ui.ask != UiState::Ask::None || ui.copying != UiState::Copying::Off) return false;
    const auto& t = c.track();
    if (roll_lane(t) >= 0) return false; // 16 Levels on a kit: the pads are pitches of one pad
    auto& p = c.pattern();
    // The record belongs to the track and pattern the press wrote on: a selection change meanwhile (MIDI Remote,
    // a launch) voids it, so the cancellation cannot touch another pattern's note or length.
    const bool wrote_here = ui.roll_wrote_track == ui.track && ui.roll_wrote_pattern == t.pattern;
    if (ui.roll_pad_wrote >= 0 && (ui.held_pads >> ui.roll_pad_wrote & 1) && wrote_here) { // the press was to choose, not to write
        for (size_t n = p.lower(ui.roll_wrote.tick); n < p.events.size() && p.events[n].tick == ui.roll_wrote.tick; ++n)
            if (p.events[n].key == ui.roll_wrote.key && p.events[n].pitch == ui.roll_wrote.pitch) {
                p.events.erase(p.events.begin() + long(n));
                // The press may have grown the pattern to hold the note (NEW BAR): take the growth back too, so
                // cancellation restores the clip as it was, not just the note. The growth is kept apart from the
                // note's tick: the wheel may have moved the note back inside the old length.
                if (ui.roll_wrote_grew && ui.roll_wrote_length && ui.roll_wrote_length < p.length) {
                    p.length = ui.roll_wrote_length;
                    p.free = ui.roll_wrote_free;
                    p.fit_lanes();
                }
                break;
            }
        c.sync_pattern(ui.track, t.pattern);
    }
    ui.roll_pad_wrote = -1;
    ui.roll_wrote_length = 0;
    ui.roll_wrote_grew = false;
    std::vector<int> keys;
    for (unsigned pad = 0; pad < 16; ++pad)
        if (ui.held_pads >> pad & 1) { int key = pad_key(c.project, t, pad); if (key >= 0) keys.push_back(key); }
    if (keys.empty()) return false;
    ui.shift_used = true; // its release keeps the marks
    ui.held_note = -1;    // the cards act on the marks, not a lock
    unsigned slice = 0;
    if (int at = roll_focus(p, ui); keys.size() == 1 && at >= 0 && p.events[size_t(at)].key == keys[0]) slice = p.events[size_t(at)].slice;
    auto r = roll_mark_keys(p, ui, t.pattern, keys, slice);
    if (!r.notes) { c.notice(ui::Icon::Ban, keys.size() == 1 ? key_label(t, keys[0]) + ": no notes" : std::string("No notes")); return true; }
    std::string what = keys.size() == 1 ? key_label(t, keys[0]) : std::to_string(keys.size()) + " pads";
    if (r.slice) what += slice == slice_random ? std::string(" random slice") : " slice " + std::to_string(slice);
    const std::string count = std::to_string(r.notes) + (r.notes == 1 ? " note" : " notes");
    if (r.on) c.notice(ui::Icon::Note, what + ": " + (r.full ? std::string("128 max") : count));
    else c.notice(ui::Icon::Note, what + ": off");
    roll_select(p, ui, -1);
    return true;
}

void roll_hear_marks(Context& c, bool settle) {
    const auto& p = c.pattern();
    const uint32_t q = p.q(), from = roll_cursor(p, c.ui) * q;
    std::vector<Event> here, all;
    for (auto n : roll_marked_events(p, c.ui)) {
        const auto& e = p.events[n];
        all.push_back(e);
        if (e.tick >= from && e.tick < from + q) here.push_back(e);
    }
    c.preview_notes(here.empty() ? all : here, settle);
}

bool roll_selection_mute(Context& c) {
    if (!selected(c)) return false;
    if (c.ui.shift) c.ui.shift_used = true;
    bool muted = false;
    c.edit_pattern(c.ui.track, c.track().pattern, "Mute notes", [&] {
        muted = roll_marks_mute(c.pattern(), c.ui);
        c.sync_pattern(c.ui.track, c.track().pattern);
    });
    if (muted) c.notice(ui::Icon::SpeakerOff, "Notes muted");
    else c.notice(ui::Icon::Speaker, "Notes unmuted");
    return true;
}

bool roll_selection_repeat(Context& c) {
    if (!selected(c)) return false;
    if (c.ui.shift) c.ui.shift_used = true;
    unsigned hits = 0;
    c.edit_pattern(c.ui.track, c.track().pattern, "Ratchet notes", [&] {
        hits = roll_marks_ratchet(c.pattern(), c.ui);
        c.sync_pattern(c.ui.track, c.track().pattern);
    });
    c.notice(ui::Icon::Note, hits > 1 ? "Ratchet x" + std::to_string(hits) : std::string("Ratchet off"));
    return true;
}

} // namespace melodee
