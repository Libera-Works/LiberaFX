using Avalonia.Controls;
using Avalonia.Layout;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Procedural;

// #356: the cards whose values are more than numbers: Color Ramp, Curve, and the nodes with a list to choose from.
public sealed partial class ProceduralWorkspaceView
{
    private PictureNodeEditor? _pictureEditor;
    private Guid _pictureStage;
    private bool _rampEndsOpen;

    // The control stays while the user edits it, so the selected key and the focus do too.
    private void PictureEditor(Panel parent, int slot, ProceduralPixelOperation op)
    {
        var selectedKey = _pictureStage == op.Id ? _pictureEditor?.SelectedKey ?? 0 : 0;
        var values = new StackPanel { Spacing = 6 };
        void ShowValues()
        {
            if (op.Kind != ProceduralResourceSchema.ColorRampKind) return;
            values.Children.Clear();
            for (var index = 0; index < 12; ++index)
                if (PixelParameter((int)op.Kind, index) is { } name) PixelNumber(values, slot, index, name);
        }
        _pictureStage = op.Id;
        _pictureEditor = new PictureNodeEditor(op, edit =>
        {
            var before = _suppressInspectorRebuild;
            _suppressInspectorRebuild = true;
            try { Pixel(slot, edit); }
            finally { _suppressInspectorRebuild = before; }
            ShowValues();
        }) { SelectedKey = selectedKey };
        parent.Children.Add(_pictureEditor);
        if (op.Kind != ProceduralResourceSchema.ColorRampKind) return;
        ShowValues();
        var ends = new Expander
        {
            Name = "RampEnds", Header = T("RampEnds"), Content = values, IsExpanded = _rampEndsOpen || op.Exposed != 0,
            HorizontalAlignment = HorizontalAlignment.Stretch
        };
        ends.PropertyChanged += (_, e) => { if (e.Property == Expander.IsExpandedProperty) _rampEndsOpen = ends.IsExpanded; };
        parent.Children.Add(ends);
    }

    private void PixelNumber(Panel parent, int slot, int component, string parameter)
    {
        var op = Recipe.Operations[slot];
        var label = LocalizationService.Shared.Get(ProceduralResourceSchema.ParameterLabelKey(false, parameter));
        Number(parent, label, op.Values[component], v => Pixel(slot, x =>
        {
            var next = (float[])x.Values.Clone();
            next[component] = v;
            return x with { Values = next };
        }), ExposeButton(label, ProceduralResourceSchema.IsOuterPin(op, component), exposed => Pixel(slot, x => x with
        {
            Exposed = exposed ? x.Exposed | 1u << component : x.Exposed & ~(1u << component)
        })), hint: LocalizationService.Shared.GetHint(ProceduralResourceSchema.ParameterLabelKey(false, parameter)));
    }

    private void ModeChoice(Panel parent, int slot, ProceduralPixelOperation op, (string Parameter, string[] Names) mode)
    {
        var parameter = ImageNode(op.Kind).Parameters.Single(item => item.Id == mode.Parameter);
        var names = mode.Names.Select(name => parameter.Editor?.Choices?.FirstOrDefault(choice => choice.Value == name) is { } choice
            ? LocalizationService.Shared.GetOrDefault(choice.DisplayNameKey, choice.Name) : name);
        ChoiceText(parent, LocalizationService.Shared.GetOrDefault(parameter.DisplayNameKey, parameter.Name), names, op.Mode,
            chosen => Pixel(slot, x => x with { Mode = chosen }));
    }

    private static GraphNodeDefinition ImageNode(uint kind) => GraphNodeDefinition.Find(new GraphNodeKind("Image" + ProceduralResourceSchema.PixelNames[kind]))!;

    private static string PixelInputKey(uint kind, int input) => ImageNode(kind).InputPorts![input].DisplayNameKey!["Procedural.".Length..];
}
