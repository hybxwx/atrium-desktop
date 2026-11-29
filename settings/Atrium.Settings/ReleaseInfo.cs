using System.Net;
using System.Net.Http.Headers;
using System.Text.Json;

namespace Atrium.Settings;

// The public latest-release endpoint excludes drafts and prereleases.
internal sealed record ReleaseInfo(Version Version, string Tag, Uri Page, Uri? Download, string? Digest = null)
{
    internal static readonly HttpClient Http = new()
    {
        Timeout = TimeSpan.FromSeconds(15),
        DefaultRequestHeaders =
        {
            UserAgent = { new ProductInfoHeaderValue("Atrium-Desktop", "1.0") },
            Accept = { new MediaTypeWithQualityHeaderValue("application/vnd.github+json") },
        },
    };

    // [CUSTOM] Two repositories are kept as update sources. The caller picks by the user's
    // setting; the fork (this edition) is the default.
    public const string ForkRepo = "3254319230-blip/atrium-desktop";
    public const string UpstreamRepo = "wynter-yaxley/atrium-desktop";
    public static string PageFor(string source) =>
        "https://github.com/" + (source == "upstream" ? UpstreamRepo : ForkRepo) + "/releases/latest";

    public static async Task<ReleaseInfo?> FetchLatestAsync(CancellationToken cancel, string source = "fork")
    {
        string repo = source == "upstream" ? UpstreamRepo : ForkRepo;
        using var response = await Http.GetAsync($"https://api.github.com/repos/{repo}/releases/latest", cancel);
        if (response.StatusCode == HttpStatusCode.NotFound) return null;
        response.EnsureSuccessStatusCode();
        using var stream = await response.Content.ReadAsStreamAsync(cancel);
        using var json = await JsonDocument.ParseAsync(stream, cancellationToken: cancel);
        return FromJson(json.RootElement);
    }

    internal static ReleaseInfo FromJson(JsonElement release)
    {
        string tag = release.GetProperty("tag_name").GetString()!;
        string number = tag.TrimStart('v', 'V').Split('+')[0];
        if (!Version.TryParse(number, out var version)) throw new JsonException("Invalid release version.");
        // Assembly versions have four components; v1.0.0 must equal 1.0.0.0.
        version = new Version(version.Major, version.Minor, Math.Max(0, version.Build), Math.Max(0, version.Revision));
        Uri? download = null;
        string? digest = null;
        foreach (var asset in release.GetProperty("assets").EnumerateArray())
        {
            if (asset.GetProperty("name").GetString() == $"Atrium-{number}-win-x64.zip")
            {
                download = new Uri(asset.GetProperty("browser_download_url").GetString()!);
                digest = asset.TryGetProperty("digest", out var hash) ? hash.GetString() : null;
                break;
            }
        }

        return new ReleaseInfo(version, tag, new Uri(release.GetProperty("html_url").GetString()!), download, digest);
    }
}
