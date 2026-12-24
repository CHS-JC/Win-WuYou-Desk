using System.Diagnostics;
using System.Runtime.InteropServices;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace WuYou.Settings;

// The Performance card: how much WuYou may cost, and what it costs right now.
public sealed partial class SystemPage
{
    private const int UsageEveryMs = 3000;
    private readonly DispatcherTimer _usageTimer = new() { Interval = TimeSpan.FromMilliseconds(UsageEveryMs) };
    private (TimeSpan Cpu, long At)? _usageBefore;
    private bool _usageAsked;

    private void OnPerformanceChecked(object sender, RoutedEventArgs e)
    {
        if (sender is not RadioButton { Tag: string level }) return;
        ShowPerformanceNote(level);
        Apply(s => s.Performance = level);
    }

    private void ShowPerformanceNote(string level)
    {
        SparingNote.Visibility = level == "sparing" ? Visibility.Visible : Visibility.Collapsed;
        EffectsNote.Visibility = level == "effects" ? Visibility.Visible : Visibility.Collapsed;
        BalancedNote.Visibility = level is "sparing" or "effects" ? Visibility.Collapsed : Visibility.Visible;
    }

    // Looks only while this page can be seen.
    private void WatchUsage()
    {
        _usageTimer.Tick += async (_, _) => await ShowUsageAsync();
        Loaded += (_, _) => FollowUsage();
        Unloaded += (_, _) => _usageTimer.Stop();
        RegisterPropertyChangedCallback(VisibilityProperty, (_, _) => FollowUsage());
    }

    private void FollowUsage()
    {
        _usageTimer.Stop();
        _usageBefore = null;
        if (!IsLoaded || Visibility != Visibility.Visible) return;
        _usageTimer.Start();
        _ = ShowUsageAsync();
    }

    private async Task ShowUsageAsync()
    {
        if (_usageAsked) return;
        _usageAsked = true;
        try
        {
            var (cpu, bytes) = await Task.Run(ReadUsage);
            long at = Stopwatch.GetTimestamp();
            if (bytes == 0)
            {
                UsageText.Text = string.Empty;
                _usageBefore = null;
                return;
            }
            string memory = (bytes / (1024.0 * 1024)).ToString("N0", Loc.DateCulture);
            if (_usageBefore is { } before && cpu >= before.Cpu)
            {
                double share = 100 * (cpu - before.Cpu) / Stopwatch.GetElapsedTime(before.At, at) / Environment.ProcessorCount;
                UsageText.Text = Loc.F("Right now: {0} MB of memory, {1}% of the processor", memory, share.ToString("N1", Loc.DateCulture));
            }
            else
            {
                UsageText.Text = Loc.F("Right now: {0} MB of memory", memory);
            }
            _usageBefore = (cpu, at);
        }
        finally
        {
            _usageAsked = false;
        }
    }

    // WuYou itself, not this window: the core, its guard and its desktop agent are all the same program.
    private static (TimeSpan Cpu, long Bytes) ReadUsage()
    {
        TimeSpan cpu = default;
        long bytes = 0;
        foreach (var process in Process.GetProcessesByName("WuYou"))
        {
            using (process)
            {
                try
                {
                    cpu += process.TotalProcessorTime;
                    bytes += OwnBytes(process);
                }
                catch (Exception e) when (e is InvalidOperationException or System.ComponentModel.Win32Exception)
                {
                    // It ended meanwhile, or is run by an administrator.
                }
            }
        }
        return (cpu, bytes);
    }

    // As the Task Manager counts it: without what it shares with other programs, where Windows tells (Windows 11).
    private static long OwnBytes(Process process)
    {
        var counters = new MemoryCounters { Size = (uint)Marshal.SizeOf<MemoryCounters>() };
        return K32GetProcessMemoryInfo(process.Handle, ref counters, counters.Size) ? (long)counters.PrivateWorkingSet : process.WorkingSet64;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct MemoryCounters // PROCESS_MEMORY_COUNTERS_EX2
    {
        public uint Size, PageFaults;
        public nuint PeakWorkingSet, WorkingSet, PeakPaged, Paged, PeakNonPaged, NonPaged, Pagefile, PeakPagefile, Private, PrivateWorkingSet;
        public ulong SharedCommit;
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool K32GetProcessMemoryInfo(IntPtr process, ref MemoryCounters counters, uint size);
}
