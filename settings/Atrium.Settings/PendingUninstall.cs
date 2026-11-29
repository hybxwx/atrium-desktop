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

    /// <summary>Ask the uninstaller page to open on `target`. The core writes the same file when
    /// an app is dropped on the dock's bin; the tool page uses this for its game list.</summary>
    internal static void Write(string target)
    {
        try
        {
            File.WriteAllText(RequestPath, target, new UTF8Encoding(false));
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or ArgumentException)
        {
            // The page still opens; it just has no preselected program.
        }
    }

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
