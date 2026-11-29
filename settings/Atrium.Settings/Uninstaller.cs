using System.ComponentModel;
using System.Diagnostics;
using System.Globalization;
using System.Security.Principal;
using System.Text;
using Microsoft.Win32;

namespace Atrium.Settings;

/// <summary>One program Windows knows how to remove, read from the registry's Uninstall keys.</summary>
public sealed class InstalledProgram
{
    public string Name { get; init; } = "";
    public string Version { get; init; } = "";
    public string Publisher { get; init; } = "";
    public string InstallLocation { get; init; } = "";
    public string UninstallString { get; init; } = "";
    public string QuietUninstallString { get; init; } = "";
    public string RegistryPath { get; init; } = "";
    public long SizeBytes { get; init; }
    public string Architecture { get; init; } = "";

    public string Meta
    {
        get
        {
            var parts = new List<string>();
            if (Version.Length > 0) parts.Add(Version);
            if (Publisher.Length > 0) parts.Add(Publisher);
            if (Architecture.Length > 0) parts.Add(Architecture);
            if (SizeBytes > 0) parts.Add(FormatSize(SizeBytes));
            return string.Join(" · ", parts);
        }
    }

    internal static string FormatSize(long bytes) => bytes switch
    {
        >= 1L << 30 => (bytes / (double)(1L << 30)).ToString("0.0", CultureInfo.CurrentCulture) + " GB",
        >= 1L << 20 => (bytes / (double)(1L << 20)).ToString("0", CultureInfo.CurrentCulture) + " MB",
        >= 1L << 10 => (bytes / (double)(1L << 10)).ToString("0", CultureInfo.CurrentCulture) + " KB",
        _ => bytes.ToString(CultureInfo.CurrentCulture) + " B",
    };
}

/// <summary>The program list, from the three places Windows keeps an uninstall entry.</summary>
internal static class InstalledPrograms
{
    private const string UninstallRoot = @"SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall";

    public static List<InstalledProgram> All()
    {
        var found = new List<InstalledProgram>();
        Collect(found, RegistryHive.LocalMachine, RegistryView.Registry64, "64-bit");
        Collect(found, RegistryHive.LocalMachine, RegistryView.Registry32, "32-bit");
        Collect(found, RegistryHive.CurrentUser, RegistryView.Default, "this user");

        // The same program often appears in more than one place (per-machine and per-user).
        var unique = new List<InstalledProgram>();
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var program in found)
        {
            string key = program.Name + "\u0001" + program.Version + "\u0001" + program.InstallLocation;
            if (seen.Add(key)) unique.Add(program);
        }
        unique.Sort((a, b) => string.Compare(a.Name, b.Name, StringComparison.CurrentCultureIgnoreCase));
        return unique;
    }

    private static void Collect(List<InstalledProgram> into, RegistryHive hive, RegistryView view, string architecture)
    {
        try
        {
            using var baseKey = RegistryKey.OpenBaseKey(hive, view);
            using var root = baseKey.OpenSubKey(UninstallRoot);
            if (root == null) return;

            foreach (string name in root.GetSubKeyNames())
            {
                using var key = root.OpenSubKey(name);
                if (key == null) continue;
                string display = ReadString(key, "DisplayName");
                if (!Listable(display, key)) continue;

                long size = 0;
                if (key.GetValue("EstimatedSize") is int kilobytes) size = kilobytes * 1024L;

                into.Add(new InstalledProgram
                {
                    Name = display,
                    Version = ReadString(key, "DisplayVersion"),
                    Publisher = ReadString(key, "Publisher"),
                    InstallLocation = ReadString(key, "InstallLocation").Trim('"', ' '),
                    UninstallString = ReadString(key, "UninstallString"),
                    QuietUninstallString = ReadString(key, "QuietUninstallString"),
                    RegistryPath = UninstallKeyPath(hive, view, name),
                    SizeBytes = size,
                    Architecture = architecture,
                });
            }
        }
        catch (Exception error) when (error is UnauthorizedAccessException or System.Security.SecurityException or IOException)
        {
            // A key that cannot be read is left out; the rest of the list still comes through.
        }
    }

    // The 32-bit view is a view, not a path: a key read through it has to be named with
    // WOW6432Node in it to be found again later by anything that opens it by name.
    private static string UninstallKeyPath(RegistryHive hive, RegistryView view, string subKey)
    {
        if (hive == RegistryHive.CurrentUser)
            return @"HKEY_CURRENT_USER\" + UninstallRoot + @"\" + subKey;
        string root = view == RegistryView.Registry32
            ? @"HKEY_LOCAL_MACHINE\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\"
            : @"HKEY_LOCAL_MACHINE\" + UninstallRoot + @"\";
        return root + subKey;
    }

    /// <summary>Whether Windows still lists the program — which decides whether anything here is left over.</summary>
    public static bool IsStillInstalled(InstalledProgram program)
    {
        if (program.RegistryPath.Length == 0) return false;
        int cut = program.RegistryPath.IndexOf('\\');
        if (cut <= 0) return false;
        RegistryHive? hive = program.RegistryPath[..cut] switch
        {
            "HKEY_CURRENT_USER" => RegistryHive.CurrentUser,
            "HKEY_LOCAL_MACHINE" => RegistryHive.LocalMachine,
            _ => null,
        };
        if (hive == null) return false;
        try
        {
            using var baseKey = RegistryKey.OpenBaseKey(hive.Value, RegistryView.Default);
            using var key = baseKey.OpenSubKey(program.RegistryPath[(cut + 1)..]);
            return key != null;
        }
        catch (Exception error) when (error is UnauthorizedAccessException or System.Security.SecurityException or IOException)
        {
            return false;
        }
    }

    // The Uninstall keys also hold Windows' own updates and runtimes, which have no window and no
    // business being offered as something to remove.
    private static bool Listable(string display, RegistryKey key)
    {
        if (string.IsNullOrWhiteSpace(display)) return false;
        if (key.GetValue("SystemComponent") is int component && component == 1) return false;
        if (key.GetValue("ParentKeyName") != null) return false;
        if (key.GetValue("NoRemove") is int noRemove && noRemove == 1) return false;

        string release = ReadString(key, "ReleaseType");
        if (release.Contains("Update", StringComparison.OrdinalIgnoreCase) ||
            release.Contains("Hotfix", StringComparison.OrdinalIgnoreCase))
        {
            return false;
        }

        if (display.StartsWith("KB", StringComparison.OrdinalIgnoreCase) && display.Length > 2 &&
            char.IsAsciiDigit(display[2]))
        {
            return false;
        }
        if (display.StartsWith("Update for ", StringComparison.OrdinalIgnoreCase)) return false;
        if (display.StartsWith("Security Update for ", StringComparison.OrdinalIgnoreCase)) return false;

        // Without either command there is nothing here to run.
        return ReadString(key, "UninstallString").Length > 0 || ReadString(key, "QuietUninstallString").Length > 0;
    }

    private static string ReadString(RegistryKey key, string name) => key.GetValue(name) as string ?? "";
}

/// <summary>How sure the scan is that something really belongs to the program.</summary>
public enum LeftoverRisk
{
    Low,
    Medium,
}

/// <summary>One candidate to clean up, and why it was picked.</summary>
public sealed class LeftoverItem
{
    public string Kind { get; init; } = ""; // folder | registry | shortcut
    public string Path { get; init; } = "";
    public string Reason { get; init; } = "";
    public long SizeBytes { get; init; }
    public LeftoverRisk Risk { get; init; }
    public bool Selected { get; set; } = true;

    public bool IsRegistry => Kind == "registry";

    public string Detail
    {
        get
        {
            string size = SizeBytes > 0 ? " · " + InstalledProgram.FormatSize(SizeBytes) : "";
            string unsure = Risk == LeftoverRisk.Medium ? " · " + Loc.T("check this one") : "";
            return Reason + size + unsure;
        }
    }
}

/// <summary>What a scan found, and whether the program is still on the machine at all.</summary>
public sealed class ScanResult
{
    /// <summary>True while Windows still lists the program: nothing found is left over yet.</summary>
    public bool StillInstalled { get; init; }

    public List<LeftoverItem> Items { get; init; } = [];
}

/// <summary>
/// What an uninstall can leave behind. Two rules keep the guesswork honest: a folder is only
/// offered when it is the recorded install folder or carries the program's own name, and a
/// shortcut is only offered when it points into the install folder or carries that name. Nothing
/// is offered because it merely looks similar.
/// </summary>
internal static class LeftoverFinder
{
    public static ScanResult Scan(InstalledProgram program)
    {
        var items = new List<LeftoverItem>();
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

        // While the program is still listed, everything found is what it is using right now, not
        // what it left behind — so nothing is ticked and the page says why.
        bool stillInstalled = InstalledPrograms.IsStillInstalled(program);
        bool tick = !stillInstalled;

        string install = program.InstallLocation;
        if (install.Length > 0 && !Directory.Exists(install)) install = "";
        string leaf = install.Length > 0 ? LeafOf(install) : "";
        if (leaf.Length < 2) leaf = CoreName(program.Name);

        // 1. The folder the registry said it was installed to: as certain as it gets.
        if (install.Length > 0 && !SamePath(install, CoreClient.DataDirectory) && !IsSharedName(install))
            AddFolder(items, seen, install, Loc.T("The folder the program was installed to."), LeftoverRisk.Low, tick);

        // 2. Folders carrying the program's own name under the usual places.
        foreach (string root in FolderRoots())
        {
            foreach (string candidate in NameCandidates(program, leaf))
            {
                string path = Path.Combine(root, candidate);
                if (!Directory.Exists(path) || SamePath(path, install)) continue;
                if (IsSharedName(path)) continue;
                AddFolder(items, seen, path, Loc.T("Named after the program, in this folder:"), LeftoverRisk.Medium,
                          tick);
            }
        }

        // 3. Registry keys carrying that name under SOFTWARE.
        foreach (string candidate in NameCandidates(program, leaf))
        {
            foreach (string key in RegistryCandidates(program, candidate))
            {
                if (!RegistryKeyExists(key)) continue;
                seen.Add(key);
                items.Add(new LeftoverItem
                {
                    Kind = "registry",
                    Path = key,
                    Reason = Loc.T("A settings key left under SOFTWARE (exported to a .reg file first)."),
                    Risk = LeftoverRisk.Medium,
                    Selected = tick,
                });
            }
        }

        // 4. Shortcuts: by where they point, or by the name on them.
        foreach (string folder in ShortcutFolders())
        {
            foreach (string file in ShortcutFiles(folder))
            {
                string name = Path.GetFileNameWithoutExtension(file);
                bool pointsIn = install.Length > 0 && PointsInto(file, install);
                bool named = MatchesName(name, program.Name, leaf);
                if (!pointsIn && !named) continue;
                seen.Add(file);
                items.Add(new LeftoverItem
                {
                    Kind = "shortcut",
                    Path = file,
                    Reason = pointsIn
                        ? Loc.T("A shortcut pointing into the program's folder.")
                        : Loc.T("A shortcut named after the program."),
                    Risk = pointsIn ? LeftoverRisk.Low : LeftoverRisk.Medium,
                    Selected = tick,
                });
            }
        }

        items.Sort((a, b) =>
        {
            int byKind = string.Compare(a.Kind, b.Kind, StringComparison.Ordinal);
            return byKind != 0 ? byKind : string.Compare(a.Path, b.Path, StringComparison.OrdinalIgnoreCase);
        });
        return new ScanResult { StillInstalled = stillInstalled, Items = items };
    }

    private static void AddFolder(List<LeftoverItem> items, HashSet<string> seen, string path, string reason,
                                  LeftoverRisk risk, bool selected)
    {
        if (!seen.Add(path)) return;
        items.Add(new LeftoverItem
        {
            Kind = "folder",
            Path = path,
            Reason = reason,
            SizeBytes = FolderSize(path),
            Risk = risk,
            Selected = selected,
        });
    }

    private static string LeafOf(string path)
    {
        string trimmed = path.TrimEnd('\\', '/');
        int cut = trimmed.LastIndexOfAny(['\\', '/']);
        return cut >= 0 ? trimmed[(cut + 1)..] : trimmed;
    }

    // The display name with the noise taken off: "7-Zip 24.08 (x64)" becomes "7-Zip".
    internal static string CoreName(string display)
    {
        string text = display;
        int bracket = text.IndexOfAny(['(', '（']);
        if (bracket > 0) text = text[..bracket];
        foreach (string tail in new[] { " for Windows", " - 64-bit", " 64-bit", " (64-bit)", " x64", " x86" })
        {
            if (text.EndsWith(tail, StringComparison.OrdinalIgnoreCase)) text = text[..^tail.Length];
        }
        // A trailing version number is not part of any folder name.
        while (text.Length > 0)
        {
            int space = text.LastIndexOf(' ');
            if (space <= 0) break;
            string last = text[(space + 1)..];
            bool version = last.Length > 0;
            foreach (char c in last)
            {
                if (!char.IsAsciiDigit(c) && c != '.' && c != 'v' && c != 'V') { version = false; break; }
            }
            if (!version) break;
            text = text[..space];
        }
        return text.Trim();
    }

    private static List<string> NameCandidates(InstalledProgram program, string leaf)
    {
        var names = new List<string>();
        void Add(string value)
        {
            string trimmed = value.Trim();
            if (trimmed.Length < 2) return;
            if (!names.Contains(trimmed, StringComparer.OrdinalIgnoreCase)) names.Add(trimmed);
        }
        Add(leaf);
        Add(CoreName(program.Name));
        Add(program.Name);
        return names;
    }

    private static IEnumerable<string> FolderRoots()
    {
        foreach (string raw in new[]
                 {
                     Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles),
                     Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86),
                     Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData),
                     Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                     Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData),
                     Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Programs"),
                 })
        {
            if (raw.Length > 0 && Directory.Exists(raw)) yield return raw;
        }
    }

    private static IEnumerable<string> RegistryCandidates(InstalledProgram program, string name)
    {
        yield return @"HKEY_CURRENT_USER\SOFTWARE\" + name;
        yield return @"HKEY_LOCAL_MACHINE\SOFTWARE\" + name;
        yield return @"HKEY_LOCAL_MACHINE\SOFTWARE\WOW6432Node\" + name;
        if (program.Publisher.Length < 2) yield break;
        yield return @"HKEY_LOCAL_MACHINE\SOFTWARE\" + program.Publisher + @"\" + name;
        yield return @"HKEY_LOCAL_MACHINE\SOFTWARE\WOW6432Node\" + program.Publisher + @"\" + name;
        yield return @"HKEY_CURRENT_USER\SOFTWARE\" + program.Publisher + @"\" + name;
    }

    // Folder names that belong to Windows or to a whole vendor: a name match here would be a
    // wrong guess with a large price.
    private static bool IsSharedName(string path)
    {
        string leaf = LeafOf(path);
        string[] shared =
        [
            "Microsoft", "Windows", "Common Files", "WindowsApps", "Temp", "Packages", "Programs",
            "Google", "Intel", "NVIDIA", "AMD", "Apple", "Mozilla", "Steam", "Atrium",
        ];
        return shared.Contains(leaf, StringComparer.OrdinalIgnoreCase);
    }

    private static bool MatchesName(string shortcutName, string display, string leaf)
    {
        string a = Normalize(shortcutName);
        foreach (string raw in new[] { display, leaf, CoreName(display) })
        {
            string b = Normalize(raw);
            if (b.Length >= 4 && string.Equals(a, b, StringComparison.Ordinal)) return true;
        }
        return false;
    }

    private static string Normalize(string text)
    {
        var builder = new StringBuilder(text.Length);
        foreach (char c in text)
        {
            if (char.IsAsciiLetterOrDigit(c)) builder.Append(char.ToLowerInvariant(c));
        }
        return builder.ToString();
    }

    private static bool SamePath(string a, string b) =>
        !string.IsNullOrEmpty(a) && !string.IsNullOrEmpty(b) &&
        string.Equals(a.TrimEnd('\\'), b.TrimEnd('\\'), StringComparison.OrdinalIgnoreCase);

    private static bool RegistryKeyExists(string full)
    {
        int cut = full.IndexOf('\\');
        if (cut <= 0) return false;
        RegistryHive? hive = full[..cut] switch
        {
            "HKEY_CURRENT_USER" => RegistryHive.CurrentUser,
            "HKEY_LOCAL_MACHINE" => RegistryHive.LocalMachine,
            _ => null,
        };
        if (hive == null) return false;
        try
        {
            using var baseKey = RegistryKey.OpenBaseKey(hive.Value, RegistryView.Default);
            using var key = baseKey.OpenSubKey(full[(cut + 1)..]);
            return key != null;
        }
        catch (Exception error) when (error is UnauthorizedAccessException or System.Security.SecurityException or IOException)
        {
            return false;
        }
    }

    private static IEnumerable<string> ShortcutFolders()
    {
        foreach (string raw in new[]
                 {
                     Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonPrograms)),
                     Environment.GetFolderPath(Environment.SpecialFolder.Programs),
                     Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory),
                     Environment.GetFolderPath(Environment.SpecialFolder.CommonDesktopDirectory),
                 })
        {
            if (raw.Length > 0 && Directory.Exists(raw)) yield return raw;
        }
    }

    private static IEnumerable<string> ShortcutFiles(string folder)
    {
        string[] found;
        try
        {
            found = Directory.GetFiles(folder, "*.lnk", SearchOption.AllDirectories);
        }
        catch (Exception error) when (error is UnauthorizedAccessException or IOException)
        {
            yield break;
        }
        foreach (string file in found) yield return file;
    }

    // A .lnk carries its target as text inside the file; looking for the install folder in there
    // needs no COM and is what makes "this shortcut belongs to that program" a fact rather than a
    // guess. ANSI paths are in there too, so both readings are tried.
    private static bool PointsInto(string shortcut, string install)
    {
        try
        {
            var info = new FileInfo(shortcut);
            if (info.Length is <= 0 or > 1048576) return false;
            byte[] bytes = File.ReadAllBytes(shortcut);
            string text = Encoding.Unicode.GetString(bytes);
            if (text.Contains(install, StringComparison.OrdinalIgnoreCase)) return true;
            string ansi = Encoding.Latin1.GetString(bytes);
            return ansi.Contains(install, StringComparison.OrdinalIgnoreCase);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return false;
        }
    }

    private static long FolderSize(string path)
    {
        long total = 0;
        int counted = 0;
        try
        {
            foreach (string file in Directory.EnumerateFiles(path, "*", SearchOption.AllDirectories))
            {
                try
                {
                    total += new FileInfo(file).Length;
                }
                catch (Exception error) when (error is IOException or UnauthorizedAccessException)
                {
                    // A file that cannot be measured contributes nothing.
                }
                if (++counted > 20000) break; // a big tree is measured roughly, not forever
            }
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            // A folder that cannot be walked reports what was counted so far.
        }
        return total;
    }
}

/// <summary>A program that was removed, kept so its leftovers can still be looked for.</summary>
public sealed class RemovedProgram
{
    public string Name { get; init; } = "";
    public string InstallLocation { get; init; } = "";
    public string Publisher { get; init; } = "";
    public string When { get; init; } = "";
}

/// <summary>
/// Once a program is removed its registry entry goes with it, so it drops out of the list above —
/// and with it any way to look for what it left. This keeps the last few removals on disk for that.
/// </summary>
internal static class UninstallHistory
{
    private const int Limit = 40;

    private static string Path => System.IO.Path.Combine(CoreClient.DataDirectory, "uninstall-history.tsv");

    public static void Record(InstalledProgram program)
    {
        if (program.Name.Length == 0) return;
        var lines = new List<string>
        {
            Clean(DateTime.Now.ToString("yyyy-MM-dd HH:mm", CultureInfo.InvariantCulture)) + "\t" +
            Clean(program.Name) + "\t" + Clean(program.InstallLocation) + "\t" + Clean(program.Publisher),
        };
        foreach (var existing in All())
        {
            if (string.Equals(existing.Name, program.Name, StringComparison.OrdinalIgnoreCase)) continue;
            lines.Add(Clean(existing.When) + "\t" + Clean(existing.Name) + "\t" +
                      Clean(existing.InstallLocation) + "\t" + Clean(existing.Publisher));
            if (lines.Count >= Limit) break;
        }
        try
        {
            Directory.CreateDirectory(CoreClient.DataDirectory);
            File.WriteAllLines(Path, lines, new UTF8Encoding(false));
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            // A history that cannot be written only costs the entry.
        }
    }

    public static List<RemovedProgram> All()
    {
        var found = new List<RemovedProgram>();
        try
        {
            if (!File.Exists(Path)) return found;
            foreach (string line in File.ReadAllLines(Path, Encoding.UTF8))
            {
                string[] fields = line.Split('\t');
                if (fields.Length < 2 || fields[1].Length == 0) continue;
                found.Add(new RemovedProgram
                {
                    When = fields[0],
                    Name = fields[1],
                    InstallLocation = fields.Length > 2 ? fields[2] : "",
                    Publisher = fields.Length > 3 ? fields[3] : "",
                });
            }
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            // An unreadable history is an empty one.
        }
        return found;
    }

    private static string Clean(string value) => value.Replace("\t", " ", StringComparison.Ordinal)
                                                       .Replace("\r", "", StringComparison.Ordinal)
                                                       .Replace("\n", " ", StringComparison.Ordinal);
}

/// <summary>What came back from a cleanup.</summary>
public sealed class PurgeOutcome
{
    public bool Cancelled { get; init; }
    public bool Ran { get; init; }
    public int RegistryRemoved { get; init; }
    public int PathsRecycled { get; init; }
    public int Failed { get; init; }
    public string BackupFolder { get; init; } = "";
    public List<string> Failures { get; init; } = [];
}

/// <summary>
/// Runs an uninstall, and hands the cleanup to the core under UAC — the settings app is a
/// single-instance window, so elevating it would only bring the running one to the front. The core
/// is a separate process, and `--purge` makes it export the registry backups, recycle the files
/// and exit.
/// </summary>
internal static class UninstallRunner
{
    public static bool IsElevated()
    {
        try
        {
            using var identity = WindowsIdentity.GetCurrent();
            return new WindowsPrincipal(identity).IsInRole(WindowsBuiltInRole.Administrator);
        }
        catch (Exception error) when (error is UnauthorizedAccessException or System.Security.SecurityException)
        {
            return false;
        }
    }

    // The program's own remover, run visibly so the user sees what it asks. `quiet` uses the
    // publisher's silent command when there is one.
    public static bool Start(InstalledProgram program, bool quiet, out string message)
    {
        string command = quiet && program.QuietUninstallString.Length > 0
            ? program.QuietUninstallString
            : program.UninstallString;
        if (command.Length == 0) command = program.QuietUninstallString;
        if (command.Length == 0)
        {
            message = Loc.T("This program did not leave a command to remove it. Remove it from Windows' own settings.");
            return false;
        }

        var (file, arguments) = SplitCommand(command);
        if (file.Length == 0)
        {
            message = Loc.T("This program's remove command could not be read.");
            return false;
        }
        try
        {
            var start = new ProcessStartInfo(file, arguments) { UseShellExecute = true };
            if (!Path.IsPathRooted(file))
            {
                // A bare name (msiexec, for one) is found through the shell.
                start.FileName = file;
                start.Arguments = arguments;
            }
            Process.Start(start);
            message = Loc.T("The program's own remover was started. When it has finished, look for what it left behind.");
            return true;
        }
        catch (Exception error) when (error is Win32Exception or InvalidOperationException or FileNotFoundException)
        {
            message = Loc.T("The program's remover could not be started.");
            return false;
        }
    }

    // "C:\Folder\unins000.exe" /SILENT, or MsiExec.exe /X{GUID}
    private static (string File, string Arguments) SplitCommand(string command)
    {
        string text = command.Trim();
        if (text.Length == 0) return ("", "");
        if (text[0] == '"')
        {
            int close = text.IndexOf('"', 1);
            if (close > 1) return (text[1..close], text[(close + 1)..].Trim());
        }
        int space = text.IndexOf(' ');
        return space < 0 ? (text, "") : (text[..space], text[(space + 1)..].Trim());
    }

    public static PurgeOutcome Purge(IReadOnlyList<LeftoverItem> items)
    {
        var chosen = new List<LeftoverItem>();
        foreach (var item in items)
        {
            if (item.Selected) chosen.Add(item);
        }
        if (chosen.Count == 0) return new PurgeOutcome { Ran = false };

        string? exe = CoreClient.CoreExe();
        if (string.IsNullOrEmpty(exe)) return new PurgeOutcome { Ran = false };

        string root = Path.Combine(CoreClient.DataDirectory, "uninstall-backups",
                                   DateTime.Now.ToString("yyyyMMdd-HHmmss", CultureInfo.InvariantCulture));
        try
        {
            Directory.CreateDirectory(root);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return new PurgeOutcome { Ran = false };
        }

        // The core reads this as UTF-16, one instruction per line, and refuses to run at all if the
        // backup folder is missing from it.
        string planPath = Path.Combine(root, "plan.txt");
        try
        {
            WritePlan(chosen, root, planPath);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return new PurgeOutcome { Ran = false };
        }

        try
        {
            var start = new ProcessStartInfo(exe, "--purge \"" + planPath + "\"")
            {
                UseShellExecute = true,
                Verb = "runas",
                WindowStyle = ProcessWindowStyle.Hidden,
            };
            using var process = Process.Start(start);
            process?.WaitForExit();
        }
        catch (Win32Exception)
        {
            // 1223: the user said no at the UAC prompt.
            return new PurgeOutcome { Cancelled = true, BackupFolder = root };
        }
        catch (Exception error) when (error is InvalidOperationException or FileNotFoundException)
        {
            return new PurgeOutcome { Ran = false, BackupFolder = root };
        }

        return ReadOutcome(planPath + ".result", root);
    }

    /// <summary>The list the core runs on: the backup folder first, then one instruction per line.</summary>
    internal static void WritePlan(IReadOnlyList<LeftoverItem> chosen, string backupFolder, string planPath)
    {
        var plan = new StringBuilder();
        plan.Append("BACKUP\t").Append(backupFolder).Append("\r\n");
        foreach (var item in chosen)
        {
            plan.Append(item.IsRegistry ? "REG" : "PATH").Append('\t').Append(item.Path).Append("\r\n");
        }
        // UTF-16 with a BOM is what the core reads; a byte-order slip here would be read as an
        // empty plan, and an empty plan deletes nothing.
        File.WriteAllText(planPath, plan.ToString(), Encoding.Unicode);
    }

    private static PurgeOutcome ReadOutcome(string path, string root)
    {
        var failures = new List<string>();
        int registry = 0, paths = 0, failed = 0;
        if (!File.Exists(path)) return new PurgeOutcome { Ran = true, BackupFolder = root };

        string[] lines;
        try
        {
            lines = File.ReadAllLines(path, Encoding.Unicode);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return new PurgeOutcome { Ran = true, BackupFolder = root };
        }

        foreach (string line in lines)
        {
            string[] fields = line.Split('\t');
            if (fields.Length < 2) continue;
            if (fields[0] == "SUMMARY" && fields.Length >= 5)
            {
                _ = int.TryParse(fields[1], NumberStyles.Integer, CultureInfo.InvariantCulture, out registry);
                _ = int.TryParse(fields[2], NumberStyles.Integer, CultureInfo.InvariantCulture, out failed);
                _ = int.TryParse(fields[3], NumberStyles.Integer, CultureInfo.InvariantCulture, out paths);
                continue;
            }
            if (fields[1] is "FAIL" or "SKIP")
            {
                string why = fields.Length >= 4 ? fields[3] : "";
                failures.Add(fields.Length >= 3 ? fields[2] + " — " + why : line);
            }
        }
        return new PurgeOutcome
        {
            Ran = true,
            RegistryRemoved = registry,
            PathsRecycled = paths,
            Failed = failed,
            BackupFolder = root,
            Failures = failures,
        };
    }
}
