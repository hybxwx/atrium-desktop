using System.Diagnostics;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace Atrium.Settings;

/// <summary>Tools: what Atrium does for a game, and for the app you are working in.</summary>
public sealed partial class ToolsPage : UserControl
{
    private Func<BarSettings>? _settings;
    private Func<bool>? _isLoading;
    private Action? _onChanged;
    private bool _populating;

    public ToolsPage()
    {
        InitializeComponent();
    }

    internal Panel Sections => RootStack;

    internal void Bind(Func<BarSettings> settings, Func<bool> isLoading, Action onChanged)
    {
        _settings = settings;
        _isLoading = isLoading;
        _onChanged = onChanged;
        PopulatePowerPicker("");
    }

    internal void Load(BarSettings s)
    {
        AutoSwitch.IsOn = s.PerfAuto;
        _populating = true;
        (s.PerfTier switch { 0 => TierEco, 2 => TierPerformance, 3 => TierBeast, _ => TierBalanced }).IsChecked = true;
        _populating = false;
        BoostSwitch.IsOn = s.GameBoostPriority;
        DvrSwitch.IsOn = s.GameDisableDvr;
        TrimSwitch.IsOn = s.GameMemoryTrim;
        TrimIntervalPicker.SelectedIndex = s.GameTrimInterval switch
        {
            <= 60 => 0,
            <= 120 => 1,
            <= 300 => 2,
            _ => 3,
        };
        TrimIntervalPicker.IsEnabled = s.GameMemoryTrim;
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
        GamePowerPicker.Items.Add(new ComboBoxItem { Content = Loc.T("Leave the plan alone"), Tag = "" });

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
        string scheme = !nothing && useOwnPlan ? RecommendedPlanGuid() : "";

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
    private static (bool Boost, bool Dvr, bool Trim, int Fps) KnobsOf(int tier) => tier switch
    {
        0 => (false, false, false, 0),
        2 => (true, true, false, 1),
        3 => (true, true, true, 2),
        _ => (false, false, false, 1),
    };

    private void OnTierChecked(object sender, RoutedEventArgs e)
    {
        if (_populating || _isLoading?.Invoke() != false || _settings == null) return;
        if (sender is not RadioButton { Tag: string tag } || !int.TryParse(tag, out int tier)) return;
        var (boost, dvr, trim, fps) = KnobsOf(tier);
        Apply(s =>
        {
            s.PerfTier = tier;
            s.GameBoostPriority = boost;
            s.GameDisableDvr = dvr;
            s.GameMemoryTrim = trim;
            s.FpsTier = fps;
        });
        _populating = true;
        BoostSwitch.IsOn = boost;
        DvrSwitch.IsOn = dvr;
        TrimSwitch.IsOn = trim;
        TrimIntervalPicker.IsEnabled = trim;
        _populating = false;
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
