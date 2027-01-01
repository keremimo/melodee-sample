// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Markus Sunela
#pragma once
#include "melodee/controller/controller.h"

namespace melodee {
namespace controller {

// When selected, Generic claims ports no registered needle claims: mapped CCs only.
// Mapped CCs are consumed even when their target cannot be written; unmapped CCs use normal MIDI-in.
class GenericController : public Controller {
public:
    explicit GenericController(Context& c) : Controller(c) { known_index = 0xfe; }
    bool midi(const MidiPacket& packet, uint32_t now_ms) override;
};

} // namespace controller
} // namespace melodee
