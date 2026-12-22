// #139: libera_package_read_info reads package metadata through the C ABI (target engine, counts, flags) and fills
// only the fields that fit a host's structSize.
#include "liberafx/engine/Package/LbFormatVersions.h"
#include "liberafx/LiberaFX.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {
void require(bool condition)
{
    if (!condition) std::abort();
}
void put(std::uint8_t* destination, std::uint64_t value, int size)
{
    for (auto index = 0; index < size; ++index) destination[index] = static_cast<std::uint8_t>(value >> (index * 8));
}
// Header (24) + target engine string + the empty package body + the root keep-alive flag
// (the same bytes as SpawnablePackageVersionTests).
auto package(const char* engine) -> std::vector<std::uint8_t>
{
    auto bytes = std::vector<std::uint8_t>(70, 0);
    std::memcpy(bytes.data(), "LFXP", 4);
    put(bytes.data() + 4, liberafx::formatVersions::kLbSpawnablePackageBinary, 2);
    put(bytes.data() + 6, 24, 2);
    put(bytes.data() + 16, liberafx::formatVersions::kLbSpawnablePackage, 4);
    const auto length = std::strlen(engine);
    put(bytes.data() + 24, length, 4);
    bytes.insert(bytes.begin() + 28, engine, engine + length);
    put(bytes.data() + 8, bytes.size(), 8);
    return bytes;
}
}

int main()
{
    auto info = LiberaPackageInfo{};
    info.structSize = sizeof(info);
    const auto plain = package("");
    require(libera_package_read_info(plain.data(), plain.size(), &info) == LIBERA_OK);
    require(info.structSize == sizeof(info) && info.packageVersion == liberafx::formatVersions::kLbSpawnablePackage);
    require(info.templateCount == 0 && info.gameIoPortCount == 0 && info.targetEngineLength == 0 && !info.targetEngine[0]);

    const auto engine = package("MyEngine");
    require(libera_package_read_info(engine.data(), engine.size(), &info) == LIBERA_OK);
    require(info.targetEngineLength == 8 && std::strcmp(info.targetEngine, "MyEngine") == 0);

    // An older host's shorter struct: only the fields that fit are written.
    auto shortInfo = LiberaPackageInfo{};
    std::memset(&shortInfo, 0xCD, sizeof(shortInfo));
    shortInfo.structSize = offsetof(LiberaPackageInfo, templateCount);
    require(libera_package_read_info(engine.data(), engine.size(), &shortInfo) == LIBERA_OK);
    require(shortInfo.structSize == offsetof(LiberaPackageInfo, templateCount));
    require(shortInfo.packageVersion == liberafx::formatVersions::kLbSpawnablePackage);
    require(shortInfo.templateCount == 0xCDCDCDCDu && static_cast<unsigned char>(shortInfo.targetEngine[0]) == 0xCD);

    auto broken = engine;
    broken[0] = 'X';
    require(libera_package_read_info(broken.data(), broken.size(), &info) == LIBERA_INVALID_BINARY);
    require(libera_package_read_info(nullptr, 0, &info) == LIBERA_INVALID_ARGUMENT);
    require(libera_package_read_info(engine.data(), engine.size(), nullptr) == LIBERA_INVALID_ARGUMENT);
    auto zero = LiberaPackageInfo{};
    require(libera_package_read_info(engine.data(), engine.size(), &zero) == LIBERA_INVALID_ARGUMENT);
    return 0;
}
