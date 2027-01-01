using System.Text.Json;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.VisualTree;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Controls;
using static LiberaFx.Tests.FormulaFieldTests;

namespace LiberaFx.Tests;

internal static partial class CodeNodeTests
{
    /// <summary>A Code node in a library: saved, placed, edited, locked and detached, from the card and from its open text alike.</summary>
    private static void SharedAsset()
    {
        var root = Path.Combine(AppDataDirectory.Root, "code-assets");
        if (Directory.Exists(root)) Directory.Delete(root, true);
        var profiles = new TeamProfilesService(Path.Combine(root, "profiles.json"));
        Require(profiles.Save(null, "Code", Path.Combine(root, "library")), profiles.Status);
        using var catalog = new GroupAssetCatalog(profiles);
        With(shown =>
        {
            var graph = shown.Graph;
            void Click(string button)
            {
                var found = Part<IconButton>(shown.Inspector, button);
                Require(found.IsEffectivelyVisible && found.IsEffectivelyEnabled, $"{button} cannot be pressed (open: {graph.IsCodeGraph}).");
                found.Command!.Execute(null);
                Wait(shown.Window);
            }
            // The blocks of a group, with what they say.
            string Blocks() => string.Join(" | ", new[] { "SaveGroupButton", "GroupLockButton", "UnlinkGroupButton" }.Select(name => Part<IconButton>(shown.Inspector, name) is var button ? $"{name} {button.IsEffectivelyVisible} {button.IsEffectivelyEnabled}" : "")) +
                $" | places {Part<Border>(shown.Inspector, "GroupPlacesCard").IsEffectivelyVisible}";
            void SameOpened(string when)
            {
                graph.SelectNode(Card(graph));
                Wait(shown.Window);
                var selected = Blocks();
                shown.Open(Card(graph));
                Require(graph.IsCodeGraph && Blocks() == selected && selected.EndsWith("places True", StringComparison.Ordinal), $"{when}: selected the Inspector has {selected}; opened {Blocks()}.");
            }
            void Back() { graph.NavigateToGraph(0); Wait(shown.Window); }

            Wired(shown, Ember).Name = "Ember";
            SameOpened("No asset yet");
            Click("SaveGroupButton");
            var link = graph.ContainingSpawnable!.GroupAsset;
            Require(link is { Revision: 1 } && catalog.Assets.Single(asset => asset.Id == link.Id) is { Name: "Ember" } saved && saved.Graph.Code == Ember, "The open text is not saved as an asset.");
            Require(graph.IsCodeGraph && shown.Box.Text == Ember, "Saving closes the text.");
            graph.History.Undo();
            Wait(shown.Window);
            Require(graph.ContainingSpawnable!.GroupAsset is null && graph.IsCodeGraph, "The link is not one undo step.");
            graph.History.Redo();
            Wait(shown.Window);
            Back();
            SameOpened("With an asset");
            Back();

            // Placed again it is a Code node with the same text, and wired on its own.
            var copy = graph.CreateGroupAssetNode(link!.Id, 420, 400);
            copy.Name = "Copy";
            Require(copy.IsCode && copy.ChildGraph!.Code == Ember && copy.GroupAsset == link && graph.ReadCode([copy.Id]) is { HasMistakes: false }, "A Code node from the library is another one.");
            GraphNodeViewModel Named(string name) => graph.Nodes.Single(node => node.Name == name);
            Require(graph.TryConnectNodes(Named("before"), copy, out var problem, targetPortId: copy.Definition.InputPorts![0].Id, sourcePortId: Named("before").Definition.OutputPorts?[0].Id) &&
                graph.TryConnectNodes(copy, Named("after"), out problem, targetPortId: "b", sourcePortId: copy.Definition.OutputPorts![0].Id), "A Code node from the library cannot be wired: " + problem);

            // Another version, each time from the other one of the two; the one that is left behind takes it and keeps its wires.
            foreach (var (from, other, change) in new[] { ("Ember", "Copy", "0.3"), ("Copy", "Ember", "0.4") })
            {
                var text = Ember.Replace("0.2", change);
                shown.Open(Named(from));
                Put(shown.Box, text);
                Wait(shown.Window);
                Click("SaveGroupButton");
                Back();
                var latest = catalog.Assets.Single(asset => asset.Id == link.Id);
                Require(latest.Graph.Code == text && Named(from).GroupAsset!.Revision == latest.Revision, $"{from}: the new version is not in the library.");
                var updates = graph.FindGroupUpdates();
                Require(updates.Count == 1 && updates[0].Name == other && !updates[0].HasLocalChanges, $"{other} is not offered the new version: " + string.Join("; ", updates));
                Require(graph.ApplyGroupUpdates(updates) == 1 && Named(other).ChildGraph!.Code == text && Wires(graph) == 4, $"{other} does not take the new version with its wires ({Wires(graph)} of 4).");
                Wait(shown.Window);
            }

            // Locked while it is open: its text can only be read, in both.
            shown.Open(Named("Ember"));
            Click("GroupLockButton");
            Require(shown.Box.IsReadOnly && graph.IsCodeLocked([IdOf(graph, "Ember")]) && catalog.Assets.Single(asset => asset.Id == link.Id).Locked, "A locked text can be typed in.");
            Require(!Part<IconButton>(shown.Inspector, "SaveGroupButton").IsEffectivelyEnabled, "A locked asset can be saved.");
            Click("GroupLockButton");
            Require(!shown.Box.IsReadOnly, "An unlocked text cannot be typed in.");

            // The places: what is chosen on the open text is there on the card.
            var places = ((ViewModels.Panels.NodePropertiesPaneViewModel)shown.Inspector.DataContext!).GroupPlaceItems;
            places.First(item => item.CanChoose && item.IsChosen && item.Place != NodePlace.Effect).IsChosen = false;
            Wait(shown.Window);
            Require(graph.IsCodeGraph && graph.ContainingSpawnable!.ChildGraph is { GroupPlaces: not null, Code: not null }, "A place cannot be chosen for an open text: " + string.Join(", ", graph.ContainingSpawnable?.ChildGraph?.GroupPlaces ?? ["none"]) + " " + graph.ConnectionStatus);
            var allowed = graph.ContainingSpawnable!.ChildGraph!.GroupPlaces!;
            Put(shown.Box, Ember.Replace("0.2", "0.5"));
            Wait(shown.Window);
            Require(graph.ContainingSpawnable!.ChildGraph!.GroupPlaces is { } kept && kept.SequenceEqual(allowed), "Another text forgets the places.");
            graph.History.Undo();
            graph.History.Undo();
            Wait(shown.Window);

            Click("GroupLockButton");
            Click("UnlinkGroupButton");
            Require(graph.IsCodeGraph && graph.ContainingSpawnable!.GroupAsset is null && !shown.Box.IsReadOnly, "A locked Code node cannot be detached while it is open.");
            Back();
            Require(Named("Ember").GroupAsset is null && Named("Copy").GroupAsset is not null && Wires(graph) == 4, "Detaching works on another card.");
        }, catalog: catalog);
    }

    private static Guid IdOf(GraphWorkspaceViewModel graph, string name) => graph.CreateSnapshot().Nodes.Single(node => node.Name == name).Id;

    /// <summary>A line that the CPU calculates and the GPU cannot: said at the line, on the card, in the Inspector and by the export, and gone when it is right.</summary>
    private static void OnlyOnTheGpu()
    {
        const string wrong = "spark = fbm(position: vector3(Age, 0, 0), octaves: 1 + Age)";
        foreach (var gpu in new[] { true, false })
        {
            var (first, id, _) = CodeTextTests.ForOwners(gpu);
            With(shown =>
            {
                var graph = shown.Graph;
                var way = Way(first, [], id)!;
                var text = graph.CodeAt(way)!.Code!;
                var bad = text.Replace("output Brightness = clamp(", wrong + "\noutput Brightness = clamp(spark * ");
                var line = CodeText.Lines(bad).ToList().IndexOf(wrong) + 1;
                Require(line > 1, "The text of the test is another one.");
                foreach (var step in way) { graph.EnterGraph(graph.Nodes.Single(node => node.Id == step)); Wait(shown.Window); }
                Put(shown.Box, bad);
                Wait(shown.Window);
                string[] Mistakes() => [.. shown.Code.GetVisualDescendants().OfType<TextBlock>().Where(row => row.Name == "CodeMistake" && row.IsEffectivelyVisible).Select(row => row.Text!)];
                string? Refused()
                {
                    try { CodeTextTests.Compile(graph.CreateSnapshot()); return null; }
                    catch (InvalidDataException error) { return error.Message; }
                }
                if (!gpu)
                {
                    Require(Mistakes().Length == 0 && Refused() is null, "On the CPU the line is wrong too: " + string.Join("; ", Mistakes()) + Refused());
                    return;
                }
                foreach (var (language, said) in new[] { ("en", $"Line {line}: On the GPU: octaves takes a fixed number there, and here a calculation gives it."), ("ja", $"{line} 行目：GPU では：octaves には決まった数が必要です。ここでは計算が値を決めています。") })
                {
                    Speak(language);
                    Wait(shown.Window);
                    Require(Mistakes() is [var only] && only == said, $"The text says '{string.Join("; ", Mistakes())}', not '{said}'.");
                    Require(Part<TextBlock>(shown.Code, "CodeSides").Text is "", "The foot of the page says where the text runs, beside a mistake that says it otherwise.");
                    Require(shown.Pins!.GetVisualDescendants().OfType<TextBlock>().Any(row => row.Text == said && row.IsEffectivelyVisible), "The Inspector does not say the line.");
                }
                Picture(shown, "gpu-line-ja");
                Speak("en");
                Wait(shown.Window);
                Picture(shown, "gpu-line-en");
                Require(Refused() is { } message && message.Contains($"'embers', line {line}: "), $"The export does not name the line: {Refused()}");
                graph.NavigateToGraph(way.Length - 1);
                Wait(shown.Window);
                Require(graph.TypeProblems.Any(problem => problem.Message.Contains($"embers, line {line}")), "The card does not name the line: " + string.Join("; ", graph.TypeProblems.Select(problem => problem.Message)));
                // An assistant that switches the particles to the GPU is told the line too.
                graph.NavigateToGraph(0);
                var (provider, particles) = (new ActiveGraphProvider(graph), graph.Nodes.Single(node => node.Id == way[0]));
                JsonElement answer = default;
                foreach (var side in new[] { RunsOnSetting.Cpu, RunsOnSetting.Gpu })
                {
                    var asked = LiberaFxMcpTools.SetParameter(provider, particles.Id.ToString(), RunsOnSetting.ParameterId, JsonSerializer.SerializeToElement(side));
                    while (!asked.IsCompleted) { Avalonia.Threading.Dispatcher.UIThread.RunJobs(); Thread.Sleep(1); }
                    answer = JsonDocument.Parse(asked.GetAwaiter().GetResult()).RootElement;
                }
                Require(answer.GetProperty("notRunning").EnumerateArray().Any(item => item.GetProperty("line") is { ValueKind: JsonValueKind.Number } number && number.GetInt32() == line), "The assistant is not told the line: " + answer.GetProperty("notRunning"));
                foreach (var step in way) { graph.EnterGraph(graph.Nodes.Single(node => node.Id == step)); Wait(shown.Window); }
                Put(shown.Box, bad.Replace("1 + Age", "3"));
                Wait(shown.Window);
                Require(Mistakes().Length == 0 && Refused() is null, "The repaired line is still wrong: " + string.Join("; ", Mistakes()) + Refused());
            }, first);
        }
    }

    /// <summary>The same in the graph that draws the particles.</summary>
    private static void LineInARenderGraph()
    {
        const string text = "Turn : input Scalar = 0\n\nn = fbm(position: vector3(Turn, 0, 0), octaves: 1 + Turn)\noutput Size = vector2(0.1 + n, 0.1)";
        try { CodeTextTests.Compile(CodeTextTests.InARenderGraph(text)); Require(false, "Octaves that are calculated went to the GPU."); }
        catch (InvalidDataException error) { Require(error.Message.Contains("'twinkle', line 3: "), "The Render Graph does not name the line: " + error.Message); }
        CodeTextTests.Compile(CodeTextTests.InARenderGraph(text.Replace("1 + Turn", "3")));
    }

    /// <summary>In the graph of a picture the text speaks the nodes of pictures, whichever way it comes there.</summary>
    private static void InPictures()
    {
        foreach (var kind in new[] { "ProceduralTexture", "ProceduralMaterial" })
        {
            var result = CodePictureTests.Node(ProceduralPixelGraph.ResultKind);
            var picture = CodePictureTests.Node(kind, new([result], []));
            With(shown =>
            {
                var graph = shown.Graph;
                graph.EnterGraph(graph.Nodes.Single(node => node.Id == picture.Id));
                Wait(shown.Window);
                Require(graph.CanCreateCode && graph.NamedNodePresets().Any(preset => preset.Kind == NamedNodePreset.Code), $"{kind}: the editor offers no Code node in a picture.");
                const string text = "// Soft waves\nSpeed : input Scalar = 2\n\nr = image.radial(scale: 1.4)\nwave = 0.5 + 0.5 * sin(r * 20 - time * Speed)\nglow = r.x * wave\ncalm = Speed * 0.25\n\noutput Picture = glow * (1, 0.7, 0.3, 1)";
                string Ask(string code, string? node = null)
                {
                    var asked = LiberaFxMcpTools.SetCode(new ActiveGraphProvider(graph), code, node);
                    while (!asked.IsCompleted) { Avalonia.Threading.Dispatcher.UIThread.RunJobs(); Thread.Sleep(1); }
                    return asked.IsFaulted ? asked.Exception!.GetBaseException().Message : asked.GetAwaiter().GetResult();
                }
                var answer = Ask("output y = time > 1 ? 1 : 0");
                Require(answer.Contains("The graph of a picture has no conditions.", StringComparison.Ordinal) && graph.Nodes.Count == 1, "An assistant is not told what is wrong: " + answer);
                answer = Ask(text);
                Require(answer.Contains("Picture", StringComparison.Ordinal), $"{kind}: an assistant cannot make a Code node: {answer}");
                Wait(shown.Window);
                var card = graph.Nodes.Single(node => node.IsCode);
                Require(graph.TryConnectNodes(card, graph.GetNode(result.Id), out var why, targetPortId: "color", sourcePortId: card.Definition.OutputPorts![0].Id), $"{kind}: the picture of a text cannot be wired: {why}");
                string? Refused()
                {
                    try { NodeAvailability.RequireUsable(graph.CreateSnapshot()); return null; }
                    catch (InvalidDataException error) { return error.Message; }
                }
                Require(Refused() is null && !graph.AvailabilityProblems(graph.CreateCurrentSnapshot()).Any() && graph.TypeProblems.Count == 0, $"{kind}: the text is refused: {Refused()} {string.Join("; ", graph.TypeProblems.Select(problem => problem.Message))}");
                var program = CodePictureTests.Program(graph.CreateSnapshot().Nodes[0]);
                Require(program.Length > 200, "The text gives no picture.");

                shown.Open(card);
                string Values()
                {
                    for (var turn = 0; turn < 400 && !(Part<TextBlock>(shown.Code, "CodeValues").Text ?? "").Contains('–'); turn++) { Thread.Sleep(5); Wait(shown.Window); }
                    return Part<TextBlock>(shown.Code, "CodeValues").Text!;
                }
                var values = Values().Split('\n');
                Require(values[1] == NumberOf(2) && values[3] == "–" && values[4] == "–" && values[5] == "–" && values[6] == NumberOf(.5) && values[8] == "–", "The values beside the lines are: " + string.Join(" | ", values));
                Require(Part<TextBlock>(shown.Code, "CodeSides").Text == LocalizationService.Shared.Get("Code.Runs.Picture"), "The foot of the page says: " + Part<TextBlock>(shown.Code, "CodeSides").Text);
                if (kind == "ProceduralMaterial")
                    foreach (var language in new[] { "ja", "en" }) { Speak(language); Wait(shown.Window); Values(); Picture(shown, "in-a-picture-" + language); }

                // The words that are offered are those of a picture.
                string[] Offered(string line, string typed) => [.. (new LiberaFx.Services.Language.CodeCompletion(graph, () => graph.CodeAt(graph.GraphPath)).Offer(line + typed, line.Length + typed.Length, true)?.Entries ?? []).Select(entry => entry.Insert)];
                Require(Offered("z = ", "si").Contains("sin()") && Offered("z = ", "image.u").Contains("image.uv") && Offered("z = ", "image.t").Contains("image.textureSample()") == (kind == "ProceduralMaterial"), $"{kind} offers {string.Join(", ", Offered("z = ", "image.t"))}.");
                Require(Offered("z = ", "par").All(word => !word.StartsWith("particle", StringComparison.Ordinal)) && !Offered("z = ", "no").Contains("not "), "What a picture does not have is offered.");
                Require(Offered("z = r.", "").Contains("scale") && Offered("z = glow.", "").All(word => word is not "q"), $"Behind a dot stands {string.Join(", ", Offered("z = r.", ""))}.");

                foreach (var (language, said) in new[] { ("en", "Line 6: A picture has no conditions."), ("ja", "6 行目：画像では条件を使えません。") })
                {
                    Speak(language);
                    Put(shown.Box, text.Replace("r.x * wave", "wave > 1", StringComparison.Ordinal));
                    Wait(shown.Window);
                    Require(shown.Code.GetVisualDescendants().OfType<TextBlock>().Any(row => row.Name == "CodeMistake" && row.Text!.StartsWith(said, StringComparison.Ordinal)), $"The mistake is not said as '{said}': " + string.Join("; ", shown.Code.GetVisualDescendants().OfType<TextBlock>().Where(row => row.Name == "CodeMistake").Select(row => row.Text)));
                    if (kind == "ProceduralMaterial") Picture(shown, "in-a-picture-mistake-" + language);
                    Put(shown.Box, text);
                    Wait(shown.Window);
                }
                Speak("en");

                // An assistant that reads the graph is told the mistakes of the kind of place, also when no node of a picture is left.
                Put(shown.Box, "output Picture = floor(2)");
                Wait(shown.Window);
                var whole = LiberaFxMcpTools.GetGraph(new ActiveGraphProvider(graph));
                while (!whole.IsCompleted) { Avalonia.Threading.Dispatcher.UIThread.RunJobs(); Thread.Sleep(1); }
                Require(whole.GetAwaiter().GetResult().Contains("The graph of a picture has no node", StringComparison.Ordinal), $"{kind}: an assistant reads no mistake: {whole.Result}");
                Put(shown.Box, text);
                Wait(shown.Window);

                graph.NavigateToGraph(1);
                Wait(shown.Window);
                card = graph.Nodes.Single(node => node.IsCode);
                graph.TurnIntoCards(card);
                Wait(shown.Window);
                Require(Refused() is null && CodePictureTests.Program(graph.CreateSnapshot().Nodes[0]).AsSpan().SequenceEqual(program), $"{kind}: as cards it is another picture.");
                graph.History.Undo();

                // A text of a particle, pasted here, speaks the nodes of pictures; the other way round too.
                var ordinary = CodePictureTests.Node("GraphGroup") with { Name = "Pasted" };
                ordinary = ordinary with { ChildGraph = CodeText.Read("x : input Scalar = 1\n\noutput y = clamp(sin(x * 2), 0, 1)", ordinary.Id, null, NodePlace.CpuUpdate).Graph };
                graph.PasteSnapshot(new([ordinary], []), 500, 400);
                var pasted = graph.Nodes.Single(node => node.Name == "Pasted");
                Require(pasted.IsCode && PictureTypes.IsPicture(pasted.ChildGraph!.Nodes) && Refused() is null && !graph.ReadCode(graph.CodePath(pasted)!)!.HasMistakes, $"{kind}: a pasted text keeps the nodes of a particle: {Refused()}");
                var taken = graph.CreateSnapshot().Nodes[0].ChildGraph!.Nodes.Single(node => node.Name == "Pasted");
                graph.NavigateToGraph(0);
                graph.PasteSnapshot(new([taken], []), 500, 400);
                Require(graph.Nodes.Single(node => node.Name == "Pasted") is { IsCode: true } back && !PictureTypes.IsPicture(back.ChildGraph!.Nodes) && Refused() is null, "Pasted into the effect it keeps the nodes of a picture: " + Refused());
            }, new([picture], []));
        }
    }

    private static string NumberOf(double value) => NumberText.Brief(value, System.Globalization.CultureInfo.CurrentCulture);

    private static void Picture(Shown shown, string name)
    {
        if (Environment.GetEnvironmentVariable("LIBERAFX_CODE_PICTURES") is not { Length: > 0 } folder) return;
        Directory.CreateDirectory(folder);
        FormulaPictures.Save(shown.Window, Path.Combine(folder, name + ".png"));
    }
}
