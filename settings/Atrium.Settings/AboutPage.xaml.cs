using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Shapes;
using Windows.UI;

namespace Atrium.Settings;

/// <summary>Application metadata, software update status, and settings file path.</summary>
public sealed partial class AboutPage : UserControl
{
    // [CUSTOM] Appearance colour + uninstall live in About, as requested.
    internal event RoutedEventHandler? TintChanged;
    internal uint? PendingTint { get; private set; }
    internal event RoutedEventHandler? UninstallClicked;

    private readonly List<(Ellipse Ring, uint Rgb)> _tintRings = [];

    private static readonly (string Name, uint Rgb)[] KTints =
    [
        ("White", 0xFFFFFF), ("Warm white", 0xFFE6C8), ("Cool blue", 0xD3E6FF),
        ("Rose", 0xFFD0DC), ("Mint", 0xCCF4E0), ("Graphite", 0x2E3138),
    ];

    public AboutPage()
    {
        InitializeComponent();
        foreach (var (name, rgb) in KTints)
        {
            // A selection ring gives immediate feedback that the tap registered, even though the
            // tint itself changes the taskbar/window glass, not this settings window.
            var ring = new Ellipse
            {
                Width = 28,
                Height = 28,
                Stroke = (Brush)Application.Current.Resources["AccentBrush"],
                StrokeThickness = 2,
                Opacity = 0,
            };
            var dot = new Ellipse
            {
                Width = 22,
                Height = 22,
                Fill = new SolidColorBrush(Color.FromArgb(255, (byte)(rgb >> 16), (byte)(rgb >> 8), (byte)rgb)),
                Stroke = (Brush)Application.Current.Resources["CardStrokeBrush"],
                StrokeThickness = 1,
            };
            var button = new Button
            {
                Content = new Grid { Width = 28, Height = 28, Children = { ring, dot } },
                Width = 32,
                Height = 32,
                CornerRadius = new CornerRadius(16),
                Style = (Style)Application.Current.Resources["IconButtonStyle"],
            };
            AutomationProperties.SetName(button, Loc.F("Tint {0}", Loc.T(name)));
            ToolTipService.SetToolTip(button, Loc.T(name));
            button.Click += (_, e) =>
            {
                PendingTint = rgb;
                foreach (var (child, _) in _tintRings)
                    child.Opacity = 0;
                ring.Opacity = 1;
                TintChanged?.Invoke(this, e);
            };
            _tintRings.Add((ring, rgb));
            TintRow.Children.Add(button);
        }
    }

    internal Image LogoImage => AboutLogo;
    internal TextBlock VersionLabel => VersionText;
    internal TextBlock PathLabel => PathText;
    internal TextBlock UpdateStatusText => UpdateStatus;
    internal ProgressRing UpdateProgressRing => UpdateProgress;
    internal Button CheckButton => CheckUpdateButton;
    internal StackPanel ReleaseLinksPanel => ReleaseLinks;
    internal Button InstallButton => InstallRelease;
    internal HyperlinkButton ReleaseNotesLink => ReleaseNotes;
    internal ToggleTile AutoUpdateToggle => AutoUpdateSwitch;
    internal RadioButton SourceForkOption => SourceFork;
    internal RadioButton SourceUpstreamOption => SourceUpstream;

    internal event RoutedEventHandler? CheckForUpdatesClicked;
    internal event RoutedEventHandler? InstallReleaseClicked;
    internal event RoutedEventHandler? AutoUpdateToggled;
    internal event RoutedEventHandler? UpdateSourceChanged;
    private bool _loading;

    internal void Load(BarSettings s)
    {
        // [CUSTOM] Localise the new About strings (XAML holds English source text).
        AppearanceSectionTitle.Text = Loc.T("Appearance colour");
        AppearanceNote.Text = Loc.T("Pick the taskbar glass tint. Applies to the bar and widgets, not this window.");
        UninstallTitle.Text = Loc.T("Remove Atrium");
        UninstallNote.Text = Loc.T("Your personal settings and desktop widget layout are kept.");
        UninstallButton.Content = Loc.T("Uninstall Atrium");
        AutomationProperties.SetName(UninstallButton, Loc.T("Uninstall Atrium"));
        foreach (var (ring, rgb) in _tintRings)
            ring.Opacity = rgb == s.Tint ? 1 : 0;
        _loading = true;
        AutoUpdateSwitch.IsOn = s.AutoUpdate;
        bool upstream = s.UpdateSource == "upstream";
        SourceFork.IsChecked = !upstream;
        SourceUpstream.IsChecked = upstream;
        _loading = false;
        ShowSourceNote(upstream);
        string repo = upstream ? ReleaseInfo.UpstreamRepo : ReleaseInfo.ForkRepo;
        RepoLink.NavigateUri = new Uri("https://github.com/" + repo);
        RepoLinkText.Text = "github.com/" + repo;
    }

    private void ShowSourceNote(bool upstream)
    {
        SourceNote.Text = upstream
            ? Loc.T("Original project: releases from the original author's repository.")
            : Loc.T("This edition: releases from this fork's own repository.");
    }

    private void OnCheckForUpdates(object sender, RoutedEventArgs e) => CheckForUpdatesClicked?.Invoke(sender, e);
    private void OnInstallRelease(object sender, RoutedEventArgs e) => InstallReleaseClicked?.Invoke(sender, e);
    private void OnAutoUpdateToggled(object sender, RoutedEventArgs e) => AutoUpdateToggled?.Invoke(sender, e);
    private void OnUninstall(object sender, RoutedEventArgs e) => UninstallClicked?.Invoke(this, e);

    private void OnSourceChecked(object sender, RoutedEventArgs e)
    {
        if (_loading) return;
        bool upstream = SourceUpstream.IsChecked == true;
        ShowSourceNote(upstream);
        UpdateSourceChanged?.Invoke(sender, e);
    }
}
