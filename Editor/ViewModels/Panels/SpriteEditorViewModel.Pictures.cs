using System.Globalization;
using System.Runtime.InteropServices;
using System.Text.RegularExpressions;
using Avalonia;
using Avalonia.Media.Imaging;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Settings;
using LiberaFx.Services.Sprite;

namespace LiberaFx.ViewModels.Panels;

/// <summary>What opening written pictures did with the track.</summary>
public enum PictureTrack
{
    /// <summary>One frame for each picture, in order.</summary>
    New,
    /// <summary>The same pictures were here already, as many as now: order and durations stayed.</summary>
    Kept,
    /// <summary>The same pictures were here with another number, or with an empty tile that is gone: the track is new.</summary>
    Changed
}

// #425: the sheet that the editor wrote itself. Its tiles are known, so nothing has to be found in the picture.
public sealed partial class SpriteEditorViewModel
{
    // The path of the texture that the cells were cut from: an engine's asset or the written file.
    private string _draftTexture = "";
    private bool _draftFromPictures;

    [GeneratedRegex(@"^(?<name>.+)_(?<columns>\d+)x(?<rows>\d+)$")]
    private static partial Regex SheetName();

    private static (string Name, int Columns, int Rows)? Sheet(string path)
    {
        var file = path[(path.LastIndexOfAny(['/', '\\']) + 1)..];
        var match = SheetName().Match(file.Split('.')[0]);
        return match.Success && int.TryParse(match.Groups["columns"].Value, out var columns) && int.TryParse(match.Groups["rows"].Value, out var rows) &&
            columns > 0 && rows > 0 ? (match.Groups["name"].Value, columns, rows) : null;
    }

    private static bool IsDark(SpriteAnimationCell cell) => string.Equals(cell.Name, PictureSequenceDescription.DarkCell, StringComparison.OrdinalIgnoreCase);

    /// <summary>The picture on show is this sheet, perhaps from before it was written again.</summary>
    public bool Shows(string descriptionFile) => _draftFromPictures && Sheet(_draftTexture) is { } draft &&
        string.Equals(Path.GetDirectoryName(_draftTexture), Path.GetDirectoryName(descriptionFile), StringComparison.OrdinalIgnoreCase) &&
        string.Equals(draft.Name + PictureSequenceDescription.FileSuffix, Path.GetFileName(descriptionFile), StringComparison.OrdinalIgnoreCase);

    /// <summary>What <see cref="OpenPictures"/> will do with the track; null: it holds something else, which goes away.</summary>
    public PictureTrack? TrackFor(string descriptionFile)
    {
        var description = PictureSequenceDescription.Read(File.ReadAllBytes(descriptionFile));
        if (Parts.All(part => part.Frames.Count == 0)) return PictureTrack.New;
        if (description.Files.Count != 1 || Sheet(description.Files[0]) is not { } sheet || Sheet(_draftTexture) is not { } draft ||
            !string.Equals(sheet.Name, draft.Name, StringComparison.OrdinalIgnoreCase)) return null;
        return Cells.Count(cell => !IsDark(cell)) == description.Frames && _draftTextureWidth > 0 && _draftTextureHeight > 0 ? PictureTrack.Kept : PictureTrack.Changed;
    }

    /// <summary>
    /// Shows a written sheet with its tiles as cells. The track holds them in order at the rate of the writing, or stays as it is
    /// when the same pictures were written again. Nothing of the effect changes before Apply.
    /// </summary>
    public PictureTrack OpenPictures(string descriptionFile)
    {
        var description = PictureSequenceDescription.Read(File.ReadAllBytes(descriptionFile));
        var animation = description.Animation();
        var file = Path.Combine(Path.GetDirectoryName(descriptionFile)!, description.Files.Single());
        var track = TrackFor(descriptionFile) ?? PictureTrack.New;
        var bitmap = new Bitmap(file);
        if (bitmap.PixelSize != new PixelSize(animation.TextureWidth, animation.TextureHeight))
        {
            bitmap.Dispose();
            throw new InvalidDataException("The sheet has another size than its description says.");
        }
        var old = Cells.Count(cell => !IsDark(cell));
        var kept = track == PictureTrack.Kept ? Moved(animation, Sheet(_draftTexture)!.Value) : null;
        if (track == PictureTrack.Kept && kept is null) track = PictureTrack.Changed;
        Playing = false;
        _thumbnailRequest?.Cancel();
        _localPreview = true;
        _loadedData = null;
        _draftTexture = file;
        _draftFromPictures = true;
        SetSourceSizeMismatch(false);
        SourceBitmap = bitmap;
        if (kept is null)
        {
            _loadedComposition = null;
            ClearParts();
            Cells.Clear();
            AddPart();
            ReplaceDraft(animation);
        }
        else
        {
            _draftTextureWidth = animation.TextureWidth;
            _draftTextureHeight = animation.TextureHeight;
            var selected = SelectedCell?.Id;
            Cells.Clear();
            foreach (var cell in kept) Cells.Add(cell);
            SelectedCell = Cells.FirstOrDefault(cell => cell.Id == selected) ?? Cells.FirstOrDefault();
        }
        GridWidth = description.Width.ToString(CultureInfo.InvariantCulture);
        GridHeight = description.Height.ToString(CultureInfo.InvariantCulture);
        var texture = SelectImported(file);
        CaptureContext();
        foreach (var property in new[] { nameof(TextureDimensions), nameof(TexturePixelWidth), nameof(TexturePixelHeight), nameof(HasSpriteData),
                     nameof(IsComposition), nameof(TotalFrames), nameof(CanApply) }) OnPropertyChanged(property);
        RefreshPreview();
        var text = LocalizationService.Shared;
        Status = string.Join(' ', track switch
        {
            PictureTrack.Kept => text.Get("Sprite.Pictures.Kept", description.Frames),
            PictureTrack.Changed when old == description.Frames => text.Get("Sprite.Pictures.NoEmptyTile"),
            PictureTrack.Changed => text.Get("Sprite.Pictures.Changed", old, description.Frames),
            _ => text.Get("Sprite.Pictures.New", description.Frames)
        }, texture is null ? text.Get("Sprite.Pictures.Import") : text.Get("Sprite.Pictures.Texture", texture));
        return track;
    }

    // The cells keep their ids, so that the frames find them. A cell that was a whole tile is the whole new tile.
    private List<SpriteAnimationCell>? Moved(SpriteAnimationData animation, (string Name, int Columns, int Rows) from)
    {
        var tiles = animation.Cells.Where(cell => !IsDark(cell)).ToArray();
        int width = _draftTextureWidth / from.Columns, height = _draftTextureHeight / from.Rows;
        var moved = new List<SpriteAnimationCell>();
        foreach (var cell in Cells)
        {
            var index = cell.X / Math.Max(1, width) + cell.Y / Math.Max(1, height) * from.Columns;
            var tile = IsDark(cell) || index >= tiles.Length ? animation.Cells.FirstOrDefault(IsDark) : tiles[index];
            if (tile is null) return null;
            int left = cell.X % width, top = cell.Y % height;
            var whole = left <= 1 && top <= 1 && cell.Width >= width - 2 && cell.Height >= height - 2;
            // A cell that the user made smaller stays the same part of its tile.
            double Scale(int value, int now, int before) => (double)value * now / before;
            moved.Add(whole ? cell with { X = tile.X, Y = tile.Y, Width = tile.Width, Height = tile.Height } : cell with
            {
                X = Math.Min(tile.X + (int)Scale(left, tile.Width, width), tile.X + tile.Width - 1),
                Y = Math.Min(tile.Y + (int)Scale(top, tile.Height, height), tile.Y + tile.Height - 1),
                Width = Math.Clamp((int)Scale(cell.Width, tile.Width, width), 1, tile.Width - Math.Min((int)Scale(left, tile.Width, width), tile.Width - 1)),
                Height = Math.Clamp((int)Scale(cell.Height, tile.Height, height), 1, tile.Height - Math.Min((int)Scale(top, tile.Height, height), tile.Height - 1))
            });
        }
        if (!moved.Any(IsDark) && animation.Cells.FirstOrDefault(IsDark) is { } dark && moved.Count < PictureSequenceSettings.MaximumSheetFrames) moved.Add(dark);
        return moved;
    }

    // The engine told the path when it imported the picture (#450), or the place in its project tells it. Null: the user chooses the texture.
    private string? SelectImported(string file)
    {
        Catalog.RefreshPeers();
        if (_main.PreviewAssets.Imported(file) is { } imported)
            return SelectInitialAsset(imported.Peer, new(imported.Path, Path.GetFileNameWithoutExtension(file), "texture", imported.Engine)) ? imported.Path : null;
        if (EngineProjectFile.AssetPath(file) is not { } asset) return null;
        bool Fits(Guid peer) => _main.PreviewAssets.EngineOf(peer) == asset.Engine;
        var peer = Catalog.SelectedPeer is { } chosen && Fits(chosen.ClientId) ? chosen : Catalog.Peers.FirstOrDefault(item => Fits(item.ClientId));
        return peer is not null && SelectInitialAsset(peer.ClientId, new(asset.Path, Path.GetFileNameWithoutExtension(file), "texture", asset.Engine)) ? asset.Path : null;
    }

    /// <summary>A frame after the selected one that shows nothing: the cell of an empty place in the sheet.</summary>
    public bool AddDarkFrame()
    {
        if (DarkCell() is not { } dark)
        {
            Status = LocalizationService.Shared.Get(SourceBitmap is null ? "Sprite.OpenSourceBeforeDrawing" : "Sprite.NoEmptyCell");
            return false;
        }
        var selected = SelectedCell;
        if (!Cells.Contains(dark)) Cells.Add(dark);
        SelectedCell = dark;
        InsertFrame();
        SelectedCell = selected ?? SelectedCell;
        return true;
    }

    private SpriteAnimationCell? DarkCell()
    {
        if (SourceBitmap is not { } bitmap || _sourceSizeMismatch) return Cells.FirstOrDefault(IsDark);
        bool Clear(SpriteAnimationCell cell) => IsClear(bitmap, new(cell.X, cell.Y, cell.Width, cell.Height));
        if (Cells.FirstOrDefault(cell => IsDark(cell) && Clear(cell)) is { } known) return known;
        if (Cells.FirstOrDefault(Clear) is { } empty) return empty;
        if (Cells.Count >= 512 || !TryGridSize(out var width, out var height)) return null;
        // From the last tile back: a sheet that is not full has its empty tiles there.
        for (var y = (bitmap.PixelSize.Height / height - 1) * height; y >= 0; y -= height)
            for (var x = (bitmap.PixelSize.Width / width - 1) * width; x >= 0; x -= width)
                if (IsClear(bitmap, new(x, y, width, height)))
                {
                    var name = PictureSequenceDescription.DarkCell;
                    for (var number = 2; Cells.Any(cell => string.Equals(cell.Name.Trim(), name, StringComparison.OrdinalIgnoreCase)); number++)
                        name = $"{PictureSequenceDescription.DarkCell} {number}";
                    return new(Guid.NewGuid(), name, x, y, width, height);
                }
        return null;
    }

    private static bool IsClear(Bitmap bitmap, PixelRect area)
    {
        if (area.X < 0 || area.Y < 0 || area.Right > bitmap.PixelSize.Width || area.Bottom > bitmap.PixelSize.Height) return false;
        var row = new byte[area.Width * 4];
        var memory = GCHandle.Alloc(row, GCHandleType.Pinned);
        try
        {
            for (var y = area.Y; y < area.Bottom; y++)
            {
                bitmap.CopyPixels(new PixelRect(area.X, y, area.Width, 1), memory.AddrOfPinnedObject(), row.Length, row.Length);
                // The alpha is the last byte in every format that a picture is decoded to.
                for (var index = 3; index < row.Length; index += 4) if (row[index] != 0) return false;
            }
            return true;
        }
        finally { memory.Free(); }
    }
}
