using System.Numerics;
using System.Runtime.InteropServices;
using System.Text.Json;
using Windows.Graphics.Imaging;
using Windows.Storage;

namespace Atrium.Settings;

// Bundled, credited photographs. Only the default and current selection retain decoded pixels;
// switching does not accumulate a full-resolution cache. Decoding stays on the render worker.
internal sealed class Photo
{
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern bool SystemParametersInfoW(uint action, uint param, [Out] char[] value, uint winIni);

    // How far down the photo the crop sits when it is cropped top and bottom (0 top, 1 bottom).
    public const float FocusY = 0.62f;
    private const int MaxDimension = 1600;

    public static string? Path { get; } = SamplePath("flow");
    private static readonly Lazy<Photo> Flow = new(() => Load(Path), LazyThreadSafetyMode.ExecutionAndPublication);
    private static Lazy<Photo> _selected = Flow;

    public static string Selected { get; private set; } = "flow";
    // The file behind the selection, for the previews that show it as a XAML image.
    public static string? SelectedPath { get; private set; } = Path;
    public static int Generation => _generation;
    private static volatile int _generation;
    public static Photo Default => Flow.Value;
    public static Lazy<Photo> Capture() => _selected;

    public static bool Select(string which)
    {
        if (which == Selected) return false;
        string? path = which == "wallpaper" ? Wallpaper() : SamplePath(which);
        Selected = which;
        SelectedPath = path;
        _selected = which == "flow" ? Flow : new Lazy<Photo>(() => Load(path), LazyThreadSafetyMode.ExecutionAndPublication);
        _generation++;
        return true;
    }

    private readonly int _w, _h;
    private readonly byte[]? _bgra; // null: no picture, a flat grey

    private Photo(int w, int h, byte[]? bgra) { _w = w; _h = h; _bgra = bgra; }

    private static string? SamplePath(string name)
    {
        string asset = System.IO.Path.Combine(AppContext.BaseDirectory, "Assets", "Backgrounds", name + ".jpg");
        return File.Exists(asset) ? asset : null;
    }

    private static string? Wallpaper()
    {
        // What the desktop actually looks like comes first. A live wallpaper is drawn over Windows'
        // own picture, so the file Windows keeps is the layer underneath, not what is on screen.
        string? drawn = LiveWallpaperPreview();
        if (drawn != null) return drawn;

        char[] buffer = new char[520];
        if (SystemParametersInfoW(0x0073 /* SPI_GETDESKWALLPAPER */, (uint)buffer.Length, buffer, 0))
        {
            int end = Array.IndexOf(buffer, '\0');
            string path = new(buffer, 0, end < 0 ? buffer.Length : end);
            if (path.Length > 0 && File.Exists(path)) return path;
        }
        string transcoded = System.IO.Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "Microsoft", "Windows", "Themes", "TranscodedWallpaper");
        return File.Exists(transcoded) ? transcoded : null;
    }

    // Wallpaper Engine paints over the desktop, so what the user sees is its picture, not Windows'.
    // While it is running it records which project it is drawing, and every project ships the
    // preview it shows in its own browser — that still is the wallpaper. Nothing is read from it
    // when it is not running: then the desktop really is Windows' own picture.
    private static string? LiveWallpaperPreview()
    {
        string? install = WallpaperEngineDirectory();
        if (install == null) return null;
        string config = System.IO.Path.Combine(install, "config.json");
        if (!File.Exists(config)) return null;
        try
        {
            using var document = JsonDocument.Parse(File.ReadAllText(config));
            // The file is keyed by Windows user name (one entry starts with "?" and holds settings):
            // whichever entry carries a "general" object is the one to read.
            if (!TryUserSettings(document.RootElement, out var general)) return null;
            if (!general.TryGetProperty("wallpaperconfig", out var layout)) return null;
            if (!layout.TryGetProperty("selectedwallpapers", out var monitors)) return null;
            foreach (var monitor in monitors.EnumerateObject())
            {
                if (!monitor.Value.TryGetProperty("file", out var file)) continue;
                if (file.ValueKind != JsonValueKind.String) continue;
                string? package = file.GetString();
                if (string.IsNullOrEmpty(package)) continue;
                string? preview = ProjectPreview(package);
                if (preview != null) return preview;
            }
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException or InvalidOperationException or System.Security.SecurityException)
        {
            // A configuration that cannot be read only means the desktop picture is used instead.
        }
        return null;
    }

    private static bool TryUserSettings(JsonElement root, out JsonElement general)
    {
        general = default;
        if (root.ValueKind != JsonValueKind.Object) return false;
        foreach (var entry in root.EnumerateObject())
        {
            if (entry.Name.StartsWith('?') || entry.Value.ValueKind != JsonValueKind.Object) continue;
            if (!entry.Value.TryGetProperty("general", out general)) continue;
            return true;
        }
        return false;
    }

    // The wallpaper's folder, from the running instance: an install can sit anywhere on any drive,
    // and the process itself is the one thing that always knows where.
    private static string? WallpaperEngineDirectory()
    {
        foreach (string name in new[] { "wallpaper64", "wallpaper32" })
        {
            System.Diagnostics.Process[] running;
            try
            {
                running = System.Diagnostics.Process.GetProcessesByName(name);
            }
            catch (Exception error) when (error is InvalidOperationException or System.ComponentModel.Win32Exception)
            {
                continue;
            }
            try
            {
                foreach (var process in running)
                {
                    string? exe;
                    try
                    {
                        exe = process.MainModule?.FileName;
                    }
                    catch (Exception error) when (error is System.ComponentModel.Win32Exception or InvalidOperationException or NotSupportedException)
                    {
                        continue;
                    }
                    if (!string.IsNullOrEmpty(exe)) return System.IO.Path.GetDirectoryName(exe);
                }
            }
            finally
            {
                foreach (var process in running) process.Dispose();
            }
        }
        return null;
    }

    // A project's own preview: named in its project.json, else the file the workshop always ships.
    private static string? ProjectPreview(string packagePath)
    {
        string? folder = System.IO.Path.GetDirectoryName(packagePath);
        if (string.IsNullOrEmpty(folder)) return null;

        string manifest = System.IO.Path.Combine(folder, "project.json");
        if (File.Exists(manifest))
        {
            try
            {
                using var document = JsonDocument.Parse(File.ReadAllText(manifest));
                if (document.RootElement.TryGetProperty("preview", out var preview) &&
                    preview.ValueKind == JsonValueKind.String &&
                    preview.GetString() is string declared && declared.Length > 0)
                {
                    string named = System.IO.Path.Combine(folder, declared.Replace('/', '\\'));
                    if (File.Exists(named)) return named;
                }
            }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException)
            {
                // Falls through to the usual file names.
            }
        }
        foreach (string name in new[] { "preview.jpg", "preview.png", "preview.jpeg", "preview.webp" })
        {
            string candidate = System.IO.Path.Combine(folder, name);
            if (File.Exists(candidate)) return candidate;
        }
        return null;
    }

    private static Photo Load(string? path)
    {
        if (path == null) return new Photo(1, 1, null);
        try
        {
            var file = StorageFile.GetFileFromPathAsync(path).AsTask().GetAwaiter().GetResult();
            using var stream = file.OpenReadAsync().AsTask().GetAwaiter().GetResult();
            var decoder = BitmapDecoder.CreateAsync(stream).AsTask().GetAwaiter().GetResult();
            double k = Math.Min(1.0, (double)MaxDimension / Math.Max(decoder.OrientedPixelWidth, decoder.OrientedPixelHeight));
            // The transform scales the stored picture and turns it upright afterwards (EXIF).
            var t = new BitmapTransform
            {
                ScaledWidth = (uint)Math.Max(1, Math.Round(decoder.PixelWidth * k)),
                ScaledHeight = (uint)Math.Max(1, Math.Round(decoder.PixelHeight * k)),
                InterpolationMode = BitmapInterpolationMode.Fant,
            };
            bool turned = decoder.OrientedPixelWidth != decoder.PixelWidth;
            var data = decoder.GetPixelDataAsync(BitmapPixelFormat.Bgra8, BitmapAlphaMode.Ignore, t,
                ExifOrientationMode.RespectExifOrientation, ColorManagementMode.DoNotColorManage).AsTask().GetAwaiter().GetResult();
            return turned ? new Photo((int)t.ScaledHeight, (int)t.ScaledWidth, data.DetachPixelData())
                          : new Photo((int)t.ScaledWidth, (int)t.ScaledHeight, data.DetachPixelData());
        }
        catch (Exception e)
        {
            System.Diagnostics.Debug.WriteLine("specimen photo unreadable: " + e.Message);
            return new Photo(1, 1, null);
        }
    }

    // The photo covering an art of artW x artH DIP (cropped, never letterboxed), painted for a
    // pw x ph pixel viewport whose top-left is (x0, y0) DIP, at ppd pixels per DIP. BGRA8.
    // `focusY` is where the picture sits when the art is taller than it: 0.62 keeps the face of a
    // wallpaper in view, 1 the bottom edge - which is what a preview of the bar (a thing that
    // sits at the bottom of the screen) has to show.
    public void Paint(byte[] bgra, int pw, int ph, float artW, float artH, float x0, float y0, float ppd, float focusY = FocusY)
    {
        float s = MathF.Max(artW / _w, artH / _h); // DIP per photo pixel
        float ox = (artW - _w * s) * 0.5f, oy = (artH - _h * s) * focusY;
        Parallel.For(0, ph, GlassRenderer.Options, j =>
        {
            float v = (y0 + (j + 0.5f) / ppd - oy) / s;
            for (int i = 0; i < pw; i++)
            {
                float u = (x0 + (i + 0.5f) / ppd - ox) / s;
                var c = Sample(u, v);
                int o = (j * pw + i) * 4;
                bgra[o] = To8(c.Z); bgra[o + 1] = To8(c.Y); bgra[o + 2] = To8(c.X); bgra[o + 3] = 255;
            }
        });
    }

    private static byte To8(float v) => (byte)(Math.Clamp(v, 0f, 1f) * 255f + 0.5f);

    // Bilinear, clamped; (u, v) in photo pixels.
    private Vector3 Sample(float u, float v)
    {
        if (_bgra == null) return new Vector3(0.80f, 0.83f, 0.87f);
        u -= 0.5f; v -= 0.5f;
        float fu = MathF.Floor(u), fv = MathF.Floor(v), tu = u - fu, tv = v - fv;
        int x0 = Math.Clamp((int)fu, 0, _w - 1), y0 = Math.Clamp((int)fv, 0, _h - 1);
        int x1 = Math.Min(x0 + 1, _w - 1), y1 = Math.Min(y0 + 1, _h - 1);
        Vector3 a = Px(x0, y0), b = Px(x1, y0), c = Px(x0, y1), d = Px(x1, y1);
        a += (b - a) * tu;
        c += (d - c) * tu;
        return a + (c - a) * tv;
    }

    private Vector3 Px(int x, int y)
    {
        int i = (y * _w + x) * 4;
        return new Vector3(_bgra![i + 2], _bgra[i + 1], _bgra[i]) * (1f / 255f);
    }
}
