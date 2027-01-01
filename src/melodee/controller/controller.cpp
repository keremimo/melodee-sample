// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Markus Sunela
#include "melodee/controller/controller.h"
#include "melodee/controller/generic_controller.h"
#include "melodee/controller/launchkey_mk4.h"
#include "melodee/shell/program_in.h" // learn_ms
#include "melodee/plugin/plugin_rack.h"
#include "melodee/model/sampler.h"
#include "melodee/model/scales.h"
#include "melodee/shell/playheads.h"
#include "melodee/shell/project_store.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace melodee {
namespace controller {

namespace {
// Which registered controller a port of `name` is, honouring MIDI Config's Controller row
// (Settings::controller: 0 Auto any, 1 None, 2+n only registered n, then Generic for the
// ports no needle claims); -1 for none, -2 for the Generic fallback.
int match_index(const std::string& name, uint8_t mode) {
    if (mode == 1) return -1;
    bool registered = false; // a registered device's own port is never the Generic fallback's
    for (unsigned n = 0; n < known_count(); ++n)
        if (known_port(name, n)) {
            registered = true;
            if (mode == 0 || int(mode) - 2 == int(n)) return int(n);
        }
    if (registered) return -1; // the row excludes this device: its port stays unclaimed, not Generic's
    if (is_generic_mode(mode)) return -2; // Generic selected: the ports no needle claims
    return -1;
}
// The class behind registry.h's known[] (same length), or the Generic fallback for match -2.
Controller* make_known(int match, Context& c) {
    if (match == -2) return new GenericController(c);
    Controller* made = nullptr;
    switch (match) {
    case 0: made = new LaunchkeyMk4(c); break;
    default: return nullptr;
    }
    made->known_index = unsigned(match);
    return made;
}
} // namespace

const std::string& Controller::device_id() const {
    if (device_id_cache.empty()) { // once: the registry index is set before attach
        if (known_index == 0xfe) device_id_cache = "Generic";
        else if (known_index < known_count()) device_id_cache = known[known_index].needle;
    }
    return device_id_cache;
}

void Controller::key_name(const Track& t, int key, char* buf, size_t size) {
    if (t.engine == EngineKind::Sampler && key >= int(sampler_first_note) && key <= int(sampler_last_key)) {
        char label[4];
        pad_label(unsigned(key) - sampler_first_note, label);
        std::snprintf(buf, size, "%s", label);
        return;
    }
    if (drum_pads(t) && drum_pad_of(key) >= 0) {
        char label[4];
        pad_label(unsigned(drum_pad_of(key)), label);
        std::snprintf(buf, size, "%s", label);
        return;
    }
    // note_name()'s work without its std::string (core's, not editable here): letter + octave.
    if (key < 0) { std::snprintf(buf, size, "-"); return; }
    std::snprintf(buf, size, "%s%d", note_letter(unsigned(key) % 12), key / 12 - 1);
}

void Controller::queue(const uint8_t* bytes, unsigned size) {
    if (!size || size > 256) return;
    if (out_count >= out_capacity) return; // the ring is full: the newest packet is dropped
    MidiPacket& p = out_ring[(out_head + out_count) % out_capacity];
    std::copy_n(bytes, size, p.bytes.begin());
    p.size = size;
    p.timestamp_ns = 0;
    ++out_count;
}

void Controller::queue_note_on(uint8_t channel, uint8_t note, uint8_t velocity) {
    const uint8_t message[] {uint8_t(0x90 | channel), note, velocity};
    queue(message, 3);
}

void Controller::queue_cc(uint8_t channel, uint8_t cc, uint8_t value) {
    const uint8_t message[] {uint8_t(0xB0 | channel), cc, value};
    queue(message, 3);
}

void Controller::queue_sysex(const uint8_t* bytes, unsigned size) {
    const std::size_t header = sysex_header.size();
    if (!size || header + size + 1 > 256) return;
    if (out_count >= out_capacity) return; // the ring is full: the newest packet is dropped
    MidiPacket& p = out_ring[(out_head + out_count) % out_capacity];
    std::copy_n(sysex_header.data(), header, p.bytes.begin());
    std::copy_n(bytes, size, p.bytes.begin() + header);
    p.bytes[header + size] = 0xF7;
    p.size = unsigned(header + size + 1);
    p.timestamp_ns = 0;
    ++out_count;
}

bool Controller::parse_midi(const MidiPacket& packet, uint8_t& status, uint8_t& channel, uint8_t& note, uint8_t& velocity) {
    if (packet.size < 2 || packet.bytes[0] >= 0xF0) return false; // realtime passes on
    status = packet.bytes[0] & 0xF0;
    channel = packet.bytes[0] & 0x0F;
    note = packet.bytes[1];
    velocity = packet.size > 2 ? packet.bytes[2] : 0;
    return true;
}

std::string Controller::level_to_db_text(uint8_t level) {
    char text[16];
    std::snprintf(text, sizeof text, "%.1f dB", 20 * std::log10(level / 127.0));
    return text;
}

void Controller::track_name_of(int8_t track, char* buf, size_t size) {
    if (track < 0 || unsigned(track) >= track_count) { std::snprintf(buf, size, "NO TRACK"); return; }
    const char* name = context.project.tracks[track].name;
    if (name[0]) { std::snprintf(buf, size, "%s", name); return; }
    std::snprintf(buf, size, "T%d", int(track) + 1);
}

// The nearest configured track from `track` going `way`, or -1 when there is none. An unused
// selected track still has neighbours: search from its Melodee number rather than disabling both buttons.
int8_t Controller::neighbour_track(uint8_t track, int8_t way) const {
    if (!way || track >= track_count) return -1;
    const int direction = way > 0 ? 1 : -1;
    const int steps = way < 0 ? -int(way) : int(way);
    int candidate = track;
    for (int step = 0; step < steps; ++step) {
        do candidate += direction;
        while (candidate >= 0 && candidate < int(track_count) && from_melodee_index(int8_t(candidate)) < 0);
        if (candidate < 0 || candidate >= int(track_count)) return -1;
    }
    return int8_t(candidate);
}

void Controller::update_tracks() {
    int8_t old_active = to_melodee_index(track_active);
    int cur_index = 0;
    for (int8_t track = 0; unsigned(track) < track_count; track++)
        if (context.project.tracks[track].used())
            track_indices[cur_index++] = track;
    tracks_used = uint8_t(cur_index);
    for (uint8_t track = tracks_used; track < track_count; track++)
        track_indices[track] = -1;
    if (old_active != -1)
        track_active = from_melodee_index(old_active);
    if (track_active < 0 && tracks_used > 0)
        track_active = 0;
}

// ---- MIDI learn: plug-in parameter mappings ----

void Controller::map_plugin_parameter(const std::string& plugin, const PluginParamTarget& param, uint32_t now_ms) {
    learn_plugin = plugin;
    learn_target = param;
    learn_until = now_ms + learn_ms;
}

bool Controller::user_cc(unsigned channel, unsigned cc, unsigned value) {
    if (!user_controls()) return false;
    // MIDI learn in hand: the first learnable CC takes the mapping.
    if (learning_parameter() && learnable_cc(uint8_t(cc))) return learn_capture(channel, cc), true;
    // A mapped CC drives its parameter when available and is consumed even when the target is
    // absent, asleep or refuses the write; only unmapped CCs pass to the normal MIDI-in.
    bool project = false;
    const ParamMapping* m = mapping_for(context.mappings, context.ui.settings.maps, device_id(), channel, cc, &project);
    if (!m) return false;
    PluginParamTarget target;
    if (context.mapped_target(*m, project, target))
        context.set_plugin_param(target, int(std::lround(value * double(plugin_param_max) / 127)), ParamSource::Mapping);
    return true;
}

bool Controller::learn_capture(unsigned channel, unsigned cc) {
    if (learn_plugin.empty() || learn_target.id.empty()) return false;
    const ParamMapping m = learned_mapping(device_id(), learn_plugin, learn_target, channel, cc);
    cancel_learn(); // the learn ends; the MIDI Config row stops asking
    context.ui.ctrl_learn_until = 0;
    // A learn leaves the control mapped only to this parameter, and the parameter to this control.
    if (!context.put_project_mapping(m)) { context.notice(ui::Icon::Ban, "Mappings full"); return false; }
    context.notice(ui::Icon::Check, std::string("Mapped ") + m.param_name());
    return true;
}

bool Controller::turn_plugin_param(unsigned shown, int detents) {
    auto& p = *shared_params;
    const auto& t = context.track();
    if (t.engine != EngineKind::Plugin || t.plugin != p.entry || context.ui.track % track_count != p.track || shown >= p.count()) return false;
    const int steps = p.steps[shown], now = p.values[shown];
    int next;
    if (steps >= 2) { // fewer steps than the range: a step and its value round back to each other
        const int at = std::clamp(int(std::lround(now * double(steps - 1) / plugin_param_max)) + detents, 0, steps - 1);
        next = int(std::lround(at * double(plugin_param_max) / (steps - 1)));
    } else next = std::clamp(now + int(std::lround(detents * double(plugin_param_max) / 128)), 0, plugin_param_max);
    PluginParamTarget target;
    target.entry = p.entry; target.generation = p.generation; target.index = p.indices[shown]; target.id = p.ids[shown]; target.name = p.names[shown];
    if (target.index < 0 || !context.set_plugin_param(target, next, ParamSource::Controller)) return false;
    p.values[shown] = next;
    return true;
}

bool Controller::send_queued(MidiOutput& out) {
    if (port_addresses.empty()) return false;
    bool ok = true; // each message to the first claimed interface (DAW In and Out alike) that takes it
    while (out_count) {
        const MidiPacket& p = out_ring[out_head];
        bool sent = false;
        for (const auto& address : port_addresses) if (out.send(address, p)) { sent = true; break; }
        if (!sent) { // the port's queue is full or it is gone: the packet stays at the head
            ok = false; // and goes out on the next output pass, oldest first - never dropped here
            break;
        }
        out_head = (out_head + 1) % out_capacity;
        --out_count;
    }
    return ok;
}

template <class F> bool Rack::guarded(const char* where, F&& f) {
    try {
        f();
        return true;
    } catch (const std::exception& e) {
        fault(where, e.what());
    } catch (...) {
        fault(where, "unknown exception");
    }
    return false;
}

Controller* Rack::attach_new(int match, const MidiPortInfo& port) {
    auto made = std::unique_ptr<Controller>(make_known(match, context));
    if (!made) return nullptr;
    Controller* c = made.get();
    controllers.push_back(std::move(made));
    c->share(plugin_params);
    c->attach(port); // the first interface: sets the device up (DAW mode on)
    context.notice(ui::Icon::Usb, std::string(match == -2 ? "Generic" : known_name(unsigned(match))) + " " + port.name);
    return c;
}

void Rack::release(std::unique_ptr<Controller> c, uint32_t now_ms, bool detached) {
    if (detached) c->detach(now_ms);
    else c->lost(now_ms);
    c->mark_dying(now_ms);
    dying_.push_back(std::move(c));
}

bool Rack::midi(const MidiPortInfo& port, const MidiPacket& packet, uint32_t now_ms) {
    if (port.surface || !packet.size) return false;
    if (detaching) return true; // shutdown owns the ports until the release drains
    if (controllers.empty()) return false; // the usual case: no lookup
    auto claimed = [&] {
        for (auto& c : controllers) if (c->is_port(port)) return true;
        return false;
    };
    // A faulted or throwing controller's ports stay swallowed: DAW traffic must not leak into MIDI-in.
    if (faulted) return claimed();
    bool taken = false;
    const bool ran = guarded("midi", [&] {
        Controller* found = nullptr;
        for (auto& c : controllers)
            if (c->is_port(port)) { found = c.get(); break; }
        if (!found) {
            const int match = port_match(port); // a port no scan has seen yet is matched here, and may allocate
            if (match == -1) { taken = user_port_cc(port, packet, now_ms); return; }
            // Another interface of an attached device is claimed by it (scan_ports' identity rule).
            for (auto& c : controllers)
                if (c->known_index == (match == -2 ? 0xfeu : unsigned(match)) && c->same_device(port)) { found = c.get(); found->claim(port); break; }
            if (!found && !(found = attach_new(match, port))) return;
        }
        found->expire_learn(now_ms);
        taken = found->midi(packet, now_ms);
    });
    return ran ? taken : claimed();
}

bool Rack::user_port_cc(const MidiPortInfo& port, const MidiPacket& packet, uint32_t now_ms) {
    uint8_t status, channel, cc, value;
    if (!Controller::parse_midi(packet, status, channel, cc, value) || status != 0xB0) return false;
    for (auto& c : controllers)
        if (known_user_port(port.name, c->known_index) && c->same_device(port)) { c->expire_learn(now_ms); return c->user_cc(channel, cc, value); }
    return false;
}

int Rack::port_match(const MidiPortInfo& port) const {
    for (size_t i = 0; i < port_count; ++i)
        if (port.address == port_table[i].address) return port_table[i].match;
    // A port no scan has seen yet (plugged in inside the last second): match it here.
    return match_index(port.name, context.ui.settings.controller);
}

void Rack::fault(const char* where, const char* what) {
    if (faulted) return; // the first fault is logged
    faulted = true;
    std::fprintf(stderr, "melodee: controller fault in Rack::%s: %s - controllers disabled until the device is replugged\n", where, what);
}

// Attach from the port list: the DAW port is silent until DAW mode is on.
// Rebuild at most once a second and only when ports or the Controller row change.
void Rack::scan_ports(const std::vector<MidiPortInfo>& ports, uint32_t now_ms) {
    if (detaching || faulted) return; // no reattach while the exit release drains
    if (ports_known && int32_t(now_ms - last_scan_ms) < 1000) return; // signed: rollover-safe
    last_scan_ms = now_ms;
    guarded("scan_ports", [&] {
        const uint8_t mode = context.ui.settings.controller;
        // The same external ports, in the same order, with the same row as the table holds:
        // nothing changed. Compared against the fixed table, no signature string built.
        if (ports_known && mode == scanned_mode) {
            size_t n = 0;
            bool same = true;
            for (const auto& port : ports) {
                if (port.surface) continue;
                if (n >= port_count || port.address != port_table[n].address
                    || port.input != port_table[n].input || port.output != port_table[n].output
                    || port.name != port_table[n].name) { same = false; break; }
                ++n;
            }
            if (same && n == port_count) return;
        }
        // Rebuild the fixed table (the external ports, in order, with their matches).
        port_count = 0;
        for (const auto& port : ports) {
            if (port.surface) continue;
            if (port_count >= max_known_ports) break;
            PortEntry& e = port_table[port_count++];
            std::snprintf(e.address, sizeof e.address, "%s", port.address.c_str());
            std::snprintf(e.name, sizeof e.name, "%s", port.name.c_str());
            e.input = port.input; e.output = port.output;
            e.match = match_index(port.name, mode);
        }
        ports_known = true;
        scanned_mode = mode;
        // Release controllers no open port claims. Walk the whole list: matches beyond the fixed
        // table are computed on the spot.
        std::vector<bool> keep(controllers.size(), false);
        size_t n = 0;
        for (const auto& port : ports) {
            if (port.surface) continue;
            const int match = n < port_count ? port_table[n].match : match_index(port.name, mode);
            ++n;
            if (match == -1) continue; // -2 is the Generic fallback
            bool found = false;
            for (size_t k = 0; k < controllers.size() && !found; ++k) {
                auto& c = controllers[k];
                if (c->is_port(port) || (c->known_index == (match == -2 ? 0xfeu : unsigned(match)) && c->same_device(port))) {
                    found = keep[k] = true;
                    c->claim(port); // another interface of the same device (its DAW Out beside the DAW In)
                }
            }
            if (!found && attach_new(match, port)) keep.push_back(true);
        }
        for (size_t k = controllers.size(); k-- > 0;)
            if (!keep[k]) {
                release(std::move(controllers[k]), now_ms, false);
                controllers.erase(controllers.begin() + long(k));
            }
    });
}

void Rack::lost(uint32_t now_ms) {
    if (detaching) return;
    // An input went away: the table is dropped, so the next scan_ports() rebuilds it at once and
    // lets go only the controllers whose ports are gone.
    ports_known = false;
    port_count = 0;
    if (!faulted) return;
    faulted = false; // a fault clears: a replugged device retries with a fresh controller
    guarded("lost", [&] { for (auto& c : controllers) release(std::move(c), now_ms, false); });
    controllers.clear();
}

void Rack::detach(uint32_t now_ms) {
    if (detaching) return;
    detaching = true;
    if (!faulted) guarded("detach", [&] { for (auto& c : controllers) release(std::move(c), now_ms, true); });
    controllers.clear();
    release_pending.store(!faulted && !dying_.empty(), std::memory_order_release); // a fault must not hold shutdown open
}

void Rack::output(MidiOutput& out, uint32_t now_ms) {
    const bool ran = !faulted && guarded("output", [&] {
        // A let-go controller's reset (its lost()'s DAW mode off) goes out first, while a port still
        // takes it and before a re-attached device's own setup. A full port queue keeps the controller
        // here so the reset retries; a gone port never takes it, so the wait is bounded (2 s).
        for (auto it = dying_.begin(); it != dying_.end();) {
            if ((*it)->flush(out) || now_ms - (*it)->dying_at() >= 2000) it = dying_.erase(it);
            else ++it;
        }
        if (detaching && dying_.empty()) release_pending.store(false, std::memory_order_release);
        if (!controllers.empty()) refresh_plugin_params(now_ms);
        for (auto& c : controllers) {
            c->expire_learn(now_ms); // a learn whose wait ran out is let go even with no packets coming
            c->poll_cache();
            if (const uint32_t events = std::exchange(c->pending_events, 0u)) c->state_changed(events, now_ms);
            c->output(out, now_ms);
        }
    });
    if (!ran) release_pending.store(false, std::memory_order_release); // never hold the runtime open on a fault
}

void Rack::refresh_plugin_params(uint32_t now_ms) {
    auto& p = plugin_params;
    const auto& t = context.track();
    const uint8_t track = uint8_t(context.ui.track % track_count);
    const uint8_t entry = t.engine == EngineKind::Plugin && context.plugins ? t.plugin : no_plugin;
    if (entry == no_plugin) {
        if (p.entry != no_plugin) { p.entry = no_plugin; p.names.clear(); p.steps.clear(); p.values.clear(); ++p.serial; }
        return;
    }
    auto& rack = *context.plugins;
    const unsigned changes = rack.changes();
    const bool listed = entry == p.entry && track == p.track && changes == p.rack_changes;
    if (listed && now_ms - p.values_at < 100) return;
    // The values by the list's own indices (the MPC's pots and automation move them too); a new list reads both
    // under one lock, as does a plug-in opened again since.
    if (!listed || (p.generation && !rack.parameter_values(entry, p.generation, p.indices, p.values))) {
        p.entry = entry; p.track = track; p.rack_changes = changes;
        rack.parameter_list(entry, p.generation, p.names, p.ids, p.indices, p.steps, p.values);
        ++p.serial;
    }
    p.values_at = now_ms;
}

void Rack::panic(uint32_t now_ms) {
    if (!faulted) for (auto& c : controllers) c->panic(now_ms);
}

void Rack::state_changed(uint32_t events) {
    if (detaching || faulted) return;
    for (auto& c : controllers) c->pending_events |= events; // coalesced: the redraw runs in output()
}

bool Rack::learn_plugin_param(const std::string& plugin, const PluginParamTarget& param, uint32_t now_ms) {
    if (controllers.empty() || faulted) return false;
    controllers.front()->map_plugin_parameter(plugin, param, now_ms);
    return true;
}

void Rack::cancel_learn() {
    for (auto& c : controllers) c->cancel_learn();
}

} // namespace controller
} // namespace melodee
