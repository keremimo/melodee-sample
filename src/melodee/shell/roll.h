// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/model/pattern.h"
#include "melodee/model/project.h"
#include "melodee/shell/ui_state.h"
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

// Roll (pages/roll_page.cpp), read from the pattern's events. The cursor is
// a tick (UiState::roll_at: a quarter of Q, or where a note starts) inside a
// step of Q (UiState::step_cursor, shared with Steps and Step Edit) and a
// pitch (UiState::roll_key); the event starting on that tick on that key is
// in focus. The view scrolls with the cursor a step at a time, never by the
// page, and its rows reach from the lowest note to the highest (roll_fit).
// The functions here are pure (tests/melodee.cpp); the ones that write the
// pattern take the Context.
namespace melodee {

class Context;

constexpr unsigned roll_columns = 16, roll_rows = 12;
constexpr unsigned roll_rows_max = 31; // the rows' floor: 126 px of rows at 4 px each
constexpr unsigned roll_quarters = 4;  // the wheel's stops in a step of Q

// Roll's zoom (Shift + K3), per track in UiState::roll_span: the ticks across the view. 0 is 16 steps of Q, as
// before the zoom; roll_all the whole pattern.
constexpr uint32_t roll_all = UINT32_MAX;
// The widths Shift + K3 stops at: 1 and 2 beats, 1, 2, 4 and 8 bars, each at least a step of Q and shorter than
// the pattern, then roll_all.
std::vector<uint32_t> roll_zoom_stops(const Pattern& pattern, unsigned bar_ticks, unsigned beat_ticks);
// The stop nearest the view's width now (by ratio; 16 steps of Q until a zoom is set).
unsigned roll_zoom_stop(const Pattern& pattern, const UiState& ui, unsigned bar_ticks, unsigned beat_ticks);
// The steps of Q across the view: 16 until a zoom is set, the whole pattern at roll_all, else the zoom's width
// (a step at least, the pattern at most).
unsigned roll_view_steps(const Pattern& pattern, const UiState& ui);
// A stop as the ZOOM card shows it: "1" "beat", "4" "bars", "ALL" "8 bars" (the pattern's bars, when whole).
struct RollZoomName { std::string value, unit; };
RollZoomName roll_zoom_name(const Pattern& pattern, uint32_t width, unsigned bar_ticks, unsigned beat_ticks);
// The steps kept in view beside the cursor: an eighth of the view (2 at 16 across).
inline unsigned roll_view_margin(unsigned steps) { return steps / 8; }

// 16 Levels on a kit track: one pad plays on all sixteen, each at a pitch of its own (Seq Record keeps them as that
// pad's key with the semitones in Event::pitch). Roll then has a row for each pitch, as a synth's roll, and shows
// only that pad's notes. `lane`: the pad's key, -1 for a roll of keys (a synth) or of pads (a kit).
inline int roll_lane(const Track& t) {
    return t.engine == EngineKind::Sampler && t.levels ? int(sampler_first_note + t.levels_pad % sampler_pads) : -1;
}
// The highest key the track's roll may show: a kit's pad keys reach sampler_last_key; a 16 Levels roll's pitch rows
// stop at 127, as roll_row clamps them, and so does every other track.
inline int roll_key_limit(const Track& t) {
    return t.engine == EngineKind::Sampler && roll_lane(t) < 0 ? int(sampler_last_key) : 127;
}
// A note's identity at its tick: its key, pitch and slice.
inline bool same_note(const Event& e, uint8_t key, int8_t pitch, uint8_t slice) { return e.key == key && e.pitch == pitch && e.slice == slice; }
// The row a note sits on: its key, or with a lane its pitch over C4 (60, an instrument's root); -1 off the roll.
inline int roll_row(const Event& e, int lane) {
    if (lane < 0) return e.key;
    return int(e.key) == lane ? std::clamp(60 + int(e.pitch), 0, 127) : -1;
}

// The cursor's step, inside the pattern.
unsigned roll_cursor(const Pattern& pattern, const UiState& ui);
// The cursor's step for the view: past the last step into the spare steps while the pattern can grow
// (UiState::roll_spare, shell/spare_bar.h), so a note lengthened past the end keeps its end in view.
unsigned roll_caret(const Pattern& pattern, const UiState& ui);
// The cursor's tick: UiState::roll_at while it lies in the cursor's step (in the spare steps past the pattern's
// end too, while the pattern can grow); else (the step set by another page) where the step's first note on roll_key
// starts, or the step's start.
uint32_t roll_tick(const Pattern& pattern, const UiState& ui, int lane = -1);
// The cursor onto `tick` (inside the pattern): its step and roll_at.
void roll_put_tick(const Pattern& pattern, UiState& ui, uint32_t tick);
// The view's cursor onto `tick`, which may lie past the pattern's end in the spare steps while the pattern can grow
// (`end_steps`: spare_end, shell/spare_bar.h): step_cursor stays on the last step, roll_spare carries the step.
void roll_put_caret(const Pattern& pattern, UiState& ui, uint32_t tick, unsigned end_steps);
// The wheel's next stop after `tick` going on (`way` > 0) or before it going back: the nearer of the next quarter of
// Q and the next tick a note starts on; -1 past the pattern's ends.
int64_t roll_stop(const Pattern& pattern, uint32_t tick, int way, int lane = -1);
// The rows in view: from the lowest note (or the cursor's key) to the highest, a row spare above and below;
// roll_rows at least, roll_rows_max at most (then the view scrolls with the cursor, UiState::roll_top).
struct RollFit {
    unsigned rows = roll_rows;
    int low = 0, high = 0; // the lowest and highest row of the notes and the cursor's key
    bool all = true;       // every note in view
};
RollFit roll_fit(const Pattern& pattern, const UiState& ui, int lane = -1);
// The first step in view, inside the pattern - or into the spare steps past its end while the pattern can grow
// (`end_steps`: spare_end; 0: the pattern's own steps only).
unsigned roll_first(const Pattern& pattern, const UiState& ui, unsigned end_steps = 0);
// The note in focus: its index in pattern.events, or -1 when none starts on the cursor's tick on roll_key.
int roll_focus(const Pattern& pattern, const UiState& ui, int lane = -1);
// The view onto the cursor: its step roll_view_margin steps from either edge (past the pattern's end into the spare
// steps while the pattern can grow, `end_steps`: spare_end); the rows roll_fit's, centred on the notes when they all
// fit, else the cursor's key a row from the top or bottom.
void roll_follow(const Pattern& pattern, UiState& ui, int lane = -1, unsigned end_steps = 0);
// Step Edit's selection (step_event) onto the note in focus, so its card, fader and erase functions act on it.
void roll_select(const Pattern& pattern, UiState& ui, int lane = -1);
// Roll opening on a pattern whose notes all lie outside the rows in view (a bass line in octave 2 under a cursor left
// on C4): the cursor's pitch goes to the note nearest its step in time, so the page opens on the notes. Left as it
// was when one is in view, or the pattern is empty.
void roll_open(const Pattern& pattern, UiState& ui, int lane = -1);
// The wheel, `way` detents: each to the next note of the chord on the cursor's tick (up going on, down going back),
// past the last to the next stop (roll_stop: a quarter of Q, or a note's start between), onto its lowest note going on
// and its highest going back; a stop without notes keeps the pitch. Stops at the pattern's ends. `gain` (the wheel
// turned fast, wheel_gain): a detent goes on over up to that many stops without notes, halting on the first with one.
void roll_step(const Pattern& pattern, UiState& ui, int way, int lane = -1, unsigned gain = 1);
// The selection (UiState::roll_marks). Marks count while they are of this track's pattern `pattern`.
inline bool roll_selection(const UiState& ui, unsigned pattern) {
    return ui.roll_marked && ui.roll_mark_track == ui.track && ui.roll_mark_pattern == pattern;
}
// Shift let go after marking: the marks act (the wheel moves them, and so on).
inline bool roll_selected(const UiState& ui, unsigned pattern) { return roll_selection(ui, pattern) && !ui.roll_marking; }
inline void roll_unmark(UiState& ui) { ui.roll_marked = 0; ui.roll_marking = false; }
// Event `n` is marked.
bool roll_is_marked(const Pattern& pattern, const UiState& ui, size_t n);
// The marked notes still in the pattern: their indexes in pattern.events, in order.
std::vector<size_t> roll_marked_events(const Pattern& pattern, const UiState& ui);
// Shift + wheel: walks `way` detents, marking the note in focus at the start and at each detent (another pattern's
// marks dropped first).
void roll_mark_walk(const Pattern& pattern, UiState& ui, int way, unsigned pattern_index, int lane = -1, unsigned gain = 1);
// The marked notes `way` steps of Q later (earlier), hopping over notes of the same row in their way; false when one
// would leave the pattern. The cursor goes with them.
bool roll_marks_move(Pattern& pattern, UiState& ui, int way);
// The marked notes `way` rows up (down), hopping over notes in their way; false when one would leave the rows
// (0..max_key, or with a lane -48..48 semitones). The cursor's pitch goes with them.
bool roll_marks_pitch(Pattern& pattern, UiState& ui, int way, int lane, int max_key, int hop = 1); // hop 12: by octaves
// Shift + K1 NUDGE with notes marked: the marked notes `ticks` later (earlier), all or none; false when one would
// leave the pattern or land on a note of its key and pitch. The cursor goes with them.
bool roll_marks_shift(Pattern& pattern, UiState& ui, int64_t ticks);
// The marked note NUDGE reads: the note in focus when it is marked, else the first marked; -1 with none marked.
int roll_marks_lead(const Pattern& pattern, const UiState& ui, int lane = -1);
// Pads held, then Shift (issue 110): the notes of `keys` (the held pads' keys) in track `ui.track`'s pattern
// `pattern_index` marked, added to the marks there; when they are all marked already, unmarked. `slice` (n + 1, 0
// none) with one key: that chopped slice's notes first, then (all of them marked) every note of the key, then none.
// Marks of another pattern are dropped first; at most roll_marks_max stay.
struct RollPadMarks {
    unsigned notes = 0; // the notes acted on
    bool on = false;    // marked (else unmarked)
    bool slice = false; // a slice's notes only
    bool full = false;  // some not marked: roll_marks_max reached
};
// SELECT's Push: the note in focus marked, or unmarked when it is; 1 marked, -1 unmarked, 0 none there (or
// roll_marks_max reached). Marks of another pattern are dropped first.
int roll_toggle_mark(const Pattern& pattern, UiState& ui, unsigned pattern_index, int lane = -1);
// A Shift tap on Roll at `now` (ms): in SELECT it leaves SELECT (the marks stay); a second tap within
// roll_double_tap_ms turns SELECT on with the marks the first tap cleared; else it clears the marks.
constexpr uint32_t roll_double_tap_ms = 400;
enum class RollShiftTap { None, Cleared, SelectOn, SelectOff };
RollShiftTap roll_shift_tap(UiState& ui, unsigned pattern_index, uint32_t now);
RollPadMarks roll_mark_keys(const Pattern& pattern, UiState& ui, unsigned pattern_index, const std::vector<int>& keys, unsigned slice = 0);
// The marked notes out of the pattern, in order; and the marks onto a list of notes (their new place).
std::vector<Event> roll_take_marked(Pattern& pattern, const UiState& ui);
void roll_remark(UiState& ui, const std::vector<Event>& events);
// The marked notes out of the pattern; how many went. The marks are cleared.
unsigned roll_marks_erase(Pattern& pattern, UiState& ui);
// Mute on the marked notes: all muted when any played, else all played again; true when they are muted now.
bool roll_marks_mute(Pattern& pattern, const UiState& ui);
// Note Repeat on the marked notes: their ratchet the next of 1, 2, 3, 4, 6, 8 after the first's; the hits set.
unsigned roll_marks_ratchet(Pattern& pattern, const UiState& ui);
// K2 on the marked notes: their lowest and highest velocity; false with none marked.
bool roll_marks_span(const Pattern& pattern, const UiState& ui, int& low, int& high);
// K2 on the marked notes: every velocity moved by as much, the lowest to `low` (60, 85, 100 to 70: 70, 95, 110).
// `low` is held to 1 .. 127 - (high - low), so no note stops at 1 or 127 and the spacing stays. True when one changed.
bool roll_marks_velocity(Pattern& pattern, const UiState& ui, int low);

// The cursor's key `rows` up (down), held to 0 .. key_limit (roll_key_limit): with the pads when Minus / Plus move
// them. `end_steps` (spare_end): the caret stays in the spare steps when it is there.
void roll_key_move(const Pattern& pattern, UiState& ui, int rows, int lane = -1, unsigned end_steps = 0, int key_limit = 127);
// The cursor's key a row up (down): roll_key_move by one, for a controller's row encoder.
inline void roll_pitch(const Pattern& pattern, UiState& ui, int way, int lane = -1, unsigned end_steps = 0, int key_limit = 127) {
    roll_key_move(pattern, ui, way > 0 ? 1 : -1, lane, end_steps, key_limit);
}
// Minus / Plus held + wheel `way`, from `tick`: Minus a bar's start (on: the next; back: this bar's, or the one
// before when on it); Plus (`ends`) a bar's last step of `q` (on: this bar's, or the next when on it; back: the
// last before it). May fall before 0 or past the pattern. `grid` (Step Edit: `q`, where Q does not divide the bar):
// a start the first tick of it at or after the bar's, an end the last before the next bar's.
inline int64_t bar_stop(int64_t tick, int64_t bar, int64_t q, bool ends, int way, int64_t grid = 1) {
    auto down = [](int64_t a, int64_t b) { return a / b - (a % b < 0); };
    auto up = [&](int64_t t) { return down(t + grid - 1, grid) * grid; };
    auto stop = [&](int64_t k) { return ends ? up((k + 1) * bar) - q : up(k * bar); }; // bar k's
    int64_t k = down(tick, bar) + (way > 0 ? -1 : 1);
    if (way > 0) while (stop(k) <= tick) ++k;
    else while (stop(k) >= tick) --k;
    return stop(k);
}
// Shift + B2's mode: the wheel walks steps of Q only, keeping the pitch, not stopping on the notes in them.
void roll_walk(const Pattern& pattern, UiState& ui, int way, int lane = -1);
// Where a tick sits as the MPC counts it: bar.beat.step of Q within the beat ("2.2.3"), 1-based.
std::string roll_position(uint32_t tick, unsigned bar_ticks, unsigned beat_ticks, unsigned q);

// A pad or a MIDI key played on Roll, heard already: with Seq Record armed (UiState::rec_armed) it writes (roll_write);
// else, stopped or playing, only the cursor goes to its row, onto the note there if one starts on the cursor's tick.
// The first on an empty place since Roll opened says "Arm to write".
void roll_play(Context& c, int key, uint8_t velocity, int pitch = 0, int cutoff = -1);
// The write itself: `key` at the cursor's tick, NEW NOTE long, or the note there focused if it is already written. With 16 Levels on a
// kit (roll_lane), the levels pad's key at `pitch` semitones, with the level's cutoff (-1 the pad's own).
void roll_write(Context& c, int key, uint8_t velocity, int pitch = 0, int cutoff = -1);
// The held note of pad `pad` (UiState::roll_held): its place there, or -1.
inline int roll_held_index(const UiState& ui, int pad) {
    for (unsigned k = 0; k < ui.roll_held_count; ++k) if (ui.roll_held[k].pad == pad) return int(k);
    return -1;
}
// No pad held on a note: the held notes forgotten.
inline void roll_drop_held(UiState& ui) { ui.held_note = -1; ui.roll_held_count = 0; }
// Pad `pad` held on note `e` of track `track`'s pattern `pattern_no`, written by its press (`wrote`) or not: the note's
// identity kept (UiState::roll_held), after the others held; it is UiState::held_note. Another track's or pattern's
// held notes are dropped first.
inline void roll_hold(UiState& ui, unsigned pad, const Event& e, int lane, unsigned track, unsigned pattern_no, bool wrote = false) {
    if (ui.held_track != track || ui.held_pattern != pattern_no) ui.roll_held_count = 0;
    if (int k = roll_held_index(ui, int(pad)); k >= 0) { // pressed again: to the end
        std::copy(ui.roll_held.begin() + k + 1, ui.roll_held.begin() + ui.roll_held_count, ui.roll_held.begin() + k);
        --ui.roll_held_count;
    }
    if (ui.roll_held_count >= ui.roll_held.size()) return;
    ui.roll_held[ui.roll_held_count++] = {int8_t(pad), true, wrote, int32_t(e.tick), int16_t(roll_row(e, lane)), e.key, e.pitch, e.slice};
    ui.held_track = uint8_t(track); ui.held_pattern = uint8_t(pattern_no);
    ui.held_note = int8_t(pad);
}
// Pad `pad` let go: its note stays, out of the wheel's and the cards' hands; held_note the last still held. With none
// held, the held notes are forgotten.
inline void roll_let_go(UiState& ui, unsigned pad) {
    if (roll_held_index(ui, int(pad)) < 0) return;
    ui.held_note = -1;
    for (unsigned k = 0; k < ui.roll_held_count; ++k) {
        auto& h = ui.roll_held[k];
        if (h.pad == int(pad)) h.down = h.wrote = false;
        if (h.down) ui.held_note = h.pad;
    }
    if (ui.held_note < 0) ui.roll_held_count = 0;
}
// Held note `k` (-1: held_note's) by its identity (roll_hold): its index in pattern.events, or -1. The retained track
// and pattern must still be the selection (`pattern_no`), or -1: a change mid-hold invalidates the identity.
int roll_held_event(const Pattern& p, const UiState& ui, int lane, uint8_t pattern_no, int k = -1);
// The view onto the far end of the notes held down (roll_follow onto that step, the cursor left where it is); none
// held: onto the cursor.
void roll_follow_held(const Pattern& pattern, UiState& ui, int lane, unsigned end_steps, uint8_t pattern_no);
// The view's first column roll_follow_held would set, the view left as it is.
unsigned roll_first_held(const Pattern& pattern, const UiState& ui, int lane, unsigned end_steps, uint8_t pattern_no);
// While pads are held on their notes, the wheel reshapes them all: one step of Q a detent; turned below one step, a
// note's start moves a step earlier. The cursor stays. False when no pad is held, so the wheel keeps its own job.
bool roll_entry_wheel(Context& c, int delta);
// The last held pad let go: the cursor just past the longest held note's end (the "track head").
void roll_after_note(Context& c);
// The wheel with the caret in the spare steps (UiState::roll_spare >= 0): whole steps of Q within the room the
// pattern can grow to, so the wheel does not teleport the caret back into the pattern (roll_edit.cpp).
void roll_spare_wheel(Context& c, int delta);
// Erase tapped alone, Delete on the sheet: the marked notes go, else the note in focus (one undo); false when none.
bool roll_erase(Context& c);
// The sheet: accent, slide or tie on the note in focus, on or off.
void roll_flag(Context& c, uint8_t flag);
// The selection's jobs with the Context: the wheel (moves; Shift: pitch, or marks while marking), Shift let go (marking
// ends; a tap clears the marks), Mute and Note Repeat pressed (false when there is no selection: their own job).
bool roll_selection_wheel(Context& c, int way);
// Minus / Plus held + wheel with notes marked (not in SELECT): the marks a bar on (back); false with none.
bool roll_marks_bar(Context& c, int way);
// The wheel's pace on Roll (wheel_gain): 1 turned slowly, up to 64 turned fast.
unsigned roll_wheel_gain(Context& c, int way);
void roll_shift_up(Context& c);
// Shift pressed with pads held on Roll (issue 110): their notes marked (or unmarked; a chopped pad: the slice in focus
// first, roll_mark_keys), and a note the held pad's press just wrote taken back out. False when it is not that.
bool roll_shift_down(Context& c);
// SELECT's Push: the note in focus marked or unmarked; false when SELECT is off (Push's own job).
bool roll_pick(Context& c);
bool roll_selection_mute(Context& c);
bool roll_selection_repeat(Context& c);
// Settings > SEQ > Note preview: the marked notes in the cursor's step heard once (none there: the first marked);
// `settle`: once the wheel rests.
void roll_hear_marks(Context& c, bool settle);

} // namespace melodee
