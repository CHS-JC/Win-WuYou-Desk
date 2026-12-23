using System.Collections.ObjectModel;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace WuYou.Settings;

// The apps with a window docked at the screen's edge (edgeDockApps), on Stage Manager's page.
public sealed partial class MainWindow
{
    private const int MostDocked = 16;
    private readonly ObservableCollection<ExcludedVm> _dockedApps = [];

    private void RebuildDocked()
    {
        var entries = CurrentSettings.EdgeDockApps;
        if (!_dockedApps.SelectMany(vm => vm.Entries).SequenceEqual(entries, StringComparer.OrdinalIgnoreCase))
        {
            _dockedApps.Clear();
            foreach (string entry in entries)
            {
                bool path = entry.Contains('\\');
                bool program = entry.EndsWith(".exe", StringComparison.OrdinalIgnoreCase) && !path;
                string icon = path ? entry : entry.Contains('!') ? @"shell:AppsFolder\" + entry : "";
                _dockedApps.Add(new ExcludedVm(RemoveDocked, ExcludedTitle(entry), icon, program ? [entry] : [], [entry]));
            }
            foreach (var vm in _dockedApps) _ = LoadRowIconAsync(vm);
        }
        RefreshDocked();
    }

    private void RefreshDocked()
    {
        DockedEmpty.Visibility = _dockedApps.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        DockedList.Visibility = _dockedApps.Count == 0 ? Visibility.Collapsed : Visibility.Visible;
    }

    private void SyncDocked()
    {
        CurrentSettings.EdgeDockApps = [.. _dockedApps.SelectMany(vm => vm.Entries)];
        RefreshDocked();
        Changed();
    }

    private void RemoveDocked(ExcludedVm vm)
    {
        if (_dockedApps.Remove(vm)) SyncDocked();
    }

    private async void OnAddDocked(object sender, RoutedEventArgs e)
    {
        var button = (Button)sender;
        button.IsEnabled = false;
        List<PickedApp>? picked;
        try { picked = await _client.PickAppsAsync("edge"); }
        finally { if (!_session.Closed) button.IsEnabled = true; }
        if (_session.Closed) return;
        ExcludedVm? last = null;
        var seen = new HashSet<string>(CurrentSettings.EdgeDockApps, StringComparer.OrdinalIgnoreCase);
        foreach (var app in picked ?? [])
        {
            string entry = app.StageEntry;
            if (entry.Length == 0 || _dockedApps.Count >= MostDocked || !seen.Add(entry)) continue;
            if (app.Exe.Length > 0 && entry.EndsWith(".exe", StringComparison.OrdinalIgnoreCase)) lock (ProgramPaths) ProgramPaths[entry] = app.Exe;
            string icon = app.Path.Length > 0 ? app.Path : app.Aumid.Length > 0 ? @"shell:AppsFolder\" + app.Aumid : "";
            last = new ExcludedVm(RemoveDocked, app.Name.Length > 0 ? app.Name : ExcludedTitle(entry), icon, [], [entry], named: app.Name.Length > 0);
            _dockedApps.Add(last);
            _ = LoadRowIconAsync(last);
        }
        if (last != null) SyncDocked();
    }
}
