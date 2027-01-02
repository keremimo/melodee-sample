// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2027 Markus Sunela
// Plug-in parameter Motion lanes (model/plugin_lanes.h): the rows found again in the plug-ins that are open, sent to
// the audio thread (engine/plugin_lane_map.h), the user's values kept current, and the values the pages show.
#include "melodee/shell/context.h"
#include "melodee/engine/engine_host.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/plugin/plugin_users.h"
#include <algorithm>
#include <cstdio>
#include <memory>

namespace melodee {

namespace {
template <size_t N> void put(char (&to)[N], const std::string& text) { std::snprintf(to, N, "%s", text.c_str()); }

// Rows a modulator swings: their plug-in values are not the user's.
std::bitset<plugin_lanes> modulated(const Project& project) {
    std::bitset<plugin_lanes> out;
    for (const auto& m : project.modulators)
        if (m.kind != ModKind::Off)
            for (const auto& g : m.targets)
                if (g.used() && is_plugin_lane(g.param) && plugin_lane_row(g.param, g.pad) < plugin_lanes) out.set(plugin_lane_row(g.param, g.pad));
    return out;
}
} // namespace

int Context::plugin_owner(unsigned entry) const {
    for (unsigned t = 0; t < track_count; ++t)
        if (each_track_plugin(project, t, [&](unsigned e) { return e == entry; })) return int(t);
    return -1;
}

int Context::plugin_lane_of(const PluginParamTarget& target, bool add) {
    std::string who, version, name; // its name the plug-in's own, not a page file's label: a VST2 is found by it
    if (!plugins || target.entry >= max_plugins || target.id.empty() || !plugins->lane_plugin(target.entry, who, version, target.index, &name))
        return -1;
    // A VST2's other version with another parameter at the row's index: the row is its old one's (resolve_lane).
    auto stale = [&](int row) {
        const auto& lane = project.plugin_lanes[size_t(row)];
        return who.rfind("vst2:", 0) == 0 && lane.version[0] && version != lane.version && name != lane.name;
    };
    int row = plugin_lane_find(project, target.entry, who.c_str(), target.id.c_str());
    if (row >= 0 && stale(row)) { // its old parameter perhaps only moved: a map gives the row its new id
        plugin_lanes_map();
        row = plugin_lane_find(project, target.entry, who.c_str(), target.id.c_str());
    }
    bool held = false; // the old parameter's row, which its Motion still names
    if (row >= 0 && stale(row)) {
        const auto r = size_t(row);
        if (r >= plugin_lanes || plugin_lanes_named(project, patterns)[r] || lanes.sent.rows[r].resolved()) {
            held = true;
            row = -1;
        } else { // nothing names it: this parameter's now
            auto& lane = project.plugin_lanes[r];
            put(lane.version, version);
            put(lane.name, name.empty() ? target.name : name);
            lane.base = -1;
            lanes.due.reset(r);
            lanes.user[r] = {};
            lanes.stale = true;
            dirty = true;
        }
    }
    if (row >= 0 || !add) return row;
    PluginLane lane;
    const bool fits = !held && who.size() < sizeof(lane.who) && target.id.size() < sizeof(lane.id);
    if (fits) {
        lane.entry = target.entry;
        put(lane.who, who);
        put(lane.version, version);
        put(lane.id, target.id);
        put(lane.name, name.empty() ? target.name : name);
        row = plugin_lane_add(project, lane);
    }
    if (row < 0) { // told once a burst of turns
        if (now - lanes.refused_at >= 1000) notice(ui::Icon::Ban, held ? "Lane of old version" : fits ? "Plug-in lanes full" : "Id too long");
        lanes.refused_at = now;
        return -2;
    }
    lanes.stale = true;
    dirty = true;
    return row;
}

int Context::plugin_card_lane(int32_t id, bool add) {
    PluginParamTarget target;
    if (!plugins || !plugins->target(plugin_binding_entry(id), plugin_binding_shown(id), target)) return -1;
    const int row = plugin_lane_of(target, add);
    if (row < 0) return row;
    const auto lane = plugin_lane(unsigned(row));
    return motion_lane(lane.param, lane.pad);
}

bool Context::plugin_card_param(int32_t id, PluginParamTarget& target, std::string& who) {
    std::string version;
    return plugins && plugins->target(plugin_binding_entry(id), plugin_binding_shown(id), target) && plugins->lane_plugin(target.entry, who, version);
}

int Context::same_plugin(PluginParamTarget& target, const std::string& who) {
    std::string now, version;
    if (!plugins || !plugins->lane_plugin(target.entry, now, version)) return -1;
    if (now != who) return 0;
    target.generation = 0;
    return 1;
}

// Motion's card for a plug-in lane: its parameter set as a card sets it.
void Context::set_plugin_lane(unsigned row, int value, ParamSource source) {
    if (!plugins || row >= project.plugin_lanes.size() || row >= plugin_lanes || !lanes.sent.rows[row].resolved()) return;
    const auto& lane = project.plugin_lanes[row];
    PluginParamTarget target;
    target.entry = lane.entry;
    target.generation = plugins->lane_generation(lanes.sent.rows[row]);
    if (!target.generation) return; // another plug-in's since the map
    target.index = lanes.sent.rows[row].index;
    target.id = lane.id;
    target.name = lane.name;
    set_plugin_param(target, card_of_lane(value), source);
}

void Context::set_lane_base(unsigned row, int value) {
    if (row >= plugin_lanes) return;
    lanes.sent.rows[row].base = lanes.user[row].base = int16_t(value);
    if (lanes.due[row] && row < project.plugin_lanes.size()) project.plugin_lanes[row].base = int16_t(value); // not the saved one
    auto& shown = ui.plugin_lanes_shown[row];
    if (shown.value != value) shown.text[0] = 0; // the text of the value before
    shown.value = int16_t(value);
    if (!host.set_plugin_base(row, int16_t(value))) lanes.stale = true; // the next map takes it
}

int Context::plugin_lane_base(int lane, int otherwise) const {
    if (lane < 0 || !is_plugin_lane(lane_param(lane))) return otherwise;
    const unsigned row = plugin_lane_row(lane_param(lane), lane_pad(lane));
    return row < plugin_lanes && lanes.sent.rows[row].resolved() ? lanes.sent.rows[row].base : otherwise;
}

uint32_t Context::lane_turn() { return plugins ? plugins->lane_turn() : 0; }

void Context::forget_plugin_bases(unsigned entry) {
    for (unsigned row = 0; row < plugin_lanes; ++row)
        if (lanes.user[row].resolved() && lanes.user[row].entry == entry) lanes.user[row] = {};
}

PluginBases Context::plugin_bases(unsigned entry) {
    plugin_lanes_map(); // a preset loaded since the last tick: its values
    PluginBases out;
    for (unsigned row = 0; row < project.plugin_lanes.size() && row < plugin_lanes; ++row) {
        const auto& lane = project.plugin_lanes[row];
        const auto& user = lanes.user[row];
        if (lanes.due[row] ? lane.entry == entry && lane.base >= 0 : user.resolved() && user.entry == entry)
            out.push_back({lane.who, lane.id, lanes.due[row] ? lane.base : user.base});
    }
    return out;
}

void Context::restore_plugin_bases(unsigned entry, const PluginBases& bases) {
    forget_plugin_bases(entry);
    // The restored plug-in's rows the state leaves out: its values, not one due before. Its identity its rows'; none
    // kept, every row of the entry's (another plug-in's come back with their own undo step's values).
    auto restored = [&](const PluginLane& lane) {
        return bases.empty() || std::any_of(bases.begin(), bases.end(), [&](const PluginBase& b) { return b.who == lane.who; });
    };
    for (size_t row = 0; row < project.plugin_lanes.size() && row < plugin_lanes; ++row)
        if (auto& lane = project.plugin_lanes[row]; lane.entry == entry && restored(lane)) {
            lane.base = -1;
            lanes.due.reset(row);
        }
    for (const auto& b : bases) // its row now: the same parameter's on the entry
        if (const int row = plugin_lane_find(project, entry, b.who.c_str(), b.id.c_str()); row >= 0 && unsigned(row) < plugin_lanes) {
            project.plugin_lanes[size_t(row)].base = b.base;
            lanes.due.set(size_t(row));
        }
    lanes.stale = true;
}

void Context::keep_plugin_bases() {
    plugin_lanes_map(); // a preset loaded since the last tick: its values
    for (unsigned row = 0; row < project.plugin_lanes.size() && row < plugin_lanes; ++row)
        if (lanes.user[row].resolved() && !lanes.due[row]) project.plugin_lanes[row].base = lanes.user[row].base;
}

void Context::plugin_lanes_map() {
    if (!plugins) return;
    for (PluginLaneMap* done = nullptr; host.take_done_plugin_lanes(done);) delete done;
    const unsigned seen = plugins->lane_changes();
    const bool changed = lanes.stale || seen != lanes.rack_seen || project.plugin_lanes.size() != lanes.rows_seen;
    // A project on its way in: its Reload drops any map sent before it.
    if (!reloading.pack && changed) {
        auto map = std::make_unique<PluginLaneMap>();
        plugins->lane_targets(project.plugin_lanes, lanes.due, *map, lanes.live);
        for (size_t row = 0; row < lanes.live.size(); ++row) {
            auto& lane = project.plugin_lanes[row];
            const auto& live = lanes.live[row];
            std::string who, version;
            if ((live.found.moved || live.found.updated) && plugins->lane_plugin(lane.entry, who, version)) { // a new version's
                put(lane.version, version);
                if (live.found.moved) put(lane.id, live.found.id);
                dirty = true;
            }
            auto& target = map->rows[row];
            auto& user = lanes.user[row];
            if (!target.resolved()) {
                if (!live.waiting && !live.crashed) user = {}; // another plug-in there, or the parameter gone
                continue;
            }
            if (lanes.due[row]) continue; // the saved value, set on it
            // A preset loaded after the row's last hand turn: its value; else the user's, set again on a reopened plug-in.
            const auto& seen = lanes.presets[target.entry];
            if (live.preset >= 0 && live.preset_at > lanes.turned[row] && (seen.first == target.offer ? seen.second : 0) < live.presets)
                target.base = live.preset;
            else if (user.resolved() && user.entry == target.entry) { // its parameter perhaps at another index now
                if (user.offer != target.offer && user.base != target.base) plugins->lane_set(target, user.base);
                target.base = user.base;
            }
        }
        const PluginLaneMap sent = *map;
        if (host.set_plugin_lanes(map.get())) { // the host's until it hands it back
            map.release();
            lanes.sent = sent;
            lanes.stale = false;
            lanes.rack_seen = seen;
            lanes.rows_seen = project.plugin_lanes.size();
            for (unsigned row = 0; row < plugin_lanes; ++row) {
                const auto& target = lanes.sent.rows[row];
                auto& shown = ui.plugin_lanes_shown[row];
                shown.found = target.resolved() || (row < lanes.live.size() && lanes.live[row].waiting);
                if (!target.resolved()) continue;
                if (shown.value < 0) shown.value = target.base;
                lanes.user[row] = target;
                lanes.due.reset(row);
                lanes.presets[target.entry] = {target.offer, lanes.live[row].presets};
            }
        }
    }
}

void Context::plugin_lanes_tick() {
    if (!plugins) return;
    plugin_lanes_map();
    const bool playing = host.playing();
    if (lanes.were_playing && !playing) lanes.stopped_at = now;
    lanes.were_playing = playing;
    if (now - lanes.read_at < 250) return;
    lanes.read_at = now;
    // The values read: the rows the selected track's pattern holds; stopped a while, once a second every row's, so a
    // value the plug-in changed itself becomes the user's (not one a modulator swings).
    const bool bases = !playing && now - lanes.stopped_at >= 500 && now - lanes.bases_at >= 1000;
    if (bases) lanes.bases_at = now;
    std::vector<bool> want(plugin_lanes, bases), shown(plugin_lanes, false);
    for (const auto& m : pattern().motion)
        if (is_plugin_lane(m.param)) { const unsigned row = plugin_lane_row(m.param, m.pad); if (row < plugin_lanes) shown[row] = true; }
    plugins->lane_values(lanes.sent, want, shown, lanes.values, lanes.texts);
    const auto swung = bases ? modulated(project) : std::bitset<plugin_lanes> {};
    for (unsigned row = 0; row < plugin_lanes; ++row) {
        auto& at = ui.plugin_lanes_shown[row];
        const auto& sent = lanes.sent.rows[row];
        at.value = int16_t(lanes.values[row] >= 0 ? lanes.values[row] : sent.resolved() ? sent.base : -1);
        put(at.text, shown[row] ? lanes.texts[row] : std::string());
        if (!bases || lanes.values[row] < 0 || lanes.values[row] == lanes.sent.rows[row].base || swung[row] || host.plugin_lane_moved(row)) continue;
        set_lane_base(row, lanes.values[row]);
    }
}

} // namespace melodee
