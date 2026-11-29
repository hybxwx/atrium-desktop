using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace Atrium.Settings;

/// <summary>Stage Manager inspector options and gesture reference.</summary>
public sealed partial class StageInspector : UserControl
{
    private Func<BarSettings>? _settings;
    private Func<bool>? _isLoading;
    private Action<bool, bool>? _onChanged;
    private bool _settingSide;
    private bool _populating;

    public StageInspector()
    {
        InitializeComponent();
        // [CUSTOM] Discrete option sliders instead of segment buttons.
        StageMaxSlider.ConfigureSteps("Windows kept on stage", [Loc.T("One at a time"), Loc.T("Keep them all")]);
        StageSideSlider.ConfigureSteps("Recent apps", [Loc.T("Left side"), Loc.T("Right side")]);
        StageModeSlider.ConfigureSteps("Visibility", [Loc.T("Visible"), Loc.T("Show on hover")]);
        StageMaxSlider.UserValueChanged += OnStageMaxSlider;
        StageSideSlider.UserValueChanged += OnStageSideSlider;
        StageModeSlider.UserValueChanged += OnStageModeSlider;
    }

    internal void Bind(Func<BarSettings> settings, Func<bool> isLoading, Action<bool, bool> onChanged)
    {
        _settings = settings;
        _isLoading = isLoading;
        _onChanged = onChanged;
    }

    internal void Load(BarSettings s)
    {
        _populating = true;
        StageSwitch.IsOn = s.StageManager;
        StageMaxSlider.SetValue(s.StageMaxWindows == 0 ? 0 : 1);
        StageSideSlider.SetValue(s.StageOnRight ? 1 : 0);
        StageModeSlider.SetValue(s.StageAutoHide ? 1 : 0);
        _populating = false;
        StageMinimizeSwitch.IsOn = s.StageMinimize;
        StageDragMergeSwitch.IsOn = s.StageDragMerge;
        StageCloseButtonSwitch.IsOn = s.StageCloseButton;
        StageScrollWrapSwitch.IsOn = s.StageScrollWrap;
        StageAvoidSwitch.IsOn = s.StageAvoid;
    }

    internal void SetSide(bool isRight)
    {
        _settingSide = true;
        StageSideSlider.SetValue(isRight ? 1 : 0);
        _settingSide = false;
    }

    private void Apply(Action<BarSettings> update, bool refreshPreview = false, bool syncWidgets = false)
    {
        if (_settingSide || _isLoading?.Invoke() != false || _settings == null) return;
        update(_settings());
        _onChanged?.Invoke(refreshPreview, syncWidgets);
    }

    private void OnStageToggled(object sender, RoutedEventArgs e) =>
        Apply(s => s.StageManager = StageSwitch.IsOn, refreshPreview: true, syncWidgets: StageSwitch.IsOn);

    // [CUSTOM] Slider handlers. Apply() guards on _isLoading; these also guard on _populating so a
    // programmatic SetValue during Load never writes a setting back.
    private void OnStageMaxSlider(double v)
    {
        if (_populating) return;
        // 0 = one at a time; any positive stored value means "keep every window on stage".
        Apply(s => s.StageMaxWindows = v < 0.5 ? 0 : 4);
    }

    private void OnStageSideSlider(double v)
    {
        if (_populating || _settingSide) return;
        Apply(s => s.StageOnRight = v >= 0.5, refreshPreview: true, syncWidgets: _settings?.Invoke().StageManager == true);
    }

    private void OnStageModeSlider(double v)
    {
        if (_populating) return;
        Apply(s => s.StageAutoHide = v >= 0.5, refreshPreview: true);
    }

    private void OnStageMinimizeToggled(object sender, RoutedEventArgs e) =>
        Apply(s => s.StageMinimize = StageMinimizeSwitch.IsOn);

    private void OnStageDragMergeToggled(object sender, RoutedEventArgs e) =>
        Apply(s => s.StageDragMerge = StageDragMergeSwitch.IsOn);

    private void OnStageAvoidToggled(object sender, RoutedEventArgs e) =>
        Apply(s => s.StageAvoid = StageAvoidSwitch.IsOn);

    private void OnStageCloseButtonToggled(object sender, RoutedEventArgs e) =>
        Apply(s => s.StageCloseButton = StageCloseButtonSwitch.IsOn);

    private void OnStageScrollWrapToggled(object sender, RoutedEventArgs e) =>
        Apply(s => s.StageScrollWrap = StageScrollWrapSwitch.IsOn);

}
