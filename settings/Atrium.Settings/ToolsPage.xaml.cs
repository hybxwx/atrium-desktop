using System.Diagnostics;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;

namespace Atrium.Settings;

/// <summary>Tools: what Atrium does for a game, and for the app you are working in.</summary>
public sealed partial class ToolsPage : UserControl
{
    private Func<BarSettings>? _settings;
    private Func<bool>? _isLoading;
    private Action? _onChanged;
    private bool _populating;
    private bool _gamesLoaded;

    public ToolsPage()
    {
        InitializeComponent();
        BuildTierTable();
        TrimThreshold.Configure(Loc.T("Memory usage threshold"), 30, 95, 1, "%");
        TrimThreshold.UserValueChanged += v =>
        {
            if (_populating || _isLoading?.Invoke() != false || _settings == null) return;
            Apply(s => s.TrimMemoryThreshold = (int)Math.Round(v));
        };
    }

    internal Panel Sections => RootStack;

    // The tool page asks the window to open the uninstaller after a game was picked.
    internal event Action? UninstallRequested;

    // Publishers that make games. An installed entry from one of these is a game (or its
    // launcher), and — unlike a Steam library folder — it has a real uninstaller to run.
    private static readonly string[] GamePublishers =
        ["Valve", "Epic Games", "Riot Games", "Blizzard", "miHoYo", "HoYoverse", "Ubisoft",
         "EA", "Activision", "Bandai", "Square Enix", "Capcom", "Konami", "Sony", "CD Projekt"];

    private void LoadGames()
    {
        _populating = true;
        GameUninstallPicker.Items.Clear();
        // Only entries Windows can actually uninstall belong here: a Steam game folder has no
        // UninstallString, so it would open the uninstaller with nothing to select.
        foreach (var program in InstalledPrograms.All())
        {
            if (string.IsNullOrEmpty(program.UninstallString)) continue;
            string pub = program.Publisher;
            if (!GamePublishers.Any(p => pub.Contains(p, StringComparison.OrdinalIgnoreCase))) continue;
            if (program.InstallLocation.Length == 0) continue; // no folder to match in the uninstaller
            GameUninstallPicker.Items.Add(new ComboBoxItem { Content = program.Name, Tag = program.InstallLocation });
        }
        _populating = false;
        GameUninstallStatus.Text = GameUninstallPicker.Items.Count == 0
            ? Loc.T("No games were found on this PC.")
            : Loc.F("{0} games found", GameUninstallPicker.Items.Count);
    }

    private void OnGameUninstallChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_populating || GameUninstallPicker.SelectedItem is not ComboBoxItem { Tag: string entry } || entry.Length == 0) return;
        PendingUninstall.Write(entry);
        GameUninstallStatus.Text = Loc.F("Opening the uninstaller for {0}…", (GameUninstallPicker.SelectedItem as ComboBoxItem)?.Content as string ?? "");
        UninstallRequested?.Invoke();
    }

    // A compact table of what each tier actually changes. The four steps used to differ by one
    // switch at a time, which read as "four names for the same thing"; showing all five knobs
    // side by side makes the boundary between them obvious before the user picks one.
    private void BuildTierTable()
    {
        // Row 0: headers. Rows 1..4: the knobs. The value cells carry their tier as Tag so the
        // active tier's column can be highlighted when the choice changes.
        string[] headers = [Loc.T("Setting"), Loc.T("Eco"), Loc.T("Balanced"), Loc.T("Performance"), Loc.T("Beast")];
        // Rows: label, then the four values. On / off read as a tick or a dash.
        string yes = "\u2713", no = "\u2014";
        (string Label, string[] Values)[] rows =
        [
            (Loc.T("Desktop refresh"), ["15 fps", "30 fps", "60 fps", "60 fps"]),
            (Loc.T("Priority + no recording"), [no, no, yes, yes]),
            (Loc.T("Memory upkeep"), [no, no, no, Loc.T("Every 60s")]),
            (Loc.T("Best for"), [Loc.T("Battery / quiet"), Loc.T("Everyday"), Loc.T("Gaming"), Loc.T("Heavy games")]),
        ];
        var ink = (SolidColorBrush)Application.Current.Resources["TextFillColorPrimaryBrush"];
        var sub = (SolidColorBrush)Application.Current.Resources["TextFillColorSecondaryBrush"];
        var accent = Tokens.Brush("AccentBrush");

        void Cell(string text, int row, int col, bool header, bool strong)
        {
            var block = new TextBlock
            {
                Text = text,
                TextWrapping = TextWrapping.Wrap,
                FontSize = 12,
                Foreground = header ? accent : (strong ? ink : sub),
                HorizontalAlignment = col == 0 ? HorizontalAlignment.Left : HorizontalAlignment.Center,
                VerticalAlignment = VerticalAlignment.Center,
                Margin = new Thickness(2, 5, 2, 5),
            };
            Grid.SetRow(block, row);
            Grid.SetColumn(block, col);
            if (col > 0) block.Tag = col - 1; // the tier this column stands for
            TierTable.Children.Add(block);
        }
        for (int c = 0; c < headers.Length; c++) Cell(headers[c], 0, c, true, true);
        for (int r = 0; r < rows.Length; r++)
        {
            Cell(rows[r].Label, r + 1, 0, false, true);
            for (int c = 0; c < 4; c++) Cell(rows[r].Values[c], r + 1, c + 1, false, rows[r].Values[c] != no);
        }
    }

    // Dim the other columns and mark the one in force; the note says the same in words.
    private void HighlightTier(int tier)
    {
        foreach (var child in TierTable.Children)
        {
            if (child is not TextBlock block || block.Tag is not int col) continue;
            var sub = (SolidColorBrush)Application.Current.Resources["TextFillColorSecondaryBrush"];
            bool on = col == tier;
            block.Opacity = tier < 0 || on ? 1.0 : 0.42;
            if (tier >= 0 && on) block.Foreground = Tokens.Brush("AccentBrush");
            else if (block.Text is not ("\u2713" or "\u2014")) block.Foreground = sub;
        }
        TierNote.Text = tier switch
        {
            0 => Loc.T("Eco: the desktop redraws at about 15 fps and nothing is boosted. Quiet and cool — best on battery."),
            1 => Loc.T("Balanced: about 30 fps, no game tweaks. The everyday setting."),
            2 => Loc.T("Performance: 60 fps; while a game is in front it gets CPU priority and recording is off."),
            3 => Loc.T("Beast: everything in Performance, plus background memory is handed back every 60 seconds."),
            _ => Loc.T("Custom: the switches below are set by hand. Right-click the dock to pick a tier again."),
        };
    }

    internal void Bind(Func<BarSettings> settings, Func<bool> isLoading, Action onChanged)
    {
        _settings = settings;
        _isLoading = isLoading;
        _onChanged = onChanged;
        PopulatePowerPicker("");
    }

    internal void Load(BarSettings s)
    {
        if (!_gamesLoaded) { _gamesLoaded = true; LoadGames(); }
        AutoSwitch.IsOn = s.PerfAuto;
        _populating = true;
        (s.PerfTier switch { 0 => TierEco, 2 => TierPerformance, 3 => TierBeast, _ => TierBalanced }).IsChecked = true;
        BoostSwitch.IsOn = s.GameBoostPriority;
        DvrSwitch.IsOn = s.GameDisableDvr;
        TrimSwitch.IsOn = s.GameMemoryTrim;
        TrimThreshold.SetValue(s.TrimMemoryThreshold); // fires ValueChanged: keep it under the guard
        TrimIntervalPicker.SelectedIndex = s.GameTrimInterval switch
        {
            <= 60 => 0,
            <= 120 => 1,
            <= 180 => 2,
            <= 300 => 3,
            _ => 4,
        };
        TrimIntervalPicker.IsEnabled = s.GameMemoryTrim;
        _populating = false;
        HighlightTier(s.PerfTier);
        TrimStatus.Text = s.GameMemoryTrim
            ? Loc.T("On: the app in front keeps its memory, the ones behind it hand theirs back.")
            : Loc.T("Off: nothing is freed.");
        SelectPowerPlan(s.GamePowerScheme);
    }

    private void Apply(Action<BarSettings> update)
    {
        if (_populating || _isLoading?.Invoke() != false || _settings == null) return;
        update(_settings());
        _onChanged?.Invoke();
    }

    // Every plan this machine has (read from powrprof, so a vendor's or a tuning suite's plan is
    // offered too), with a first entry that leaves the system's plan alone.
    private void PopulatePowerPicker(string selected)
    {
        _populating = true;
        GamePowerPicker.Items.Clear();
        // [CUSTOM] The recommended default: a stock plan is raised to the fastest one here while
        // a plan the user tuned is left untouched. The two explicit choices remain available.
        GamePowerPicker.Items.Add(new ComboBoxItem { Content = Loc.T("Auto (recommended)"), Tag = "auto" });
        GamePowerPicker.Items.Add(new ComboBoxItem { Content = Loc.T("Leave the plan alone"), Tag = "none" });

        string recommended = RecommendedPlanGuid();
        foreach (var plan in PowerPlans.All())
        {
            string label = plan.Name;
            if (plan.Guid == recommended) label += " · " + Loc.T("recommended");
            if (plan.Active) label += " · " + Loc.T("in use now");
            GamePowerPicker.Items.Add(new ComboBoxItem { Content = label, Tag = plan.Guid });
        }
        _populating = false;
        SelectPowerPlan(selected);
    }

    private void SelectPowerPlan(string guid)
    {
        // Older settings stored "" for the default; that now means "auto" as well.
        if (string.IsNullOrEmpty(guid)) guid = "auto";
        _populating = true;
        GamePowerPicker.SelectedIndex = 0;
        for (int i = 0; i < GamePowerPicker.Items.Count; i++)
        {
            if (GamePowerPicker.Items[i] is ComboBoxItem item &&
                string.Equals(item.Tag as string, guid, StringComparison.OrdinalIgnoreCase))
            {
                GamePowerPicker.SelectedIndex = i;
                break;
            }
        }
        _populating = false;
    }

    // A suggestion among the plans that are here: one named for performance first, else the one
    // in use. Only a label in the list — picking it is still the user's call.
    private static string RecommendedPlanGuid()
    {
        var plans = PowerPlans.All();
        string[] hints = ["high performance", "高性能", "ultimate", "卓越", "performance", "卓越性能"];
        foreach (string hint in hints)
        {
            var hit = plans.FirstOrDefault(p => p.Name.Contains(hint, StringComparison.OrdinalIgnoreCase));
            if (hit != null) return hit.Guid;
        }
        return plans.FirstOrDefault(p => p.Active)?.Guid ?? "";
    }

    private void OnGamePowerChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_populating || _isLoading?.Invoke() != false || _settings == null) return;
        if (GamePowerPicker.SelectedItem is not ComboBoxItem { Tag: string guid }) return;
        if (string.Equals(_settings().GamePowerScheme, guid, StringComparison.OrdinalIgnoreCase)) return;
        Apply(s => s.GamePowerScheme = guid);
    }

    private void OnTrimToggled(object sender, RoutedEventArgs e)
    {
        Apply(s =>
        {
            s.GameMemoryTrim = TrimSwitch.IsOn;
            TrimIntervalPicker.IsEnabled = TrimSwitch.IsOn;
            TrimStatus.Text = TrimSwitch.IsOn
                ? Loc.T("On: the app in front keeps its memory, the ones behind it hand theirs back.")
                : Loc.T("Off: nothing is freed.");
        });
    }

    private void OnTrimIntervalChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_populating || _isLoading?.Invoke() != false || _settings == null) return;
        if (TrimIntervalPicker.SelectedItem is not ComboBoxItem { Tag: string raw }) return;
        if (!int.TryParse(raw, out int seconds)) return;
        Apply(s => s.GameTrimInterval = seconds);
    }

    // The core does the work: showing Windows' taskbar and letting go of the auto-hide Atrium set.
    private void OnFixTaskbar(object sender, RoutedEventArgs e)
    {
        string? exe = CoreClient.CoreExe();
        if (string.IsNullOrEmpty(exe)) return;
        try
        {
            Process.Start(new ProcessStartInfo(exe, "--fix-taskbar") { UseShellExecute = false, CreateNoWindow = true });
            TrimStatus.Text = Loc.T("The taskbar was asked to come back.");
        }
        catch (Exception)
        {
            TrimStatus.Text = Loc.T("Could not reach the core to bring the taskbar back.");
        }
    }

    private void OnBoostToggled(object sender, RoutedEventArgs e) => Apply(s => s.GameBoostPriority = BoostSwitch.IsOn);
    private void OnDvrToggled(object sender, RoutedEventArgs e) => Apply(s => s.GameDisableDvr = DvrSwitch.IsOn);

    // Three questions in plain words, then the four switches above are set from the answers. It is
    // a shortcut, not a different mechanism: everything it sets can still be changed by hand.
    private async void OnQuiz(object sender, RoutedEventArgs e)
    {
        if (_isLoading?.Invoke() != false || _settings == null) return;

        var aim = new ComboBox { Header = Loc.T("What matters more when you play?"), HorizontalAlignment = HorizontalAlignment.Stretch };
        aim.Items.Add(new ComboBoxItem { Content = Loc.T("Smooth frames, a little more power used"), Tag = "perf" });
        aim.Items.Add(new ComboBoxItem { Content = Loc.T("A quiet, cool PC — I would rather not push it"), Tag = "quiet" });
        aim.Items.Add(new ComboBoxItem { Content = Loc.T("Change nothing"), Tag = "none" });
        aim.SelectedIndex = 0;

        var background = new ComboBox { Header = Loc.T("Do you keep a lot open in the background?"), HorizontalAlignment = HorizontalAlignment.Stretch };
        background.Items.Add(new ComboBoxItem { Content = Loc.T("Yes — browser, chat, office work"), Tag = "yes" });
        background.Items.Add(new ComboBoxItem { Content = Loc.T("No, the game has the machine to itself"), Tag = "no" });
        background.SelectedIndex = 0;

        var plan = new ComboBox { Header = Loc.T("Have you tuned a power plan of your own?"), HorizontalAlignment = HorizontalAlignment.Stretch };
        plan.Items.Add(new ComboBoxItem { Content = Loc.T("Yes — switch to it while I play"), Tag = "use" });
        plan.Items.Add(new ComboBoxItem { Content = Loc.T("Yes, but leave it alone"), Tag = "leave" });
        plan.SelectedIndex = 0;

        var body = new StackPanel { Spacing = 14 };
        body.Children.Add(aim);
        body.Children.Add(background);
        body.Children.Add(plan);

        var dialog = new ContentDialog
        {
            XamlRoot = XamlRoot,
            Title = Loc.T("Three questions"),
            Content = body,
            PrimaryButtonText = Loc.T("Apply"),
            CloseButtonText = Loc.T("Cancel"),
            DefaultButton = ContentDialogButton.Primary,
        };
        if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;

        string aimTag = (aim.SelectedItem as ComboBoxItem)?.Tag as string ?? "perf";
        bool manyOpen = ((background.SelectedItem as ComboBoxItem)?.Tag as string) == "yes";
        bool useOwnPlan = ((plan.SelectedItem as ComboBoxItem)?.Tag as string) == "use";

        bool nothing = aimTag == "none";
        bool boost = !nothing;
        bool dvr = aimTag == "perf";
        bool trim = !nothing && manyOpen;
        string scheme = !nothing && useOwnPlan ? RecommendedPlanGuid() : "auto";

        Apply(s =>
        {
            s.GameBoostPriority = boost;
            s.GameDisableDvr = dvr;
            s.GameMemoryTrim = trim;
            s.GamePowerScheme = scheme;
        });

        // The controls follow what was just written.
        BoostSwitch.IsOn = boost;
        DvrSwitch.IsOn = dvr;
        TrimSwitch.IsOn = trim;
        TrimIntervalPicker.IsEnabled = trim;
        SelectPowerPlan(scheme);
        TrimStatus.Text = trim
            ? Loc.T("On: the app in front keeps its memory, the ones behind it hand theirs back.")
            : Loc.T("Off: nothing is freed.");
    }

    // What a tier turns on — the same table the core uses (settings.h PerfTierOf).
    private static (bool Boost, bool Dvr, bool Trim, int Fps, int Interval) KnobsOf(int tier) => tier switch
    {
        0 => (false, false, false, 0, 300),
        1 => (false, false, false, 1, 180),
        2 => (true, true, false, 2, 120),
        3 => (true, true, true, 2, 60),
        _ => (false, false, false, 1, 180),
    };

    private void OnTierChecked(object sender, RoutedEventArgs e)
    {
        if (_populating || _isLoading?.Invoke() != false || _settings == null) return;
        if (sender is not RadioButton { Tag: string tag } || !int.TryParse(tag, out int tier)) return;
        var (boost, dvr, trim, fps, interval) = KnobsOf(tier);
        Apply(s =>
        {
            s.PerfTier = tier;
            s.GameBoostPriority = boost;
            s.GameDisableDvr = dvr;
            s.GameMemoryTrim = trim;
            s.FpsTier = fps;
            s.GameTrimInterval = interval;
        });
        _populating = true;
        BoostSwitch.IsOn = boost;
        DvrSwitch.IsOn = dvr;
        TrimSwitch.IsOn = trim;
        TrimIntervalPicker.SelectedIndex = interval switch { <= 60 => 0, <= 120 => 1, <= 180 => 2, <= 300 => 3, _ => 4 };
        TrimIntervalPicker.IsEnabled = trim;
        _populating = false;
        HighlightTier(tier);
        TrimStatus.Text = trim
            ? Loc.T("On: the app in front keeps its memory, the ones behind it hand theirs back.")
            : Loc.T("Off: nothing is freed.");
    }

    private void OnAutoToggled(object sender, RoutedEventArgs e) => Apply(s => s.PerfAuto = AutoSwitch.IsOn);

    // Removing the software: the core does the work, exactly as it does when Windows' own list of
    // apps is used. This window asks first, so the core is told not to ask again.
    private async void OnUninstall(object sender, RoutedEventArgs e)
    {
        string? exe = CoreClient.CoreExe();
        if (string.IsNullOrEmpty(exe)) return;

        var body = new StackPanel { Spacing = 10 };
        body.Children.Add(new TextBlock
        {
            Text = Loc.T("Atrium will be removed from this computer. Your settings and your desktop layout are kept, so putting it back later leaves everything as it was."),
            TextWrapping = TextWrapping.Wrap,
        });

        var dialog = new ContentDialog
        {
            XamlRoot = XamlRoot,
            Title = Loc.T("Uninstall Atrium?"),
            Content = body,
            PrimaryButtonText = Loc.T("Uninstall"),
            CloseButtonText = Loc.T("Cancel"),
            DefaultButton = ContentDialogButton.Close,
        };
        if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;

        try
        {
            Process.Start(new ProcessStartInfo(exe, "--uninstall --uninstall-yes") { UseShellExecute = false, CreateNoWindow = true });
            UninstallStatus.Text = Loc.T("Atrium is removing itself. This window will close.");
            // The program is on its way out; this window goes with it.
            DispatcherQueue.TryEnqueue(() => App.CurrentWindow?.Close());
        }
        catch (Exception error) when (error is System.ComponentModel.Win32Exception or InvalidOperationException)
        {
            UninstallStatus.Text = Loc.T("The uninstaller could not be started.");
        }
    }
}
