// #201 Shared Point Sets through the C ABI (liberafx/LiberaFX.h): publish under a name with an Unreal basis, the schema,
// the stats, removing a publisher and invalid calls.
#include "liberafx/LiberaFX.h"
#include "../TestCheck.h"
#include <cstdint>
#include <cstdio>

int main()
{
    auto handle = LiberaEffectWorldHandle{};
    LIBERAFX_CHECK(libera_effect_world_create(16, 0, &handle) == LIBERA_OK);
    const auto unreal = LiberaCoordinateBasis{2, 3, 1, 100};
    const double positions[] = {100, 200, 300};
    const std::uint64_t ids[] = {1};
    const char* attributes[] = {"Strength"};
    const float values[] = {1, 0, 0, 0};
    LIBERAFX_CHECK(libera_effect_world_set_shared_points(handle, 5, "SM_Chandelier_A/Candles", positions, ids, 1, attributes, 1,
                                                         values, &unreal) == LIBERA_OK);
    auto stats = LiberaSharedPointStats{};
    stats.structSize = sizeof(stats);
    LIBERAFX_CHECK(libera_effect_world_shared_point_stats(handle, "SM_Chandelier_A/Candles", &stats) == LIBERA_OK);
    LIBERAFX_CHECK(stats.publishers == 1 && stats.points == 1 && stats.explicitSchema == 0);
    // #374: Alive 0 keeps a point's place without the point.
    const double two[] = {100, 200, 300, 0, 0, 0};
    const std::uint64_t twoIds[] = {1, 2};
    const char* withAlive[] = {"Strength", "Alive"};
    const float twoValues[] = {1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    LIBERAFX_CHECK(libera_effect_world_set_shared_points(handle, 5, "SM_Chandelier_A/Candles", two, twoIds, 2, withAlive, 2,
                                                         twoValues, &unreal) == LIBERA_OK);
    LIBERAFX_CHECK(libera_effect_world_shared_point_stats(handle, "SM_Chandelier_A/Candles", &stats) == LIBERA_OK);
    LIBERAFX_CHECK(stats.publishers == 1 && stats.points == 1);
    // #593: by number it is the same name.
    const std::uint64_t numbers[] = {libera_shared_name("Alive", 5), libera_shared_name("Strength", 8)};
    const float numberValues[] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    LIBERAFX_CHECK(libera_effect_world_set_shared_points_by_id(handle, 5, libera_shared_name("SM_Chandelier_A/Candles", 23), two, twoIds, 2,
                                                               numbers, 2, numberValues, &unreal) == LIBERA_OK);
    LIBERAFX_CHECK(libera_effect_world_shared_point_stats(handle, "SM_Chandelier_A/Candles", &stats) == LIBERA_OK);
    LIBERAFX_CHECK(stats.publishers == 1 && stats.points == 2);
    const char* other[] = {"Size"};
    LIBERAFX_CHECK(libera_effect_world_set_shared_points(handle, 6, "SM_Chandelier_A/Candles", positions, ids, 1, other, 1, values,
                                                         &unreal) == LIBERA_INVALID_VALUE_TYPE);
    LIBERAFX_CHECK(libera_effect_world_shared_point_stats(handle, "SM_Chandelier_A/Candles", &stats) == LIBERA_OK &&
                   stats.rejectedPublishers == 1);
    LIBERAFX_CHECK(libera_effect_world_set_shared_point_schema(handle, "SM_Chandelier_A/Candles", attributes, 1, 1) == LIBERA_OK);
    LIBERAFX_CHECK(libera_effect_world_shared_point_stats(handle, "SM_Chandelier_A/Candles", &stats) == LIBERA_OK &&
                   stats.explicitSchema == 1);
    LIBERAFX_CHECK(libera_effect_world_remove_shared_point_publisher(handle, 5) == LIBERA_OK);
    LIBERAFX_CHECK(libera_effect_world_remove_shared_point_publisher(handle, 6) == LIBERA_OK);
    LIBERAFX_CHECK(libera_effect_world_shared_point_stats(handle, "SM_Chandelier_A/Candles", &stats) == LIBERA_OK &&
                   stats.publishers == 0 && stats.rejectedPublishers == 0);
    LIBERAFX_CHECK(libera_effect_world_set_shared_points(handle, 5, nullptr, positions, ids, 1, nullptr, 0, nullptr, &unreal) ==
                   LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_effect_world_set_shared_point_schema(handle, "A", nullptr, 0, 2) == LIBERA_INVALID_ARGUMENT);
    stats.structSize = 0;
    LIBERAFX_CHECK(libera_effect_world_shared_point_stats(handle, "A", &stats) == LIBERA_INVALID_ARGUMENT);
    // #203 stage C: nothing reads a name yet, so nothing dangles; bad arguments are refused.
    auto dangling = uint32_t{99};
    LIBERAFX_CHECK(libera_effect_world_dangling_shared_reads(handle, &dangling) == LIBERA_OK && dangling == 0);
    LIBERAFX_CHECK(libera_effect_world_dangling_shared_reads(handle, nullptr) == LIBERA_INVALID_ARGUMENT);
    auto length = uint32_t{};
    char name[8]{};
    LIBERAFX_CHECK(libera_effect_world_dangling_shared_read(handle, 0, name, sizeof(name), &length) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_effect_world_dangling_shared_read(handle, 0, nullptr, 4, &length) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_effect_world_release(handle) == LIBERA_OK);
    std::puts("interop shared point sets: ok");
    return 0;
}
