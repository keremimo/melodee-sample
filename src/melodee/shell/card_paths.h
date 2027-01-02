// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <sys/statvfs.h>
#include <cstdlib>
#include "drivers/platform.h"
#include "melodee/model/project.h"
#include "melodee/model/project_file.h"
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

// A card mounts at /media/<its volume id>, and a project, a bank file or the settings name their files with that
// folder in front. On another card (a new one with the files copied over, or the same files on a card formatted
// again) that folder is not there: the files are looked for at the same place on the card in now. A path on the
// card in now, off the mounts (the internal drive), relative, or there as saved stays as it is.
namespace melodee {

// Whether a mount is the card: the MPC's /media/<its volume id>; on the TrimUI Brick Pro the card the system itself
// mounted, Knulli's /userdata or TrimUI's firmware's /mnt/SDCARD (melodee-brick); on Ableton Move a folder of the
// Move's user data, /data/UserData/... (melodee-move's drivers report it); anywhere, MELODEE_CARD (the tests). On a host
// build only MELODEE_CARD (--sd-card-root): the host's own mounts are not cards.
inline bool card_mount(const std::string& path) {
    if (const char* forced = std::getenv("MELODEE_CARD"); forced && *forced && path == forced) return true;
#ifdef HOST_BUILD
    return false;
#else
    return path.rfind("/media/", 0) == 0 || path == "/userdata" || path == "/mnt/SDCARD" || path.rfind("/data/UserData/", 0) == 0;
#endif
}

// The card's top folder: the first card_mount() among the mounts; on a host build MELODEE_CARD. Empty for none.
inline std::string card_top([[maybe_unused]] const std::vector<StorageSpace>& storage) {
#ifdef HOST_BUILD
    const char* forced = std::getenv("MELODEE_CARD");
    return forced ? forced : "";
#else
    for (const auto& space : storage) if (card_mount(space.path)) return space.path;
    return {};
#endif
}
// The card as card_top() finds it, with its space. An empty path for none.
inline StorageSpace card_space(const std::vector<StorageSpace>& storage) {
#ifdef HOST_BUILD
    StorageSpace card;
    card.path = card_top(storage);
    struct statvfs space {};
    if (!card.path.empty() && statvfs(card.path.c_str(), &space) == 0) {
        card.read_only = space.f_flag & ST_RDONLY;
        card.free_bytes = uint64_t(space.f_bavail) * space.f_frsize;
        card.total_bytes = uint64_t(space.f_blocks) * space.f_frsize;
    }
    return card;
#else
    for (const auto& space : storage) if (card_mount(space.path)) return space;
    return {};
#endif
}

inline std::string on_card_now(const std::string& saved, const std::string& card_top) {
    namespace fs = std::filesystem;
    if (card_top.empty() || saved.empty() || saved[0] != '/') return saved;
    fs::path top = fs::path(card_top).lexically_normal();
    if (top.filename().empty()) top = top.parent_path(); // "/media/card/"
    const fs::path path = fs::path(saved).lexically_normal();
    const auto under = [&](const fs::path& folder) {
        const fs::path inside = path.lexically_relative(folder);
        return !inside.empty() && *inside.begin() != "." && *inside.begin() != "..";
    };
    fs::path mounts = top.parent_path();                 // "/media"
#ifdef HOST_BUILD
    // A host's card is a folder anywhere: a path the MPC saved names its card at /media/<its volume id>.
    if ((mounts == top.root_path() || !under(mounts)) && under("/media")) mounts = "/media";
#endif
    if (mounts.empty() || mounts == top.root_path()) return saved;
    const fs::path inside = path.lexically_relative(mounts);
    if (!under(mounts)) return saved; // not on a mount
    auto part = inside.begin();
    if (mounts / *part == top) return saved; // on the card in now
    fs::path rest;
    for (++part; part != inside.end(); ++part) rest /= *part;
    if (rest.empty()) return saved;
    std::error_code e;
    if (fs::exists(saved, e)) return saved; // that card or drive is in too
    return (top / rest).string();
}

// A project's sample files and plug-ins, saved on another card: on the card in now. True when one moved.
inline bool samples_on_card_now(Project& project, const std::string& card_top) {
    if (card_top.empty()) return false;
    bool moved = false;
    for (size_t n = 0; n < project.samples.size(); ++n) {
        if (!project.samples[n].used()) continue; // read without making a block
        const std::string now = on_card_now(project.samples[n].path, card_top);
        if (now == project.samples[n].path || now.size() >= sizeof(SampleRef::path)) continue;
        std::snprintf(project.samples.edit(n).path, sizeof(SampleRef::path), "%s", now.c_str());
        moved = true;
    }
    for (auto& ref : project.plugins) {
        if (!ref.used()) continue;
        const std::string now = on_card_now(ref.path, card_top);
        if (now == ref.path || now.size() >= sizeof(ref.path)) continue;
        std::snprintf(ref.path, sizeof(ref.path), "%s", now.c_str());
        moved = true;
    }
    return moved;
}

// A bank file's samples, saved on another card: on the card in now.
inline void samples_on_card_now(BankFile& bank, const std::string& card_top) {
    if (card_top.empty()) return;
    for (auto& ref : bank.samples) {
        if (!ref.used()) continue;
        const std::string now = on_card_now(ref.path, card_top);
        if (now != ref.path && now.size() < sizeof(ref.path)) std::snprintf(ref.path, sizeof(ref.path), "%s", now.c_str());
    }
}

} // namespace melodee
