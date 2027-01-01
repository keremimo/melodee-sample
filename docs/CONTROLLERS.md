# External MIDI controllers

Melodee can be driven over USB by the **Novation Launchkey MK4** (25/37/49/61
and Mini MK4). Add devices in `src/melodee/controller/` with a class, a
`registry.h` entry and a `make_known()` case. The DAW USB port is the control
surface; the MIDI port uses normal MIDI-in.

## Choosing the controller — MIDI Config (Shift + Pad 8)

The **Controller** row picks who drives Melodee:

| Value | Meaning |
|---|---|
| Auto | any registered controller takes its port when it is plugged in |
| None | external controllers are ignored entirely |
| Launchkey MK4 | only the Launchkey's DAW port is claimed |
| Generic | every port no registered device claims attaches to the Generic fallback, which does nothing but the parameter mappings below |

The row is stepped with Minus/Plus or set with K1, like any other row. The
change is picked up on the next port scan (about a second).

## MIDI learn: mapping controls to plug-in parameters

The **Map param** row (Push, like MIDI Panic) ties a user control on the
attached controller to a plug-in parameter. User controls are those the device
leaves to the user (USER mode): a Generic device's CCs always, the Launchkey's
only in its Custom modes, so a mapping never overrides the controls Melodee
drives itself.

1. On a PLUGIN track, open its page (Edit on Stage's B1) and move the wheel
   so the row with the parameter you want is in view — the parameter in hand
   is the row's first card (K1).
2. MIDI Config (Shift + Pad 8), wheel to **Map param**, **Push**. The display
   says "Learning …" and the MPC shows `Learning <plug-in> <parameter> - move
   a control`.
3. Move a user control (on the Launchkey: an encoder, fader or pad in a
   Custom mode), which sends a **CC**. The mapping is stored and saved —
   `Mapped <parameter>` for example; the plug-in page then shows the CC.
4. Push on **Map param** again while the parameter is mapped: the mapping is
   removed.

Mappings come on two levels. A learn makes a **project** mapping: this
plug-in instance's parameter, saved with the project (a `MAPS` section after
the project's own, which older builds skip). A **global** mapping (Melodee's
settings, `mapN=` rows, every project) names the plug-in by its name and acts
on that plug-in on the selected track; where the selected track does not hold
it, the control does nothing. A project mapping of a control wins over a
global one. Both name the parameter by its stable id (its format's own
parameter id, as page files use), so they survive a plug-in update that
reorders its parameters; a mapping from an earlier build has only the
parameter's name, and does nothing where different parameters share it. Older DAW-control
mappings in Melodee's settings are dropped once, with the notice *Old mappings
dropped*: learn them again in a Custom mode.

MIDI Config's **Mappings** row (Push) lists them, `P` project and `G` global,
dim where the mapping acts on nothing now: **Erase + Push** removes one,
**Shift + Push** makes a project mapping global or a global one this project's
(the selected track's instance), and **Clear all** (after a question) removes
both levels. A project saved as an MPC project (`.xpj`) keeps no project
mappings.

While a mapping exists, the plug-in's page shows the CC (e.g. `cc 21 ch 1`)
next to the parameter's value. A mapped CC sets the parameter at once
(position = value; on the Launchkey, its Settings menu's Fader Pickup Type
picks up Custom-mode faders on the device). A learn that sees no motion for
10 s gives up. A mapped CC is always consumed, even when its target is absent,
asleep or refuses the write; only unmapped CCs use the normal MIDI-in
fallback. Mappings of the Launchkey's DAW-mode encoders and faders from earlier
builds are dropped at start, with a notice. Every plug-in parameter write (K1-K3,
a controller, a mapping, a plug-in's screen) goes through one path
(`Context::set_plugin_param`), which asks before changing a frozen track. Plug-in
parameters have no undo steps or Motion lanes in Melodee yet, mapped or not.

## Launchkey MK4

On attach the device is put in DAW mode and Melodee redraws its surface
whenever something on the MPC changes (track, pattern, mixer, transport,
metronome, the page in view). All controls run on the DAW port (channel 16
for encoders/faders and the buttons, channel 1 for DAW pads, channel 10 for
DAW Drum pads; mode reports on channel 7). A Custom mode (the mode report's
pads 5–8, encoders and faders 6–9) makes that surface the user's: its
controls send on the MIDI port what Novation Components sets, normal MIDI-in
takes them, and learned mappings act on their CCs (USER mode, above). The
mapping, display and LED behavior below is **hardware-unverified**.

- **Pads** (DAW mode): pick the selected track's Clip as the MPC's pads do
  (on Launch's bar, kept in the Scene in hand; the playing one green, the one
  waiting to play pulsing). **Func** (0x69) alone cycles the pad
  pages: Clip launch, Scene launch, Mute/Solo (the 16 pads are the tracks;
  Shift = solo), and Step edit (the Clip's steps at the bar in view). Scene
  pads call Melodee's global Scene launcher when **Sequences** is enabled;
  a kept Scene in hand is green and pulses while its launch waits for the bar.
  Other present Scenes use their own palette colour, or dim white when they
  have no colour; an empty in-hand Scene follows that same colour/plain rule.
  **Scene Launch** (0x68, arrow right) launches the current Scene directly.
  A Step pad moves the UI cursor to its step before toggling it and refreshes
  the pad LEDs immediately.
  **Page up/down** (0x6A/0x6B) step the pad page of 16. In DAW Drum / Drum
  modes the pads play the MPC's pads 1:1 through normal MIDI-in. Record remains
  the transport button (0x75).
- **Encoders** (relative CCs 0x55–0x5C): mode set on the device — **Plugin**
  turns the selected track's plug-in parameters, eight to a page (encoder page
  0x33/0x34). A Plugin page change shows a temporary three-line display: the
  page's first parameter, its last parameter, then the page number (for
  example `1/8`). **Mixer** track volumes then pans, bank by bank (encoder 1 on
  the first Mixer page is the master); **Sends** the four send buses A–D per
  track; **Transport** the playhead position, the row in view (Roll) and the
  edit loop's start/length.
- **Faders** (full-sized MK4, CCs 0x05–0x0D, nine): eight track faders, volume or
  pan, in pages of eight used tracks, plus the dedicated ninth **master**
  fader (0x0D) for main volume in every mode (full-sized Shift + page up/down
  steps the track pages). Melodee turns the device's own DAW fader pickup
  off (CC 0x46): a fader sets its value where it sits. A track fader or
  Mixer/Sends encoder writes as an MPC pot does (one undo step a gesture);
  Motion records it on the selected track only. **Fader buttons**
  (0x25–0x2C) are Arm/Mute/Solo/Select for those tracks; the ninth physical
  button 0x2D cycles them. Shift + 0x25/0x26 picks Volume/Pan.
- **Track navigation**: full-sized MK4s use dedicated previous/next track
  buttons 0x67/0x66; Shift + 0x6A/0x6B pages the faders. Mini uses Shift 0x3F:
  holding it shows the current track name and lights 0x6A/0x6B with the
  previous/next used track's colour, or completely off when there is none.
  Shift + 0x6A / 0x6B selects the previous/next used track, skipping unused
  slots, and shows a temporary current-track plus active Clip name (or active
  Scene name on Scene launch). Releasing Shift dismisses that overlay and
  restores the main display. Without Shift, both versions page the pads.
- **Buttons**: play 0x73, stop 0x74, record 0x75, loop 0x76 (edit loop on/off),
  metronome 0x4C (full-sized only; its LED follows the MPC Tap Tempo phase),
  undo 0x4D (Shift + undo = redo), **capture 0x4A** (replays buffered DAW Drum
  notes into the selected track as MIDI in, with relative timing after the last
  silent gap over one bar; a held note is not a gap, and recording is independent
  of Seq Record), and **quantize 0x4B** (Rec quantize on/off, LED lit while on).
- **Display**: shows the mode, the track/Clip in hand and each control's name
  and value. Temporary messages use three rows; their timeout remains the
  device's own setting.
- **LEDs**: palette colours — the assigned track colour on its pads and buttons,
  and a Scene's own colour where applicable. Static/flashing/pulsing modes are
  device-handled; the full-sized metronome is the exception, using Melodee's
  beat clock for the MPC Tap Tempo phase. An unavailable 0x6A/0x6B page or track
  direction clears stationary, flashing and pulsing output completely.

The output ring is bounded: when it is full, a redraw burst drops newer packets
rather than growing the queue, so final packet delivery under sustained mashing
is not guaranteed. A plug-in encoder's turn goes through `Context::apply` (as
an MPC pot's: a frozen track's ask, MOD learn) and reads the Rack's shared
parameter list; the list's refresh and the value texts still take the plug-in
rack's lock on the MIDI thread's output pass, and learned mappings on it on
their motion path. Shutdown has the same transport limit: `Rack::drained()`
means the controller ring was accepted by `MidiOutput`, not that ALSA wrote every
final DAW-mode-off byte; `EAGAIN`, short writes, or errors can leave it unsent.

Func's colour identifies the current DAW pad page; it is completely off in
DAW Drum / Drum, where no alternate DAW pad page is available:

| Pad page | Func LED |
|---|---|
| Clip launch | Green |
| Scene launch | Yellow |
| Mute/Solo | Red |
| Step edit | White |
