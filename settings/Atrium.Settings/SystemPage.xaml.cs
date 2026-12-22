using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace Atrium.Settings;

/// <summary>Language, Windows startup, and shell integration controls.</summary>
public sealed partial class SystemPage : UserControl
{
    private Func<BarSettings>? _settings;
    private Func<bool>? _isLoading;
    private Action? _onChanged;
    private bool _populating;

    public SystemPage()
    {
        InitializeComponent();
    }

    internal event RoutedEventHandler? AdminActionClicked;

    internal void UpdateAdminCard(AdminCardState model)
    {
        AdminStatusText.Text = model.Status;
        AdminNoteText.Text = model.Note;
        AdminActionButton.Visibility = model.ButtonVisible ? Visibility.Visible : Visibility.Collapsed;
        AdminActionButton.Content = model.ButtonText ?? string.Empty;
        AdminActionButton.IsEnabled = model.ButtonEnabled;
    }

    internal void Bind(Func<BarSettings> settings, Func<bool> isLoading, Action onChanged)
    {
        _settings = settings;
        _isLoading = isLoading;
        _onChanged = onChanged;
        PopulateLanguagePicker();
        StartupSwitch.IsEnabled = !CoreClient.Development;
        StartupMethodPicker.IsEnabled = !CoreClient.Development;
        if (CoreClient.Development)
        {
            string tip = Loc.T("Development builds do not change Windows startup.");
            ToolTipService.SetToolTip(StartupSwitch, tip);
            ToolTipService.SetToolTip(StartupMethodPicker, tip);
        }
    }

    internal void Load(BarSettings s)
    {
        HideTaskbarSwitch.IsOn = s.HideTaskbar;
        KeepTaskbarWindowSwitch.IsOn = s.HideTaskbarKeepWindow;
        PeekSwitch.IsOn = s.WindowPeek;
        AltTabSwitch.IsOn = s.AltTabSwitcher;
        WinTabSwitch.IsOn = s.WinTabOverview;
        (s.SwitcherSpeed switch
        { "fastest" => AltTabSpeedFastest, "fast" => AltTabSpeedFast, "slow" => AltTabSpeedSlow, _ => AltTabSpeedNormal }).IsChecked = true;
        (s.OverviewSpeed switch
        { "fastest" => WinTabSpeedFastest, "fast" => WinTabSpeedFast, "slow" => WinTabSpeedSlow, _ => WinTabSpeedNormal }).IsChecked = true;
        ShowSpeedTiles();
        TouchpadSwitch.IsOn = s.TouchpadGestures;
        HideBannersSwitch.IsOn = s.HideBanners;
        WinKeySwitch.IsOn = s.WinKeyStart;
        WinNumbersSwitch.IsOn = s.WinNumbers;
        FastSearchSwitch.IsOn = s.FastSearch;
        FilesExplorerSwitch.IsOn = s.FilesExplorer;
        FilesDefaultSwitch.IsOn = s.FilesDefault;
        ShowFilesDefault();
        RemoteVisibleSwitch.IsOn = s.RemoteVisible;
        PauseDuringGamesSwitch.IsOn = s.PauseDuringGames;
        StartupSwitch.IsOn = s.StartOnLogin;
        UpdateStartupMethodState(s);

        string currentLanguage = s.Language == "zh" ? "zh-Hans" : s.Language;
        LanguagePicker.SelectedIndex = 0;
        for (int i = 0; i < LanguagePicker.Items.Count; i++)
        {
            if (LanguagePicker.Items[i] is ComboBoxItem item && (item.Tag as string) == currentLanguage)
                LanguagePicker.SelectedIndex = i;
        }
    }

    private void UpdateStartupMethodState(BarSettings s)
    {
        string mode = s.StartupMode == "task" ? "task" : "run";
        StartupMethodPicker.SelectedIndex = mode == "task" ? 1 : 0;
        StartupMethodPicker.IsEnabled = !CoreClient.Development && s.StartOnLogin;
    }

    // The picker follows locales/manifest.json: adding a language file and a
    // manifest entry is enough; no code change here.
    private void PopulateLanguagePicker()
    {
        _populating = true;
        LanguagePicker.Items.Clear();
        LanguagePicker.Items.Add(new ComboBoxItem { Content = Loc.T("Follow system"), Tag = "auto" });
        foreach (var (tag, name) in Loc.Languages)
            LanguagePicker.Items.Add(new ComboBoxItem { Content = name, Tag = tag });
        _populating = false;
    }

    private void Apply(Action<BarSettings> update)
    {
        if (_populating || _isLoading?.Invoke() != false || _settings == null) return;
        update(_settings());
        _onChanged?.Invoke();
    }

    private void OnLanguageChanged(object sender, SelectionChangedEventArgs e) =>
        Apply(s => s.Language = (LanguagePicker.SelectedItem as ComboBoxItem)?.Tag as string ?? "auto");

    private void OnStartupToggled(object sender, RoutedEventArgs e)
    {
        Apply(s =>
        {
            s.StartOnLogin = StartupSwitch.IsOn;
            StartupMethodPicker.IsEnabled = !CoreClient.Development && s.StartOnLogin;
        });
    }

    private void OnStartupMethodChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_populating || _isLoading?.Invoke() != false || _settings == null) return;
        if (StartupMethodPicker.SelectedItem is not ComboBoxItem { Tag: string raw }) return;
        string mode = raw == "task" ? "task" : "run";
        if (string.Equals(_settings().StartupMode, mode, StringComparison.Ordinal)) return;
        Apply(s => s.StartupMode = mode);
    }

    private void OnHideTaskbarToggled(object sender, RoutedEventArgs e) => Apply(s => s.HideTaskbar = HideTaskbarSwitch.IsOn);
    private void OnKeepTaskbarWindowToggled(object sender, RoutedEventArgs e) => Apply(s => s.HideTaskbarKeepWindow = KeepTaskbarWindowSwitch.IsOn);
    private void OnPeekToggled(object sender, RoutedEventArgs e) => Apply(s => s.WindowPeek = PeekSwitch.IsOn);
    private void OnAltTabToggled(object sender, RoutedEventArgs e)
    {
        ShowSpeedTiles();
        Apply(s => s.AltTabSwitcher = AltTabSwitch.IsOn);
    }

    private void OnWinTabToggled(object sender, RoutedEventArgs e)
    {
        ShowSpeedTiles();
        Apply(s => s.WinTabOverview = WinTabSwitch.IsOn);
    }

    // As the genie's speed: shown while its switch is on.
    private void ShowSpeedTiles()
    {
        AltTabSpeedTile.Visibility = AltTabSwitch.IsOn ? Visibility.Visible : Visibility.Collapsed;
        WinTabSpeedTile.Visibility = WinTabSwitch.IsOn ? Visibility.Visible : Visibility.Collapsed;
    }

    private void OnAltTabSpeedChecked(object sender, RoutedEventArgs e)
    {
        if (sender is RadioButton { Tag: string t }) Apply(s => s.SwitcherSpeed = t);
    }

    private void OnWinTabSpeedChecked(object sender, RoutedEventArgs e)
    {
        if (sender is RadioButton { Tag: string t }) Apply(s => s.OverviewSpeed = t);
    }
    private void OnTouchpadToggled(object sender, RoutedEventArgs e) => Apply(s => s.TouchpadGestures = TouchpadSwitch.IsOn);
    private void OnHideBannersToggled(object sender, RoutedEventArgs e) => Apply(s => s.HideBanners = HideBannersSwitch.IsOn);
    private void OnWinKeyToggled(object sender, RoutedEventArgs e) => Apply(s => s.WinKeyStart = WinKeySwitch.IsOn);
    private void OnWinNumbersToggled(object sender, RoutedEventArgs e) => Apply(s => s.WinNumbers = WinNumbersSwitch.IsOn);
    private void OnFastSearchToggled(object sender, RoutedEventArgs e) => Apply(s => s.FastSearch = FastSearchSwitch.IsOn);
    private void OnFilesExplorerToggled(object sender, RoutedEventArgs e)
    {
        ShowFilesDefault();
        Apply(s => s.FilesExplorer = FilesExplorerSwitch.IsOn);
    }
    private void OnFilesDefaultToggled(object sender, RoutedEventArgs e) => Apply(s => s.FilesDefault = FilesDefaultSwitch.IsOn);

    // Other programs' folders can only go where WuYou's own do.
    private void ShowFilesDefault() =>
        FilesDefaultSwitch.Visibility = FilesExplorerSwitch.IsOn ? Visibility.Visible : Visibility.Collapsed;

    private void OnRemoteVisibleToggled(object sender, RoutedEventArgs e) => Apply(s => s.RemoteVisible = RemoteVisibleSwitch.IsOn);
    private void OnPauseDuringGamesToggled(object sender, RoutedEventArgs e) => Apply(s => s.PauseDuringGames = PauseDuringGamesSwitch.IsOn);
    private void OnAdminActionClicked(object sender, RoutedEventArgs e) => AdminActionClicked?.Invoke(sender, e);
}
