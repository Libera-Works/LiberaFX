namespace LiberaFx.Models.Graph;

/// <summary>
/// "Make this a texture" (docs/design/procedural-textures-2.md, section 1): the picture of a Procedural Material moves
/// into a new Procedural Texture, and the material only samples it. The nodes keep their ids, so their pins keep theirs.
/// </summary>
public static class PictureTexture
{
    private const uint TextureSample = 30, Channel = 28, ComposeVector4 = 42;

    /// <param name="Slot">The texture slot of <paramref name="Material"/> that <paramref name="Texture"/> goes to.</param>
    public sealed record Split(GraphNodeSnapshot Material, GraphNodeSnapshot Texture, int Slot);

    /// <summary>
    /// Null if the picture reads the particle, the scene or a texture, if it already is a texture that is only sampled, or
    /// if no slot or node is left for it.
    /// </summary>
    public static Split? Of(GraphNodeSnapshot material, Guid texture)
    {
        if (ProceduralResourceSchema.Name(material.Kind) != "ProceduralMaterial" || PictureGroups.Has(material.ChildGraph)) return null;
        var recipe = ProceduralResourceSchema.ReadEffective(material);
        var operations = recipe.Operations;
        IEnumerable<uint> Inputs(ProceduralPixelOperation op) => Enumerable.Range(0, ProceduralResourceSchema.PixelInputCount(op.Kind))
            .Select(input => ProceduralResourceSchema.PixelInput(op, input)).Where(register => register > 0);

        // What the result shows moves. Of the rest, only what a texture cannot have stays, with all that reads it.
        var stays = new bool[operations.Length + 1];
        for (var register = 1; register <= operations.Length; register++)
            stays[register] = ProceduralResourceSchema.IsMaterialOnly(operations[register - 1].Kind) || Inputs(operations[register - 1]).Any(input => stays[input]);
        var channels = recipe.OutputChannels;
        var shown = channels is null ? [recipe.OutputRegister] : channels.Where(channel => channel.Register is not null).Select(channel => channel.Register!.Value).ToArray();
        if (shown.Length == 0 || shown.Any(source => stays[PixelSource.Row(source)])) return null;

        // What the Normal slot reads stays (#490). A node that the picture reads too is then in both graphs, with an id of its own in the texture's.
        bool[] Reached(IEnumerable<uint> sources)
        {
            var reached = new bool[operations.Length + 1];
            foreach (var source in sources) reached[PixelSource.Row(source)] = true;
            for (var register = operations.Length; register > 0; register--)
                if (reached[register]) foreach (var input in Inputs(operations[register - 1])) reached[PixelSource.Row(input)] = true;
            return reached;
        }
        var bends = Reached([recipe.NormalRegister]);
        var pictured = Reached(shown);
        bool Both(int register) => bends[register] && pictured[register];
        // A pin of the owner cannot go to two nodes.
        if (Enumerable.Range(1, operations.Length).Any(register => Both(register) && operations[register - 1].Exposed != 0)) return null;
        var (moved, moves) = Take(operations, register => !stays[register] && !bends[register] || Both(register));
        for (var register = 1; register <= operations.Length; register++)
            if (Both(register)) moved[(int)moves[register] - 1] = moved[(int)moves[register] - 1] with { Id = Guid.NewGuid() };
        var (kept, keeps) = Take(operations, register => stays[register] || bends[register]);
        var free = Enumerable.Range(0, ProceduralResourceSchema.TextureSlots).Except(kept.Where(op => ProceduralResourceSchema.SamplesTexture(op.Kind)).Select(op => (int)op.Values[0])).ToArray();
        if (free.Length == 0) return null;

        uint Moves(uint source) => PixelSource.Map(source, row => moves[row]);
        uint output;
        if (shown.Distinct().Count() == 1) output = Moves(shown[0]);
        else
        {
            // The channels come from several nodes: the texture puts them together.
            uint Add(ProceduralPixelOperation op) { moved.Add(op); return (uint)moved.Count; }
            var picks = new Dictionary<(uint, int), uint>();
            var lanes = channels!.Select(channel =>
            {
                if (channel.Register is not { } register) return 0u;
                if (channel.Channel == 0) return Moves(register);
                if (picks.TryGetValue((register, channel.Channel), out var known)) return known;
                var pick = ProceduralResourceSchema.CreatePixel(Channel, Moves(register));
                pick.Values[0] = channel.Channel;
                return picks[(register, channel.Channel)] = Add(pick);
            }).ToArray();
            var together = ProceduralResourceSchema.CreatePixel(ComposeVector4, 0);
            for (var lane = 0; lane < lanes.Length; lane++) together = ProceduralResourceSchema.WithPixelInput(together, lane, lanes[lane]);
            output = Add(together);
            channels = [.. channels!.Select((channel, lane) => channel.Register is null ? channel : channel with { Channel = lane })];
        }

        var sample = ProceduralResourceSchema.CreatePixel(TextureSample, 0);
        sample.Values[0] = free[0];
        kept.Add(sample);
        var sampled = (uint)kept.Count;
        // The comments go with the picture. Result stays in the material.
        var graph = material.ChildGraph!;
        GraphSnapshot Without(Func<GraphNodeSnapshot, bool> gone)
        {
            var nodes = graph.Nodes.Where(node => !gone(node)).ToArray();
            var ids = nodes.Select(node => node.Id).ToHashSet();
            return graph with { Nodes = nodes, Connections = [.. graph.Connections.Where(edge => ids.Contains(edge.SourceNodeId) && ids.Contains(edge.TargetNodeId))] };
        }
        var stayIds = kept.Select(op => op.Id).ToHashSet();
        var definition = GraphNodeDefinition.Find(new GraphNodeKind("ProceduralTexture"))!;
        var producer = ProceduralPixelGraph.WithRecipe(new GraphNodeSnapshot(texture, definition.Kind, definition.Name, material.X - 340, material.Y,
                definition.PortType, definition.PortCategory, ChildGraph: Without(node => ProceduralPixelGraph.IsResult(node.Kind) || stayIds.Contains(node.Id)),
                Parameters: CardGraph.WithDisplay(null, CardGraph.OpensAsNodes(material.Parameters))),
            new ProceduralRecipe { Operations = [.. moved], OutputRegister = output, Resolution = recipe.Resolution });
        var sampler = ProceduralPixelGraph.WithRecipe(
            material with { ChildGraph = Without(node => !ProceduralPixelGraph.IsResult(node.Kind) && !stayIds.Contains(node.Id)) },
            recipe with
            {
                Operations = [.. kept], OutputRegister = sampled, NormalRegister = PixelSource.Map(recipe.NormalRegister, row => keeps[row]),
                OutputChannels = channels is null ? null : [.. channels.Select(channel => channel.Register is null ? channel : channel with { Register = sampled })]
            });
        return new(sampler, producer, free[0]);
    }

    // The chosen rows with their inputs renumbered, and the new register of each old one. An input that is not chosen is UV.
    private static (List<ProceduralPixelOperation> Rows, uint[] Registers) Take(ProceduralPixelOperation[] operations, Func<int, bool> chosen)
    {
        var rows = new List<ProceduralPixelOperation>();
        var registers = new uint[operations.Length + 1];
        for (var register = 1; register <= operations.Length; register++)
        {
            if (!chosen(register)) continue;
            rows.Add(ProceduralResourceSchema.MapPixelInputs(operations[register - 1], input => registers[input]));
            registers[register] = (uint)rows.Count;
        }
        return (rows, registers);
    }
}
