// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Markus Sunela
#pragma once
#include "melodee/controller/mappings.h"
#include "melodee/model/project.h"
#include "melodee/plugin/plugin_panel.h"
#include "melodee/plugin/plugin_users.h"
#include <array>
#include <cstring>
#include <string>
#include <vector>

// Learned mappings on two levels (docs/CONTROLLERS.md). Global ones (Settings::maps): a plug-in by name and a
// parameter by id, acting on that plug-in on the selected track. Project ones (MappingStore, Context::mappings): one
// instance (ParamMapping::entry) and a parameter by id, kept in the project file's MAPS section after the project's,
// as the jams are (model/jam_log.h): older builds skip it. A project mapping wins over a global one of the same
// control. Pure, for the shell and the tests.
namespace melodee {
namespace controller {

using MappingTable = std::array<ParamMapping, mappings_capacity>;

struct MappingStore {
    MappingTable project {};
};

// The mapping a control takes: the project's first, else a global one; null none.
inline const ParamMapping* mapping_for(const MappingStore& store, const MappingTable& global, const std::string& device, unsigned channel,
                                       unsigned cc, bool* project = nullptr) {
    auto takes = [&](const ParamMapping& m) { return !m.empty() && (!m.device[0] || device == m.device) && m.channel == channel && m.cc == cc; };
    for (const auto& m : store.project) if (takes(m)) { if (project) *project = true; return &m; }
    for (const auto& m : global) if (takes(m)) { if (project) *project = false; return &m; }
    return nullptr;
}

// The entry a mapping acts on: a project one's own, a global one's first on the selected track `t` that `has(entry)`
// (the plug-in by its name, the parameter by its id); -1 none.
template <class Has> int mapping_entry(const ParamMapping& m, bool project_map, const Project& project, unsigned t, Has has) {
    if (project_map) return m.entry != no_plugin && has(unsigned(m.entry)) ? int(m.entry) : -1;
    int found = -1;
    each_track_plugin(project, t, [&](unsigned e) { if (has(e)) found = int(e); return found >= 0; });
    return found;
}

// A learn's mapping: this control to the parameter of this instance (a project mapping).
inline ParamMapping learned_mapping(const std::string& device, const std::string& plugin, const PluginParamTarget& param, unsigned channel,
                                    unsigned cc) {
    ParamMapping m;
    m.set_device(device);
    m.set_plugin(plugin);
    m.set_param(param.name);
    m.set_id(param.id);
    m.entry = param.entry;
    m.channel = uint8_t(channel);
    m.cc = uint8_t(cc);
    return m;
}

// Into `table`: the mapping, replacing any of the same control (either device "" : any) and of the same parameter
// (`same`); false, the table unchanged, when it is full.
template <class Same> bool put_mapping(MappingTable& table, const ParamMapping& m, Same same) {
    auto matches = [&](const ParamMapping& e) {
        const bool control = (!e.device[0] || !m.device[0] || std::strcmp(e.device, m.device) == 0) && e.channel == m.channel && e.cc == m.cc;
        return !e.empty() && (control || same(e));
    };
    size_t at = table.size();
    for (size_t i = 0; i < table.size(); ++i) {
        if (matches(table[i])) { at = i; break; }
        if (table[i].empty() && at == table.size()) at = i;
    }
    if (at == table.size()) return false;
    for (size_t i = 0; i < table.size(); ++i) if (i != at && matches(table[i])) table[i] = ParamMapping {};
    table[at] = m;
    return true;
}

// A project mapping into the store, replacing its control's and its parameter's (the same instance and id).
inline bool put_project_mapping(MappingStore& store, const ParamMapping& m) {
    return put_mapping(store.project, m, [&](const ParamMapping& e) { return e.entry == m.entry && std::strcmp(e.id, m.id) == 0; });
}

// The project's mappings as a MAPS section ("entry;mapping" a line), appended to its file; none: nothing.
inline void write_mappings(std::vector<uint8_t>& file, const MappingStore& store) {
    std::string body;
    for (const auto& m : store.project) if (!m.empty()) body += std::to_string(m.entry) + ';' + m.encode() + '\n';
    if (body.empty()) return;
    const uint32_t n = uint32_t(body.size());
    const uint8_t head[] {'M', 'A', 'P', 'S', uint8_t(n), uint8_t(n >> 8), uint8_t(n >> 16), uint8_t(n >> 24)};
    file.insert(file.end(), head, head + sizeof(head));
    file.insert(file.end(), body.begin(), body.end());
}

// A project file's mappings; none for a file without them.
inline void read_mappings(const std::vector<uint8_t>& file, MappingStore& store) {
    store = MappingStore {};
    if (file.size() < 8 || std::memcmp(file.data(), "MELODEE1", 8) != 0) return;
    for (size_t at = 8; at + 8 <= file.size();) {
        const size_t size = size_t(file[at + 4]) | size_t(file[at + 5]) << 8 | size_t(file[at + 6]) << 16 | size_t(file[at + 7]) << 24;
        if (size > file.size() - at - 8) return;
        if (std::memcmp(file.data() + at, "MAPS", 4) == 0) {
            const std::string body(file.begin() + long(at + 8), file.begin() + long(at + 8 + size));
            size_t k = 0;
            for (size_t from = 0, end; from < body.size() && k < store.project.size(); from = end + 1) {
                end = body.find('\n', from);
                if (end == std::string::npos) end = body.size();
                const std::string line = body.substr(from, end - from);
                const size_t cut = line.find(';');
                ParamMapping m;
                if (cut == std::string::npos || !ParamMapping::decode(line.substr(cut + 1), m)) continue;
                const int entry = std::atoi(line.substr(0, cut).c_str());
                if (entry < 0 || entry >= int(max_plugins) || !m.id[0]) continue;
                m.entry = uint8_t(entry);
                store.project[k++] = m;
            }
            return;
        }
        at += 8 + size;
    }
}

} // namespace controller
} // namespace melodee
