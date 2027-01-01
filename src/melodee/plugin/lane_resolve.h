// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2027 Markus Sunela
#pragma once
#include "melodee/model/plugin_lanes.h"
#include "melodee/plugin/page_file.h"
#include "melodee/plugin/plugin_files.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// Plug-in Motion lanes (model/plugin_lanes.h) found again in the plug-in that is open: a row names its parameter by
// the plug-in's identity and the parameter's stable id. Plain data; the host tests run it. PluginRack fills
// LaneParams from the plug-in under its lock.
namespace melodee {

// A plug-in's identity as a row keeps it (PluginLane::who): its CLAP id, VST2 unique id, LV2 URI, VST3 class id
// (`vst3`, JUCE's hash of it), else its format, vendor and name (a device's module).
inline std::string lane_who(const PluginIdentity& who, PluginFormat format, uint32_t vst3 = 0) {
    auto hex = [](const char* kind, uint32_t id) {
        char text[24];
        std::snprintf(text, sizeof text, "%s:%08x", kind, unsigned(id));
        return std::string(text);
    };
    if (!who.clap.empty()) return "clap:" + who.clap;
    if (who.vst2 != 0) return hex("vst2", uint32_t(who.vst2));
    if (!who.lv2.empty()) return "lv2:" + who.lv2;
    if (format == PluginFormat::Vst3 && vst3 != 0) return hex("vst3", vst3);
    const char* kind = format == PluginFormat::Device ? "dev:" : format == PluginFormat::Clap ? "clap:"
                     : format == PluginFormat::Lv2 ? "lv2:" : format == PluginFormat::Vst3 ? "vst3:" : "vst2:";
    return kind + who.vendor + "/" + who.name;
}

// A text as a row's field of `room` bytes keeps it (cut, as snprintf cuts it).
inline std::string lane_text(const std::string& text, size_t room) { return text.substr(0, room - 1); }

// The open plug-in: its identity, version and every parameter's stable id and name, by index, the version and names
// cut as a row keeps them (lane_text). `by_index`: its ids are its indices (VST2), which a new version may renumber.
struct LaneParams {
    std::string who, version;
    bool by_index = false;
    std::vector<std::string> ids, names;
};

struct LaneFound {
    int32_t index = -1;  // the parameter; -1 not there (another plug-in, or its parameter gone)
    bool moved = false;  // a VST2's new version holds it elsewhere, found by its name: the row's id and version to change
    bool updated = false; // a VST2's new version holds it where it was: the row's version to change
    std::string id;      // the id the row is to keep
};

// A row as the rack finds it in the plug-in open for its entry (PluginRack::lane_targets).
struct LaneLive {
    LaneFound found;
    bool waiting = false;  // its plug-in is opening, asleep or restarting: not written, not dimmed
    bool crashed = false;  // its 32-bit VST2's bridge died: dimmed, the user's value kept for a Reload
    uint32_t presets = 0;  // presets its plug-in loaded since it opened
    uint32_t preset_at = 0; // the last one's place among hand turns (PluginRack::lane_turn())
    int16_t preset = -1;   // the row's value as the last of them left it (0..plugin_lane_max), -1 none
};

// Where row `row`'s parameter is in `live`. By its id; a VST2 of another version than the row's by its index while
// the name there is the row's, else by the one parameter of that name.
inline LaneFound resolve_lane(const PluginLane& row, const LaneParams& live) {
    LaneFound out;
    if (!row.used() || live.who != row.who) return out;
    const int count = int(live.ids.size());
    if (!live.by_index || !row.version[0] || live.version == row.version) {
        for (int n = 0; n < count; ++n)
            if (live.ids[size_t(n)] == row.id) { out.index = n; out.id = row.id; return out; }
        return out;
    }
    auto named = [&](int n) { return n >= 0 && n < count && size_t(n) < live.names.size() && live.names[size_t(n)] == row.name; };
    char* end = nullptr;
    const long at = std::strtol(row.id, &end, 10);
    if (end != row.id && !*end && named(int(at))) {
        out.index = int32_t(at);
        out.id = row.id;
        out.updated = true;
        return out;
    }
    int found = -1;
    for (int n = 0; n < count; ++n)
        if (named(n)) {
            if (found >= 0) return out; // two of that name: neither is sure
            found = n;
        }
    if (found < 0) return out;
    out.index = found;
    out.id = live.ids[size_t(found)];
    out.moved = true;
    return out;
}

} // namespace melodee
