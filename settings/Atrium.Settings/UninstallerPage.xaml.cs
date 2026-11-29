using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Windows.ApplicationModel.DataTransfer;

namespace Atrium.Settings;

/// <summary>
/// The bin's other half. The dock's bin takes files straight to the Recycle Bin; this page is for
/// the thing a bin cannot do — taking a program out along with what it leaves behind.
/// </summary>
public sealed partial class UninstallerPage : UserControl
{
    private readonly List<ProgramVm> _all = [];
    private readonly List<LeftoverItem> _leftovers = [];
    private readonly List<(CheckBox Box, LeftoverItem Item)> _boxes = [];
    private string? _portableTarget; // a program with no Windows uninstall entry (a portable app)
    private InstalledProgram? _selected;
    private bool _busy;
    private bool _suppressListSelection;

    public UninstallerPage()
    {
        InitializeComponent();
        LoadPrograms();
        LoadHistory();
        ApplyPendingRequest();
    }

    /// <summary>
    /// The dock's bin asked for a program to be uninstalled: the core wrote the target down and
    /// opened this page. The program is found by its file, and the page shows it ready to go.
    /// </summary>
    internal void ApplyPendingRequest()
    {
        string? target = PendingUninstall.Take();
        if (target == null) return;

        var match = FindByFile(target);
        if (match == null)
        {
            ShowPortableOption(target);
            return;
        }
        PortableRemoveButton.Visibility = Visibility.Collapsed;
        _portableTarget = null;
        // Show it in the list: clear the search, then select the entry.
        SearchBox.Text = "";
        ApplyFilter();
        var entry = _all.FirstOrDefault(e => ReferenceEquals(e.Program, match));
        if (entry != null)
        {
            ProgramList.SelectedItem = entry;
            ShowProgram(entry.Program);
        }
        else
        {
            ShowProgram(match);
        }
        DetailPanel.StartBringIntoView();
        StatusLine.Text = Loc.T("This app is to be uninstalled. Check the details, then start the removal.");
    }

    // ---- HiBit-style drop: a shortcut dropped here resolves to the program it points to ----

    private void OnDropZoneEnter(object sender, DragEventArgs e)
    {
        e.AcceptedOperation = DataPackageOperation.Copy;
        e.DragUIOverride.Caption = Loc.T("Find this program");
        e.DragUIOverride.IsCaptionVisible = true;
    }

    private void OnDropZoneOver(object sender, DragEventArgs e)
    {
        e.AcceptedOperation = DataPackageOperation.Copy;
    }

    private async void OnDropZoneDrop(object sender, DragEventArgs e)
    {
        if (!e.DataView.Contains(StandardDataFormats.StorageItems)) return;
        var items = await e.DataView.GetStorageItemsAsync();
        foreach (var item in items)
        {
            string path = item.Path;
            string target = ResolveShortcut(path);
            if (target.Length == 0) target = path; // an exe dropped directly
            if (target.Length == 0) continue;
            var match = FindByFile(target);
            if (match == null)
            {
                ShowPortableOption(target);
                continue;
            }
            PortableRemoveButton.Visibility = Visibility.Collapsed;
            _portableTarget = null;
            SearchBox.Text = "";
            ApplyFilter();
            var entry = _all.FirstOrDefault(x => ReferenceEquals(x.Program, match));
            ProgramList.SelectedItem = entry ?? null;
            ShowProgram(match);
            DetailPanel.StartBringIntoView();
            StatusLine.Text = Loc.F("Found: {0}", match.Name);
            break;
        }
    }

    // Resolve a .lnk through the shell's own parser (the same one Windows uses), via Shell.Application.
    private static string ResolveShortcut(string path)
    {
        if (!path.EndsWith(".lnk", StringComparison.OrdinalIgnoreCase)) return "";
        try
        {
            string folder = Path.GetDirectoryName(path) ?? "";
            string name = Path.GetFileName(path);
            var shellType = Type.GetTypeFromProgID("Shell.Application");
            if (shellType == null) return "";
            dynamic shell = Activator.CreateInstance(shellType)!;
            try
            {
                dynamic ns = shell.NameSpace(folder);
                dynamic item = ns.ParseName(name);
                string? target = item?.GetLink?.Path;
                return target ?? "";
            }
            finally
            {
                System.Runtime.InteropServices.Marshal.ReleaseComObject(shell);
            }
        }
        catch (Exception error) when (error is System.Runtime.InteropServices.COMException or InvalidOperationException or ArgumentException)
        {
            return "";
        }
    }

    // A portable app has no Windows uninstall entry, so there is nothing to run. Offer to move its
    // folder to the Recycle Bin — the same reversible end state HiBit gives such programs.
    private void ShowPortableOption(string exe)
    {
        string folder = Path.GetDirectoryName(exe) ?? "";
        _portableTarget = folder.Length > 3 && Directory.Exists(folder) ? folder : null;
        PortableRemoveButton.Visibility = _portableTarget == null ? Visibility.Collapsed : Visibility.Visible;
        StatusLine.Text = _portableTarget == null
            ? Loc.T("That program was not found in the list of installed programs.")
            : Loc.F("This program has no Windows uninstall entry (a portable app). Its folder is {0}; you can move it to the Recycle Bin below.", folder);
    }

    private async void OnPortableRemove(object sender, RoutedEventArgs e)
    {
        if (_portableTarget == null) return;
        var dialog = new ContentDialog
        {
            XamlRoot = XamlRoot,
            Title = Loc.T("Move this folder to the Recycle Bin?"),
            Content = new TextBlock
            {
                Text = Loc.F("This cannot be undone from Atrium, but the files stay in the Recycle Bin and can be restored there.\n\n{0}", _portableTarget),
                TextWrapping = TextWrapping.Wrap,
            },
            PrimaryButtonText = Loc.T("Move to Recycle Bin"),
            CloseButtonText = Loc.T("Cancel"),
            DefaultButton = ContentDialogButton.Close,
        };
        if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;
        try
        {
            var shellType = Type.GetTypeFromProgID("Shell.Application");
            if (shellType == null) return;
            dynamic shell = Activator.CreateInstance(shellType)!;
            try
            {
                string folder = Path.GetDirectoryName(_portableTarget) ?? "";
                string name = Path.GetFileName(_portableTarget.TrimEnd('\\'));
                dynamic ns = shell.NameSpace(folder);
                dynamic item = ns.ParseName(name);
                item?.InvokeVerb("delete");
                StatusLine.Text = Loc.T("Sent to the Recycle Bin.");
                PortableRemoveButton.Visibility = Visibility.Collapsed;
                _portableTarget = null;
            }
            finally
            {
                System.Runtime.InteropServices.Marshal.ReleaseComObject(shell);
            }
        }
        catch (Exception error) when (error is System.Runtime.InteropServices.COMException or InvalidOperationException or ArgumentException)
        {
            StatusLine.Text = Loc.F("Could not move it: {0}", error.Message);
        }
    }

    /// <summary>
    /// The program whose files cover `path`: the same folder, or the file itself. The uninstall
    /// entry rarely names the program, but it nearly always names where it lives.
    /// </summary>
    private static InstalledProgram? FindByFile(string path)
    {
        if (path.Length == 0) return null;
        string full;
        try { full = Path.GetFullPath(path); }
        catch (Exception) { full = path; }
        string? folder = Path.GetDirectoryName(full);
        string fileName = Path.GetFileName(full);

        InstalledProgram? best = null;
        int bestScore = 0;
        foreach (var program in InstalledPrograms.All())
        {
            string location = program.InstallLocation;
            if (location.Length == 0) continue;
            string locFull;
            try { locFull = Path.GetFullPath(location.TrimEnd('\\')); }
            catch (Exception) { locFull = location; }
            int score = 0;
            if (!string.IsNullOrEmpty(folder))
            {
                string folderFull;
                try { folderFull = Path.GetFullPath(folder); }
                catch (Exception) { folderFull = folder; }
                if (string.Equals(folderFull, locFull, StringComparison.OrdinalIgnoreCase)) score = 3;
                else if (folderFull.StartsWith(locFull + "\\", StringComparison.OrdinalIgnoreCase)) score = 2;
            }
            // The uninstall command may name the very file that was dragged.
            if (score == 0 && program.UninstallString.Contains(full, StringComparison.OrdinalIgnoreCase)) score = 1;
            if (score > bestScore)
            {
                bestScore = score;
                best = program;
            }
        }
        if (best != null) return best;
        // Nothing matched by folder: fall back to the name of the file.
        string stem = Path.GetFileNameWithoutExtension(fileName);
        if (stem.Length < 2) return null;
        return InstalledPrograms.All().FirstOrDefault(p =>
            p.Name.Contains(stem, StringComparison.OrdinalIgnoreCase) ||
            stem.Contains(p.Name, StringComparison.OrdinalIgnoreCase));
    }

    /// <summary>What the list shows: a program with its version, publisher and size.</summary>
    public sealed class ProgramVm
    {
        public string Name { get; init; } = "";
        public string Meta { get; init; } = "";
        public InstalledProgram Program { get; init; } = new();
    }

    private void LoadPrograms()
    {
        _all.Clear();
        foreach (var program in InstalledPrograms.All())
            _all.Add(new ProgramVm { Name = program.Name, Meta = program.Meta, Program = program });

        if (!UninstallRunner.IsElevated()) ElevationNote.Visibility = Visibility.Visible;
        ApplyFilter();
        ListNote.Text = _all.Count == 0
            ? Loc.T("No programs were found in the registry.")
            : _all.Count + " " + Loc.T("programs");
    }

    private void OnSearch(object sender, TextChangedEventArgs e) => ApplyFilter();

    private void ApplyFilter()
    {
        string query = SearchBox.Text.Trim();
        var shown = new List<ProgramVm>();
        foreach (var entry in _all)
        {
            if (query.Length == 0 || entry.Name.Contains(query, StringComparison.CurrentCultureIgnoreCase))
                shown.Add(entry);
        }
        ProgramList.ItemsSource = shown;
        if (shown.Count == 0) ClearDetail();
    }

    private void OnSelected(object sender, SelectionChangedEventArgs e)
    {
        if (_suppressListSelection) return;
        if (ProgramList.SelectedItem is not ProgramVm entry)
        {
            ClearDetail();
            return;
        }
        ShowProgram(entry.Program);
    }

    private void ShowProgram(InstalledProgram program)
    {
        _selected = program;
        DetailEmpty.Visibility = Visibility.Collapsed;
        DetailPanel.Visibility = Visibility.Visible;
        DetailName.Text = program.Name;
        DetailMeta.Text = program.Meta;
        DetailPath.Text = program.InstallLocation.Length > 0
            ? program.InstallLocation
            : Loc.T("This program did not record where it was installed.");
        UninstallButton.IsEnabled = program.UninstallString.Length > 0 || program.QuietUninstallString.Length > 0;
        StatusLine.Text = "";
        ResetLeftovers();
    }

    private void LoadHistory()
    {
        var removed = UninstallHistory.All();
        var shown = new List<RemovedProgram>();
        foreach (var entry in removed) shown.Add(entry);
        HistoryList.ItemsSource = shown;
        HistoryEmpty.Text = shown.Count == 0
            ? Loc.T("Nothing has been removed from this page yet.")
            : "";
    }

    // A program removed earlier drops out of the list above; its record is still here, so the scan
    // can still be run and the leftovers cleaned.
    private async void OnHistorySelected(object sender, SelectionChangedEventArgs e)
    {
        if (HistoryList.SelectedItem is not RemovedProgram entry) return;
        _suppressListSelection = true;
        ProgramList.SelectedItem = null;
        _suppressListSelection = false;

        var program = new InstalledProgram
        {
            Name = entry.Name,
            InstallLocation = entry.InstallLocation,
            Publisher = entry.Publisher,
        };
        ShowProgram(program);
        DetailPanel.StartBringIntoView();
        await ScanAsync(program);
    }

    private void ClearDetail()
    {
        _selected = null;
        DetailPanel.Visibility = Visibility.Collapsed;
        DetailEmpty.Visibility = Visibility.Visible;
        ResetLeftovers();
    }

    private void ResetLeftovers()
    {
        _leftovers.Clear();
        _boxes.Clear();
        LeftoverPanel.Children.Clear();
        LeftoverSection.Visibility = Visibility.Collapsed;
        CleanupRow.Visibility = Visibility.Collapsed;
        LeftoverNote.Text = "";
    }

    private void OnUninstall(object sender, RoutedEventArgs e)
    {
        if (_selected == null) return;
        bool started = UninstallRunner.Start(_selected, QuietCheck.IsChecked == true, out string message);
        StatusLine.Text = message;
        if (!started) return;

        // The program's registry entry disappears with it, so it is remembered here: this is the
        // only way back to its leftovers once it is gone from the list.
        UninstallHistory.Record(_selected);
        LoadHistory();
    }

    private async void OnScan(object sender, RoutedEventArgs e)
    {
        if (_selected == null) return;
        await ScanAsync(_selected);
    }

    private async Task ScanAsync(InstalledProgram program)
    {
        if (_busy) return;
        _busy = true;
        ScanButton.IsEnabled = false;
        StatusLine.Text = Loc.T("Looking through the usual places…");
        try
        {
            var result = await Task.Run(() => LeftoverFinder.Scan(program));
            ShowLeftovers(result);
        }
        finally
        {
            _busy = false;
            ScanButton.IsEnabled = true;
        }
    }

    private void ShowLeftovers(ScanResult result)
    {
        ResetLeftovers();
        LeftoverSection.Visibility = Visibility.Visible;
        StatusLine.Text = "";

        // While the program is still listed, what was found is what it is using, not what it left.
        if (result.StillInstalled && result.Items.Count > 0)
        {
            LeftoverNote.Text = Loc.T("This program is still installed, so none of this is left over yet — it is what the program is using right now. Remove it first, then look again. Nothing is ticked.");
        }

        if (result.Items.Count == 0)
        {
            if (!result.StillInstalled)
                LeftoverNote.Text = Loc.T("Nothing was found that could be tied to this program with confidence.");
            LeftoverSection.Visibility = Visibility.Visible;
            return;
        }

        long total = 0;
        foreach (var item in result.Items)
        {
            total += item.SizeBytes;
            var line = new StackPanel { Spacing = 2 };
            line.Children.Add(new TextBlock { Text = item.Path, TextWrapping = TextWrapping.Wrap, IsTextSelectionEnabled = true });
            line.Children.Add(new TextBlock
            {
                Text = item.Detail,
                TextWrapping = TextWrapping.Wrap,
                FontSize = 12,
                Opacity = 0.7,
            });

            var box = new CheckBox { Content = line, IsChecked = item.Selected };
            box.Checked += OnItemChecked;
            box.Unchecked += OnItemChecked;
            LeftoverPanel.Children.Add(box);
            _boxes.Add((box, item));
            _leftovers.Add(item);
        }

        if (!result.StillInstalled)
        {
            LeftoverNote.Text = result.Items.Count + " " + Loc.T("items") +
                                (total > 0 ? " · " + InstalledProgram.FormatSize(total) : "") + " · " +
                                Loc.T("the ticks are only a suggestion — untick anything you want to keep.");
        }
        CleanupRow.Visibility = Visibility.Visible;
    }

    private void OnItemChecked(object sender, RoutedEventArgs e)
    {
        for (int i = 0; i < _boxes.Count; i++)
        {
            if (!ReferenceEquals(_boxes[i].Box, sender)) continue;
            _leftovers[i].Selected = _boxes[i].Box.IsChecked == true;
            return;
        }
    }

    private void OnSelectAll(object sender, RoutedEventArgs e)
    {
        bool all = AllCheck.IsChecked == true;
        foreach (var (box, item) in _boxes)
        {
            box.IsChecked = all;
            item.Selected = all;
        }
    }

    private async void OnClean(object sender, RoutedEventArgs e) => await CleanAsync();

    private async Task CleanAsync()
    {
        if (_busy || _selected == null) return;

        var chosen = new List<LeftoverItem>();
        int registry = 0;
        long bytes = 0;
        foreach (var item in _leftovers)
        {
            if (!item.Selected) continue;
            chosen.Add(item);
            if (item.IsRegistry) registry++;
            bytes += item.SizeBytes;
        }
        if (chosen.Count == 0) return;

        // One plain-words confirmation covering the whole batch: what goes, what comes back.
        var body = new StackPanel { Spacing = 10 };
        body.Children.Add(new TextBlock
        {
            Text = chosen.Count + " " + Loc.T("items will be cleaned up:") + " " +
                   (chosen.Count - registry) + " " + Loc.T("folders or shortcuts") + ", " +
                   registry + " " + Loc.T("registry keys") + ".",
            TextWrapping = TextWrapping.Wrap,
        });
        body.Children.Add(new TextBlock
        {
            Text = Loc.T("Folders and shortcuts go to the Recycle Bin, so they can be brought back. Every registry key is copied to a .reg file first — double-click it to undo that part."),
            TextWrapping = TextWrapping.Wrap,
            Opacity = 0.75,
        });
        if (bytes > 0)
        {
            body.Children.Add(new TextBlock
            {
                Text = Loc.T("About") + " " + InstalledProgram.FormatSize(bytes) + " " + Loc.T("of files."),
                TextWrapping = TextWrapping.Wrap,
                Opacity = 0.75,
            });
        }

        var dialog = new ContentDialog
        {
            XamlRoot = XamlRoot,
            Title = Loc.T("Clean up what is left?"),
            Content = body,
            PrimaryButtonText = Loc.T("Clean up"),
            CloseButtonText = Loc.T("Cancel"),
            DefaultButton = ContentDialogButton.Close,
        };
        if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;

        _busy = true;
        CleanButton.IsEnabled = false;
        StatusLine.Text = Loc.T("Working…");
        try
        {
            var outcome = await Task.Run(() => UninstallRunner.Purge(chosen));
            StatusLine.Text = Describe(outcome);
            if (outcome.Ran)
            {
                // What was cleaned is gone; what could not be goes back on the list.
                var remaining = new List<LeftoverItem>();
                foreach (var item in _leftovers)
                {
                    if (!item.Selected) remaining.Add(item);
                }
                foreach (var item in remaining) item.Selected = true;
                ShowLeftovers(new ScanResult
                {
                    StillInstalled = _selected != null && InstalledPrograms.IsStillInstalled(_selected),
                    Items = remaining,
                });
                StatusLine.Text = Describe(outcome);
            }
        }
        finally
        {
            _busy = false;
            CleanButton.IsEnabled = true;
        }
    }

    private void OnOpenRecycleBin(object sender, RoutedEventArgs e)
    {
        try
        {
            System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("explorer.exe", "shell:RecycleBinFolder")
            {
                UseShellExecute = true,
            });
        }
        catch (Exception error) when (error is System.ComponentModel.Win32Exception or InvalidOperationException)
        {
            // Nothing to say: the button simply did not open a window.
        }
    }

    private static string Describe(PurgeOutcome outcome)
    {
        if (outcome.Cancelled) return Loc.T("Windows did not grant the rights, so nothing was cleaned up.");
        if (!outcome.Ran) return Loc.T("The cleanup could not be started.");

        string summary = outcome.PathsRecycled + " " + Loc.T("recycled") + ", " +
                         outcome.RegistryRemoved + " " + Loc.T("registry keys removed");
        if (outcome.Failed > 0) summary += " · " + outcome.Failed + " " + Loc.T("could not be touched");
        if (outcome.BackupFolder.Length > 0) summary += "\n" + Loc.T("Backups:") + " " + outcome.BackupFolder;
        if (outcome.Failures.Count > 0)
        {
            var lines = new List<string> { summary };
            foreach (string failure in outcome.Failures) lines.Add("· " + failure);
            return string.Join("\n", lines);
        }
        return summary;
    }
}
