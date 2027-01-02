using System.Globalization;
using System.Text;

namespace WuYou.Settings;

// A setting as the search finds it: its name, where it is (page, group), what it says about itself, the choices it
// has. `Target`: its row on the page.
internal sealed record SearchEntry(string Title, string Area, string Group, string Note, string Words, int Page, object? Target = null);

// The settings window's search (MainWindow.Overview.cs): every word typed has to be found in a setting, its name
// counting most; case, accents and spaces do not matter ("stagemanager", "uber"), nor does one wrong letter in a
// longer word.
internal static class SettingsSearch
{
    // Other words people use for a setting, by its English name: in English, German and Chinese, whatever language the
    // window has.
    internal static readonly Dictionary<string, string> Synonyms = new(StringComparer.Ordinal)
    {
        ["Excluded from Work&Flow"] = "exception ignore games blacklist ausnahme ausschließen spiele 排除 例外 游戏",
        ["Start with Windows"] = "autostart startup boot login sign in systemstart anmelden hochfahren starten 开机 启动 自启",
        ["Startup method"] = "autostart scheduled task registry systemstart aufgabe registrierung 开机 计划任务",
        ["Interface language"] = "language translation sprache übersetzung deutsch english 语言 翻译",
        ["Hide the system taskbar"] = "windows taskbar taskleiste ausblenden 隐藏 任务栏",
        ["Run as administrator"] = "admin rights elevated uac rechte 管理员",
        ["Put Windows back as it was"] = "restore reset undo revert safe mode uninstall registry " +
            "zurücksetzen rückgängig wiederherstellen sicherer modus deinstallieren registrierung 恢复 还原 撤销 安全模式 卸载 注册表",
        ["Switch windows with Alt+Tab"] = "task switcher fensterwechsel umschalten 切换 窗口",
        ["See all windows with Win+Tab"] = "overview mission control expose übersicht alle fenster 总览",
        ["Touchpad gestures like a Mac"] = "trackpad swipe fingers gesten wischen 手势 触控板",
        ["Win key opens Start menu"] = "windows key taste tastatur 键",
        ["Pause WuYou during games"] = "gaming fullscreen spiele spielen vollbild 游戏",
        ["Hide system banners"] = "do not disturb toast nicht stören benachrichtigungen 勿扰",
        ["Remote control compatibility"] = "teamviewer anydesk screen sharing fernsteuerung fernwartung 远程",
        ["Effects and power use"] = "performance battery gpu graphics cpu memory ram leistung akku strom sparsam grafikkarte speicher lüfter 性能 省电 显卡",
        ["Corner radius"] = "rounded corners windows menus abrundung ecken rund fenster einheitlich 圆角",
        ["Visibility"] = "auto hide autohide ausblenden verstecken 自动隐藏",
        ["Dodge windows"] = "auto hide overlap ausweichen verstecken 避让",
        ["Position"] = "edge side place rand seite oben unten links rechts 位置",
        ["Icon size"] = "symbol größe big small 图标 大小",
        ["Unread badges"] = "counter number notification zähler ungelesen 角标",
        ["Open folders in WuYou's file manager"] = "explorer files dateimanager ordner 资源管理器 文件夹",
        ["Folders from other programs too"] = "explorer default download chrome standard ordner öffnen 默认",
        ["Open and save dialogs of other programs"] = "file dialog upload attach dateidialog hochladen speichern 对话框",
        ["Find files at once"] = "file search index everything dateisuche suchen 搜索",
        ["Windows Explorer"] = "explorer.exe closed memory beenden arbeitsspeicher 内存",
    };

    // Words for a whole page, by its English title.
    internal static readonly Dictionary<string, string> PageWords = new(StringComparer.Ordinal)
    {
        ["Material"] = "glass blur transparency color colour theme design look style glas unschärfe transparenz farbe aussehen stil 玻璃 模糊 透明 颜色 外观",
        ["Shape"] = "size width height corner radius größe breite höhe ecken rundung form 大小 宽度 圆角",
        ["Taskbar"] = "dock bar pinned apps leiste angeheftet 任务栏 程序坞",
        ["Notifications"] = "toast banner message popup meldung nachricht 通知 消息",
        ["Widgets"] = "weather clock calendar photo wetter uhr kalender 小组件 天气",
        ["Work&Flow"] = "stage manager workflow window group arrange tile side by side fenster gruppe anordnen nebeneinander 台前调度 工作流 窗口",
        ["Displays"] = "monitor screen resolution bildschirm anzeige 显示器 屏幕",
        ["System"] = "windows general startup allgemein 系统",
        ["About"] = "version update license aktualisierung lizenz 关于 更新",
        ["Start menu"] = "windows key apps programme startmenü 开始菜单",
        ["Tray"] = "notification area system tray icons infobereich symbole 托盘",
        ["Status bar"] = "wifi volume battery control center wlan lautstärke akku kontrollzentrum 状态 音量 电池",
        ["Time"] = "clock date seconds uhrzeit datum sekunden 时间 日期",
        ["Input method"] = "ime keyboard language layout tastatur eingabe 输入法 键盘",
        ["Now Playing"] = "music media spotify player musik medien wiedergabe 音乐 播放",
        ["File Stacks"] = "folder downloads ordner stapel 文件夹 下载",
        ["WorkDesk"] = "shelf clipboard screenshot phone airdrop drop temporary ablage zwischenablage bildschirmfoto handy 暂存 截图 手机 剪贴板",
        ["Launchpad"] = "all apps grid alle programme 启动台 应用",
        ["Menu bar"] = "top bar mac file edit oben menü 菜单栏",
        ["Spotlight"] = "search find suche suchen finden 搜索",
        ["Rust tools"] = "file manager explorer task manager dateimanager taskmanager werkzeuge 文件管理器 任务管理器",
    };

    // Lower case, without accents; ß as ss. Chinese stays as it is.
    internal static string Fold(string text)
    {
        var folded = new StringBuilder(text.Length);
        foreach (char ch in text.Normalize(NormalizationForm.FormD))
        {
            if (CharUnicodeInfo.GetUnicodeCategory(ch) == UnicodeCategory.NonSpacingMark) continue;
            if (ch == 'ß') folded.Append("ss");
            else folded.Append(char.IsLetterOrDigit(ch) || ch == '+' ? char.ToLowerInvariant(ch) : ' ');
        }
        return folded.ToString();
    }

    private static string[] Words(string folded) => folded.Split(' ', StringSplitOptions.RemoveEmptyEntries);

    // How well a word fits a text (0: not at all): its beginning, a word's beginning, anywhere, but for a letter.
    private static int Fit(string word, string text)
    {
        if (text.Length == 0) return 0;
        string[] words = Words(text);
        if (words.Contains(word)) return 100;
        if (words.Any(w => w.StartsWith(word, StringComparison.Ordinal))) return 80;
        if (word.Length >= 4 && string.Concat(words).Contains(word, StringComparison.Ordinal)) return 60;
        if (word.Length >= 2 && text.Contains(word, StringComparison.Ordinal)) return word.Length >= 3 || word[0] > 0x2E80 ? 50 : 20;
        if (word.Length >= 5 && words.Any(w => Close(word, w))) return 30;
        return 0;
    }

    // One letter wrong, missing, too much, or two swapped; the text's word may go on.
    internal static bool Close(string word, string of)
    {
        if (of.Length < word.Length - 1) return false;
        for (int cut = Math.Min(of.Length, word.Length + 1); cut >= Math.Max(1, word.Length - 1); cut--)
            if (OneApart(word, of[..cut])) return true;
        return false;
    }

    private static bool OneApart(string a, string b)
    {
        int i = 0, j = a.Length - 1, k = b.Length - 1;
        while (i < a.Length && i < b.Length && a[i] == b[i]) i++;
        while (j >= i && k >= i && a[j] == b[k]) { j--; k--; }
        int left = j - i + 1, right = k - i + 1;
        return left <= 1 && right <= 1 || left == 2 && right == 2 && a[i] == b[i + 1] && a[i + 1] == b[i];
    }

    internal static int Score(SearchEntry entry, string query)
    {
        string[] words = Words(Fold(query));
        if (words.Length == 0) return 0;
        string title = Fold(entry.Title), other = Fold(entry.Words), where = Fold(entry.Area + " " + entry.Group), note = Fold(entry.Note);
        int sum = 0;
        foreach (string word in words)
        {
            int best = Math.Max(Math.Max(Fit(word, title) * 10, Fit(word, other) * 7), Math.Max(Fit(word, where) * 4, Fit(word, note) * 2));
            if (best == 0) return 0;
            sum += best;
        }
        sum /= words.Length;
        string whole = string.Concat(words), name = string.Concat(Words(title));
        if (name == whole) sum += 600;
        else if (name.StartsWith(whole, StringComparison.Ordinal)) sum += 250;
        return sum;
    }

    internal static List<T> Find<T>(IEnumerable<T> all, Func<T, SearchEntry> of, string query, int most) =>
        [.. all.Select((item, at) => (Item: item, At: at, Score: Score(of(item), query))).Where(x => x.Score > 0)
            .OrderByDescending(x => x.Score).ThenBy(x => x.At).Take(most).Select(x => x.Item)];
}
