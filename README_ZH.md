<p align="center">
  <img src="assets/wuyou-256.png" alt="WuYou" width="96">
</p>

<h1 align="center">Win-WuYou-Desk</h1>

<p align="center">
  <b>更快、更好看的 Windows 桌面。</b><br>
  工作流（窗口成组、整齐并排）、边输入边找文件、快速的文件管理器，还有玻璃质感的任务栏。
</p>

<p align="center">
  <a href="#安装"><b>安装</b></a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="#最初五分钟"><b>开始使用</b></a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="#卸载"><b>卸载</b></a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="README.md"><b>Deutsch</b></a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="README_EN.md"><b>English</b></a>
</p>

<p align="center">
  <img src="docs/images/readme/hero.jpg" alt="使用 WuYou 的桌面" width="100%">
</p>

程序名叫 **WuYou**，它的文件和文件夹也是。3.2 及更早版本仍沿用其来源项目的名称；新版首次启动时会接管这样的安装并保留全部设置。

## 安装

**系统要求：** Windows 11（推荐），或 Windows 10 2004（内部版本 19041）及以上，64 位（x64）。WuYou 不需要管理员权限。

有两种方式。[Releases](https://github.com/CHS-JC/Win-WuYou-Desk/releases) 页面里有 ZIP 文件就用方式 A；页面是空的就用方式 B。

如果那里只有 `WuYou-Einrichtung-<版本>.zip`，它会替你完成方式 B：下载、**全部解压缩**，再双击 **`START.cmd`**。它会安装缺少的开发工具，编译并启动 WuYou（提示文字是德语）。

### 方式 A：现成的 ZIP 文件

不需要再安装别的东西，所需的都在 ZIP 里。

1. 在 [Releases](https://github.com/CHS-JC/Win-WuYou-Desk/releases) 下载 `WuYou-<版本>-win-x64.zip`。仓库是私有的时候，需要先登录 GitHub。
2. 右键点击 ZIP 文件 › **全部解压缩…**，选一个以后不再移动的文件夹，例如 `C:\Users\<用户名>\Apps`。不要直接在 ZIP 里运行。
3. 打开解压出来的 `WuYou` 文件夹，运行 **`WuYou.exe`**。

屏幕底部会出现新的任务栏。第一次启动时，它会导入固定在 Windows 任务栏上的应用。如果 Windows 弹出警告，请看[Windows 阻止启动时](#windows-阻止启动时)。

### 方式 B：自己构建

需要一次性安装几个开发工具，约 10 GB 可用空间，还要一点耐心。

**1. 安装工具。** 打开 **PowerShell**（开始菜单 › “PowerShell”），逐行运行下面的命令。安装 Visual Studio 时，Windows 会要求管理员权限。

```powershell
winget install Microsoft.VisualStudio.2022.BuildTools --override "--wait --passive --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended --add Microsoft.VisualStudio.Component.Windows11SDK.26100"
```

```powershell
winget install Microsoft.DotNet.SDK.10 --version 10.0.403
```

```powershell
winget install Rustlang.Rustup
```

```powershell
winget install Kitware.CMake
```

```powershell
winget install Ninja-build.Ninja
```

| 工具 | 用途 |
| --- | --- |
| Visual Studio 生成工具（含 C++ 和 Windows SDK） | 任务栏、工作流和动画 |
| .NET SDK 10.0.4xx（10.0.403 或更新） | 设置 |
| Rust | 文件管理器、文件搜索、任务管理器和手机连接 |
| CMake 和 Ninja | 执行构建 |

**2. 获取源代码。** 在本页顶部点击 **Code** › **Download ZIP**，然后解压，最好放在 `C:\WuYou` 这样的短路径下。

**3. 构建。** 打开一个**新的** PowerShell 窗口，这样它才能找到新装的工具。进入本 README 所在的文件夹：

```powershell
cd C:\WuYou\Win-WuYou-Desk-main
```

```powershell
powershell -ExecutionPolicy Bypass -File .\tools\build.ps1 -Ninja -Zip
```

最后会显示 `dist ready`。程序在 `dist\WuYou`，ZIP 文件在 `dist`。

**4. 启动。** 按方式 A 第 2 步起的说明解压 `dist` 里的 ZIP，然后运行 `WuYou.exe`。

## 最初五分钟

**双击 WuYou 的托盘图标**（任务栏右侧的小图标）即可打开设置。有些功能默认是关闭的：

| 想要的功能 | 在哪里打开 | 默认 |
| --- | --- | --- |
| **工作流** | 右键点击任务栏空白处 › 工作流 | 关 |
| 最小化时的**神奇效果** | 设置 › 任务栏 › 神奇效果 | 关 |
| 用 **Win 键**打开 WuYou 开始菜单 | 设置 › 系统 › Win 键打开 WuYou 开始菜单 | 关 |
| 屏幕顶部的**菜单栏** | 设置 › 菜单栏 | 关 |
| **聚焦搜索**：按 **Alt+空格** 搜索应用、文件和设置 | 设置 › 聚焦搜索 | 开 |
| **WorkDesk**：临时存放，并连接手机 | 设置 › WorkDesk | 开 |
| 开始菜单和聚焦搜索里的**文件搜索** | 设置 › Rust 工具 › 即时查找文件 | 开 |
| Win+E 打开 WuYou 的**文件管理器** | 设置 › Rust 工具 › 用 WuYou 文件管理器打开文件夹 | 开 |
| Ctrl+Shift+Esc 打开 WuYou 的**任务管理器** | 设置 › Rust 工具 › 使用 WuYou 的任务管理器 | 开 |

**Rust 工具**页面说明每个工具的作用，并显示它当前占用的内存。Windows 资源管理器如何处理也在那里选择，见[让资源管理器少占内存](#让资源管理器少占内存)。

界面语言有简体中文、英语、俄语和土耳其语（设置 › 系统 › 语言）。

## 使用方法

### 工作流

<p align="center">
  <img src="docs/images/readme/stage.jpg" alt="三个窗口并排，其他窗口是左侧的倾斜卡片" width="100%">
</p>

正在使用的窗口在中间，其他窗口以小卡片的形式在边上等待。

- **切换：** 点击卡片，卡片上看得见的那个窗口就到中间来。每个应用只有一张卡片，不管开了几个窗口；图标下面有两个小圆点，表示有好几个。与别的应用组合在一起的窗口，在那一组自己的卡片上。
- **挑选窗口：** 点按卡片下面的图标，这个应用的所有窗口会横向排开，每个都有画面和标题。点按想要的那个，或直接把它拖出来：拖到中间，就排在那里的窗口旁边；拖到另一张卡片上，就加入那一组。键盘：方向键加回车，Esc 关闭。
- **组成一组：** 把卡片拖到中间，或把窗口拖到卡片上。按住 Shift 点击卡片也可以。窗口会自动并排放好，不会互相叠住；拖动时，轮廓显示每个窗口将放到哪里。
- **改变大小：** 放大或缩小组里的一个窗口，其他窗口立即跟着调整；关闭一个，其余的填满空出的地方。
- **调节快慢：** 设置 › 工作流里，窗口上台和收到侧边的速度可以分别选择。
- **内容实时变化：** 窗口放大或缩小时，里面的内容一路跟着重新排版，而不是到最后才变。需要 Windows 11，可在 设置 › 工作流 里关闭。
- **临时拆开一组：** **Ctrl+Alt+G**，再按一次就恢复。
- **关闭卡片里的窗口：** 指向卡片，点击叉号。

**打开或关闭**工作流时，桌面总是先变干净：打开后，所有窗口以卡片形式在边上等待；关闭后，所有窗口都最小化到任务栏，再从那里以各自原来的大小回来：曾经组合在一起的窗口回到屏幕中央，其他窗口回到原来的位置。退出 WuYou 时，所有窗口直接回到原处。

### WorkDesk：临时存放，与手机互传

WorkDesk 是任务栏右侧的托盘图标，用来放只需暂时保留的内容。重启 Windows 后自动清空。

- **放入：** 把文件、图片或文字拖到图标上。原文件不动，WorkDesk 里是副本。刚复制的内容可以在里面按 **Ctrl+V** 放入。截图会自动出现。
- **取用：** 点一下就复制，在别的程序里按 **Ctrl+V** 粘贴；也可以直接拖过去。
- **只留在这里：** 在“设置 › WorkDesk”里可以选择截图不再同时保存在“屏幕截图”文件夹。

**用 Wi-Fi 连接手机**，不需要应用，任何品牌都行：点 WorkDesk 里的手机图标，用手机相机扫描二维码，会打开由你的电脑自己提供的网页。Windows 第一次询问时，请允许 **WuYouLink** 访问专用网络。

- 照片和文件用网页上的按钮发送，文字粘贴到网页即可。电脑马上弹出通知：文字已在剪贴板里，照片点一下通知就能复制。
- 在电脑上复制的文字会出现在手机网页上。密码管理器标记为保密的内容不会发送。
- 任何网页都不能自己读取手机的相册或剪贴板，手机系统不允许。

**用数据线连接手机：** 手机插着、已解锁并共享文件时（安卓选“文件传输”，iPhone 点“信任”），每张新照片都会自动进入 WorkDesk 并弹出通知。以前的照片不会动。

负责与手机通信的部分只在连接手机时运行。内容在两台设备之间直接传送并加密。在咖啡馆等陌生网络里仍建议用数据线，原因见 [docs/RUST.md](docs/RUST.md#the-phone-link)。

### 查找和打开文件

- **搜索：** 按 **Alt+空格** 打开聚焦搜索，或打开 WuYou 的开始菜单，直接输入。应用下面会列出所有内置硬盘上匹配的文件。第一次启动后，WuYou 需要一点时间来读取全部文件名。
- **文件管理器：** 按 **Win+E** 打开。支持标签页、边输入边搜索，可以打开 ZIP 和 7z。
- **换回资源管理器：** Windows 资源管理器仍然保留，没有改动。用上表中的开关可以让 Win+E 重新打开它。

搜索只在本机进行，文件名不会离开你的电脑。

### 让资源管理器少占内存

即使没有打开文件夹，Windows 资源管理器也在运行，因为桌面和 Windows 通知由它绘制。在“设置 › Rust 工具”里有三种选择：

| 选项 | 效果 |
| --- | --- |
| **照常** | 资源管理器照常运行。 |
| **省内存**（默认） | 继续运行，但每次你停下来时交还暂时不用的内存。一切功能照常。 |
| **关闭**（实验性） | WuYou 结束它并接手它的工作：带图标和壁纸的桌面、商店应用、截图和它的快捷键。这期间没有 Windows 通知、音量和网络弹出面板、剪贴板历史记录（Win+V）和贴靠布局。 |

选择**关闭**后，WuYou 会在第一次以及每次 Windows 更新后询问是否一切正常。如果没有回答，资源管理器会在 30 秒后恢复。改选其他选项，或 WuYou 退出、崩溃、无响应时，它也会回来，最迟在下次登录时。

### 任务栏和桌面

- 指向一个应用，可以看到它的窗口预览。右键显示最近的文件和更多命令。
- **Alt+Tab** 和 **Win+Tab** 有自己的界面，显示窗口的实时画面。
- 点击右侧的圆环，可以调整 Wi‑Fi、蓝牙、音量和每台显示器的亮度，也能看天气。
- **触屏：** 轻点和长按相当于左键和右键。从任务栏向内滑动打开开始菜单，向外滑动打开通知。
- 右键点击任务栏 › **添加小组件…** 可以添加小组件。

## WuYou 会改动 Windows 的哪些地方

WuYou 不替换系统文件，不侵入其他程序，也不安装服务。它只改动当前用户账户的以下内容，而且每一项都可以撤销：

| 改动 | 何时恢复 |
| --- | --- |
| 隐藏 Windows 任务栏 | 退出 WuYou 后立即恢复 |
| 关闭系统通知横幅 | 退出 WuYou 后立即恢复 |
| 随 Windows 启动（可关闭） | 关闭该选项或卸载时 |
| 开始菜单和已安装应用列表中的条目 | 卸载时 |
| 其他程序的文件夹也用 WuYou 打开（仅在你开启后） | 关闭该选项、退出 WuYou 或注销时 |
| Windows 资源管理器已结束（仅在你选择**关闭**后） | 改回其他选项或退出 WuYou 后 |
| 其他程序的打开和保存对话框由 WuYou 显示（可关闭） | 关闭该选项、退出 WuYou 或注销时 |
| 关闭窗口在屏幕边缘的贴靠 | 关闭工作流或退出 WuYou 后 |
| 关闭 Windows 自带的三指和四指滑动（仅在使用 WuYou 触控板手势时） | 关闭该选项或退出 WuYou 后 |
| 双显卡笔记本：Windows 为 `WuYou.exe` 记住使用省电显卡 | 恢复原样或卸载时 |
| `WuYouLink.exe` 的防火墙规则（连接手机时由你同意、Windows 创建） | 在 Windows 防火墙里手动删除；程序不在时它不起作用 |

设置、文件索引和 WorkDesk 保存在 `%LOCALAPPDATA%\WuYou`。

### 回到原来的 Windows

一键恢复到使用 WuYou 之前的样子：**设置 › 系统 › 回到原来的 Windows › 恢复**。如果设置窗口打不开，请双击 WuYou 文件夹中的 `RestoreWindows.cmd`。

WuYou 会退出（即使已卡死），撤销表中除开始菜单和应用列表条目以外的全部改动，并且不再随 Windows 启动。崩溃之后也有效。你的窗口保持打开，设置也会保留：再次启动 WuYou，一切照旧。

你通过 WuYou 在 Windows 里做的个人选择（深色模式、夜间模式、壁纸）会保留，可随时在 Windows 中更改。隐藏的桌面图标和控制中心里的节电模式则会恢复。

**退出：** 右键点击任务栏空白处或 WuYou 图标 › **退出 WuYou**，Windows 任务栏随即恢复。

## 更新

WuYou 会自动在 [Releases](https://github.com/CHS-JC/Win-WuYou-Desk/releases) 检查新版本，但只有仓库公开时才有效。仓库私有时请手动更新：

1. 退出 WuYou。
2. 把新的 ZIP 解压到一个新的空文件夹。
3. 运行其中的 `WuYou.exe`，原来的设置会保留。
4. 删除旧文件夹。

## 卸载

打开 **Windows 设置 › 应用 › 安装的应用 › WuYou › 卸载**，然后确认。

首先恢复 WuYou 对 Windows 的全部改动（见[回到原来的 Windows](#回到原来的-windows)），然后删除程序、开机启动项、注册表中 WuYou 的所有条目和文件索引。个人设置会保留，供以后重新安装时使用；如果也想删除，请在确认时勾选**同时删除我的设置**。

## 遇到问题

### Windows 阻止启动时

WuYou 没有数字签名，所以 Windows 不认识这些文件。请只运行来自本仓库或你自己构建的文件。

- **“Windows 已保护你的电脑”：** **更多信息** › **仍要运行**。
- **“应用程序控制策略已阻止此文件”：** 这是智能应用控制或公司策略。智能应用控制可以在 Windows 安全中心 › 应用和浏览器控制 中关闭。在某些 Windows 版本上，关闭后只有重装 Windows 才能重新打开，请先考虑清楚。

### 其他情况

| 问题 | 解决办法 |
| --- | --- |
| WuYou 已经不在运行，但 Windows 任务栏没有出现 | 再运行一次 `WuYou.exe`，然后用 **退出 WuYou** 退出。还不行就在任务管理器里重启“Windows 资源管理器”。 |
| 远程控制或录屏里看不到 WuYou | 打开 设置 › 系统 › 远程控制兼容 |
| `build.ps1` 提示 `Rust is missing` 或找不到 `cmake` | 关闭 PowerShell，重新打开后再构建 |
| `build.ps1` 提示 `dist/WuYou is in use` | WuYou 正从 `dist` 文件夹运行，请先退出再构建。 |
| 其他问题 | [提交 Issue](https://github.com/CHS-JC/Win-WuYou-Desk/issues) 并描述经过。附上 `%LOCALAPPDATA%\WuYou\logs\core.log` 会很有帮助，上传前请先检查里面有没有隐私内容。 |

## 已知限制

- 尚未充分测试：多显示器、HDR、高刷新率和睡眠唤醒。
- 用数据线连接手机的功能尚未在真机上测试。
- 网络驱动器和 U 盘不在文件索引中，文件管理器会直接搜索当前打开的文件夹。
- 程序自己最小化时，神奇效果下面可能会短暂露出 Windows 自带的动画。
- 双显卡笔记本第一次启动后，需要重启一次 WuYou。

## 开发者

核心是 C++20（Win32、Direct3D 11、DirectComposition），设置是 C# 和 WinUI 3，文件管理器、文件搜索、任务管理器和手机连接是 Rust。

- [CONTRIBUTING.md](CONTRIBUTING.md)：结构、规则和测试
- [docs/RUST.md](docs/RUST.md)：文件管理器和搜索
- [docs/DESIGN.md](docs/DESIGN.md)：设计规范
- [SECURITY.md](SECURITY.md)：报告安全问题

## 来源与许可

许可证：[MIT](LICENSE)。

- 基于 [Atrium Desktop](https://github.com/wynter-yaxley/atrium-desktop)（MIT），版本 3.3.0。
- 文件管理器和任务管理器来自 [WinRust](https://github.com/HuhDept/WinRust)（MIT / Apache-2.0），采用和修改的内容见 [rust/NOTICE.md](rust/NOTICE.md)。
- 工作流参考了 [CueStage](https://github.com/XXLDinosaur/CueStage-releases) 的思路，不包含它的代码。

WuYou 与 Apple、Microsoft 无关。<sub>图片为绘制的示意图，用来展示 WuYou 的外观；其中的图标和内容均为虚构。</sub>
