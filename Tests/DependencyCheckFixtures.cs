using LiberaFx.Models.Dependencies;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Tests;

// #217 (docs/design/dependency-graph.md §7): one package per engine whose dependency table lists hard dependencies the
// engine must check without loading anything. Written next to the shared chandelier fixtures
// (--shared-chandelier-fixtures DIR): dependency-check.unreal.lfxp, dependency-check.unity.lfxp,
// dependency-check.godot.lfxp. Each table holds an embedded effect (inside the package: never a problem), a resource
// the engine has, a resource it does not have, a resource named only by its display name (no engine asset: a problem),
// a built-in path fallback (the game's own: not checked) and a soft read (never a problem). Every engine expects
// exactly two problems: the missing resource and the display-name-only one. Unreal Libera.Runtime.SharedChandelier,
// Unity LiberaSharedChandelierVerification and Godot shared_chandelier_smoke check them.
internal static class DependencyCheckFixtures
{
    internal static readonly Guid Embedded = new("6a1f8e0c-2b7d-4c55-9a3e-1d2c3b4a5f60");
    internal static readonly Guid Present = new("0b6e3c3e-8f4a-4d8b-a1d2-5c6b7a8f9e01");
    internal static readonly Guid Missing = new("1c7f4d4f-9a5b-4e9c-b2e3-6d7c8b9a0f12");
    internal static readonly Guid DisplayOnly = new("2d805e50-ab6c-4fad-83f4-7e8d9cab1023");
    internal const string DisplayName = "Lantern Glass";

    // Unity identities: GUID:local id. The verification binds Present to a texture; Missing is in no project.
    internal const string UnityPresent = "5f0d6a8e-7c1b-4b2a-9e3d-0a1b2c3d4e5f:2800000";
    internal const string UnityMissing = "6a1e7b9f-8d2c-4c3b-af4e-1b2c3d4e5f60:2800000";

    internal static readonly (string Engine, string File, string Present, string Missing)[] Engines =
    [
        ("Unreal", "dependency-check.unreal.lfxp", "/Engine/BasicShapes/Cube.Cube", "/Game/LiberaMissing/Gone.Gone"),
        ("Unity", "dependency-check.unity.lfxp", UnityPresent, UnityMissing),
        ("Godot", "dependency-check.godot.lfxp", "res://liberafx.gdextension", "res://liberafx_missing/gone.tres")
    ];

    internal static void Write(string directory)
    {
        Directory.CreateDirectory(directory);
        var package = SpawnableGroupPackage.Compile(SharedChandelierFixtures.Graph());
        foreach (var (engine, file, present, missing) in Engines)
            File.WriteAllBytes(Path.Combine(directory, file), SpawnableGroupPackageBinary.Serialize(package with
            {
                TargetEngine = engine,
                Dependencies = Table(present, missing)
            }));
    }

    internal static IReadOnlyList<PackageDependency> Table(string present, string missing) =>
    [
        new(PackageDependencyKind.EmbeddedEffect, DependencyStrength.Hard, DependencyChannelCategory.None, Embedded, "Candle Flame"),
        new(PackageDependencyKind.Resource, DependencyStrength.Hard, DependencyChannelCategory.None, Present, present),
        new(PackageDependencyKind.Resource, DependencyStrength.Hard, DependencyChannelCategory.None, Missing, missing),
        new(PackageDependencyKind.Resource, DependencyStrength.Hard, DependencyChannelCategory.None, DisplayOnly, DisplayName),
        new(PackageDependencyKind.Resource, DependencyStrength.Hard, DependencyChannelCategory.None, Guid.Empty, "builtin:unlit-color"),
        new(PackageDependencyKind.Read, DependencyStrength.Soft, DependencyChannelCategory.Points, Guid.Empty, "SM_Chandelier_A/Candles")
    ];
}
