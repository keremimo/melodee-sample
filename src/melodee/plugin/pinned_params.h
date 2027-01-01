// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Markus Sunela
#pragma once
#include "melodee/plugin/page_file.h"
#include <sample_host/json.h>
#include <string>
#include <string_view>
#include <vector>

// Pinned parameters (docs/PLUGIN_PAGES.md): the card's Melodee/Plugin Pages/pinned.json lists, per plug-in, the
// parameters moved onto a first page PINNED over whatever built its pages (pin_first(), plugin_pages.h). Plug-ins
// and parameters are named as page files name them. Plain C++, no JUCE: the host tests read it too.
namespace melodee {

constexpr const char* pinned_file = "pinned.json";

struct PinnedPlugin {
    PageFile plugin;                   // who: clap, vst2, lv2, name, vendor (its pages unused)
    std::vector<PageFileParam> params; // in pin order
};

// Reads `json`; false with `why` when it is not a pins file.
inline bool read_pins(std::string_view json, std::vector<PinnedPlugin>& out, std::string& why) {
    using namespace sample_host::json;
    out.clear();
    Reader r {json};
    long version = 0;
    bool ok = r.object([&](const std::string& key) {
        if (key == "melodee-pins") return r.number(&version) || r.skip();
        if (key != "plugins") return r.skip();
        return array(r, [&] {
            if (!r.peek('{')) return r.skip();
            PinnedPlugin pins;
            bool read = r.object([&](const std::string& k) {
                if (k == "plugin")
                    return r.object([&](const std::string& f) {
                        std::string* field = f == "clap" ? &pins.plugin.clap : f == "vst2" ? &pins.plugin.vst2 : f == "lv2" ? &pins.plugin.lv2
                                           : f == "name" ? &pins.plugin.name : f == "vendor" ? &pins.plugin.vendor : nullptr;
                        return field && r.peek('"') ? r.string(field) : r.skip();
                    });
                if (k != "params") return r.skip();
                return array(r, [&] {
                    PageFileParam p;
                    if (!sample_host::page_file_detail::param(r, p)) return r.skip();
                    pins.params.push_back(p);
                    return true;
                });
            });
            if (read && !pins.params.empty()) out.push_back(std::move(pins));
            return read;
        });
    });
    if (!ok) { why = "not JSON this host can read"; return false; }
    if (version != 1) { why = "no \"melodee-pins\": 1"; return false; }
    return true;
}

namespace pins_detail {
inline std::string quoted(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        if (static_cast<unsigned char>(c) >= 0x20) out += c;
    }
    return out + "\"";
}
} // namespace pins_detail

inline std::string write_pins(const std::vector<PinnedPlugin>& list) {
    using pins_detail::quoted;
    std::string out = "{\"melodee-pins\": 1, \"plugins\": [";
    for (size_t n = 0; n < list.size(); ++n) {
        const auto& who = list[n].plugin;
        std::string plugin;
        auto field = [&](const char* key, const std::string& v) { if (!v.empty()) plugin += std::string(plugin.empty() ? "" : ", ") + "\"" + key + "\": " + quoted(v); };
        field("clap", who.clap); field("vst2", who.vst2); field("lv2", who.lv2); field("name", who.name); field("vendor", who.vendor);
        out += std::string(n ? "," : "") + "\n  {\"plugin\": {" + plugin + "}, \"params\": [";
        for (size_t p = 0; p < list[n].params.size(); ++p) {
            const auto& param = list[n].params[p];
            out += p ? ", " : "";
            out += param.id.empty() ? quoted(param.name) : "{\"id\": " + quoted(param.id) + ", \"name\": " + quoted(param.name) + "}";
        }
        out += "]}";
    }
    return out + "\n]}\n";
}

// The plug-in as a pins file names it: its CLAP id, VST2 code or LV2 URI where it has one, else name and vendor.
inline PageFile pins_identity(const PluginIdentity& who) {
    PageFile f;
    if (!who.clap.empty()) f.clap = who.clap;
    else if (who.vst2) f.vst2 = vst2_code(who.vst2);
    else if (!who.lv2.empty()) f.lv2 = who.lv2;
    else { f.name = who.name; f.vendor = who.vendor; }
    return f;
}

// The pins for `who`, null none.
inline PinnedPlugin* pins_for(std::vector<PinnedPlugin>& list, const PluginIdentity& who) {
    for (auto& pins : list) if (page_file_matches(pins.plugin, who)) return &pins;
    return nullptr;
}

// The pinned parameters' indices among `shown`, in pin order; what is missing said in `problems`.
inline std::vector<int> resolve_pins(const PinnedPlugin& pins, const std::vector<int>& shown, const std::vector<std::string>& names,
                                     const std::vector<std::string>& ids, std::vector<std::string>& problems) {
    std::vector<int> out;
    for (const auto& p : pins.params) {
        const int i = find_param(p, shown, names, ids);
        if (i >= 0) out.push_back(i);
        else problems.push_back("no parameter " + (p.id.empty() ? "\"" + p.name + "\"" : "with id " + p.id));
    }
    return out;
}

// Pins parameter `index` of `who` last, or unpins it; true when pinned now. `names`/`ids` by index.
inline bool toggle_pin(std::vector<PinnedPlugin>& list, const PluginIdentity& who, int index, const std::vector<std::string>& names,
                       const std::vector<std::string>& ids) {
    const std::vector<int> any {index};
    PinnedPlugin* pins = pins_for(list, who);
    if (pins)
        for (size_t n = 0; n < pins->params.size(); ++n)
            if (find_param(pins->params[n], any, names, ids) == index) {
                pins->params.erase(pins->params.begin() + long(n));
                if (pins->params.empty()) list.erase(list.begin() + (pins - list.data()));
                return false;
            }
    if (!pins) { list.push_back({pins_identity(who), {}}); pins = &list.back(); }
    PageFileParam p;
    p.name = size_t(index) < names.size() ? names[size_t(index)] : std::string();
    p.id = size_t(index) < ids.size() ? ids[size_t(index)] : std::string();
    pins->params.push_back(p);
    return true;
}

} // namespace melodee
