#pragma once

#include "liberafx/engine/Host/LbStateSignals.h"

// Who one Play of an effect is, and what the game is told about it (#352, docs/design/sound.md §2; LbStateSignals.cpp).
namespace liberafx::spawnable_host_detail {
struct PlayRecord final {
    struct GoneInstance final {
        std::uint64_t scopeTag = 0;
        GoneReason reason{};
    };

    std::uint64_t id = nextId();
    std::uint64_t sender = 0; // SpawnableHost::setGlobalSender
    std::shared_ptr<StateSignals> signals; // null: the game is told nothing
    std::vector<GoneInstance> gone; // since the last collect; room for each of `senders`
    std::size_t senders = 0; // running instances the game had a Signal from
    bool ownerHidden = false, paused = false;

    static auto nextId() noexcept -> std::uint64_t; // never the same again while the program runs
};
} // namespace liberafx::spawnable_host_detail
