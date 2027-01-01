// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Markus Sunela
#pragma once
#include "melodee/controller/controller.h"
#include "melodee/controller/launchkey_mk4_rules.h"
#include <cstdint>

// Novation Launchkey MK4 (25/37/49/61) and Mini MK4 driver.
// The DAW USB port is the control surface; the MIDI port uses normal MIDI-in.
// See docs/CONTROLLERS.md for the control map.
namespace melodee {
namespace controller {

class LaunchkeyMk4 : public Controller {
public:
    enum class PadMode : uint8_t { Daw, DawDrum }; // the device's CC 0x1D: 0x02 DAW, 0x0F DAW Drum
    enum class DawPage : uint8_t { Patterns, Scenes, MuteSolo, Steps, Count };
    enum class EncoderMode : uint8_t { Plugin, Mixer, Sends, Transport };
    enum class FaderMode : uint8_t { Volume = 1, Pan = 2 };
    enum class FaderButtonMode : uint8_t { Arm, Mute, Solo, Select };
    enum class DisplayLayout : uint8_t { Disable = 0, ParamName_TextValue = 1, Title_ParamName_TextValue, Title_NameGrid, ParamName_Value, Show = 0x7F };
    enum class LedMode : uint8_t { Static, Flashing, Pulsing };

    explicit LaunchkeyMk4(Context& c) : Controller(c) { replay_key.fill(-1); }

    // USER mode: a Custom mode on the pads, the encoders or the faders (mode_report()). Their CCs come on the MIDI
    // port, as set in Novation Components, and learned mappings take them there (Rack::user_port_cc).
    bool user_controls() const override { return custom != 0; }
    void attached(const MidiPortInfo& port) override;
    void detach(uint32_t now_ms) override;
    bool midi(const MidiPacket& packet, uint32_t now_ms) override;
    void lost(uint32_t now_ms) override;
    void output(MidiOutput& out, uint32_t now_ms) override; // the queued messages, and the CAPTURE replay's due notes

    // The surface's capabilities (Controller's virtuals): palette colour by note/CC, display text by SysEx.
    void set_pad_led(unsigned pad, LedColour colour, LedMode mode = LedMode::Static);
    void set_button_led(uint8_t id, LedColour colour, LedMode mode = LedMode::Static);
    void set_page_leds(); // shared page LEDs; Mini Shift instead shows previous/next used-track colours

    void show_temporary_text(const char* line1, const char* line2, const char* line3);

    void set_display_text(uint8_t target, uint8_t field, const std::string& text);
    // Fixed-buffer overload for the MIDI thread's motion paths (no allocation at the call site).
    void set_display_text(uint8_t target, uint8_t field, const char* text);
    void show_display(uint8_t target);
    void hide_display(uint8_t target);
    void hide_temporary(); // the temporary screen and the per-control displays, so the main screen shows
    void config_display(uint8_t target, DisplayLayout layout);
    void state_changed(uint32_t events, uint32_t now_ms) override; // Melodee changed: redraw what shows it

private:
    PadMode pad_mode = PadMode::Daw;
    DawPage daw_page = DawPage::Patterns;
    EncoderMode encoder_mode = EncoderMode::Plugin;
    FaderMode fader_mode = FaderMode::Volume;
    FaderButtonMode fader_button_mode = FaderButtonMode::Select;
    uint16_t encoder_page = 0, encoder_pages = 0; // the encoders' pages of 8; mappings store the same 16-bit page
    uint8_t fader_page = 0, fader_pages = 0; // eight track faders per page; the ninth is always master
    uint8_t pad_page = 0, pad_pages = 0; // the pads' pages of 16
    bool shift_held = false;
    uint8_t master_level = 100;  // the main volume last set here, initialized from settings on attach
    bool mini = false;            // "Mini" in the port name: the SysEx header's last byte is 13h, not 14h
    bool mini_track_flash = false; // keep the Mini track/Clip/Scene temporary through the pending ev_track redraw
    bool plugin_page_flash = false; // coalesce the page redraw through pending_events
    uint32_t launch_drawn = 0; // the playing Clip and waiting launches the pads last showed (poll_cache)
    unsigned params_drawn = 0; // plugin_params().serial the encoders last showed
    uint8_t value_dirty = 0;   // the plug-in encoders whose value text is stale (bit per encoder)
    std::array<int, 8> values_drawn {}; // the values the plug-in encoders' texts show
    uint8_t custom = 0; // the surfaces in a Custom mode: 1 the pads, 2 the encoders, 4 the faders
    // The Plugin page's first and last names, for the temporary page display.
    char plugin_page_first[17] {};
    char plugin_page_last[17] {};
    bool plugin_page_names_valid = false;

    // CAPTURE (0x4A): every DAW Drum pad note is buffered as it comes, whether or not Seq
    // Record is on; the button replays the buffer into the selected track as MIDI in, with
    // relative timing after the last gap longer than one bar (output() pumps the due ones).
    struct CaptureEvent { uint8_t pad = 0, velocity = 0; bool down = false; uint32_t at = 0; };
    struct CaptureScan {
        std::array<bool, 16> held {};
        bool quiet = false;
        uint32_t quiet_since = 0;
    };
    enum class CaptureHold : uint8_t { None, Note, Command };
    std::array<CaptureHold, 16> capture_hold {}; // the press's origin, so a mode change cannot lose its release
    std::array<CaptureEvent, 256> capture {}; // the running buffer, oldest first
    CaptureScan capture_boundary {}; // the scan state immediately before capture[0], across compaction/reset
    uint16_t capture_count = 0;
    std::array<CaptureEvent, 256> replay {}; // the take being sent to the DAW
    uint16_t replay_head = 0, replay_count = 0;
    uint32_t replay_start = 0, replay_first_at = 0;
    unsigned replay_panics = 0; // Context::midi_panics when the take started: a panic since then stops it
    // Replayed Note On track/key by pad (-1: closed). Note Off keeps that pair across track changes;
    // sustain follows the physical hold and ends when the take is sent and the pad is released.
    std::array<int, 16> replay_key {};
    std::array<uint8_t, 16> replay_track {};
    std::array<bool, 16> pad_down {};
    bool loop_led_on = false; // the Loop button's LED as last sent (output() keeps it in step with ui.edit_loop)
    uint8_t metronome_light = 0xff; // 0 off, 1 dim, 2 bright; 0xff forces the first draw
    static void capture_advance(CaptureScan& scan, const CaptureEvent& event);
    void capture_pad(unsigned pad, bool down, uint8_t velocity, uint32_t now_ms, bool buffer = true);
    void replay_capture(uint32_t now_ms);
    void end_replay_notes(); // every note the replay still has open ends: panic, lost port, detach

    static uint8_t channel_for_led_mode(LedMode mode);
    void pad(unsigned index, uint8_t velocity, bool down, uint32_t now_ms);
    void daw_pad(unsigned index, uint8_t velocity, bool down, uint32_t now_ms);
    void drum_pad(unsigned index, uint8_t velocity, bool down, uint32_t now_ms);
    void button(uint8_t cc, bool down, uint32_t now_ms);
    void encoder(unsigned index, int delta, uint32_t now_ms);
    void fader(unsigned index, uint8_t value, uint32_t now_ms);
    void mode_report(uint8_t cc, uint8_t value);
    void show_plugin_values(); // the value texts value_dirty marks, in the output pass
    void poll_cache() override; // the pads once a launch lands, the encoders once the plug-in list changes
    uint32_t launch_state() const; // the selected track's playing Clip and the waiting launches, packed
    void flash(const std::string& line0, const std::string& line1); // the display for a moment
    void flash(const char* line0, const char* line1); // fixed-buffer overload, no allocation
    void show_plugin_encoder_page(); // format the names captured by set_encoders(), plus the page number
    // Current track and active Clip, or active Scene on Scene launch.
    void show_track_name(bool temporary);
    void clear_button_led(uint8_t id); // stationary, flashing and pulsing all off

    void set_transport();
    void set_encoders();
    void set_transport_encoder(unsigned index); // one transport field set, shared by turns and redraws
    void set_pads();
    void set_faders();
    void set_metronome();
    void update_metronome(); // full-sized only: the MPC Tap Tempo beat phase, sampled on output passes
    void set_tracks();
    void set_encoder_buttons();
    void set_fader_buttons();
};

} // namespace controller
} // namespace melodee
