using System.Diagnostics;
using System.Text;
using System.Text.Json;
using Avalonia;
using Avalonia.Automation.Peers;
using Avalonia.Automation.Provider;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Input;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Assets;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Assets;
using LiberaFx.Views.Controls;
using Thumbnail = LiberaFx.Services.Assets.EngineAssetThumbnail;

namespace LiberaFx.Tests;

/// <summary>
/// #221: the lists of the Content and the Resources window as list, details and thumbnails, with one slider. With a
/// folder it also saves a picture of every form of both windows there.
/// </summary>
public static class ResourceListTests
{
    private const int Many = 5000;

    public static void Run(string? pictures = null)
    {
        if (pictures is not null) Directory.CreateDirectory(pictures);
        new MainViewModel().SelectedColorScheme = "LiberaDark";
        VerifySizeAndSetting();
        VerifyMoreRowsThanCache();
        var colours = Enumerable.Range(0, 24).Select(index => Picture(index)).ToArray();
        VerifyResources(colours, pictures);
        VerifyContent(colours, pictures);
        Console.WriteLine("Resource lists passed: one slider for list, details and thumbnails, remembered for each window; " +
            "5,000 resources with controls for the visible rows only; order by column; pages on demand.");
    }

    private static void VerifySizeAndSetting()
    {
        using (var view = new ResourceListViewModel("test-a", ResourceListViewModel.UsualList))
        {
            var forms = new List<ResourceListForm>();
            var side = 0.0;
            for (view.Size = 0; view.Size < ResourceListViewModel.MaximumSize; view.Size += 1)
            {
                if (forms.Count == 0 || forms[^1] != view.Form) { forms.Add(view.Form); side = 0; }
                Require(view.PictureSide >= side, "Inside a form the pictures only grow with the slider.");
                side = view.PictureSide;
            }
            Require(forms.SequenceEqual([ResourceListForm.List, ResourceListForm.Details, ResourceListForm.Thumbnails]),
                "The slider must go from the list over the details to the thumbnails.");
            Require(view.PictureSide == 256, "The largest thumbnail has the size that an engine sends.");
            foreach (var form in Enum.GetValues<ResourceListForm>())
            {
                view.ShowCommand.Execute(form);
                Require(view.Form == form, $"The button must show the form {form}.");
            }
            view.ShowCommand.Execute(ResourceListForm.Details);
            view.SetColumnWidth(ResourceListColumn.Name, 333);
        }
        using var again = new ResourceListViewModel("test-a", ResourceListViewModel.UsualList);
        using var other = new ResourceListViewModel("test-b", ResourceListViewModel.UsualList);
        Require(again.Form == ResourceListForm.Details && again.ColumnWidth(ResourceListColumn.Name) == 333 && other.IsList,
            "Each window must remember its own form, size and columns.");
    }

    // With small thumbnails more rows fit on a screen than the cache holds. Each is asked for once.
    private static void VerifyMoreRowsThanCache()
    {
        var requests = 0;
        var shown = 0;
        var rows = VisibleAssetThumbnails.MaximumCached + 20;
        using var cache = new VisibleAssetThumbnails((path, _) =>
        {
            requests++;
            return Task.FromResult(new Thumbnail(path, "image/png", [], 1, 1));
        });
        for (var row = 0; row < rows; row++) cache.Observe("row-" + row, _ => shown++);
        PumpUntil(() => shown >= rows);
        for (var pass = 0; pass < 20; pass++) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(2); }
        Require(requests == rows, $"{rows} visible rows asked for {requests} pictures.");
    }

    private static void VerifyResources(byte[][] pictures, string? output)
    {
        var folder = Path.Combine(AppDataDirectory.Root, "resource-list-tests", Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(folder);
        string[] names = ["Smoke", "Spark", "Flame", "Ring", "Dust", "Cloud", "Flare", "Ember"];
        for (var index = 0; index < Many; index++)
        {
            var name = $"{names[index % names.Length]} {index:0000}";
            if (index % 7 == 3) File.WriteAllText(Path.Combine(folder, name + ".lfxproj"), "{}");
            else File.WriteAllBytes(Path.Combine(folder, name + ".png"), pictures[(index * 5 + index / names.Length) % pictures.Length]);
        }
        var main = new MainViewModel();
        var model = main.AssetBrowser.ViewModel.ProjectResources;
        var view = new ProjectResourcesView { DataContext = model };
        var window = new Window { Content = view, Width = 1180, Height = 720 };
        window.Show();
        try
        {
            model.SourceIndex = 1;
            model.Folder = folder;
            Complete(model.RefreshCommand.ExecuteAsync(null));
            Require(model.Entries.Count == Many, "All 5,000 files must be listed.");
            var list = view.FindControl<ResourceListBox>("ResourceList")!;
            var bar = view.FindControl<ResourceListBar>("ResourceViewBar")!;
            VerifyForms("Resources", window, list, bar, model.List, output);

            // Every image on screen gets its picture; a project file keeps the icon of its kind.
            PumpUntil(() => OnScreen(list).All(cell => Entry(cell).LocalKind != LocalResourceKind.Image || HasPicture(cell)));
            Require(OnScreen(list).Any(cell => Entry(cell).LocalKind == LocalResourceKind.Effect) &&
                    OnScreen(list).Where(cell => Entry(cell).LocalKind == LocalResourceKind.Effect).All(cell => !HasPicture(cell) &&
                        cell.GetVisualDescendants().OfType<EditorIconView>().Single().IsVisible),
                "A resource without a picture must show the icon of its kind.");

            VerifyKeys(window, list);
            var chosen = model.SelectedEntry!;
            model.List.SortBy(ResourceListColumn.Kind);
            Settle(window);
            Require(model.SelectedEntry == chosen && Equals(list.SelectedItem, chosen), "The chosen resource stays chosen in another order.");
            Require(model.Entries.Select(entry => entry.KindLabel).SequenceEqual(
                    model.Entries.Select(entry => entry.KindLabel).Order(StringComparer.CurrentCultureIgnoreCase)), "The kinds are not in order.");
            model.List.SortBy(ResourceListColumn.Name);
            model.List.SortBy(ResourceListColumn.Name);
            Require(model.List.SortDescending && string.Compare(model.Entries[0].Name, model.Entries[^1].Name, StringComparison.CurrentCultureIgnoreCase) > 0,
                "A second click must turn the order round.");
            model.Query = "Ember";
            Settle(window);
            Require(model.Entries.Count == Many / names.Length && list.GetRealizedContainers().Any(), "A search must keep a list on screen.");
        }
        finally
        {
            window.Close();
            main.DisposeStorageFiles();
            Directory.Delete(folder, recursive: true);
        }
    }

    private static void VerifyContent(byte[][] pictures, string? output)
    {
        string[] kinds = ["texture", "model", "material"];
        string[] names = ["Smoke", "Rock", "Glow", "Spark", "Shard", "Water"];
        // The numbers are not in the order of the catalog, and the kinds stay mixed in the order of the names.
        static string NameOf(string name, int index) => $"FX_{index * 7 % Many:0000}_{name}";
        var assets = Enumerable.Range(0, Many).Select(index => new EngineAsset(
            $"/Game/Effects/{NameOf(names[index % names.Length], index)}", NameOf(names[index % names.Length], index),
            kinds[index % kinds.Length], "Unreal")).ToArray();
        var pages = new List<int>();
        var main = new MainViewModel();
        var peer = Guid.NewGuid();
        main.PreviewTelemetry.Connect(peer, 3, bytes =>
        {
            using var command = JsonDocument.Parse(bytes.AsMemory(CompiledPreviewProtocol.HeaderSize));
            var root = command.RootElement;
            var request = root.GetProperty("requestId").GetGuid();
            var path = root.TryGetProperty("path", out var pathValue) ? pathValue.GetString()! : "";
            var asset = Array.FindIndex(assets, item => item.Path == path);
            object response;
            switch (root.GetProperty("type").GetString())
            {
                case "asset_catalog":
                    var offset = root.GetProperty("offset").GetInt32();
                    pages.Add(offset);
                    response = new { type = "asset_result", operation = "catalog", requestId = request, folder = "",
                        total = assets.Length, offset, assets = assets.Skip(offset).Take(root.GetProperty("limit").GetInt32()) };
                    break;
                case "asset_details":
                    response = new { type = "asset_result", operation = "details", requestId = request, asset = assets[asset] };
                    break;
                // The engine has no picture of its materials here: they show the icon of their kind.
                case "asset_thumbnail" when assets[asset].AssetClass == "material":
                    response = new { type = "asset_result", operation = "thumbnail", requestId = request, error = "No thumbnail." };
                    break;
                default:
                    response = new { type = "asset_result", operation = "thumbnail", requestId = request, path, mime = "image/png",
                        imageBase64 = Convert.ToBase64String(pictures[asset % pictures.Length]), width = 256, height = 256 };
                    break;
            }
            Require(main.PreviewAssets.Receive(peer, JsonSerializer.SerializeToUtf8Bytes(response, JsonSerializerOptions.Web)), "Response rejected.");
            return Task.CompletedTask;
        });
        Require(main.PreviewTelemetry.Receive(peer, Encoding.UTF8.GetBytes(
            """{"type":"hello","version":1,"engine":"Unreal","role":"editor","capabilities":["assets"],"viewerName":"Resource list"}""")), "Handshake rejected.");
        var model = main.AssetBrowser.ViewModel;
        var view = new EngineAssetsWindow { DataContext = model };
        var window = new Window { Content = view, Width = 1180, Height = 720 };
        window.Show();
        try
        {
            Complete(model.SearchCommand.ExecuteAsync(null));
            Settle(window);
            var list = view.FindControl<ResourceListBox>("EngineAssetList")!;
            Require(model.Assets.Count < 300 && pages.Count < 6, $"The first screen asked the engine for {pages.Count} pages.");
            // The end of the list brings the next page, without a page button and without a jump.
            var before = model.Assets.Count;
            var top = model.Assets[0];
            list.ScrollIntoView(before - 1);
            PumpUntil(() => model.Assets.Count > before);
            Require(ReferenceEquals(model.Assets[0], top) || model.Assets[0].Path == top.Path, "More assets must come after the ones that are there.");

            // An order by a column is only true for all assets, so the rest comes at once; each page one time.
            model.List.SortBy(ResourceListColumn.Name);
            PumpUntil(() => model.Assets.Count == Many);
            Complete(model.MoreTask);
            Require(pages.Distinct().Count() == pages.Count(offset => offset > 0) + 1, "A page was read twice.");
            Require(model.Assets.Select(asset => asset.Name).SequenceEqual(assets.Select(asset => asset.Name).Order(StringComparer.CurrentCultureIgnoreCase)),
                "The assets are not in the order of their names.");
            Require(model.SelectedAsset is { } chosen && list.SelectedIndex >= 0 && model.Assets[list.SelectedIndex].Path == chosen.Path,
                $"The list lost its choice: the model has {model.SelectedAsset?.Path ?? "none"}, the list item {list.SelectedIndex}.");
            VerifyForms("Content", window, list, view.FindControl<ResourceListBar>("AssetListBar")!, model.List, output);
            PumpUntil(() => OnScreen(list).All(cell => ((EngineAsset)cell.DataContext!).AssetClass == "material" || HasPicture(cell)));
        }
        finally
        {
            window.Close();
            main.PreviewAssets.Disconnect(peer);
            main.PreviewTelemetry.Disconnect(peer);
            main.DisposeStorageFiles();
        }
    }

    // Buttons, slider, the number of controls and the time of a scroll through everything, in each form.
    private static void VerifyForms(string name, Window window, ResourceListBox list, ResourceListBar bar, ResourceListViewModel state, string? output)
    {
        foreach (var form in Enum.GetValues<ResourceListForm>())
        {
            var button = bar.FindControl<ToggleButton>(form + "Button")!;
            new ToggleButtonAutomationPeer(button).GetProvider<IToggleProvider>()!.Toggle();
            Settle(window);
            Require(state.Form == form && button.IsChecked == true &&
                    bar.GetVisualDescendants().OfType<ToggleButton>().Count(item => item.IsChecked == true) == 1,
                $"{name}: the button {form} must show this form and be the only one that is on.");
            Require(bar.FindControl<Slider>("SizeSlider")!.Value == state.Size, "The slider must follow the buttons.");

            list.ScrollIntoView(0);
            Settle(window);
            if (output is not null)
            {
                PumpUntil(() => OnScreen(list).All(cell => HasPicture(cell) || cell.DataContext is EngineAsset { AssetClass: "material" } or
                    WorkspaceResourceEntry { LocalKind: LocalResourceKind.Effect }));
                Save(window, Path.Combine(output, $"{name.ToLowerInvariant()}-{form.ToString().ToLowerInvariant()}.png"));
            }

            var scroll = list.GetVisualDescendants().OfType<ScrollViewer>().First();
            var most = 0;
            var times = new List<double>();
            const int steps = 200;
            for (var step = 0; step <= steps; step++)
            {
                var clock = Stopwatch.StartNew();
                scroll.Offset = new Vector(0, (scroll.Extent.Height - scroll.Viewport.Height) * step / steps);
                Dispatcher.UIThread.RunJobs();
                window.UpdateLayout();
                times.Add(clock.Elapsed.TotalMilliseconds);
                most = Math.Max(most, list.GetVisualDescendants().OfType<ResourceCell>().Count(cell => cell.IsEffectivelyVisible));
            }
            Require(list.ContainerFromIndex(list.ItemCount - 1) is not null, $"{name}/{form}: the end of the list must show the last item.");
            var panel = list.GetVisualDescendants().OfType<ResourceGridPanel>().Single();
            var fits = ((int)Math.Ceiling(scroll.Viewport.Height / panel.ItemHeight) + 2) * panel.Columns;
            Require(most <= fits, $"{name}/{form}: {most} cells were made where {fits} fit on the screen.");
            times.Sort();
            Console.WriteLine($"{name} {form}: {list.ItemCount} resources, {panel.Columns} columns, {most} cells; scroll step median " +
                $"{times[times.Count / 2]:0.0} ms, 95 % {times[times.Count * 95 / 100]:0.0} ms, longest {times[^1]:0.0} ms.");
        }
        // Dragging the slider through all sizes keeps the item that is in view.
        list.ScrollIntoView(2500);
        Settle(window);
        var place = list.GetVisualDescendants().OfType<ResourceGridPanel>().Single().FirstVisibleIndex;
        for (state.Size = 0; state.Size < ResourceListViewModel.MaximumSize; state.Size += 5) Settle(window);
        state.ShowCommand.Execute(ResourceListForm.Thumbnails);
        Settle(window);
        var after = list.GetVisualDescendants().OfType<ResourceGridPanel>().Single();
        Require(Math.Abs(after.FirstVisibleIndex - place) <= 12 * after.Columns, $"{name}: the size moved the list from item {place} to {after.FirstVisibleIndex}.");
    }

    private static void VerifyKeys(Window window, ResourceListBox list)
    {
        list.SelectedIndex = 0;
        list.ScrollIntoView(0);
        Settle(window);
        list.ContainerFromIndex(0)!.Focus();
        var columns = list.GetVisualDescendants().OfType<ResourceGridPanel>().Single().Columns;
        Require(columns > 1, "Thumbnails must stand side by side.");
        Press(Key.Right);
        Require(list.SelectedIndex == 1, $"Right went to {list.SelectedIndex}.");
        Press(Key.Down);
        Require(list.SelectedIndex == 1 + columns, $"Down must go to the row below, not to {list.SelectedIndex}.");
        Press(Key.End);
        Require(list.SelectedIndex == list.ItemCount - 1 && list.ContainerFromIndex(list.ItemCount - 1) is not null, "End must show the last item.");
        Press(Key.Home);
        Require(list.SelectedIndex == 0, "Home must go back to the first item.");

        void Press(Key key)
        {
            var target = (InputElement?)window.FocusManager?.GetFocusedElement() ?? list;
            target.RaiseEvent(new KeyEventArgs { RoutedEvent = InputElement.KeyDownEvent, Key = key, Source = target });
            Settle(window);
        }
    }

    private static ResourceCell[] OnScreen(ResourceListBox list) => list.GetVisualDescendants().OfType<ResourceCell>()
        .Where(cell => cell.IsEffectivelyVisible && cell.DataContext is not null &&
            cell.TranslatePoint(new Point(cell.Bounds.Width / 2, cell.Bounds.Height / 2), list) is { } middle && new Rect(list.Bounds.Size).Contains(middle)).ToArray();
    private static WorkspaceResourceEntry Entry(ResourceCell cell) => (WorkspaceResourceEntry)cell.DataContext!;
    private static bool HasPicture(ResourceCell cell) => cell.GetVisualDescendants().OfType<ResourceThumbnail>().Single().Source is not null;

    // A soft ball of one colour: enough to tell the pictures apart.
    private static byte[] Picture(int index)
    {
        const int side = 256;
        var colour = new Avalonia.Media.HsvColor(1, index * 47 % 360, .75, 1).ToRgb();
        var pixels = new byte[side * side * 4];
        for (var y = 0; y < side; y++)
            for (var x = 0; x < side; x++)
            {
                var dx = (x - side / 2.0) / (side / 2.0);
                var dy = (y - side / 2.0) / (side / 2.0);
                var light = Math.Pow(Math.Max(0, 1 - Math.Sqrt(dx * dx + dy * dy)), 1.2) * (.75 + .25 * Math.Sin((x * (index % 5) + y * (index % 3)) * .08));
                var at = (y * side + x) * 4;
                (pixels[at], pixels[at + 1], pixels[at + 2], pixels[at + 3]) =
                    ((byte)(colour.B * light), (byte)(colour.G * light), (byte)(colour.R * light), 255);
            }
        using var bitmap = new WriteableBitmap(new PixelSize(side, side), new Vector(96, 96), PixelFormat.Bgra8888, AlphaFormat.Premul);
        using (var target = bitmap.Lock()) System.Runtime.InteropServices.Marshal.Copy(pixels, 0, target.Address, pixels.Length);
        using var stream = new MemoryStream();
        bitmap.Save(stream, PngBitmapEncoderOptions.Default);
        return stream.ToArray();
    }

    private static void Save(Window window, string path)
    {
        using var bitmap = new RenderTargetBitmap(new PixelSize((int)window.Bounds.Width, (int)window.Bounds.Height));
        bitmap.Render(window);
        bitmap.Save(path, PngBitmapEncoderOptions.Default);
    }

    private static void Settle(Window window)
    {
        for (var pass = 0; pass < 3; pass++) { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); }
    }

    private static void Complete(Task task) { PumpUntil(() => task.IsCompleted); task.GetAwaiter().GetResult(); }
    private static void PumpUntil(Func<bool> done)
    {
        var deadline = DateTime.UtcNow.AddSeconds(60);
        while (!done() && DateTime.UtcNow < deadline) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
        Require(done(), "The resource list check timed out.");
    }
    private static void Require(bool value, string message) { if (!value) throw new InvalidOperationException(message); }
}
