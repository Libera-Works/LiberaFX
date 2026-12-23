using System.IO.Compression;
using System.Net;
using System.Security.Cryptography;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.Views.Windows;

/// <summary>
/// #327: the compiler for shader functions, which the user gets through the editor. The publisher's file is a local zip here, with the same library
/// (a package of the test project only), and the requests are answered in this process: no test reaches the network.
/// </summary>
internal static class ShaderCheckCompilerTests
{
    private const string LibraryEntry = @"bin\x64\dxcompiler.dll"; // as in the publisher's zip

    /// <summary>The publisher's file as the program expects it, until this is disposed; the compiler is not installed before and after.</summary>
    public sealed class StandIn : IDisposable
    {
        private readonly ShaderCheckCompilerFile _file = ShaderCheckCompiler.File;
        private readonly Func<HttpMessageHandler> _handler = ShaderCheckCompilerDownload.Handler;
        private readonly string? _data = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");

        public StandIn(string root)
        {
            // Never the compiler of the person who runs the tests. A program that the test starts looks in the same folder.
            Environment.SetEnvironmentVariable("LIBERAFX_DATA_ROOT", Directory.CreateDirectory(Path.Combine(root, "shader-compiler-data")).FullName);
            Library = File.ReadAllBytes(Path.Combine(AppContext.BaseDirectory, "ShaderCheckTest", ShaderCheckCompiler.LibraryName));
            Require(Hash(Library) == _file.LibraryHash && Library.Length == _file.LibrarySize, "The package of the test project has the library of the publisher's release");
            Zip = Make();
            Expect(Zip);
        }

        public byte[] Library { get; }
        public byte[] Zip { get; }

        // As the publisher's: also files that are not for this computer, and here one whose name leaves the folder.
        public byte[] Make(byte[]? library = null, bool twice = false, string[]? texts = null)
        {
            using var made = new MemoryStream();
            using (var zip = new ZipArchive(made, ZipArchiveMode.Create, true))
            {
                void Add(string name, byte[] data)
                {
                    using var entry = zip.CreateEntry(name, CompressionLevel.Fastest).Open();
                    entry.Write(data);
                }
                Add("../outside.txt", [1]);
                Add(@"..\outside.txt", [1]);
                Add(@"bin\arm64\dxcompiler.dll", [2]);
                Add(@"x\LICENSE-MS.txt", [3]);
                Add(LibraryEntry, library ?? Library);
                if (twice) Add(LibraryEntry, [4]);
                foreach (var text in texts ?? ShaderCheckCompiler.Texts) Add(text, System.Text.Encoding.UTF8.GetBytes(text));
            }
            return made.ToArray();
        }

        public void Expect(byte[] zip) => ShaderCheckCompiler.File = _file with { Size = zip.Length, Hash = Hash(zip) };
        public void Install() => ShaderCheckCompiler.Install(new MemoryStream(Zip));

        public void Dispose()
        {
            ShaderCheckCompiler.Remove();
            ShaderCheckCompiler.File = _file;
            ShaderCheckCompilerDownload.Handler = _handler;
            Environment.SetEnvironmentVariable("LIBERAFX_DATA_ROOT", _data);
        }
    }

    private sealed class Server(Func<HttpResponseMessage> answer) : HttpMessageHandler
    {
        public List<string> Requests { get; } = [];
        protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancel)
        {
            Requests.Add($"{request.Method} {request.RequestUri} {string.Join(" ", request.Headers.Select(item => $"{item.Key}: {string.Join(",", item.Value)}"))} {request.Content}".TrimEnd());
            return Task.FromResult(answer());
        }
    }

    /// <summary>What is refused leaves nothing behind, and only the expected library is loaded.</summary>
    public static void Store(StandIn file)
    {
        string[] Kept() => Directory.Exists(Path.Combine(ShaderCheckCompiler.Folder, "..")) ? Directory.GetFileSystemEntries(Path.GetFullPath(Path.Combine(ShaderCheckCompiler.Folder, ".."))) : [];
        void Refused(string what, byte[] zip, bool expected)
        {
            if (expected) file.Expect(zip);
            try { ShaderCheckCompiler.Install(new MemoryStream(zip)); }
            catch (InvalidDataException) { Require(Kept().Length == 0 && !ProjectShaderCheck.IsAvailable, what + ": nothing is kept"); file.Expect(file.Zip); return; }
            throw new InvalidOperationException(what + ": must be refused.");
        }
        var changed = file.Zip.ToArray();
        changed[^1] ^= 1;
        Refused("another file of the same size", changed, false);
        Refused("a longer file", [.. file.Zip, 0], false);
        var library = file.Library.ToArray();
        library[1000] ^= 1;
        Refused("another library", file.Make(library), true);
        Refused("the library twice", file.Make(twice: true), true);
        Refused("a licence text is missing", file.Make(texts: ShaderCheckCompiler.Texts[1..]), true);

        // A program was ended while it unpacked: half a library in a folder of its own.
        var half = Directory.CreateDirectory(Path.Combine(ShaderCheckCompiler.Folder, "..", "ended.new")).FullName;
        File.WriteAllBytes(Path.Combine(half, ShaderCheckCompiler.LibraryName), file.Library[..1000]);
        Directory.SetCreationTimeUtc(half, DateTime.UtcNow.AddHours(-2));
        Require(!ShaderCheckCompiler.IsInstalled && !ProjectShaderCheck.IsAvailable, "Half a compiler is none");
        file.Install();
        Require(ProjectShaderCheck.IsAvailable, "The compiler is there, and what the ended program left is gone");
        Require(Directory.GetFileSystemEntries(ShaderCheckCompiler.Folder).Select(Path.GetFileName).Order(StringComparer.Ordinal)
            .SequenceEqual(ShaderCheckCompiler.Texts.Append(ShaderCheckCompiler.LibraryName).Order(StringComparer.Ordinal)) && Kept().Length == 1, "The four named files, and nothing else");
        file.Install();
        Require(ProjectShaderCheck.IsAvailable, "Again, over the one that was in use");
        ShaderCheckCompiler.Remove();
        Require(Kept().Length == 0 && !ProjectShaderCheck.IsAvailable, "Removed");
        file.Install();
        var path = Path.Combine(ShaderCheckCompiler.Folder, ShaderCheckCompiler.LibraryName);
        File.WriteAllBytes(path, library);
        Require(!ProjectShaderCheck.IsAvailable, "A library that somebody changed is not loaded");
        ShaderCheckCompiler.Remove();
    }

    /// <summary>The settings page with a pack whose function has a mistake: no compiler, the question, a download that fails, one that works, and removing it.</summary>
    public static void Page(SettingsWindow page, string root, Func<string, object?[], string> text, Action<Func<bool>> waitFor, string mistake)
    {
        T? Named<T>(Visual view, string name) where T : Control => view.GetVisualDescendants().OfType<T>().SingleOrDefault(item => item.Name == name);
        string State() => Named<TextBlock>(page, "ShaderCompilerState")?.Text ?? "";
        bool Mistake() => page.GetVisualDescendants().OfType<TextBlock>().Any(item => item.Text?.StartsWith(mistake, StringComparison.Ordinal) == true);
        void Press(Visual view, string name) { Named<Button>(view, name)!.RaiseEvent(new RoutedEventArgs(Button.ClickEvent)); Dispatcher.UIThread.RunJobs(); }
        if (!ShaderCheckCompiler.IsSupported)
        {
            Require(State() == text("NodePacks.Compiler.NotSupported", []) && Named<Button>(page, "ShaderCompilerGet") is null && !Mistake(), "Not for this computer, so nothing is offered: " + State());
            TestEnvironment.Skip("os:windows", "getting the compiler for shader functions: it is for Windows only.");
            return;
        }
        using var file = new StandIn(root);
        var server = new Server(() => new(HttpStatusCode.NotFound));
        ShaderCheckCompilerDownload.Handler = () => server;
        ShaderCheckCompilerWindow Open()
        {
            Press(page, "ShaderCompilerGet");
            waitFor(() => page.OwnedWindows.Count == 1);
            return (ShaderCheckCompilerWindow)page.OwnedWindows.Single();
        }
        string Message(ShaderCheckCompilerWindow window)
        {
            waitFor(() => Named<TextBlock>(window, "ShaderCompilerMessage") is { IsVisible: true });
            return Named<TextBlock>(window, "ShaderCompilerMessage")!.Text!;
        }

        Require(State() == text("NodePacks.Compiler.Missing", []) && !Mistake(), "The page says that nothing is checked: " + State());
        var question = Open();
        var said = string.Join("\n", question.GetVisualDescendants().OfType<TextBlock>().Select(item => item.Text));
        foreach (var part in new[] { ShaderCheckCompiler.File.Address.ToString(), ShaderCheckCompiler.Folder, "Microsoft", "LICENSE-LLVM.txt", "LICENSE-MS.txt", "LICENSE-MIT.txt" })
            Require(said.Contains(part, StringComparison.Ordinal), $"The question has not '{part}': {said}");
        Press(question, "ShaderCompilerCancel");
        waitFor(() => page.OwnedWindows.Count == 0);
        Require(server.Requests.Count == 0 && !ShaderCheckCompiler.IsInstalled, "Without the click nothing is asked for");

        question = Open();
        Press(question, "ShaderCompilerDownload");
        var failed = Message(question);
        Require(failed.Contains("404", StringComparison.Ordinal) && failed.Contains(ShaderCheckCompiler.File.Address.ToString(), StringComparison.Ordinal), "It did not work, and where the file is: " + failed);
        Require(server.Requests is [var asked] && asked == $"GET {ShaderCheckCompiler.File.Address} User-Agent: LiberaFx/1.0", "The request says nothing else: " + string.Join(" | ", server.Requests));
        var other = file.Zip.ToArray();
        other[^1] ^= 1;
        var bytes = other;
        ShaderCheckCompilerDownload.Handler = () => new Server(() => new(HttpStatusCode.OK) { Content = new ByteArrayContent(bytes) });
        Named<TextBlock>(question, "ShaderCompilerMessage")!.Text = "";
        Press(question, "ShaderCompilerDownload");
        waitFor(() => Named<TextBlock>(question, "ShaderCompilerMessage")!.Text!.Length > 0);
        Require(Message(question) == text("NodePacks.Compiler.Wrong", []) && Directory.GetFileSystemEntries(Path.Combine(ShaderCheckCompiler.Folder, "..")).Length == 0, "Another file is not used and not kept: " + Message(question));
        bytes = file.Zip;
        Press(question, "ShaderCompilerDownload");
        waitFor(() => page.OwnedWindows.Count == 0);
        Dispatcher.UIThread.RunJobs();
        Require(ShaderCheckCompiler.IsInstalled && State().Contains(ShaderCheckCompiler.Version, StringComparison.Ordinal) && Mistake(), "Checked at once, and the page tells the mistake: " + State());

        Press(page, "ShaderCompilerRemove");
        Require(!ShaderCheckCompiler.IsInstalled && State() == text("NodePacks.Compiler.Missing", []) && !Mistake(), "Removed: " + State());
        var local = Path.Combine(root, "brought.zip");
        File.WriteAllBytes(local, file.Zip);
        question = Open();
        _ = question.UseFileAsync(local);
        waitFor(() => page.OwnedWindows.Count == 0);
        Dispatcher.UIThread.RunJobs();
        Require(ShaderCheckCompiler.IsInstalled && Mistake() && File.Exists(local), "A file that the user brought works too, and stays: " + State());
        Press(page, "ShaderCompilerRemove");
    }

    /// <summary>Pictures with the publisher's real address and sizes: the page without the compiler, the question, and the page with it.</summary>
    public static void Pictures(SettingsWindow page, string root, string folder, string language, Action<Func<bool>> waitFor)
    {
        if (!ShaderCheckCompiler.IsSupported) return;
        void Save(Window window, string name)
        {
            window.UpdateLayout();
            Dispatcher.UIThread.RunJobs();
            using var bitmap = new RenderTargetBitmap(new PixelSize((int)window.Bounds.Width, (int)window.Bounds.Height));
            bitmap.Render(window);
            bitmap.Save(Path.Combine(folder, $"{name}-{language}.png"), PngBitmapEncoderOptions.Default);
        }
        Control Card(string name) => page.GetVisualDescendants().OfType<Control>().Single(item => item.Name == name);
        var real = ShaderCheckCompiler.File;
        using var file = new StandIn(root);
        ShaderCheckCompiler.File = real;
        Card("ShaderCompilerGet").BringIntoView();
        Save(page, "shader-compiler-missing");
        Card("ShaderCompilerGet").RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        waitFor(() => page.OwnedWindows.Count == 1);
        var question = page.OwnedWindows.Single();
        Save(question, "shader-compiler-question");
        file.Expect(file.Zip);
        file.Install();
        question.Close();
        waitFor(() => page.OwnedWindows.Count == 0);
        Dispatcher.UIThread.RunJobs();
        Card("ShaderCompilerRemove").BringIntoView();
        Save(page, "shader-compiler-here");
    }

    private static string Hash(byte[] data) => Convert.ToHexStringLower(SHA256.HashData(data));

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
