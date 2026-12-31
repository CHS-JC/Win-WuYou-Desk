using System.Numerics;
using System.Runtime.InteropServices;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;

namespace WuYou.Settings;

public sealed partial class MainWindow
{
    [StructLayout(LayoutKind.Sequential)]
    private struct MonitorRect { public int Left, Top, Right, Bottom; }

    [StructLayout(LayoutKind.Sequential)]
    private struct MonitorInfo { public int Size; public MonitorRect Bounds, Work; public uint Flags; }

    [DllImport("user32.dll")] private static extern uint GetDpiForWindow(IntPtr hwnd);
    [DllImport("user32.dll")] private static extern IntPtr MonitorFromWindow(IntPtr hwnd, uint flags);
    [DllImport("user32.dll", EntryPoint = "GetMonitorInfoW")] private static extern bool GetMonitorInfo(IntPtr monitor, ref MonitorInfo info);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern bool SetProp(IntPtr hwnd, string name, IntPtr data);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern IntPtr RemoveProp(IntPtr hwnd, string name);
    [DllImport("user32.dll")] private static extern bool IsZoomed(IntPtr hwnd);
    [DllImport("user32.dll")] private static extern bool IsIconic(IntPtr hwnd);
    [DllImport("user32.dll", EntryPoint = "PostMessageW")] private static extern bool PostMessage(IntPtr hwnd, uint message, UIntPtr wparam, IntPtr lparam);
    private delegate IntPtr SubclassProc(IntPtr hwnd, uint message, UIntPtr wparam, IntPtr lparam, UIntPtr id, UIntPtr data);
    [DllImport("comctl32.dll")] private static extern bool SetWindowSubclass(IntPtr hwnd, SubclassProc proc, UIntPtr id, UIntPtr data);
    [DllImport("comctl32.dll")] private static extern bool RemoveWindowSubclass(IntPtr hwnd, SubclassProc proc, UIntPtr id);
    [DllImport("comctl32.dll")] private static extern IntPtr DefSubclassProc(IntPtr hwnd, uint message, UIntPtr wparam, IntPtr lparam);
    private readonly SubclassProc? _updateMessage;

    // Half a screen, or a third of a large one (Work&Flow lays windows beside each other): the close button is
    // always in reach.
    private const double MinWidthDip = 520, MinHeightDip = 440;

    // Asked for at every change of the window's size or place (WM_GETMINMAXINFO), never told ahead: the presenter's own
    // PreferredMinimumWidth, set while the window was just being maximized or moved, set it going anew each time.
    private static void KeepMinimumSize(IntPtr hwnd, IntPtr minMaxInfo)
    {
        const int MinTrackX = 24, MinTrackY = 28; // MINMAXINFO.ptMinTrackSize
        uint dpi = GetDpiForWindow(hwnd);
        double scale = (dpi > 0 ? dpi : 96) / 96.0;
        int width = (int)(MinWidthDip * scale), height = (int)(MinHeightDip * scale);
        var info = new MonitorInfo { Size = Marshal.SizeOf<MonitorInfo>() };
        nint monitor = MonitorFromWindow(hwnd, 2 /* MONITOR_DEFAULTTONEAREST */);
        if (monitor != IntPtr.Zero && GetMonitorInfo(monitor, ref info))
        {
            width = Math.Min(width, info.Work.Right - info.Work.Left);
            height = Math.Min(height, info.Work.Bottom - info.Work.Top);
        }
        Marshal.WriteInt32(minMaxInfo, MinTrackX, Math.Max(width, Marshal.ReadInt32(minMaxInfo, MinTrackX)));
        Marshal.WriteInt32(minMaxInfo, MinTrackY, Math.Max(height, Marshal.ReadInt32(minMaxInfo, MinTrackY)));
    }

    private int _maximizeClicks;
    private bool? _maximizedAtPress;

    // The maximize button was let go: if the window is still as it was a moment later, whatever kept it so, it is asked once
    // more the plain way.
    private async void SeeMaximized(IntPtr hwnd, bool letGo)
    {
        int click = ++_maximizeClicks;
        if (!letGo) _maximizedAtPress = IsZoomed(hwnd); // as it is let go it may be on its way already
        if (!letGo || _maximizedAtPress is not bool before) return;
        _maximizedAtPress = null;
        await Task.Delay(700);
        if (_session.Closed || click != _maximizeClicks || IsIconic(hwnd) || IsZoomed(hwnd) != before) return;
        PostMessage(hwnd, 0x0112 /* WM_SYSCOMMAND */, before ? 0xF120u /* SC_RESTORE */ : 0xF030u /* SC_MAXIMIZE */, IntPtr.Zero);
    }

    // ---- Pages ----

    // The navigation's items name their pages (Tag): the bar's parts sit under it, numbered after the others.
    private void OnNavChanged(object sender, SelectionChangedEventArgs e)
    {
        if (Nav.SelectedItem is ListViewItem { Tag: string tag } && int.TryParse(tag, out int page)) ShowPage(page);
    }

    private void SelectPage(int page)
    {
        foreach (object? item in Nav.Items)
            if (item is ListViewItem { Tag: string tag } li && tag == page.ToString()) { Nav.SelectedItem = li; return; }
    }

    // A page is its workspace part (under the title, with the live preview on the first three) and its
    // inspector part; pages without parameters of their own (system, design, about) take the full width.
    private void ShowPage(int index)
    {
        if (_page == 8 && index != 8) StopDesignAnimations();
        if (index != MaterialPage) ReturnLent(); // its page shows the stage lent to the material page
        _page = index;
        for (int i = 0; i < _mains.Length; i++)
        {
            _mains[i].Visibility = i == index ? Visibility.Visible : Visibility.Collapsed;
            if (_sides[i] is { } side) side.Visibility = i == index ? Visibility.Visible : Visibility.Collapsed;
        }
        PageTitle.Text = PageTitles[index];
        HeroBlock.Visibility = HeroShown(index) ? Visibility.Visible : Visibility.Collapsed;
        MaterialTargetBar.Visibility = index == MaterialPage ? Visibility.Visible : Visibility.Collapsed;
        LoupeToggle.Visibility = index == 0 ? Visibility.Visible : Visibility.Collapsed;
        Loupe.Visibility = index == 0 && HeroShown(index) && LoupeSwitch.IsOn ? Visibility.Visible : Visibility.Collapsed;
        // The design page reads wider than a settings page.
        CenterStack.MaxWidth = _mains[index] == DesignStack ? 1280 : 1120;
        ArrangeInspector();
        if (!_windowLoaded) return;
        ActivatePageAfterLoad(index);
    }

    private void ActivateCurrentPageAfterLoad() => ActivatePageAfterLoad(_page);

    private void RefreshLoadedPreviews(bool fromLoad)
    {
        if (!_windowLoaded) return;
        UpdateHero();
        UpdateCustomSwatch();
        if (_page == 3) ShowNotifyPreview(false);
        if (fromLoad && _page == 4) { ShowWidgetMap(); RefreshGallery(); }
        if (_page == MaterialPage && _materialSurface == MaterialSurface.Widgets) ShowWidgetMap(); // its glass follows the material
        if (MaterialScenePage >= 0) ShowModulePreview(MaterialScenePage);
        if (_page == 5)
        {
            if (fromLoad) ShowStagePreview(false);
            else StageRenderGlass(StageCanvas.Width, StageCanvas.Height);
        }
        if (_page >= 10) ShowModulePreview(_page);
    }

    private void ActivatePageAfterLoad(int index)
    {
        if (_mains[index] == DesignStack)
        {
            BuildDesignPage();
            RefreshDesignDetails(); // the "current" column follows the settings
        }
        if (_mains[index] == MainWidgets)
        {
            if (WidgetGallery.Children.Count == 0) BuildWidgetGallery(); // built when first shown
            else RefreshGallery();
            ShowWidgetMap();
        }
        if (_mains[index] == MainNotify) ShowNotifyPreview(true);
        if (_mains[index] == MainStatus)
        {
            if (ModuleGallery.Children.Count == 0) BuildModuleGallery();
            else RefreshModuleGallery();
        }
        if (_mains[index] == MainStage) ShowStagePreview(true);
        if (_mains[index] == MainDisplays) RefreshDisplays();
        if (_mains[index] == MainSystem) EnsureAdminCard();
        if (_mains[index] == MainTools) MainTools.Shown();
        if (_mains[index] == MainMenuBar) RefreshMenuBarPreview();
        if (index is >= 10 and not OverviewPage) EnterModulePage(index);
        else LeaveModulePages();
        if (index == MaterialPage) ShowMaterialPreview();
        ContinuousCorners.Install(_mains[index]);
        // Pages and the inspector are created/reparented lazily; translate the
        // one being shown now, so a language switch does not wait for a restart.
        Loc.Localize(_mains[index]);
        if (_sides[index] is { } pageSide) Loc.Localize(pageSide);
        Loc.Localize(InspectorStack);
        Loc.Localize(FoldedInspector);
        CenterScroll.ChangeView(null, 0, null, true);
        InspectorScroll.ChangeView(null, 0, null, true);
        if (HeroShown(index)) UpdateHero();
        if (index == 0) UpdateCustomSwatch();
        AnimateIn(_mains[index]);
        if (_sides[index] is { } shown) AnimateIn(shown);
    }

    // The inspector: its own column when there is room for the workspace beside it, else folded
    // under the workspace (the groups move, keeping their state).
    private const double FoldBelow = 900;

    private void OnContentSizeChanged(object sender, SizeChangedEventArgs e)
    {
        bool folded = e.NewSize.Width < FoldBelow;
        if (folded == _folded && _mains.Length > 0) return;
        _folded = folded;
        if (folded)
        {
            InspectorScroll.Content = null;
            InspectorStack.Margin = new Thickness(0, 8, 0, 0);
            FoldedInspector.Child = InspectorStack;
        }
        else
        {
            FoldedInspector.Child = null;
            InspectorStack.ClearValue(FrameworkElement.MarginProperty);
            InspectorScroll.Content = InspectorStack;
        }
        ArrangeInspector();
    }

    private void ArrangeInspector()
    {
        bool has = _sides.Length > _page && _sides[_page] != null;
        InspectorPane.Visibility = has && !_folded ? Visibility.Visible : Visibility.Collapsed;
        FoldedInspector.Visibility = has && _folded ? Visibility.Visible : Visibility.Collapsed;
    }

    // The sidebar: names and icons, or in a narrow window only the icons, their names on hover.
    private const double RailBelow = 860, SidebarWidth = 256, RailWidth = 68;
    private bool? _rail;

    private void OnRootSizeChanged(object sender, SizeChangedEventArgs e)
    {
        bool rail = e.NewSize.Width < RailBelow;
        if (rail == _rail) return;
        _rail = rail;
        SidebarColumn.Width = new GridLength(rail ? RailWidth : SidebarWidth);
        Sidebar.Padding = rail ? new Thickness(8, 12, 0, 0) : new Thickness(12, 16, 12, 0);
        TitleRow.Margin = new Thickness(rail ? 20 : 22, 0, 0, 0);
        var names = rail ? Visibility.Collapsed : Visibility.Visible;
        TitleName.Visibility = StatusTitle.Visibility = StatusMessage.Visibility = StatusDot.Visibility = DirtyText.Visibility = names;
        SearchLabel.Compact = rail;
        SearchButton.Padding = rail ? new Thickness(14, 6, 0, 7) : new Thickness(12, 6, 12, 7);
        ToolTipService.SetToolTip(SearchButton, rail ? SearchLabel.Text : null);
        foreach (var item in Nav.Items.OfType<ListViewItem>())
        {
            if (item.Content is not NavLabel label) { item.Visibility = names; continue; } // a section's title
            label.Compact = rail;
            ToolTipService.SetToolTip(item, rail ? label.Text : null);
        }
        SidebarFooter.Margin = rail ? new Thickness(0, 0, 12, 18) : new Thickness(10, 0, 18, 18);
        StatusRow.ColumnSpacing = rail ? 0 : 8; // the switch alone: beside empty columns the rail would cut it off
        CoreSwitch.HorizontalAlignment = rail ? HorizontalAlignment.Center : HorizontalAlignment.Right;
        UpdateAvailableButton.Padding = rail ? new Thickness(0, 6, 0, 7) : new Thickness(16, 6, 16, 7);
        UpdateAvailableButton.Content = rail ? new FontIcon { Glyph = "\uE896", FontSize = 14 } : Loc.T("Update available");
        RevertButton.Content = rail ? new FontIcon { Glyph = "\uE7A7", FontSize = 14 } : Loc.T("Revert");
        ToolTipService.SetToolTip(RevertButton, rail ? Loc.T("Revert") : null);
        UpdateSidebarFade(false);
    }

    // Every page uses the viewport width, including pages with small intrinsic content.
    private void OnWorkspaceSizeChanged(object sender, SizeChangedEventArgs e)
    {
        double side = e.NewSize.Width < 620 ? 18 : 32;
        if (CenterStack.Margin.Left != side) CenterStack.Margin = new Thickness(side, 24, side, CenterStack.Margin.Bottom);
        CenterStack.Width = Math.Max(0, e.NewSize.Width - CenterStack.Margin.Left - CenterStack.Margin.Right);
    }

    // The previews keep a natural proportion as the workspace widens.
    private void OnCenterSizeChanged(object sender, SizeChangedEventArgs e)
    {
        double w = e.NewSize.Width;
        HeroFrame.Height = Math.Clamp(Math.Round(w * 0.52), 280, 580);
        NotifyStage.Height = MainMenuBar.MenuBarStage.Height = Math.Clamp(Math.Round(w * 0.42), 260, 440); // a strip of screen, as the notifications
    }

    private void OnLoupeToggled(object sender, RoutedEventArgs e)
    {
        Loupe.Visibility = _page == 0 && HeroShown(_page) && LoupeSwitch.IsOn ? Visibility.Visible : Visibility.Collapsed;
        if (Loupe.Visibility == Visibility.Collapsed)
        {
            _loupeBrush.ImageSource = null;
            _loupeBmp = null;
        }
        UpdateHero();
    }

    // Fade and rise a few pixels; the transitions are attached one tick later so the start values stick.
    private void AnimateIn(UIElement e)
    {
        e.OpacityTransition = null;
        e.TranslationTransition = null;
        e.Opacity = 0;
        e.Translation = new Vector3(0, 10, 0);
        DispatcherQueue.TryEnqueue(DispatcherQueuePriority.Low, () =>
        {
            e.OpacityTransition = new ScalarTransition { Duration = TimeSpan.FromMilliseconds(240) };
            e.TranslationTransition = new Vector3Transition { Duration = TimeSpan.FromMilliseconds(300) };
            e.Opacity = 1;
            e.Translation = Vector3.Zero;
        });
    }

    // The sidebar is a virtualizing list; its entries are set directly so they
    // follow the language even before the first list container is realized.
    private void LocalizeNav()
    {
        foreach (object? entry in Nav.Items)
        {
            if (entry is not ListViewItem item) continue;
            if (item.Content is NavLabel label) label.Text = Loc.T(label.Text);
            else if (item.Content is TextBlock section) section.Text = Loc.T(section.Text); // a section's title
            string name = AutomationProperties.GetName(item);
            if (!string.IsNullOrEmpty(name)) AutomationProperties.SetName(item, Loc.T(name));
        }
    }

    // A template's elements are created after the window: localize each one as it loads.
    private void OnLocalizeTemplate(object sender, RoutedEventArgs e)
    {
        if (sender is DependencyObject root) Loc.LocalizeTemplateControls(root);
    }

    private async void OnClosing(AppWindow sender, AppWindowClosingEventArgs args)
    {
        args.Cancel = true;
        await CloseRequestedAsync();
    }

    // Window.Close does not raise AppWindow.Closing. Both the title-bar close
    // and update button explicitly use the same save/exit path before calling it.
    private async Task CloseRequestedAsync()
    {
        if (_closePending) return;
        if (_coreChanging) { _closeAfterCore = true; return; }
        if (_dialog != null) // a close while a dialog is up dismisses the dialog
        {
            _dialog.Hide();
            return;
        }
        _closePending = true;
        try
        {
            if (_session.HasUnsavedChanges)
            {
                var dialog = new ContentDialog
                {
                    Title = Loc.T("Save changes?"),
                    Content = Loc.T("Unsaved changes will be discarded when this window closes."),
                    PrimaryButtonText = Loc.T("Save"),
                    SecondaryButtonText = Loc.T("Don't save"),
                    CloseButtonText = Loc.T("Cancel"),
                    DefaultButton = ContentDialogButton.Primary,
                };
                var result = await AskAsync(dialog);
                if (result == ContentDialogResult.None) { _restartUpdate = null; return; }
                if (result == ContentDialogResult.Primary && !await SaveAsync()) { _restartUpdate = null; return; }
            }
            if (_restartUpdate != null)
            {
                try { ReleaseInstaller.Restart(_restartUpdate, _client.Connected); }
                catch (Exception error) when (error is IOException or UnauthorizedAccessException or System.ComponentModel.Win32Exception)
                {
                    _restartUpdate = null;
                    MainAbout.UpdateStatusText.Text = error is UnauthorizedAccessException
                        ? Loc.T("The installation folder is not writable; the update was not installed")
                        : Loc.F("Could not restart for the update: {0}", error.Message);
                    return;
                }
            }
            _client.Dispose(); // the core reverts any unsaved preview on disconnect
            Close();
        }
        finally { _closePending = false; }
    }
}
