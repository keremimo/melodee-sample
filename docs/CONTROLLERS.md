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

