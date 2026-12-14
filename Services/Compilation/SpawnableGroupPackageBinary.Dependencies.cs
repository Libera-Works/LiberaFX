using LiberaFx.Models.Dependencies;

namespace LiberaFx.Services.Compilation;

// #203 (dependency-graph.md §7): u32 count, then per entry u8 kind, u8 strength, u8 category, u8 0, 16-byte id
// (big-endian GUID), name (u32 length + UTF-8). Core reads the same layout (LbSpawnablePackage.cpp).
public static partial class SpawnableGroupPackageBinary
{
    private static void WriteDependencies(BinaryWriter writer, IReadOnlyList<PackageDependency> dependencies)
    {
        if (dependencies.Count > PackageDependency.MaximumCount)
            throw new InvalidDataException("Too many package dependencies.");
        writer.Write((uint)dependencies.Count);
        foreach (var item in dependencies)
        {
            if (!Enum.IsDefined(item.Kind) || !Enum.IsDefined(item.Strength) || !Enum.IsDefined(item.Category) ||
                System.Text.Encoding.UTF8.GetByteCount(item.Name) > PackageDependency.MaximumNameBytes)
                throw new InvalidDataException("Invalid package dependency.");
            writer.Write((byte)item.Kind);
            writer.Write((byte)item.Strength);
            writer.Write((byte)item.Category);
            writer.Write((byte)0);
            WriteGuid(writer, item.Id);
            WriteString(writer, item.Name);
        }
    }

    private static PackageDependency[] ReadDependencies(BinaryReader reader)
    {
        var count = reader.ReadUInt32();
        if (count is 0 or > PackageDependency.MaximumCount) throw new InvalidDataException("Invalid package dependency table.");
        var items = new PackageDependency[count];
        for (var index = 0; index < items.Length; index++)
        {
            var kind = (PackageDependencyKind)reader.ReadByte();
            var strength = (DependencyStrength)reader.ReadByte();
            var category = (DependencyChannelCategory)reader.ReadByte();
            if (!Enum.IsDefined(kind) || !Enum.IsDefined(strength) || !Enum.IsDefined(category) || reader.ReadByte() != 0)
                throw new InvalidDataException("Invalid package dependency.");
            var id = ReadGuid(reader);
            var name = ReadString(reader);
            if (System.Text.Encoding.UTF8.GetByteCount(name) > PackageDependency.MaximumNameBytes)
                throw new InvalidDataException("Invalid package dependency name.");
            items[index] = new(kind, strength, category, id, name);
        }
        return items;
    }
}
