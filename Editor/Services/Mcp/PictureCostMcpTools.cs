using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.CardPictures;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Procedural;
using LiberaFx.Views.Procedural;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #356 (docs/design/procedural-textures-2.md): what the Inspector says about the calculations of a picture.
[McpServerToolType]
public sealed class PictureCostMcpTools
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);

    [McpServerTool(Name = "libera_picture_cost", ReadOnly = true, OpenWorld = false)]
    [Description("What a Procedural Texture or Material calculates, as the Inspector says it: about how many times the calculations of a material that only shows a texture, the nodes with the largest parts, and what would make it less. It is a count, no time, and says nothing about a machine.")]
    public static async Task<string> Read(ActiveGraphProvider activeGraph,
        [Description("GUID of a Procedural Texture or Material in the current graph. Omit it while the graph of one is open.")] string? nodeId = null)
    {
        Guid? asked = nodeId is null ? null : Guid.TryParse(nodeId, out var id) ? id : throw new McpException("Invalid nodeId.");
        var (picture, around, lines) = await ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = activeGraph.Graph;
            var drawn = graph.PictureLines();
            var open = graph.CardPictureSource();
            if (asked is null || open?.Owner.Id == asked)
                return open is not null ? (open.Owner, open.Around, drawn) : throw new McpException("The open graph is not that of a picture: give nodeId.");
            var level = ReferencedResources.WithoutReroutes(graph.CreateCurrentSnapshot());
            return (level.Nodes.FirstOrDefault(node => node.Id == asked) ?? throw new McpException($"'{nodeId}' is not in the current graph."), level.Connections, drawn);
        });
        if (ProceduralResourceSchema.Name(picture.Kind) is not ("ProceduralTexture" or "ProceduralMaterial")) throw new McpException($"'{picture.Name}' is no Procedural Texture or Material.");
        var (cost, refusal) = await Task.Run(() => CompiledPictureCosts.Of(picture, around, lines));
        if (refusal is not null) throw new McpException($"'{picture.Name}' has no cost: {refusal.Message}");
        if (cost is null) throw new McpException($"'{picture.Name}' has no cost.");
        return JsonSerializer.Serialize(new
        {
            nodeId = picture.Id,
            name = picture.Name,
            says = PictureCostText.Headline(cost, english: true),
            facts = PictureCostText.Facts(cost, english: true),
            calculated = JsonNamingPolicy.CamelCase.ConvertName(cost.Calculated.ToString()),
            timesSimpleMaterial = Math.Round(cost.TimesSimple, 1),
            largest = cost.Shares.Select(share => new { nodeId = share.Node, name = share.Name, percent = PictureCostText.Percent(share.Part), runs = share.Runs }),
            nodes = cost.Cards.Count,
            calculationsPerPixel = Math.Round(cost.Calculations),
            simpleMaterial = SimpleMaterial.Calculations,
            noises = cost.Noises,
            textureReads = cost.TextureReads,
            differentTextures = cost.Textures?.Count ?? 0,
            maximumTextures = cost.Textures?.Maximum ?? ProceduralResourceSchema.MaximumTextures,
            exportStops = PictureCostText.TooManyTextures(cost, english: true),
            calculatedAgainPercent = PictureCostText.Percent(cost.ComputedAgain)
        }, JsonOptions);
    }
}
