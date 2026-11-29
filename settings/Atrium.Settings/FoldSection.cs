using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;

namespace Atrium.Settings;

// A collapsible shelf used on the Tools page: a tappable title with a chevron, and a body that
// stays folded until the title is tapped. Everything is folded by default, so a page with many
// groups reads as a short menu rather than a long wall of settings.
public sealed partial class FoldSection : UserControl
{
    private readonly Border _card = new();
    private readonly Grid _head = new()
    {
        Padding = new Thickness(18, 14, 18, 14),
        Background = new SolidColorBrush(Microsoft.UI.Colors.Transparent),
    };
    private readonly TextBlock _title = new();
    private readonly TextBlock _glyph = new();
    private readonly TextBlock _count = new();
    private readonly StackPanel _body = new() { Spacing = 12, Visibility = Visibility.Collapsed };

    public FoldSection()
    {
        IsTabStop = false;
        _title.Style = Res<Style>("RowTitleStyle");
        _title.VerticalAlignment = VerticalAlignment.Center;
        _title.TextTrimming = TextTrimming.None;
        _title.TextWrapping = TextWrapping.NoWrap;
        _glyph.FontFamily = new FontFamily("Segoe Fluent Icons, Segoe MDL2 Assets");
        _glyph.FontSize = 13;
        _glyph.VerticalAlignment = VerticalAlignment.Center;
        _glyph.Text = "\uE76B"; // chevron down
        _glyph.Foreground = Tokens.Brush("InkSecondaryBrush");
        _count.FontSize = 12;
        _count.VerticalAlignment = VerticalAlignment.Center;
        _count.Foreground = Tokens.Brush("InkSecondaryBrush");
        _count.Margin = new Thickness(8, 0, 0, 0);

        _head.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        _head.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        _head.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        _head.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(_glyph, 0);
        Grid.SetColumn(_title, 1);
        Grid.SetColumn(_count, 3);
        _head.Children.Add(_glyph);
        _head.Children.Add(_title);
        _head.Children.Add(_count);
        _head.PointerEntered += (_, _) => _head.Background = Tokens.Brush("HoverBrush");
        _head.PointerExited += (_, _) => _head.Background = new SolidColorBrush(Microsoft.UI.Colors.Transparent);
        _head.Tapped += (_, _) => IsExpanded = !IsExpanded;

        var stack = new StackPanel { Spacing = 0 };
        stack.Children.Add(_head);
        var bodyWrap = new Border { Padding = new Thickness(18, 0, 18, 16), Child = _body };
        stack.Children.Add(bodyWrap);

        _card.Child = stack;
        _card.Style = Res<Style>("GroupStyle");
        Content = _card;
    }

    private static T Res<T>(string key) => (T)Application.Current.Resources[key];

    public string Header
    {
        get => _title.Text;
        set { _title.Text = value; _title.Visibility = string.IsNullOrEmpty(value) ? Visibility.Collapsed : Visibility.Visible; }
    }

    // A short hint on the right of the title (e.g. "3 items"), optional.
    public string Badge
    {
        get => _count.Text;
        set { _count.Text = value; _count.Visibility = string.IsNullOrEmpty(value) ? Visibility.Collapsed : Visibility.Visible; }
    }

    // The children are given in XAML as <local:FoldSection.Body> ... </local:FoldSection.Body>.
    public UIElement? Body
    {
        get => _body.Children.Count > 0 ? _body.Children[0] : null;
        set
        {
            _body.Children.Clear();
            if (value != null) _body.Children.Add(value);
        }
    }

    public bool IsExpanded
    {
        get;
        set
        {
            field = value;
            _body.Visibility = value ? Visibility.Visible : Visibility.Collapsed;
            _glyph.Text = value ? "\uE70D" : "\uE76B"; // chevron up / down
        }
    }
}
