using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;

namespace Atrium.Settings;

// One adjustable parameter: name, value and slider.
public sealed partial class SliderTile : UserControl
{
    private string _unit = "";
    private string? _maxLabel;
    private double _min, _max;
    private string[]? _labels; // [CUSTOM] discrete steps: value -> label shown instead of a number

    public event Action<double>? UserValueChanged;
    public event Action<bool>? Engaged;

    public SliderTile()
    {
        InitializeComponent();
        GotFocus += (_, _) => SetEngaged(true);
        LostFocus += (_, _) => SetEngaged(false);
    }

    public void Configure(string title, double min, double max, double step, string unit, string? maxLabel = null)
    {
        _unit = unit; _maxLabel = maxLabel; _min = min; _max = max;
        TitleText.Text = title;
        Track.Minimum = min; Track.Maximum = max; Track.StepFrequency = step;
        AutomationProperties.SetName(Track, title);
    }

    // [CUSTOM] A slider whose stops are named, e.g. Bottom / Top / Left / Right. `labels[i]` is the
    // text for value `min + i * step`; the track runs from 0 to labels.Length-1.
    public void ConfigureSteps(string title, string[] labels)
    {
        _labels = labels;
        _unit = ""; _maxLabel = null; _min = 0; _max = Math.Max(0, labels.Length - 1);
        TitleText.Text = title;
        Track.Minimum = _min; Track.Maximum = _max; Track.StepFrequency = 1;
        AutomationProperties.SetName(Track, title);
    }

    // In the inspector: a plain row, no card (lit while in use all the same).
    public bool Flat
    {
        get;
        set
        {
            field = value;
            Surface.Style = (Style)Application.Current.Resources[value ? "FlatTileStyle" : "TileStyle"];
            Surface.Background = Tokens.Brush(value ? "TransparentBrush" : "CardBrush");
        }
    }

    // Sets the slider without raising UserValueChanged semantics for the caller (the caller guards with its own flag).
    public void SetValue(double v)
    {
        Track.Value = Math.Clamp(v, _min, _max);
        Refresh(Track.Value);
    }

    private void Refresh(double v)
    {
        if (_labels != null)
        {
            int i = (int)Math.Round(v);
            if (i >= 0 && i < _labels.Length)
            {
                ValueRun.Text = _labels[i];
                UnitRun.Text = "";
                return;
            }
        }
        if (_maxLabel != null && Math.Round(v) >= _max)
        {
            ValueRun.Text = _maxLabel;
            UnitRun.Text = "";
            return;
        }
        ValueRun.Text = Math.Round(v).ToString(System.Globalization.CultureInfo.InvariantCulture);
        UnitRun.Text = _unit is "" or "%" ? _unit : " " + _unit;
    }

    private void OnTrackChanged(object sender, RangeBaseValueChangedEventArgs e)
    {
        Refresh(e.NewValue);
        UserValueChanged?.Invoke(e.NewValue);
    }

    // The tile being adjusted is lit a little (the hero shows that parameter).
    private void SetEngaged(bool on)
    {
        Surface.Background = Tokens.Brush(on ? "TileActiveBrush" : Flat ? "TransparentBrush" : "CardBrush");
        Engaged?.Invoke(on);
    }
}
