using System.Text;

namespace Atrium.Settings;

/// <summary>
/// A request from the dock's bin: an app was dragged onto it, and the core wrote the target
/// down before opening this page. The file is read once and then removed, so a request is
/// never carried out twice.
/// </summary>
internal static class PendingUninstall
{
    private static string RequestPath => Path.Combine(CoreClient.DataDirectory, "uninstall-request.txt");

    /// <summary>The file's target, or null when there is no request (or it was already handled).</summary>
    internal static string? Take()
    {
        string path = RequestPath;
        try
        {
            if (!File.Exists(path)) return null;
            string text = File.ReadAllText(path, Encoding.UTF8).Trim();
            File.Delete(path);
            return text.Length > 0 ? text : null;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or ArgumentException)
        {
            return null;
        }
    }
}
