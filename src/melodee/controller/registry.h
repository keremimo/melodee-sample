// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Markus Sunela
#pragma once
#include <string>

// Registered controller labels and DAW-port needles for MIDI Config and make_known().
// When selected, Generic claims ports no registered needle claims, for mappings only.
namespace melodee {
namespace controller {

// alias matches another SKU's port name.
inline constexpr struct { const char* label; const char* needle; const char* alias; } known[] {
    {"Launchkey MK4", "Launchkey MK4", "Launchkey Mini MK4"},
};
inline unsigned known_count() { return unsigned(sizeof(known) / sizeof(known[0])); }
inline const char* known_name(unsigned n) { return n < known_count() ? known[n].label : ""; }
// The control-surface port name carries "DAW".
inline bool known_port(const std::string& port_name, unsigned n) {
    if (n >= known_count() || port_name.find("DAW") == std::string::npos) return false;
    return port_name.find(known[n].needle) != std::string::npos ||
           (known[n].alias && port_name.find(known[n].alias) != std::string::npos);
}
// The device's other port (its keys and Custom modes: no "DAW"), which normal MIDI-in keeps.
inline bool known_user_port(const std::string& port_name, unsigned n) {
    if (n >= known_count() || port_name.find("DAW") != std::string::npos) return false;
    return port_name.find(known[n].needle) != std::string::npos ||
           (known[n].alias && port_name.find(known[n].alias) != std::string::npos);
}
// MIDI Config's Controller row: 0 Auto, 1 None, 2+n a registered controller, then Generic.
inline unsigned generic_mode() { return 2 + known_count(); }
inline bool is_generic_mode(unsigned mode) { return mode == generic_mode(); }
inline const char* mode_name(unsigned mode) {
    if (mode == 0) return "Auto";
    if (mode == 1) return "None";
    if (is_generic_mode(mode)) return "Generic";
    return known_name(mode - 2);
}

} // namespace controller
} // namespace melodee
