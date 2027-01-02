// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Melodee entry point: the sample-base runtime (base/src/runtime/) hosting
// MelodeeApp, plus Melodee's own tools (--self-test, previews, sound check).
#include "runtime/app.h"
#include "runtime/control_socket.h"
#include "runtime/inventory.h"
#include "runtime/options.h"
#include "runtime/run_app.h"
#include "melodee/engine/stock_spring_ir.h"
#include "melodee/melodee_app.h"
#include "melodee/schwung/mpc_device.h"
#include "melodee/schwung/private_view.h"
#include "melodee/tools.h"
#include <sys/stat.h>
#include <unistd.h>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

#ifdef HOST_BUILD
namespace {
namespace fs = std::filesystem;
// Before any thread: locks the runtime dir and sets MELODEE_CARD from --sd-card-root, else from MELODEE_CARD, as a whole
// path; returns /tmp/md-<its hash>, /data/UserData's alias (as long).
std::string host_folders(Options& options) {
    options.runtime = fs::absolute(options.runtime).lexically_normal().string();
    lock_runtime(options.runtime);
    setenv("MELODEE_SCHWUNG_RUN", (options.runtime + "/schwung").c_str(), 1);
    setenv("MELODEE_PLUGIN_STAGE", (options.runtime + "/plugins").c_str(), 1);
    uint64_t hash = 0xcbf29ce484222325ull; // FNV-1a
    for (const char c : options.runtime) hash = (hash ^ uint8_t(c)) * 0x100000001b3ull;
    std::string alias = "/tmp/md-";
    for (int i = 0; i < 6; ++i, hash /= 36) alias += "0123456789abcdefghijklmnopqrstuvwxyz"[hash % 36];
    setenv("MELODEE_SCHWUNG_ALIAS", alias.c_str(), 1);
    const char* inherited = std::getenv("MELODEE_CARD");
    const std::string root = !options.sd_card_root.empty() ? options.sd_card_root : inherited ? inherited : "";
    if (root.empty()) return alias;
    std::error_code error;
    if (!fs::is_directory(root, error))
        throw std::runtime_error((options.sd_card_root.empty() ? "MELODEE_CARD " : "--sd-card-root ") + root + ": not a folder");
    setenv("MELODEE_CARD", fs::canonical(root).c_str(), 1);
    return alias;
}

// The alias link goes with the app (one a crash left, the next start replaces).
struct AliasGone {
    std::string alias;
    ~AliasGone() {
        struct stat link {};
        if (lstat(alias.c_str(), &link) == 0 && S_ISLNK(link.st_mode) && link.st_uid == geteuid()) unlink(alias.c_str());
    }
};
} // namespace
#endif

int main(int argc, char** argv) {
    umask(0077);
    // Spring Reverb's spring, read from the stock app on this MPC (no Akai data ships with Melodee).
    if (!melodee::stock::load_spring_ir())
        std::cerr << "melodee: no stock app 1.4.0.8 at " << melodee::stock::stock_app_path
                  << ": Spring Reverb runs without its spring\n";
    try {
        if (auto code = melodee::run_tool(argc, argv)) return *code;
        auto options = parse_options(argc, argv, "melodee");
        switch (options.mode) {
        case Options::Mode::Run: {
            if (options.app != "melodee") throw std::runtime_error("This build runs only Melodee, not " + options.app);
#ifdef HOST_BUILD
            const AliasGone alias {host_folders(options)};
#endif
            // Schwung's modules from the card (schwung/mpc_device.h): their paths rewritten to a folder in RAM that
            // leads to the card, /data/UserData refused to them (schwung/data_guard.h), and a mount namespace of
            // Melodee's own, made before its first thread, for their name servers alone. Only the MPC's build carries
            // them; a product that gave its own device (melodee-move) keeps it.
            if (schwung::use_mpc()) {
#ifndef HOST_BUILD // unshare(CLONE_NEWNS) needs CAP_SYS_ADMIN
                std::string why;
                if (!schwung::enter_own_namespace(why))
                    std::cerr << "melodee: no name servers of the shared internet for Schwung's modules: " << why << '\n';
#endif
            }
            auto app = std::make_unique<MelodeeApp>(); // Large: keep it off the stack.
            return run_app(*app, options);
        }
        case Options::Mode::Control: return send_control_command(options.runtime, options.command);
        case Options::Mode::ControlStream: return stream_control_commands(options.runtime);
        case Options::Mode::Hardware: return print_hardware();
        }
    } catch (const std::exception& error) {
        std::cerr << "melodee: " << error.what() << '\n';
    }
    return 1;
}
