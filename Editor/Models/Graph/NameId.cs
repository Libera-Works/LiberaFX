using System.Text;

namespace LiberaFx.Models.Graph;

/// <summary>#593: a name as a number, the 64-bit FNV-1a hash of its exact UTF-8 bytes. The runtime finds a name by it. Twin:
/// Core/include/liberafx/engine/Math/LbNameId.h.</summary>
public static class NameId
{
    public static ulong Hash(ReadOnlySpan<byte> bytes)
    {
        var hash = 14695981039346656037UL;
        foreach (var value in bytes) hash = unchecked((hash ^ value) * 1099511628211UL);
        return hash;
    }

    /// <summary>The number of a name; 0 for no name.</summary>
    public static ulong Of(string name) => name.Length == 0 ? 0 : Hash(Encoding.UTF8.GetBytes(name));

    /// <summary>Two different names with one number, or null. The names of one program must have different numbers.</summary>
    public static (string First, string Second)? Collision(IEnumerable<string> names)
    {
        var known = new Dictionary<ulong, string>();
        foreach (var name in names)
            if (!known.TryAdd(Of(name), name) && known[Of(name)] != name) return (known[Of(name)], name);
        return null;
    }
}
