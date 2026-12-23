namespace LiberaFx.Models.Graph;

// #218: changes of the shared name list, as the Settings page makes them. Each gives a new list; saving it validates it.
public static partial class SharedPointNames
{
    /// <summary>The list with <paramref name="entry"/> in the place of the entry with its id.</summary>
    public static IReadOnlyList<SharedPointName> With(IReadOnlyList<SharedPointName> names, SharedPointName entry) =>
        names.Select(item => item.Id == entry.Id ? entry : item).ToArray();

    /// <summary>The groups that read the name.</summary>
    public static IReadOnlyList<SharedPointName> GroupsOf(IReadOnlyList<SharedPointName> names, Guid id) =>
        names.Where(item => item.Members?.Contains(id) == true).ToArray();

    /// <summary>
    /// The list with other attributes of one entry. A group and its names have the same attributes, so whatever is tied to the
    /// entry by a group gets them too.
    /// </summary>
    public static IReadOnlyList<SharedPointName> WithAttributes(IReadOnlyList<SharedPointName> names, Guid id, IReadOnlyList<SharedPointAttribute> attributes)
    {
        var tied = new HashSet<Guid> { id };
        for (var count = 0; count != tied.Count;)
        {
            count = tied.Count;
            foreach (var group in names.Where(item => item.Members is not null))
                if (tied.Contains(group.Id) || group.Members!.Any(tied.Contains)) tied.UnionWith([group.Id, .. group.Members!]);
        }
        return names.Select(item => tied.Contains(item.Id) ? item with { Attributes = attributes } : item).ToArray();
    }

    /// <summary>The list with other names in a group, which takes their attributes.</summary>
    public static IReadOnlyList<SharedPointName> WithMembers(IReadOnlyList<SharedPointName> names, Guid group, IReadOnlyList<Guid> members) =>
        names.Select(item => item.Id == group ? item with { Members = members, Attributes = AttributesOf(names, members) ?? item.Attributes } : item).ToArray();

    /// <summary>The attributes of a group of these names: those of the first; null without one.</summary>
    public static IReadOnlyList<SharedPointAttribute>? AttributesOf(IReadOnlyList<SharedPointName> names, IReadOnlyList<Guid> members) =>
        members.Count == 0 ? null : names.FirstOrDefault(item => item.Id == members[0])?.Attributes;

    /// <summary>The list without one entry. Throws while a group reads it.</summary>
    public static IReadOnlyList<SharedPointName> Without(IReadOnlyList<SharedPointName> names, Guid id)
    {
        if (GroupsOf(names, id) is [var group, ..])
            throw new InvalidDataException($"'{names.First(item => item.Id == id).Name}' is in the group '{group.Name}'. Take it out of the group first.");
        return names.Where(item => item.Id != id).ToArray();
    }
}
