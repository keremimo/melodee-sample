// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Markus Sunela
#pragma once
#include "melodee/controller/mappings.h"
#include "melodee/controller/registry.h"
#include "melodee/shell/context.h"
#include "melodee/engine/engine_host.h"
#include "melodee/plugin/plugin_panel.h"
#include "runtime/app.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// External MIDI controllers. Rack::midi takes matched packets before normal MIDI-in.
// scan_ports() attaches the first interface and claims the rest; outbound messages use
// the first claimed address that accepts them.
namespace melodee {
namespace controller {

// RGB colour; devices without RGB map it to their palette.
struct LedColour { uint8_t r = 0, g = 0, b = 0; };

// What changed on Melodee, so the surfaces can redraw: Controller::state_changed takes a
// mask of these (Context::surface fires them; the Rack broadcasts).
enum SurfaceEvent : uint32_t {
    ev_track = 1u << 0,     // the selected track
    ev_pattern = 1u << 1,   // the active pattern (launched or picked)
    ev_mixer = 1u << 2,     // a track's mute, solo, level, pan
    ev_colour = 1u << 3,    // the palette (the tracks' colours)
    ev_transport = 1u << 4, // play, stop, record
    ev_metronome = 1u << 5, // the click
    ev_editor = 1u << 6,    // the page in view, the Roll / Step Edit caret and its content
};

// The selected track's plug-in parameters in shown order, one copy for every controller: Rack refreshes it
// on its output pass, so a control's turn reads it without the plug-in rack's lock.
struct PluginParams {
    uint8_t track = 0xff, entry = no_plugin; // no_plugin: the selected track has none
    uint32_t generation = 0;                 // the plug-in's the list was read from
    unsigned rack_changes = 0;               // PluginRack::changes() when refreshed
    unsigned serial = 0;                     // counts the refreshes of the list (not of the values)
    uint32_t values_at = 0;                  // when the values were last read
    std::vector<std::string> names, ids;     // ids: stable (getParameterID)
    std::vector<int> indices;                // in the plug-in; -1 a row's spare slot
    std::vector<uint16_t> steps;             // 0: continuous
    std::vector<int> values;                 // 0..plugin_param_max; a turn updates its own at once
    unsigned count() const { return unsigned(std::min(names.size(), values.size())); }
};

class Controller {
public:
    virtual ~Controller() = default;

    // registry.h's index this controller is (set by make_known); 0xfe for the Generic fallback.
    unsigned known_index = 0xff;
    // Surface events since the last output pass: Rack::output runs the redraw (state_changed()).
    uint32_t pending_events = 0;
    // Refresh a stale plugin_params on Rack::output's MIDI-thread pass; a device implementation
    // marks pending_events itself when the refresh should re-push the display. Default: nothing.
    virtual void poll_cache() {}

    // The first interface: claims its address and sets the device up (DAW mode on, ...).
    void attach(const MidiPortInfo& port) { claim(port); if (!attached_) { attached_ = true; attached(port); } }
    // Another interface of the same device (e.g. its DAW Out beside the DAW In): claimed too.
    void claim(const MidiPortInfo& port) {
        if (std::find(port_addresses.begin(), port_addresses.end(), port.address) == port_addresses.end())
            port_addresses.push_back(port.address);
    }
    bool is_port(const MidiPortInfo& port) const {
        return std::find(port_addresses.begin(), port_addresses.end(), port.address) != port_addresses.end();
    }
    // Whether `port` is on the same device (ALSA card, "hw:N") as a claimed interface.
    bool same_device(const MidiPortInfo& port) const {
        const auto card = [](const std::string& address) { return std::string_view(address).substr(0, address.find(',')); };
        for (const auto& address : port_addresses) if (card(address) == card(port.address)) return true;
        return false;
    }

    // Rack's shared plug-in parameter list, set before attach().
    void share(PluginParams& params) { shared_params = &params; }

    // The controller is found and port(s) are claimed. Configure the controller.
    virtual void attached(const MidiPortInfo& port) { (void)port; }
    // The controller will be released. Restore the controller back to the normal state. Free resources.
    virtual void detach(uint32_t now_ms) { (void)now_ms; }
    // The controller was lost. Free resources.
    virtual void lost(uint32_t now_ms) { (void)now_ms; }
    // Melodee MIDI panic. Turns every note off on the device's channels.
    virtual void panic(uint32_t now_ms) { (void)now_ms;
        for (uint8_t ch = 0; ch < 16; ++ch) {
            const uint8_t off[] {uint8_t(0xB0 | ch), 123, 0};
            queue(off, 3);
        }
    }
    // Sends the queued MIDI messages.
    virtual void output(MidiOutput& out, uint32_t now_ms) { (void)now_ms; send_queued(out); }
    // Sends the queued messages now: a let-go controller's reset (its lost()'s DAW mode off) goes
    // out while a port still takes it, before the controller and its queue are destroyed.
    bool flush(MidiOutput& out) { return send_queued(out); } // false: a packet stays (full or gone port)
    // The rack stamps and reads the let-go time (dying_): the reset retries until it goes out or
    // the wait ends, so a gone port cannot retain the controller forever.
    void mark_dying(uint32_t now_ms) { dying_since = now_ms; }
    uint32_t dying_at() const { return dying_since; }
    // Called every time a MIDI packet arrives to any of the claimed ports.
    // Returns true if the packet was handled, false if Melodee should still treat the packet
    // normally.
    virtual bool midi(const MidiPacket& packet, uint32_t now_ms) = 0;
    // Something on Melodee changed (a mask of SurfaceEvent): redraw the surface where it shows.
    virtual void state_changed(uint32_t events, uint32_t now_ms) { (void)events; (void)now_ms; }

    // ---- MIDI learn: plug-in parameter mappings (mappings.h) ----
    // Registered needle ("Generic" for the fallback), cached for MIDI-thread lookups.
    const std::string& device_id() const;
    // Learn the next user control's CC as the parameter's project mapping (mapping_store.h); expires after learn_ms.
    void map_plugin_parameter(const std::string& plugin, const PluginParamTarget& param, uint32_t now_ms);
    bool learning_parameter() const { return !learn_plugin.empty(); }
    // Expire a pending learn; signed subtraction keeps the deadline comparison rollover-safe.
    void expire_learn(uint32_t now_ms) {
        if (!learn_plugin.empty() && int32_t(now_ms - learn_until) >= 0) learn_plugin.clear();
    }
    // Disarm a pending learn at once (MIDI Config's unmap, via Rack::cancel_learn).
    void cancel_learn() { learn_plugin.clear(); learn_until = 0; }
    // Whether the device's controls are the user's now (USER mode): learned mappings are learnt and act only then,
    // so they never override the device's own Melodee controls. A generic device's always are; the Launchkey's
    // in its Custom modes.
    virtual bool user_controls() const { return true; }
    // A user control's CC (the Rack: from any of the device's ports): learnt while a learn is in hand, else its
    // mapping's parameter set. False when not a user control or not mapped: normal MIDI-in takes it.
    bool user_cc(unsigned channel, unsigned cc, unsigned value);
    // Parses status, channel, note and velocity from a MIDI packet.
    static bool parse_midi(const MidiPacket& packet, uint8_t& status, uint8_t& channel, uint8_t& note, uint8_t& velocity);

protected:
    Context& context;
    // SysEx message header for the device.
    std::vector<uint8_t> sysex_header;
    // Every interface claimed by the controller.
    std::vector<std::string> port_addresses;
    // Reset retry deadline; a gone port cannot retain the controller forever.
    uint32_t dying_since = 0;
    // Whether the controller is attached.
    bool attached_ = false;
    // Bounded output ring for the RT MIDI thread: no allocation, locks or file I/O here or in
    // state_changed(). An unaccepted packet stays at the head for the next output pass. When full,
    // the newest packet is dropped; a dropped tail cannot break a queued SysEx sequence.
    // Room for an attach's setup and full redraw at once, with margin.
    static constexpr size_t out_capacity = 512;
    std::array<MidiPacket, out_capacity> out_ring {};
    size_t out_head = 0, out_count = 0;
    // The controller's track index to Melodee track numbering mapping.
    int8_t track_indices[track_count] {};
    // How many tracks are actually configured and in use in Melodee.
    uint8_t tracks_used = 0;
    // Active track using the controller's index.
    int8_t track_active = -1;
    // MIDI learn in hand: the plug-in and parameter the next control motion maps to.
    std::string learn_plugin; // "" : no learn in hand
    PluginParamTarget learn_target;
    uint32_t learn_until = 0;

    // Updates the track indices.
    void update_tracks();
    // Finds the Melodee track index (only actually used tracks) for the given controller track
    // index. Returns -1 for -1 input or if the track is not configured in Melodee.
    int8_t to_melodee_index(int8_t controller_track) const {
        if (controller_track >= 0 && unsigned(controller_track) < tracks_used)
            return track_indices[controller_track];
        return -1;
    }
    // Finds the controller track index for the given Melodee track index, or -1.
    int8_t from_melodee_index(int8_t melodee_track) const {
        if (melodee_track < 0 || unsigned(melodee_track) >= track_count)
            return -1;
        for (uint8_t index = 0; index < tracks_used; index++)
            if (track_indices[index] == melodee_track)
                return index;
        return -1;
    }
    // The nearest configured track from Melodee track index going `way`, or -1 when there is
    // none (only kit, plug-in, keygroup, MIDI and audio tracks count as configured).
    int8_t neighbour_track(uint8_t track, int8_t way) const;

    // The track's name, or T1..Tn. Melodee track index. The buffer variant allocates nothing.
    void track_name_of(int8_t track, char* buf, size_t size);
    std::string track_name_of(int8_t track) { char buf[32]; track_name_of(track, buf, sizeof buf); return buf; }

    // Dimmer/lighter version of the colour, each component multiplied by fraction f.
    static LedColour dim(LedColour c, float f) { return {uint8_t(c.r * f), uint8_t(c.g * f), uint8_t(c.b * f)}; }

    bool playing() { return context.host.playing(); }
    bool played_song() { return context.played_song || context.ui.locate > 0; }
    bool recording() { return context.ui.recording; }
    bool armed() { return context.ui.rec_armed; }

    explicit Controller(Context& c) : context(c) {}

    // The name for `key` on track t: a note name, e.g. D#3, or a pad name, e.g. B08. No allocation.
    void key_name(const Track& t, int key, char* buf, size_t size);

    const PluginParams& plugin_params() const { return *shared_params; }
    // Turns the selected track's plug-in parameter `shown` by `detents` as its pot on the MPC does (Context::apply:
    // a frozen track's ask, MOD learn): a stepped parameter a step a detent, else
    // 1/128 of its range. False when the track has no such parameter.
    bool turn_plugin_param(unsigned shown, int detents);

    // Queues the supplied bytes as a MIDI message.
    void queue(const uint8_t* bytes, unsigned size);
    // Queues a SysEx message: sysex_header + bytes + 0xF7.
    void queue_sysex(const uint8_t* bytes, unsigned size);
    // Drops every queued outbound packet (the port went away: its stale LED and display
    // updates die with it).
    void clear_out() { out_head = 0; out_count = 0; }
    void queue_note_on(uint8_t channel, uint8_t note, uint8_t velocity);
    void queue_cc(uint8_t channel, uint8_t cc, uint8_t value);

    // A MIDI level as dB text, e.g. "-6.0 dB".
    static std::string level_to_db_text(uint8_t level);

    // Sends the queued packets out, oldest first, each to the first claimed interface that
    // takes it; a packet no port takes (its queue full) stays at the head for the next
    // output pass. False when a packet was left unsent or no port is claimed.
    bool send_queued(MidiOutput& out);

private:
    bool learn_capture(unsigned channel, unsigned cc); // the CC as the learn in hand's mapping
    // device_id()'s cache (the registry index is set before attach, so it never changes after).
    mutable std::string device_id_cache;
    PluginParams* shared_params = nullptr;
};

// The connected controllers, one per matched device (however many interfaces it exposes).
// Every call but drained() comes under the Shell's lock.
class Rack {
public:
    explicit Rack(Context& c) : context(c) {}
    bool midi(const MidiPortInfo& port, const MidiPacket& packet, uint32_t now_ms); // true: a controller took it
    void lost(uint32_t now_ms);   // an input went away: the next scan_ports() lets go what is gone
    void detach(uint32_t now_ms); // release the controllers and drain their final output on shutdown
    bool drained() const { return !release_pending.load(std::memory_order_acquire); } // shutdown may stop after this
    // Attach matching controllers and claim their interfaces.
    void scan_ports(const std::vector<MidiPortInfo>& ports, uint32_t now_ms);
    void output(MidiOutput& out, uint32_t now_ms);
    void panic(uint32_t now_ms);
    // Something on Melodee changed: marks the controllers' pending redraws, run in output().
    void state_changed(uint32_t events);
    // A CC from a port of an attached registered device that it does not claim (the Launchkey's MIDI port, where its
    // Custom modes send): that controller's user_cc(). False: normal MIDI-in takes it.
    bool user_port_cc(const MidiPortInfo& port, const MidiPacket& packet, uint32_t now_ms);
    // Arm MIDI learn on the first attached controller (MIDI Config's Map row, via
    // Context::controller_learn); false when no controller is attached.
    bool learn_plugin_param(const std::string& plugin, const PluginParamTarget& param, uint32_t now_ms);
    // Disarm every controller's pending learn (MIDI Config's unmap, via Context::controller_learn_cancel).
    void cancel_learn();
private:
    // A controller fault: log the first, then disable the subsystem - claimed ports keep being
    // swallowed (Rack::midi) so DAW traffic never leaks into the normal MIDI-in, and no handler
    // runs. Rack::lost() (the device unplugged) clears it: a replug retries with a fresh controller.
    void fault(const char* where, const char* what);
    // The fixed port table's answer for a packet's port: -1 none, -2 Generic, >=0 a registered
    // index. A port no scan has seen yet is matched on the spot, uncached.
    int port_match(const MidiPortInfo& port) const;
    // A new controller for `match`, attached on `port`; null when the registry has none.
    Controller* attach_new(int match, const MidiPortInfo& port);
    // Let a controller go: its reset (DAW mode off) is flushed by output(), then it is destroyed.
    void release(std::unique_ptr<Controller> c, uint32_t now_ms, bool detached);
    // Runs `f`, a fault (see fault()) when it throws; false then.
    template <class F> bool guarded(const char* where, F&& f);
    void refresh_plugin_params(uint32_t now_ms); // the list when the track, its plug-in or the rack moved; values every 100 ms
    Context& context;
    PluginParams plugin_params;
    std::vector<std::unique_ptr<Controller>> controllers;
    // Released controllers stay until output flushes their DAW-mode-off reset while a port accepts it.
    std::vector<std::unique_ptr<Controller>> dying_;
    // Fixed port/match table: known-packet lookup allocates nothing. A previously unseen port
    // is matched on the spot, uncached.
    static constexpr size_t max_known_ports = 32;
    struct PortEntry {
        char address[64] {};
        char name[128] {};
        bool input = false, output = false;
        int match = -1; // -1 none, -2 Generic, >=0 registry index
    };
    std::array<PortEntry, max_known_ports> port_table {};
    size_t port_count = 0;
    uint8_t scanned_mode = 0xff;
    bool ports_known = false;
    uint32_t last_scan_ms = 0;
    bool faulted = false;
    // Exit blocks port rescans/reattach while the final DAW-mode-off packets drain. The
    // service thread reads drained() so it cannot stop the MIDI thread before that output pass.
    bool detaching = false;
    std::atomic<bool> release_pending {false};
};

} // namespace controller
} // namespace melodee
