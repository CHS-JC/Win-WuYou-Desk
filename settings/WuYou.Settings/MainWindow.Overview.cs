using System.Numerics;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Hosting;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;

namespace WuYou.Settings;

// The first page: what there is, in a few cards, and the search over all settings. Typed into, it lists what it
// finds; a word that means several places (the look, a shortcut) asks first which one is meant. A result opens its
// page, scrolls to the setting and points at it.
public sealed partial class MainWindow
{
    private const int OverviewPage = 21;
    private const int MostResults = 24;

    // A word with several places: what it is called, other words for it, the places to choose from.
    private sealed record Topic(string Title, string Words, List<Place> Places);
    // `Setting`: the row's title there (as shown), if any; `Surface`: whose material.
    private sealed record Place(string Name, int Page, string? Setting = null, MaterialSurface? Surface = null);

    private readonly StackPanel _overview = new() { Visibility = Visibility.Collapsed, Spacing = 24 };
    private readonly TextBox _searchBox = new();
    private readonly StackPanel _searchResults = new() { Spacing = 24, Visibility = Visibility.Collapsed };
    private readonly StackPanel _overviewCards = new() { Spacing = 24 };
    private List<SearchEntry>? _searchIndex;

    private StackPanel BuildOverview()
    {
        _searchBox.PlaceholderText = Loc.T("What are you looking for?");
        _searchBox.FontSize = 16;
        _searchBox.MinHeight = 44;
        _searchBox.Padding = new Thickness(16, 10, 12, 10);
        _searchBox.CornerRadius = new CornerRadius(22);
        AutomationProperties.SetName(_searchBox, Loc.T("Search settings"));
        AutomationProperties.SetAutomationId(_searchBox, "SettingsSearch");
        _searchBox.TextChanged += (_, _) => ShowResults();
        _searchBox.KeyDown += (_, e) =>
        {
            if (e.Key == Windows.System.VirtualKey.Escape && _searchBox.Text.Length > 0) { _searchBox.Text = ""; e.Handled = true; }
            else if (e.Key == Windows.System.VirtualKey.Down) { FocusFirstResult(FocusState.Keyboard); e.Handled = true; }
            else if (e.Key == Windows.System.VirtualKey.Enter && Results().FirstOrDefault() is { } first) { Go(first); e.Handled = true; }
        };
        BuildOverviewCards();
        _overview.Children.Add(_searchBox);
        _overview.Children.Add(_searchResults);
        _overview.Children.Add(_overviewCards);
        CenterStack.Children.Insert(CenterStack.Children.IndexOf(FoldedInspector), _overview);

        var find = new KeyboardAccelerator { Key = Windows.System.VirtualKey.F, Modifiers = Windows.System.VirtualKeyModifiers.Control };
        find.Invoked += (_, e) => { OpenSearch(); e.Handled = true; };
        RootGrid.KeyboardAccelerators.Add(find);
        RootGrid.KeyboardAcceleratorPlacementMode = KeyboardAcceleratorPlacementMode.Hidden;
        return _overview;
    }

    private void OnSearchClicked(object sender, RoutedEventArgs e) => OpenSearch();

    private void OpenSearch()
    {
        SelectPage(OverviewPage);
        DispatcherQueue.TryEnqueue(DispatcherQueuePriority.Low, () =>
        {
            _searchBox.Focus(FocusState.Programmatic);
            _searchBox.SelectAll();
        });
    }

    // ---- What there is ----

    private void BuildOverviewCards()
    {
        var grid = new ResponsiveGrid { MinCellWidth = 236, Gap = 12 };
        foreach (var (glyph, title, text, page) in new (string, string, string, int)[]
        {
            ("\uE718", Loc.T("Taskbar"), Loc.T("Pinned apps, where the bar is, when it hides"), 2),
            ("\uE790", Loc.T("Material"), Loc.T("How the glass looks: for everything, or for one part"), 0),
            ("\uE7C4", Loc.T("Stage Manager"), Loc.T("Windows in groups, side by side, or docked at the screen's edge"), 5),
            ("\uE8FC", Loc.T("Start menu"), Loc.T("Its size, what it shows, how it opens"), 10),
            ("\uE8B7", Loc.T("Rust tools"), Loc.T("File manager, task manager, fast file search"), 20),
            ("\uEA8F", Loc.T("Notifications"), Loc.T("Where messages appear, and how long"), 3),
            ("\uE8A9", Loc.T("Widgets"), Loc.T("Weather, clock, calendar and more on the desktop"), 4),
            ("\uE770", Loc.T("System"), Loc.T("Language, start with Windows, keys and gestures"), 7),
        })
        {
            var words = new StackPanel { Spacing = 2 };
            words.Children.Add(new TextBlock { Text = title, Style = Res<Style>("RowTitleStyle") });
            words.Children.Add(new TextBlock { Text = text, Style = Res<Style>("RowNoteStyle") });
            Grid.SetColumn(words, 1);
            var row = new Grid { ColumnSpacing = 14 };
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            row.Children.Add(Glyph(glyph, 22));
            row.Children.Add(words);
            grid.Children.Add(CardButton(row, title, () => SelectPage(page), 24));
        }
        _overviewCards.Children.Add(Section(Loc.T("Areas"), grid));

        var often = new WrapRow();
        foreach (var place in new Place[]
        {
            new(Loc.T("Start with Windows"), 7, Loc.T("Start with Windows")),
            new(Loc.T("Language"), 7, Loc.T("Interface language")),
            new(Loc.T("Position of the taskbar"), 2, Loc.T("Position")),
            new(Loc.T("Speed of the animations"), 5, Loc.T("Speed of windows coming in")),
            new(Loc.T("Dock windows at the edge"), 5, Loc.T("Dock windows at the edge")),
            new(Loc.T("File manager"), 20, Loc.T("Open folders in WuYou's file manager")),
            new(Loc.T("Check for updates"), 9),
        })
        {
            often.Children.Add(Chip(place));
        }
        _overviewCards.Children.Add(Section(Loc.T("Often looked for"), often));
    }

    private static List<Topic> Topics() =>
    [
        new(Loc.T("Design style"), "design look theme style color colour transparency glass blur stil aussehen farbe transparenz glas designstil 外观 样式 颜色 玻璃",
        [
            new(Loc.T("Everything"), 0, null, MaterialSurface.Global), new(Loc.T("Taskbar"), 0, null, MaterialSurface.Taskbar),
            new(Loc.T("Start menu"), 0, null, MaterialSurface.Start), new(Loc.T("Launchpad"), 0, null, MaterialSurface.Launchpad),
            new(Loc.T("Spotlight"), 0, null, MaterialSurface.Spotlight), new(Loc.T("Widgets"), 0, null, MaterialSurface.Widgets),
            new(Loc.T("Menu bar"), 18), new(Loc.T("Shape and size of the taskbar"), 1),
        ]),
        new(Loc.T("Keyboard shortcuts"), "shortcut hotkey key keys tastenkürzel tastenkombination kurzbefehl hotkey 快捷键",
        [
            new(Loc.T("Stage Manager"), 5, Loc.T("Group and ungroup with Ctrl+Alt+G")), new(Loc.T("Launchpad"), 17, Loc.T("Keyboard shortcut")),
            new(Loc.T("Spotlight"), 19, Loc.T("Keyboard shortcut")), new("Alt+Tab", 7, Loc.T("Switch windows with Alt+Tab")),
            new("Win+Tab", 7, Loc.T("See all windows with Win+Tab")),
        ]),
        new(Loc.T("Animations and speed"), "animation speed motion fast slow tempo geschwindigkeit bewegung schnell langsam 动画 速度",
        [
            new(Loc.T("Stage Manager"), 5, Loc.T("Speed of windows coming in")),
            new("Alt+Tab", 7, Loc.T("Alt+Tab speed")), new("Win+Tab", 7, Loc.T("Win+Tab speed")),
            new(Loc.T("Now Playing"), 15),
        ]),
        new(Loc.T("Position"), "position place edge side corner where rand seite ecke platz 位置",
        [
            new(Loc.T("Taskbar"), 2, Loc.T("Position")), new(Loc.T("Stage Manager"), 5, Loc.T("Recent apps")),
            new(Loc.T("Notifications"), 3, Loc.T("Notification position")),
        ]),
        new(Loc.T("Show or hide"), "hide show visible auto hide ausblenden einblenden verstecken anzeigen sichtbar 隐藏 显示",
        [
            new(Loc.T("Taskbar"), 2, Loc.T("Visibility")), new(Loc.T("Windows' taskbar"), 7, Loc.T("Hide the system taskbar")),
            new(Loc.T("Stage Manager"), 5), new(Loc.T("Menu bar"), 18), new(Loc.T("Tray"), 11), new(Loc.T("Time"), 13), new(Loc.T("Status bar"), 12),
        ]),
    ];

    // ---- The search ----

    private List<SearchEntry> SearchIndex()
    {
        if (_searchIndex != null) return _searchIndex;
        var all = new List<SearchEntry>();
        string[] titles = PageTitles;
        for (int page = 0; page < _mains.Length; page++)
        {
            if (page == OverviewPage || _mains[page] == DesignStack) continue;
            string words = string.Join(' ', SettingsSearch.PageWords.Where(p => Loc.T(p.Key) == titles[page]).Select(p => p.Key + " " + p.Value));
            all.Add(new SearchEntry(titles[page], "", "", "", words, page));
            string group = "";
            foreach (var root in new[] { _mains[page], _sides[page] })
                if (root != null) Collect(root, titles[page], ref group, page, all);
        }
        return _searchIndex = all;
    }

    // The rows of a page, in its order: switches, sliders, and the titles of the others with what they say and offer.
    private static void Collect(DependencyObject at, string area, ref string group, int page, List<SearchEntry> all)
    {
        switch (at)
        {
            case ToggleTile tile:
                Add(all, tile.Title, area, group, tile.Note, page, tile);
                return;
            case SliderTile slider:
                Add(all, slider.Title, area, group, "", page, slider);
                return;
            case RadioButton { Content: string choice } when all.Count > 0 && all[^1].Page == page && all[^1].Target != null:
                all[^1] = all[^1] with { Words = all[^1].Words + " " + choice };
                return;
            case TextBlock text when text.Text.Length > 0:
                if (text.Style == Res<Style>("SectionStyle"))
                {
                    group = text.Text;
                    if (text.Tag is "list") Add(all, text.Text, area, "", "", page, text); // a list, with no row of its own to name it
                }
                else if (text.Style == Res<Style>("RowTitleStyle"))
                {
                    Add(all, text.Text, area, group, "", page, text);
                }
                else if (text.Style == Res<Style>("RowNoteStyle") && all.Count > 0 && all[^1] is { Target: TextBlock, Note: "" } last && last.Page == page)
                {
                    all[^1] = last with { Note = text.Text };
                }
                return;
            case ItemsControl or Button:
                return;
        }
        foreach (var child in Children(at))
            if (child is not UIElement { Visibility: Visibility.Collapsed }) Collect(child, area, ref group, page, all);
    }

    private static void Add(List<SearchEntry> all, string title, string area, string group, string note, int page, object target)
    {
        if (string.IsNullOrWhiteSpace(title)) return;
        string words = string.Join(' ', SettingsSearch.Synonyms.Where(s => Loc.T(s.Key) == title).Select(s => s.Key + " " + s.Value));
        all.Add(new SearchEntry(title, area, group == title || group == area ? "" : group, note, words, page, target));
    }

    // Of a page not shown yet there is no visual tree: its logical children.
    private static IEnumerable<DependencyObject> Children(DependencyObject at)
    {
        switch (at)
        {
            case Panel panel: return [.. panel.Children];
            case Border { Child: { } child }: return [child];
            case UserControl { Content: { } content }: return [content];
            case ContentControl { Content: DependencyObject content }: return [content];
            case ContentPresenter { Content: DependencyObject content }: return [content];
        }
        int n = VisualTreeHelper.GetChildrenCount(at);
        return [.. Enumerable.Range(0, n).Select(i => VisualTreeHelper.GetChild(at, i))];
    }

    private List<SearchEntry> Results() => SettingsSearch.Find(SearchIndex(), e => e, _searchBox.Text, MostResults);

    private void ShowResults()
    {
        bool typed = !string.IsNullOrWhiteSpace(_searchBox.Text);
        _searchResults.Visibility = typed ? Visibility.Visible : Visibility.Collapsed;
        _overviewCards.Visibility = typed ? Visibility.Collapsed : Visibility.Visible;
        _searchResults.Children.Clear();
        if (!typed) return;
        var topics = SettingsSearch.Find(Topics(), t => new SearchEntry(t.Title, "", "", "", t.Words, 0), _searchBox.Text, 2);
        foreach (var topic in topics)
        {
            var choices = new WrapRow();
            foreach (var place in topic.Places) choices.Children.Add(Chip(place));
            var card = new StackPanel { Spacing = 12 };
            card.Children.Add(new TextBlock { Text = Loc.F("{0}: what for?", topic.Title), Style = Res<Style>("RowTitleStyle") });
            card.Children.Add(choices);
            _searchResults.Children.Add(new Border { Style = Res<Style>("TileStyle"), Child = card });
        }
        var found = Results();
        // By page, the page of the best result first.
        foreach (var page in found.GroupBy(e => e.Page))
        {
            var rows = new StackPanel { Spacing = 6 };
            foreach (var entry in page) rows.Children.Add(ResultRow(entry));
            _searchResults.Children.Add(Section(PageTitles[page.Key], rows));
        }
        if (found.Count == 0 && topics.Count == 0)
        {
            _searchResults.Children.Add(new TextBlock
            {
                Text = Loc.T("Nothing found. Try another word, or fewer letters."),
                Style = Res<Style>("SubtitleStyle"),
                Margin = new Thickness(4, 0, 0, 0),
            });
        }
        ContinuousCorners.Install(_searchResults);
    }

    private Button ResultRow(SearchEntry entry)
    {
        var words = new StackPanel { Spacing = 1 };
        words.Children.Add(new TextBlock { Text = entry.Target == null ? Loc.F("Open “{0}”", entry.Title) : entry.Title, Style = Res<Style>("RowTitleStyle") });
        if (entry.Group.Length > 0) words.Children.Add(new TextBlock { Text = entry.Group, Style = Res<Style>("FootnoteStyle") });
        if (entry.Note.Length > 0)
            words.Children.Add(new TextBlock { Text = entry.Note, Style = Res<Style>("RowNoteStyle"), MaxLines = 2, TextTrimming = TextTrimming.WordEllipsis });
        var row = new Grid { ColumnSpacing = 12 };
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        var go = Glyph("\uE76C", 12);
        Grid.SetColumn(go, 1);
        row.Children.Add(words);
        row.Children.Add(go);
        return CardButton(row, $"{entry.Title}, {entry.Area}", () => Go(entry), 18);
    }

    private void FocusFirstResult(FocusState how)
    {
        DependencyObject from = _searchResults.Visibility == Visibility.Visible ? _searchResults : _overviewCards;
        if (FocusManager.FindFirstFocusableElement(from) is Control first) first.Focus(how);
    }

    // ---- Going there ----

    private void Go(SearchEntry entry)
    {
        SelectPage(entry.Page);
        if (entry.Target is FrameworkElement target) PointAt(target);
    }

    private void Go(Place place)
    {
        SelectPage(place.Page);
        if (place.Surface is { } surface)
        {
            foreach (var choice in MaterialTargets.Children.OfType<RadioButton>())
                if (choice.Tag as string == surface.ToString()) choice.IsChecked = true;
        }
        if (place.Setting is { } title && SearchIndex().FirstOrDefault(e => e.Page == place.Page && e.Title == title)?.Target is FrameworkElement target)
            PointAt(target);
    }

    // Once the page is laid out: scrolled to, its control focused (the ring says where), and a blink for the eye.
    private void PointAt(FrameworkElement row, int tries = 0)
    {
        DispatcherQueue.TryEnqueue(DispatcherQueuePriority.Low, async () =>
        {
            await Task.Delay(tries == 0 ? 60 : 120);
            if (_session.Closed) return;
            if (row.ActualHeight <= 0)
            {
                if (tries < 4) PointAt(row, tries + 1);
                return;
            }
            DependencyObject card = row;
            while (row is TextBlock && VisualTreeHelper.GetParent(card) is { } parent && parent != CenterStack &&
                   FocusManager.FindFirstFocusableElement(card) == null)
            {
                card = parent;
            }
            row.StartBringIntoView(new BringIntoViewOptions { AnimationDesired = true, VerticalAlignmentRatio = 0.3 });
            if (FocusManager.FindFirstFocusableElement(card) is Control control) control.Focus(FocusState.Keyboard);
            if (card is UIElement shown) Blink(shown);
        });
    }

    private static void Blink(UIElement element)
    {
        var visual = ElementCompositionPreview.GetElementVisual(element);
        var ease = visual.Compositor.CreateCubicBezierEasingFunction(new Vector2(0.4f, 0), new Vector2(0.6f, 1));
        var blink = visual.Compositor.CreateScalarKeyFrameAnimation();
        blink.InsertKeyFrame(0.25f, 0.35f, ease);
        blink.InsertKeyFrame(0.5f, 1, ease);
        blink.InsertKeyFrame(0.75f, 0.35f, ease);
        blink.InsertKeyFrame(1, 1, ease);
        blink.Duration = TimeSpan.FromMilliseconds(1100);
        blink.DelayTime = TimeSpan.FromMilliseconds(260); // after the scroll
        visual.StartAnimation("Opacity", blink);
    }

    // ---- Its parts ----

    private static T Res<T>(string key) => (T)Application.Current.Resources[key];

    private static FontIcon Glyph(string glyph, double size) => new()
    {
        Glyph = glyph,
        FontSize = size,
        VerticalAlignment = VerticalAlignment.Center,
        Foreground = Tokens.Brush("InkSecondaryBrush"),
    };

    private static StackPanel Section(string title, UIElement content)
    {
        var section = new StackPanel();
        section.Children.Add(new TextBlock { Text = title, Style = Res<Style>("SectionStyle") });
        section.Children.Add(content);
        return section;
    }

    private static Button CardButton(UIElement content, string name, Action click, double radius)
    {
        var button = new Button
        {
            Content = content,
            HorizontalAlignment = HorizontalAlignment.Stretch,
            VerticalAlignment = VerticalAlignment.Stretch,
            HorizontalContentAlignment = HorizontalAlignment.Stretch,
            Padding = new Thickness(18, 13, 18, 14),
            CornerRadius = new CornerRadius(radius),
        };
        AutomationProperties.SetName(button, name);
        button.Click += (_, _) => click();
        return button;
    }

    private Button Chip(Place place)
    {
        var chip = new Button { Content = place.Name };
        AutomationProperties.SetName(chip, place.Name);
        chip.Click += (_, _) => Go(place);
        return chip;
    }
}

// Children in lines, as many beside each other as fit.
public sealed partial class WrapRow : Panel
{
    private const double Gap = 8;

    protected override Windows.Foundation.Size MeasureOverride(Windows.Foundation.Size availableSize) => Lay(availableSize.Width, false);

    protected override Windows.Foundation.Size ArrangeOverride(Windows.Foundation.Size finalSize)
    {
        Lay(finalSize.Width, true);
        return finalSize;
    }

    private Windows.Foundation.Size Lay(double width, bool arrange)
    {
        double x = 0, y = 0, line = 0, widest = 0;
        foreach (var child in Children)
        {
            if (!arrange) child.Measure(new Windows.Foundation.Size(width, double.PositiveInfinity));
            var size = child.DesiredSize;
            if (x > 0 && x + size.Width > width + 0.5) { x = 0; y += line + Gap; line = 0; }
            if (arrange) child.Arrange(new Windows.Foundation.Rect(x, y, Math.Min(size.Width, width), size.Height));
            x += size.Width + Gap;
            line = Math.Max(line, size.Height);
            widest = Math.Max(widest, x - Gap);
        }
        return new Windows.Foundation.Size(double.IsInfinity(width) ? widest : Math.Min(widest, width), y + line);
    }
}
