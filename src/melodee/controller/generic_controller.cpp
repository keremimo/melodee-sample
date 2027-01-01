// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Markus Sunela
#include "melodee/controller/generic_controller.h"

namespace melodee {
namespace controller {

bool GenericController::midi(const MidiPacket& packet, uint32_t now_ms) {
    (void)now_ms;
    uint8_t status, channel, number, value;
    if (!parse_midi(packet, status, channel, number, value)) return false;
    return status == 0xB0 && user_cc(channel, number, value); // only CCs are mapped on a generic device
}

} // namespace controller
} // namespace melodee
