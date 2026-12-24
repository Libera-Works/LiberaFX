// #424: the Game I/O ports of a package with what its Input Properties start with, for an engine's editor (no host).
#include "liberafx/engine/Host/LbNamedIo.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "../Vm/LbVfxProgramAccess.h"

#include <cstring>
#include <new>
#include <string>
#include <vector>

namespace liberafx::package_game_io_detail
{
constexpr auto kLbEnginePrefix = "__LFX_"; // the names the engine fills in

auto readInitial(const Program& program, const ProgramGameIoPort& port, double* out) -> bool
{
    const auto view = vfx_runtime_detail::ProgramAccess::view(program);
    const auto rowWidth = port.width == 16 ? 4u : static_cast<unsigned>(port.width);
    for (auto row = 0u; row < port.nodeCount; ++row)
    {
        const auto* id = row == 0 ? port.nodeId : port.additionalNodeIds[row - 1];
        auto node = std::uint32_t{};
        while (node < view.nodeCount && std::memcmp(view.nodeId(node), id, 16) != 0) ++node;
        auto parameter = vfx_runtime_detail::ParameterRecord{};
        if (node == view.nodeCount || !view.findParameter(node, 0, parameter)) return false;
        const auto words = vfx_runtime_detail::vmTypeWords(parameter.type);
        if (words < rowWidth || parameter.offset > view.constantWords || words > view.constantWords - parameter.offset) return false;
        for (auto lane = 0u; lane < rowWidth; ++lane) out[row * rowWidth + lane] = view.constantWord(parameter.offset + lane);
    }
    return true;
}
} // namespace liberafx::package_game_io_detail

namespace liberafx
{
auto readPackageGameIo(const std::uint8_t* bytes, std::size_t count, std::vector<PackageGameIoPort>& out) -> Result
{
    out.clear();
    auto package = SpawnablePackage{};
    auto result = loadSpawnablePackage(bytes, count, package);
    if (result != Result::Ok || package.gameIoPorts.empty()) return result;
    auto program = Program{};
    result = Program::readGameIo(package.parentBytecode.data(), package.parentBytecode.size(), program);
    if (result != Result::Ok) return result;
    if (program.gameIoPortCount() != package.gameIoPorts.size()) return Result::InvalidBinary;
    auto ports = std::vector<PackageGameIoPort>{};
    ports.reserve(package.gameIoPorts.size());
    for (auto index = std::size_t{}; index < package.gameIoPorts.size(); ++index)
    {
        auto port = ProgramGameIoPort{};
        if (!program.gameIoPort(index, port)) return Result::InvalidBinary;
        auto& item = ports.emplace_back();
        item.name = port.name;
        item.kind = port.kind;
        item.width = port.width;
        item.isColor = port.isColor != 0;
        item.isBool = port.isBool != 0;
        item.isWorld = port.isWorld != 0;
        item.signalValue = port.signalValue != 0;
        if (port.kind != static_cast<std::uint8_t>(NamedIoKind::InputProperty)) continue;
        if (!package_game_io_detail::readInitial(program, port, item.initial.data())) return Result::InvalidBinary;
        item.settable = !item.signalValue && !item.isWorld && item.width <= 4 &&
            item.name.rfind(package_game_io_detail::kLbEnginePrefix, 0) != 0;
    }
    for (const auto& global : package.globals)
        if (global.port < ports.size()) ports[global.port].settable = false;
    out = std::move(ports);
    return Result::Ok;
}
} // namespace liberafx
