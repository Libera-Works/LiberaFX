using Avalonia.Controls;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Procedural;

// #357, #348: the settings of a Noise, Curl Noise, Tiles or Shape in the stack: its picture, the kinds as pictures, the presets, and only the
// values that belong to the kind. Names, order and conditions come from the node file.
public sealed partial class ProceduralWorkspaceView
{
    private readonly CardPictureView _cardPicture = new() { Name = "NoisePicture" };
    private Guid _cardPictureStage;

    private void PictureCardInspector(Panel stage, int slot, ProceduralRecipe r)
    {
        var op = r.Operations[slot];
        var definition = GraphNodeDefinition.Find(new("Image" + ProceduralResourceSchema.PixelNames[op.Kind]))!;
        var texts = LocalizationService.Shared;
        if (_cardPictureStage != op.Id) _cardPicture.Show(null);
        _cardPictureStage = op.Id;
        stage.Children.Add(_cardPicture);
        var tools = new NoiseCardTools(op.Kind == ProceduralResourceSchema.NoiseKind && !_workspace.IsReadOnly
            ? preset => Apply(() => _node.Workspace.ApplyProceduralRecipe(_node, NoisePresets.Apply(Recipe, slot, preset))) : null);
        tools.Show(op, NoteResolution(r));
        stage.Children.Add(tools);
        void Set(int index, float value) => Pixel(slot, x => { var values = (float[])x.Values.Clone(); values[index] = value; return x with { Values = values }; });
        var names = Enumerable.Range(0, 12).Select(index => ProceduralResourceSchema.PixelParameterName((int)op.Kind, index)).ToArray();
        foreach (var parameter in definition.Parameters.Where(parameter => !parameter.Hidden))
        {
            var label = texts.GetOrDefault(parameter.DisplayNameKey, parameter.Name);
            var added = stage.Children.Count;
            if (PictureCards.Choices(op.Kind) is not null && parameter.Id == ProceduralResourceSchema.PixelMode(op.Kind)!.Value.Parameter)
            {
                var kinds = ProceduralResourceSchema.PixelMode(op.Kind)!.Value.Names;
                stage.Children.Add(Controls.ParameterRow.Named(label, null, NoiseCardTools.KindList(op.Kind, kinds[op.Mode], id => Pixel(slot, x => x with { Mode = Array.IndexOf(kinds, id) }))));
            }
            else if (parameter.Id == NoiseCard.StretchParameter)
            {
                var box = new CheckBox { Name = "NoiseStretch", Content = label, IsChecked = op.Stretch };
                box.IsCheckedChanged += (_, _) => { if (!_refreshing) Pixel(slot, x => x with { Stretch = box.IsChecked == true }); };
                stage.Children.Add(box);
            }
            else if (parameter.Id == "seed") Number(stage, label, op.Seed, v => Pixel(slot, x => x with { Seed = Whole(v, 1000000, true) }), whole: (0, 1000000));
            else
            {
                var index = Array.FindIndex(names, name => name is not null && ProceduralGraph.ParameterId(name) == parameter.Id);
                if (index < 0 || !PictureCards.Uses(op, index)) continue;
                if (GraphEnumDefinition.TryGetTypeId(parameter.Type, out var list))
                    ChoiceText(stage, label, GraphEnumDefinition.All[list].Values.Select(value => texts.GetOrDefault(value.DisplayNameKey, value.Name)),
                        (int)op.Values[index], v => Set(index, v));
                else
                    Number(stage, label, op.Values[index], v => Set(index, v), ExposeButton(label, ProceduralResourceSchema.IsOuterPin(op, index),
                        exposed => Pixel(slot, x => x with { Exposed = exposed ? x.Exposed | 1u << index : x.Exposed & ~(1u << index) })), hint: texts.GetHint(parameter.DisplayNameKey, parameter.Hint));
            }
            if (texts.GetOrDefault(parameter.DisplayNameKey + "Help", "") is { Length: > 0 } help)
                foreach (var control in stage.Children.Skip(added)) ToolTip.SetTip(control, help);
        }
    }

    // A texture has the pixels of its Resolution; a material is drawn at any size.
    private int? NoteResolution(ProceduralRecipe r) => ProceduralResourceSchema.Name(_node.Definition.Kind) == "ProceduralTexture" ? r.Resolution : null;

    private async Task RenderCardPictureAsync(GraphNodeSnapshot snapshot, double time, CancellationToken token, int generation,
        ProceduralTexturePreviewFrame?[]? textures)
    {
        if (_selected < 0 || Model || !_inspector.Children.Contains(_cardPicture)) return;
        var shown = BuildSlicedSnapshot(snapshot, _selected);
        shown = ProceduralGraph.WithRecipe(shown, NoiseKindPictures.Opaque(ProceduralResourceSchema.ReadEffective(shown)));
        var lines = _workspace.PictureLines();
        var frame = await Task.Run(() => ProceduralTexturePreview.Render(lines(shown), time, token, 160, textures), token);
        if (token.IsCancellationRequested || generation != _texturePreviewGeneration || !IsVisible) return;
        _cardPicture.FileName = string.Concat($"{snapshot.Name} {T("Pixel." + ProceduralResourceSchema.PixelNames[ProceduralResourceSchema.ReadEffective(snapshot).Operations[_selected].Kind])}".Select(c => Path.GetInvalidFileNameChars().Contains(c) ? '_' : c));
        _cardPicture.RenderForFile = (size, stop) => ProceduralTexturePreview.Render(lines(shown), time, stop, size, textures);
        _cardPicture.Show(frame);
    }
}
