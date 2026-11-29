using System.Diagnostics;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace Atrium.Settings;

/// <summary>Tools: memory upkeep and taskbar repair. Game and uninstall tools are intentionally absent.</summary>
public sealed partial class ToolsPage : UserControl
{
    private Func<BarSettings>? _settings;
    private Func<bool>? _isLoading;
    private Action? _onChanged;
    private bool _populating;

    public ToolsPage()
    {
        InitializeComponent();
        TrimThreshold.Configure(Loc.T("Memory usage threshold"), 30, 95, 1, "%");
        TrimThreshold.UserValueChanged += v =>
        {
            if (_populating || _isLoading?.Invoke() != false || _settings == null) return;
            Apply(s => s.TrimMemoryThreshold = (int)Math.Round(v));
        };
    }

    internal Panel Sections => RootStack;

    internal void Bind(Func<BarSettings> settings, Func<bool> isLoading, Action onChanged)
    {
        _settings = settings;
        _isLoading = isLoading;
        _onChanged = onChanged;
    }

    internal void Load(BarSettings s)
    {
        _populating = true;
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
        TrimStatus.Text = s.GameMemoryTrim
            ? Loc.T("On: the app in front keeps its memory, the ones behind it hand theirs back.")
            : Loc.T("Off: nothing is freed.");
    }

    private void Apply(Action<BarSettings> update)
    {
        if (_populating || _isLoading?.Invoke() != false || _settings == null) return;
        update(_settings());
        _onChanged?.Invoke();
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
}
