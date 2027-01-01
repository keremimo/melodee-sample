// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Markus Sunela
#include "melodee/controller/mappings.h"
#include <sstream>
#include <vector>

namespace melodee {
namespace controller {

std::string ParamMapping::label() const { return "cc " + std::to_string(cc) + " ch " + std::to_string(channel + 1); }

bool ParamMapping::names(const std::string& plugin_name, const std::string& param_id, const std::string& param_name) const {
    if (empty() || !name_matches(plugin, plugin_name)) return false;
    return id[0] ? param_id == id : name_matches(param, param_name);
}

std::string ParamMapping::encode() const {
    std::ostringstream out;
    auto esc = [](const std::string& s) { // ';', '\n' and '\' escaped, so the names round-trip exactly
        std::string r;
        for (char ch : s) {
            switch (ch) {
            case ';': r += "\\;"; break;
            case '\n': r += "\\n"; break;
            case '\\': r += "\\\\"; break;
            default: r += ch;
            }
        }
        return r;
    };
    out << esc(device) << ';' << esc(plugin) << ';' << esc(param) << ';' << "2;0;0;" << int(channel) << ';' << int(cc) << ';' << esc(id);
    return out.str();
}

bool ParamMapping::decode(const std::string& line, ParamMapping& out, bool* dropped) {
    std::vector<std::string> parts;
    std::string cur;
    for (size_t i = 0; i < line.size(); ++i) {
        const char ch = line[i];
        if (ch == '\\' && i + 1 < line.size()) { // an escape: "\;" ';', "\\" '\', "\n" a newline
            const char next = line[++i];
            cur += next == 'n' ? '\n' : next;
        } else if (ch == ';') { parts.push_back(cur); cur.clear(); }
        else cur += ch;
    }
    parts.push_back(cur);
    if (parts.size() != 8 && parts.size() != 9) return false;
    out = ParamMapping {};
    if (parts.size() == 9 && !out.set_id(parts[8])) return false;
    out.set_device(parts[0]);
    out.set_plugin(parts[1]);
    out.set_param(parts[2]);
    const int kind = std::atoi(parts[3].c_str());
    if (kind != 2) {
        if (dropped && (kind == 0 || kind == 1) && out.plugin[0] && out.param[0]) *dropped = true;
        return false;
    }
    out.channel = uint8_t(std::atoi(parts[6].c_str()));
    out.cc = uint8_t(std::atoi(parts[7].c_str()));
    return out.plugin[0] && out.param[0];
}

} // namespace controller
} // namespace melodee
