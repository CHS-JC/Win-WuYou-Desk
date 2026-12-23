using System.Diagnostics;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace WuYou.Settings;

/// <summary>WuYou's Rust programs in place of parts of Windows, and what becomes of Explorer meanwhile.</summary>
public sealed partial class RustToolsPage : UserControl
{
    private readonly DispatcherTimer _timer = new() { Interval = TimeSpan.FromSeconds(3) };
    private Func<BarSettings>? _settings;
    private Func<bool>? _isLoading;
    private Action? _onChanged;
    private bool _reading;

    public RustToolsPage()
    {
        InitializeComponent();
        _timer.Tick += (_, _) => ReadMemory();
        Unloaded += (_, _) => _timer.Stop();
    }

    internal void Bind(Func<BarSettings> settings, Func<bool> isLoading, Action onChanged)
    {
        _settings = settings;
        _isLoading = isLoading;
        _onChanged = onChanged;
    }

    internal void Load(BarSettings s)
    {
        FilesExplorerSwitch.IsOn = s.FilesExplorer;
        FilesDefaultSwitch.IsOn = s.FilesDefault;
        FilesDialogsSwitch.IsOn = s.FilesDialogs;
        ShowFilesTiles();
        FastSearchSwitch.IsOn = s.FastSearch;
        TaskManagerSwitch.IsOn = s.TaskManager;
        (s.ExplorerMode switch { "normal" => ExplorerNormal, "off" => ExplorerOff, _ => ExplorerLight }).IsChecked = true;
    }

    // The page has come up: what each program takes, read while it is on show.
    internal void Shown()
    {
        ReadMemory();
        _timer.Start();
    }

    private async void ReadMemory()
    {
        if (Visibility != Visibility.Visible) { _timer.Stop(); return; }
        if (_reading) return;
        _reading = true;
        try
        {
            string[] names = ["WuYouFiles", "WuYouSearch", "WuYouTasks", "explorer"];
            long?[] used = await Task.Run(() => names.Select(MemoryOf).ToArray());
            TextBlock[] labels = [FilesUse, SearchUse, TasksUse, ExplorerUse];
            for (int i = 0; i < labels.Length; i++)
                labels[i].Text = used[i] is { } bytes ? Loc.F("{0} MB now", Math.Max(1, bytes >> 20)) : Loc.T("Not running");
        }
        finally { _reading = false; }
    }

    // The memory of its processes in this session, as they hold it in RAM; null: none runs.
    private static long? MemoryOf(string name)
    {
        long? sum = null;
        using var self = Process.GetCurrentProcess();
        foreach (var process in Process.GetProcessesByName(name))
        {
            using (process)
            {
                try
                {
                    if (process.SessionId == self.SessionId) sum = (sum ?? 0) + process.WorkingSet64;
                }
                catch (InvalidOperationException) { } // it has just ended
                catch (System.ComponentModel.Win32Exception) { }
            }
        }
        return sum;
    }

    private void Apply(Action<BarSettings> change)
    {
        if (_isLoading?.Invoke() != false || _settings == null) return;
        change(_settings());
        _onChanged?.Invoke();
    }

    private void OnFilesExplorerToggled(object sender, RoutedEventArgs e)
    {
        ShowFilesTiles();
        Apply(s => s.FilesExplorer = FilesExplorerSwitch.IsOn);
    }

    // Other programs' folders and dialogs can only go where WuYou's own folders do.
    private void ShowFilesTiles() =>
        FilesDefaultTile.Visibility = FilesDialogsTile.Visibility = FilesExplorerSwitch.IsOn ? Visibility.Visible : Visibility.Collapsed;

    private void OnFilesDefaultToggled(object sender, RoutedEventArgs e) => Apply(s => s.FilesDefault = FilesDefaultSwitch.IsOn);
    private void OnFilesDialogsToggled(object sender, RoutedEventArgs e) => Apply(s => s.FilesDialogs = FilesDialogsSwitch.IsOn);
    private void OnFastSearchToggled(object sender, RoutedEventArgs e) => Apply(s => s.FastSearch = FastSearchSwitch.IsOn);
    private void OnTaskManagerToggled(object sender, RoutedEventArgs e) => Apply(s => s.TaskManager = TaskManagerSwitch.IsOn);

    private void OnExplorerChecked(object sender, RoutedEventArgs e)
    {
        if (sender is RadioButton { Tag: string mode }) Apply(s => s.ExplorerMode = mode);
    }
}
