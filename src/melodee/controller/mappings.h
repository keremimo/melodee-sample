// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Markus Sunela
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

// MIDI-learned controller-to-plug-in parameter mappings: the control, the plug-in by its name and the parameter by
// its stable id; global (Settings::maps) or the project's (controller/mapping_store.h).

// The names are fixed char arrays, not std::string: Settings lives in UiState, which must stay
// trivially copyable (the shell memcpy/memcmp's it for the usage mark, shell.cpp). A full table
// refuses new learns with a notice rather than evicting silently.
namespace melodee {
namespace controller {

constexpr unsigned mappings_capacity = 32;
constexpr unsigned mapping_name_cap = 48; // device, plug-in and parameter names, truncating
constexpr unsigned mapping_id_cap = 128;  // a parameter's id, whole or not at all

struct ParamMapping {
    char device[mapping_name_cap] {}; // the controller's registered needle, e.g. "Launchkey MK4" ("" : any)
    char plugin[mapping_name_cap] {}; // the plug-in's name, its id as the project knows it
    char param[mapping_name_cap] {};  // the parameter's name (shown; an older mapping's only key)
    char id[mapping_id_cap] {};       // the parameter's stable id (getParameterID, as page files name it)
    uint8_t channel = 0; // the user control's CC (Controller::user_controls())
    uint8_t entry = 255; // a project mapping's plug-in instance (controller/mapping_store.h); 255 a global one
    uint8_t cc = 0;
    // A slot is unused when it holds no plug-in and no parameter (a real mapping always has both).
    bool empty() const { return !plugin[0] && !param[0]; }
    const char* device_name() const { return device; }
    const char* plugin_name() const { return plugin; }
    const char* param_name() const { return param; }
    // The names truncate to mapping_name_cap - 1 bytes; every comparison against a stored name
    // goes through stored_name() below, which cuts the other side the same way.
    void set_device(const std::string& s) { std::snprintf(device, sizeof device, "%s", s.c_str()); }
    void set_plugin(const std::string& s) { std::snprintf(plugin, sizeof plugin, "%s", s.c_str()); }
    void set_param(const std::string& s) { std::snprintf(param, sizeof param, "%s", s.c_str()); }
    // The id is never cut: false, and none kept, when it does not fit.
    bool set_id(const std::string& s) {
        if (s.size() >= sizeof id) { id[0] = 0; return false; }
        std::snprintf(id, sizeof id, "%s", s.c_str());
        return true;
    }
    // Whether it names this parameter of the plug-in: by id, an older mapping by name.
    bool names(const std::string& plugin_name, const std::string& param_id, const std::string& param_name) const;
    // A short label for the UIs: "cc 21 ch 1".
    std::string label() const;
    // "device;plugin;param;kind;page;index;ch;cc;id" for the settings file (kind 2, page and index 0; an older line
    // has no id).
    std::string encode() const;
    // False for a line that is no mapping; `dropped` too for an older mapping of a device's own (DAW mode) encoder
    // or fader (kind 0 or 1), which a learn in a Custom mode replaces.
    static bool decode(const std::string& line, ParamMapping& out, bool* dropped = nullptr);
};

// The name as stored: at most mapping_name_cap - 1 bytes.
inline std::string stored_name(const std::string& s) {
    return s.size() < mapping_name_cap ? s : s.substr(0, mapping_name_cap - 1);
}

// Allocation-free comparison at the stored truncation length, for the MIDI thread.
inline bool name_matches(const char* stored, const std::string& s) {
    const size_t n = std::min(s.size(), size_t(mapping_name_cap - 1));
    return std::strlen(stored) == n && std::memcmp(stored, s.data(), n) == 0;
}

} // namespace controller
} // namespace melodee
