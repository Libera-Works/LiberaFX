#pragma once
// #647 (docs/design/game-api.md, section 2.6): a call of the game with a name of the effect, an Input Property or an Input Signal. Whether the
// effect can take it, and what the log says when it cannot, is the same in every engine.
#include "liberafx/engine/Host/LbRuntimeResult.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Math/LbNameId.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace liberafx
{
enum class GameCallKind : std::uint8_t { SetProperty, ClearProperty, SendSignal };

struct GameCall final {
    GameCallKind kind = GameCallKind::SetProperty;
    NameId name;
    std::string_view text;          // of the name; empty: the game gave the number alone
    const double* values = nullptr; // null without a value
    std::size_t width = 0;
    std::optional<SpatialValueKind> space; // the kind of a spatial value
};

// The result that a playing effect would give, for a call that comes before. ports: EffectPlan::gameIoPorts; without one the effect is not
// known yet and only the value is looked at.
LIBERA_RUNTIME_CORE_API auto checkGameCall(const std::vector<PackageGameIoPort>& ports, const GameCall& call) noexcept -> Result;
// Is it a mistake in the call? Else nothing plays, a limit is reached or it is the wrong moment: the result alone says that.
LIBERA_RUNTIME_CORE_API auto isGameCallMistake(Result why) noexcept -> bool;
// For the log: which call, what it got wrong, and what the effect has, with the name that the game may have meant. why: what the call
// returned. The engine puts the object and the effect before it.
LIBERA_RUNTIME_CORE_API auto gameCallProblem(const std::vector<PackageGameIoPort>& ports, const GameCall& call, Result why) -> std::string;
} // namespace liberafx
