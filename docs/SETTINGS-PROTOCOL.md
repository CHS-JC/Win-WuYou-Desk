# SETTINGS-PROTOCOL · 设置协议

`WuYou.Settings.exe`（C# / WinUI 3，按需启动）通过命名管道调整 `WuYou.exe` 的外观（D18）。两边共享同一份设置模型：`native/core/settings.h` 与 `settings/WuYou.Settings/BarSettings.cs`，键名、范围、预设必须同步修改。

## 设置文件

`%LOCALAPPDATA%\WuYou\settings.json`，UTF-8，一个扁平 JSON 对象，原子替换写入。缺少的键取默认值，超出范围的值被截断，格式错误的文件整体回退到默认值（Core 日志会记录）。

| 键 | 类型 | 范围 | 默认（液态，参照 macOS Liquid Glass） | 说明 |
| --- | --- | --- | --- | --- |
| `version` | number | 1–4 | 4 | 架构版本。2（v0.6）：读取版本 1 的文件时忽略其中的 `notifyListener`（版本 1 保存的是旧默认值“关”），即迁移为开启。3：读取更早的文件时 `notifyPlacement` 的 `dock` 改为 `topRight`、`hideBanners` 改为开启（这些文件保存的是旧默认值）。4：读取更早的文件时 `startupMode` 改为 `task`（同样是旧默认值）；没有 `version` 的输入（管道的部分更新）不迁移 |
| `preset` | string | `liquid` / `frosted` / `custom` | `liquid` | 仅用于界面显示 |
| `transparency` | number | 0–1 | 0.95 | 1 = 完全不染色；着色混合 = 1 − transparency |
| `blur` | number | 0–1 | 0.50 | 模糊强度：主要决定 mip 级别（1 + 4.5 × blur），低值时与清晰采样混合 |
| `refraction` | number | 0–60 DIP | 30 | 边缘最大采样偏移 |
| `edge` | number | 1–80 DIP | 24 | 发生折射的边缘宽度 |
| `dispersion` | number | 0–0.5 | 0.30 | 通道分离比例 |
| `highlight` | number | 0–1 | 0.80 | 边缘高光与玻璃下内容的鲜艳度 |
| `shadow` | number | 0–1 | 0.30 | 投影浓度 |
| `tint` | string | `#RRGGBB` | `#FFFFFF` | 染色 |
| `materialTaskbar` | object / null | 见说明 | null | 任务栏自己的材质。对象含 `preset`、`transparency`、`blur`、`refraction`、`edge`、`dispersion`、`highlight`、`shadow`、`tint` 九项，键名、范围与上面的全局材质相同，缺少的项取全局材质的值；`null` 表示跟随全局材质（设置中心“材质”页选“全局”时调节的就是上面那组）。其他类型的值忽略。保存时总是写出这一键。没有单独列出的弹窗（通知、控制中心、托盘、日历、菜单等）始终使用全局材质 |
| `materialStart` | object / null | 同 `materialTaskbar` | null | 开始菜单自己的材质，格式同 `materialTaskbar` |
| `materialLaunchpad` | object / null | 同 `materialTaskbar` | null | 启动台自己的材质，格式同 `materialTaskbar` |
| `materialSpotlight` | object / null | 同 `materialTaskbar` | null | 聚焦搜索自己的材质，格式同 `materialTaskbar` |
| `materialWidgets` | object / null | 同 `materialTaskbar` | null | 桌面小组件自己的材质，格式同 `materialTaskbar` |
| `cornerRadius` | number | 0–200 DIP | 30 | 绘制时不超过高度的一半；面板、菜单、小组件、键盘布局与停靠切换条共用它；8 与 Windows 的窗口相同 |
| `width` | number | 200–8000 DIP | 1200 | `autoWidth` 关闭时的固定宽度，不超过工作区 |
| `height` | number | 32–160 DIP | 60 | |
| `margin` | number | 0–400 DIP | 10 | 与工作区底边的距离 |
| `showClock` | bool | | true | 时钟与日期 |
| `showClockSeconds` | bool | | false | 时钟在分钟之后显示秒；时间仍取系统的时间格式（含秒的长格式，系统格式没有秒时在分钟之后补上） |
| `showTray` | bool | | true | 系统托盘入口 |
| `trayHost` | bool | | true | “接管托盘图标”：WuYou 用自己的 Shell_TrayWnd 窗口接收各应用的托盘图标（实时图片、回调消息），并原样转发给 Explorer；点击按系统托盘协议直接发给应用。关闭时从 Explorer 的托盘读取。切换后立即生效（见 docs/TRAY.md） |
| `showStart` | bool | | true | 任务栏左侧的开始按钮 |
| `startTray` | bool | | true | 开始菜单底部胶囊里的托盘按钮 |
| `startStatus` | bool | | true | 开始菜单底部胶囊里的网络、音量和电池按钮 |
| `startCentered` | bool | | false | 开始菜单在屏幕水平居中打开；关闭时左边缘对齐任务栏玻璃左端 |
| `startWithBar` | bool | | false | 用 Win 键打开开始菜单时，自动隐藏中的任务栏一起升起；菜单开着时保持显示，关闭后像指针离开一样再收回。全屏应用在前时不升起。需要打开 `winKeyStart` |
| `startHideLabels` | bool | | false | 隐藏开始菜单网格图标下方的应用和文件夹名称（悬停时在浮标中显示） |
| `startSize` | string | `small` / `medium` / `large` / `xlarge` | `medium`（见回退规则） | 开始菜单一页的网格大小：小、中、大、极大，依次为 7 × 3、9 × 4、11 × 5、13 × 6 格。设置中心、菜单握把或空白处右键可选；菜单右键只列出当前图标档位与屏幕工作区能容纳的菜单档位。没有这一项时沿用 `start.json` 的 `size`，Core 启动时回填设置；实际显示可临时降档，不改变偏好 |
| `startIcon` | string | `small` / `medium` / `large` / `xlarge` | `medium`（见回退规则） | 独立于 `startSize` 的菜单图标和文件夹封面大小：34、40、52、64 DIP；对应格子宽 × 高为 62 × 82、72 × 88、94 × 100、116 × 112 DIP。设置中心和菜单空白处右键均可选四档；没有这一项时沿用 `start.json` 的 `icon`，Core 启动时回填设置 |
| `showStatus` | bool | | true | 状态环与控制中心入口 |
| `showNotifications` | bool | | true | 通知入口；关闭入口不关闭通知来源 |
| `showDesktop` | bool | | false | 任务栏最右端的“显示桌面”：一条与分隔线同样的细线，点击等同 Win+D（再点一次恢复窗口） |
| `textColor` | string | `auto` / `light` / `dark` | `auto` | 文字颜色；`auto` 按玻璃下方的实际亮度选择 |
| `language` | string | `auto` / `zh-Hans` / `en` / locale tag | `auto` | 设置中心窗口的语言：`auto` 跟随 Windows 的显示语言（中文 → 简体中文，没有翻译的 → English）；`zh-Hans` 简体中文；`en` English；其他值对应 `locales/<tag>.json`。旧配置的 `zh` 视为 `zh-Hans`。只影响设置中心；任务栏、菜单、通知、小组件、文件管理器和任务管理器始终使用 Windows 的显示语言 |
| `barDodge` | bool | | false | 常驻（`never`）或全屏时隐藏（`fullscreen`）下开启：有普通窗口与任务栏区域重叠时自动滑出让开，指针移到屏幕边缘即可唤出；旧配置里的 `"autoHide": "dodge"` 会按此项迁移 |
| `barReserve` | bool | | true | 仅常驻（`autoHide` 为 `never`）时：为窗口留出位置，栏占住屏幕边缘的一条（应用栏），最大化的窗口停在它前面；关闭时最大化窗口铺满全屏，栏浮在窗口上方 |
| `barFullscreenHide` | bool | | true | 仅常驻时：全屏应用（全屏视频、F11）在前时栏让开，退出全屏后回来；最大化的窗口不算全屏。全屏游戏无论如何都会让开 |
| `desktopIconsAvoid` | bool | | false | 桌面图标避让任务栏：位于任务栏可能占到的范围（离屏幕边缘 `margin` + `height` + `margin`；`autoWidth` 开着时为整条边，关着时为居中的固定宽度）里的桌面图标，连同桌面顺序（逐列、从上到下）在它之后的图标，依次移到之后最近的空格子，仍对齐桌面网格；之前的图标和后面不受影响的图标不动。没有图标在这个范围里就什么也不做。桌面新增文件时和每隔几秒检查一次；栏所在的显示器按 `dockDisplayMode` 定（`all` 与 `follow` 为全部显示器）。桌面开着“自动排列图标”时，WuYou 关掉桌面的自动排列、代为排列：按桌面的排序逐列紧排，跳过这个范围（桌面新增或删除文件、设置变化时先让桌面排序一次再排）；关闭此项或 WuYou 退出时把自动排列还给桌面（数据目录里的 `desktop-icons-arranging` 标记保证异常退出后下次启动也会还回）。没开自动排列时关闭此项后图标留在原处 |
| `autoHide` | string | `never` / `fullscreen` / `always` | `fullscreen` | 栏的显示方式：常驻、全屏时隐藏（有最大化、全屏或分屏铺满屏幕的窗口时滑出屏幕，前面再开小窗口也不出来）、一直隐藏。隐藏时，指针移到栏下方的屏幕底边栏就出现，离开后收回。`stageManager` 打开时（`always` 除外），运行时按 `never` 加 `barReserve`、不让开窗口处理，文件里的值不变；用户可以用栏右端的按钮或右键菜单临时收起，收起期间按 `always` 处理（`shell/stage_bar.h`），重启或关闭工作流后恢复 |
| `barEdge` | string | `bottom` / `top` / `left` / `right` | `bottom` | 栏停靠的屏幕边缘：底部、顶部、左侧或右侧；其他值视为 `bottom` |
| `statusStyle` | string | `ring` / `icons` | `ring` | 状态栏的样子：Wi-Fi 外面一圈电量或音量的圆环；或者像 Windows 任务栏那样并排的网络、音量、电池三个图标（自绘，跟随字色）。点按都打开控制中心 |
| `menuBar` | bool | | false | 主显示器顶部的菜单栏（仿 macOS）：左侧是 WuYou，点击打开设置中心（对应 macOS 的苹果菜单位置）；右侧是 `menuBarItems` 选中的项目，图标统一用菜单栏的单色。占住屏幕顶部一条，最大化的窗口停在它下面；全屏应用在前时让开 |
| `menuBarApps` | object[] | 与 `pins` 的项相同 | `[]` | 固定在菜单栏上的应用，排在右侧项目的左边，点击打开（已在运行就切到它的窗口）；在设置中心用启动台挑选；最多 16 个，没有 `path` 和 `aumid` 的项丢弃 |
| `menuBarStyle` | string | `light` / `dark` / `transparent` / `system` | `light` | 菜单栏的样子：浅色、深色（系统亚克力模糊加对应底色）、透明（无底色，白字带光晕）、跟随系统（按 Windows 的深浅色模式在浅色和深色之间切换，系统切换时随之变化）；文字和图标都用该样式的单色。其他值视为 `light` |
| `menuBarItems` | string[] | `wuyou` / `settings` / `files` / `tray` / `ime` / `weather` / `bluetooth` / `battery` / `network` / `spotlight` / `control` / `nowplaying` / `clock` | 全部 | 菜单栏显示的项目：左侧的 WuYou（点击打开设置中心）、设置（Windows 设置）、文件（文件资源管理器），右侧的托盘（点击打开与任务栏相同的托盘面板）、输入法、天气（图标和气温，点击打开 Windows 天气）、蓝牙、电池（只显示，不响应点击）、网络、聚焦搜索（放大镜，点击打开聚焦搜索）、控制中心、正在播放（与任务栏相同的五条律动条，只在有播放会话时出现，遵循 `nowPlayingShowPaused` 等筛选；点击打开正在播放卡片）、日期时间；按这里列出的固定顺序排列（与任务栏上对应入口的先后一致），未知项和重复项丢弃。天气、蓝牙、电池、网络始终在列（读入时补上），设置中心不再提供它们的开关；其余右侧项目的开关在各自功能页的“在菜单栏显示”。电池只在有电池时显示（菜单栏在图标左边带百分比），蓝牙只在有蓝牙适配器时显示 |
| `controlRows` | string[] | 每行 `格局:模块,模块,…`；格局 `wide`（一块整行宽磁贴）/ `pair`（两块磁贴）/ `left`（磁贴在左、两个圆形按钮）/ `right`（两个圆形按钮、磁贴在右）/ `four`（四个圆形按钮）；模块 `stage` / `energysaver` / `darkmode` / `hotspot` / `dnd` / `airplane` / `hideicons` / `screenshot` / `record` / `calculator` / `settings`，空着的格子写空 | `["wide:stage"]` | 控制中心的可选模块，排在投屏下面、亮度上面，一行四格，最多 8 行。放在圆形格子里的模块显示为只有图标的圆形按钮，放在磁贴格子里的显示为磁贴（图标、名称和状态）。工作流、节电模式、深色模式、移动热点、勿扰模式、飞行模式、隐藏桌面图标是开关；截屏、录屏（截图工具）、计算器、设置（Windows 设置）是按下即打开的动作。格子没填满的行绘制时收拢：剩一个是整行宽磁贴，两个是两块磁贴，三个是一块磁贴加两个圆形按钮，全空的行不画。未知格局的行丢弃，多出的格子截掉、缺的补空；未知模块和已出现过的模块（每个模块只能出现一次）置空；旧的 `nightlight` 读作 `darkmode`。没有此键但有旧的 `controlModules`（模块列表）时，按两个一行读成 `pair`，单出来的一个读成 `wide`。Wi-Fi、蓝牙、电池、投屏、亮度和声音固定显示，不在此列 |
| `controlButtonSize` | number | 56–70 | 60 | 控制中心圆形按钮的直径（DIP，整数，超出范围截断）；所在的行高 70，圆形按钮在格子里水平、垂直都居中 |
| `iconSize` | number | 16–64 DIP | 30 | 任务栏图标边长 |
| `iconSpacing` | number | 2–40 DIP | 5 | 相邻图标底板之间的间距，应用图标与右侧的托盘、状态、时钟、通知等入口一同排布；图标太多、栏放不下时仍会先收紧这个间距，再收窄底板，最后才收进溢出入口 |
| `magnify` | number | 1–2 | 1.7 | 悬停放大：指针下图标的缩放倍数，相邻图标按波形放大；1 为关闭 |
| `hoverRise` | bool | | false | 形状页的“跟随鼠标拱起”：背景随鼠标局部向上延伸，幅度复用 `magnify`；关闭后保持图标放大。默认关闭，旧配置没有这一项时也是关闭 |
| `riseNear` | bool | | true | “栏上方提前拱起”：指针停在栏上方、进入触发区（不必进到栏里）时玻璃先拱起来，图标不变大。只在 `hoverRise` 开着时有效 |
| `magnifyNear` | bool | | false | “栏上方提前放大图标”：同样的触发区里图标提前放大。与 `hoverRise` 无关，单独生效。默认关闭，旧配置没有这一项时也是关闭 |
| `nearEnter` | number | 2–160 | 40 | 触发区：指针离玻璃顶边多近（DIP）开始响应 |
| `nearLeave` | number | 2–200 | 48 | 触发区：已响应后指针退到多远（DIP）才收回；与 `nearEnter` 各自独立，可以小于它 |
| `autoWidth` | bool | | true | 宽度随内容伸缩，最大不超过所在屏幕的工作区宽度；关闭时固定为 `width` |
| `showRunning` | bool | | true | 显示未固定但正在运行的应用 |
| `showLaunchpad` | bool | | true | 开始徽标旁的启动台入口；关闭后快捷键也停用（设置的任务栏页、启动台页，或右键点图标） |
| `launchpadMaterial` | string | `bar` / `tint` | `bar` | 启动台的样子：玻璃（`materialLaunchpad`，没有时为全局材质），或同一块玻璃上加一层黑色蒙版（原色） |
| `launchpadLayout` | string | `window` / `fullscreen` | `window` | 启动台的样子：屏幕中间的一个窗口；或像 macOS 那样铺满整个屏幕（跟随任务栏时是一层模糊桌面的玻璃，原色时再加黑色蒙版），图标更大 |
| `launchpadShortcut` | string | `alt+backquote`（Alt+`，Esc 下面那个键）/ `alt+l` / `off` | `alt+backquote` | 打开（再按一次关闭）启动台的快捷键，在指针所在的显示器上打开；两个都是两键组合，不和 Windows、中文输入法和聚焦搜索（Alt+Space / Ctrl+Space）的快捷键重叠（日文输入法在美式键盘上用 Alt+` 切换全半角，这时可改用 Alt+L）；`off` 时只能从任务栏的启动台图标打开 |
| `launchpadHideLabels` | bool | | false | 隐藏启动台图标下方的应用和文件夹名称（悬停时在浮标中显示） |
| `spotlight` | bool | | true | 聚焦搜索（仿 macOS Spotlight）：屏幕上方一条玻璃搜索框，输入即可找到应用、Windows 设置与工具，以及文件和文件夹（个人文件夹；装有增强搜索服务 WuYouIndexer 时为所有本地磁盘，该服务不属于设置项） |
| `spotlightShortcut` | string | `alt+space` / `ctrl+space` / `off` | `alt+space` | 打开聚焦搜索的快捷键；`off` 时只能从菜单栏的放大镜打开 |
| `showNowPlaying` | bool | | true | 任务栏正在播放媒体入口（仅在存在媒体会话时出现） |
| `nowPlayingShowPaused` | bool | | true | 媒体会话暂停时是否在任务栏保留正在播放入口 |
| `nowPlayingMotion` | string | `off` / `subtle` / `normal` / `vivid` | `normal` | 正在播放入口五根竖杠的波形动效幅度 |
| `nowPlayingRhythm` | string | `live` / `loop` | `live` | 五根竖杠跟随播放器的实际音量律动，或播放固定的律动动画 |
| `nowPlayingAppMode` | string | `all` / `allow` / `block` | `all` | 正在播放媒体会话的应用过滤模式：全部、仅允许列表、排除列表 |
| `nowPlayingApps` | string[] | 最多 64 项 | `[]` | 正在播放过滤列表（AUMID 或可执行文件名），每项去除首尾空白并丢弃空项 |
| `workDesk` | bool | | true | 托盘左侧的 WorkDesk 入口：临时存放文件、图片、文字与截图，下次登录 Windows 时清空；关闭后不监听剪贴板 |
| `workDeskShots` | bool | | true | 截图自动进入 WorkDesk（只认截图工具与 PrintScreen 放入剪贴板的图片） |
| `workDeskShotsOnly` | bool | | false | 截图只留在 WorkDesk：Windows 同时存入“屏幕截图”文件夹的文件移入回收站 |
| `workDeskCable` | bool | | true | 手机用数据线连接时，新拍的照片、视频和截图自动复制到 WorkDesk |
| `showFolderStacks` | bool | | false | 托盘左侧的文件夹叠放入口 |
| `folderStackLayout` | string | `fan` / `column` | `fan` | 文件夹叠放的展开样式：扇形（`fan`）或列表（`column`） |
| `folderStackMax` | number | 4–24 | 8 | 文件夹叠放一次最多显示的项目数量（整数，超出范围截断） |
| `folderStacks` | string[] | 最多 32 项 | `[]` | 文件夹叠放包含的文件夹路径列表，每项去除首尾 ASCII 空白并丢弃空项 |
| `folderStackFiles` | string[] | 最多 32 项 | `[]` | 文件夹叠放包含的文件路径列表，每项去除首尾 ASCII 空白并丢弃空项 |
| `dockDisplayMode` | string | `primary` / `follow` / `fixed` / `all` | `follow` | 单个 Dock 在其他屏幕底边停留后唤出（默认，只有接了两块以上屏幕时才查看指针）；仅主屏；固定屏幕；或每个扩展显示器常驻一条任务栏 |
| `dockDisplayDelay` | number | 100–2000 ms | 450 | 跨屏唤出的连续停留时间；拖动图标、文件或使用弹出面板时不切屏 |
| `dockDisplay` | string | 显示器设备接口 ID，或空字符串 | `""` | `fixed` 模式的目标；空值跟随系统主屏；断开后临时使用主屏，保留 ID 供重连恢复 |
| `desktopDisplay` | string | 显示器设备接口 ID，或空字符串 | `""` | `widgetDisplayMode` 为 `desktop` 时小组件以及 `stageDisplayMode` 为 `desktop` 时工作流使用的屏幕，独立于 Dock；空值跟随系统主屏；切换前恢复原屏幕中工作流收起的窗口 |
| `taskbarApps` | string | `all` / `primaryAndWindow` / `window` | `all` | 运行中的应用分别显示在所有任务栏、系统主屏和窗口所在屏、或仅窗口所在屏；固定应用保留，运行标记和预览只使用符合规则的窗口 |
| `taskbarRightPrimaryOnly` | bool | | false | 仅在系统主屏显示任务栏右侧元素；副屏隐藏托盘、状态圆环、时钟日期、通知入口及分隔线，不保留占位；各元素原有的显示开关保持不变，也适用于跨屏唤出和固定显示器模式 |
| `windowsContextMenu` | bool | | true | 图标右键菜单显示 Windows 风格的内容：程序自己的跳转列表（已固定、常用、最近使用的文件夹和工作区、任务），以及“以管理员身份运行”“属性”；关闭后恢复 WuYou 原来的菜单。旧配置没有这一项时为开启 |
| `taskbarAppVolumeStep` | number | 1–20，四舍五入为整数 | 2 | 任务栏应用音量每格滚轮的变化幅度（百分点）；仅在 taskbarAppVolume 开启时生效。旧配置缺省为 2，非法类型保留原值，越界值限制在范围内。 |
| `taskbarAppVolume` | bool | | false | 在应用图标上滚轮调节音量（默认每格 2 个百分点，步长由 taskbarAppVolumeStep 控制），Ctrl + 左键切换静音；中键和 Shift + 左键仍新开实例。匹配所有活动输出设备上的应用会话并显示反馈；共用浏览器音频身份的网页应用不单独控制，不支持独占模式音频。 |
| `clickWindowPicker` | bool | | false | 点击多窗口图标直接展开窗口预览（需要打开时生效；默认关闭：应用在最前时单击只把最前面的那个窗口收进图标，其余窗口不动，再单击收下一个；在别的应用后面时单击把最近用过的打开窗口带到最前，全部收起后单击放回最近用过的那个）；不拦截 `Shift + 左键` 新开实例，且开始拖动排序时自动收起预览 |
| `touchGestures` | bool | | true | 触屏输入与手势：任务栏响应 `WM_POINTER*`（以及 `WM_TOUCH` 回退），触摸时短暂扩大命中区、抑制兼容鼠标误触发并可唤出自动隐藏的任务栏；轻点等效左键点击，向内滑动打开开始菜单、向外滑动打开通知中心；弹出面板（开始菜单、通知中心、控制中心、日历等）纵向拖动转为滚轮滚动，启动台触摸横向拖动翻页而不误拎起图标重排。关闭后沿用系统兼容鼠标事件 |
| `notifyTimeout` | number | 3–30 s | 6 | 通知弹出后停留的时间（指针停在卡片上时不计时；`notifyAlways` 开启时忽略） |
| `notifyAlways` | bool | | false | 通知弹出后一直显示，直到手动关闭或全部清除（开启后忽略 `notifyTimeout`） |
| `notifyPlacement` | string | `dock` / `topLeft` / `topRight` / `bottomLeft` / `bottomRight` | `topRight` | 默认在系统主屏的右上角（版本 3 起；之前的文件里的 `dock` 迁移一次为 `topRight`，选过的角落不变），`dock` 在任务栏上方堆叠；角落模式下，弹窗和铃铛打开的通知中心均固定在系统主屏工作区的该角；几条新通知叠成一摞（与 `dock` 相同）：最新的一张贴着角落在最前，后面最多露出两张的边（上方的角露在下面、下方的角露在上面），新通知从所在一侧的屏幕边缘滑到最前，已有的退到它后面，弹窗只有这一摞那么高，那一侧屏幕的其余地方空着；滚轮翻看这一摞，点它在原处展开成列表（通知中心）。铃铛打开的通知中心多于一条时也先是一摞，点它展开成列表，“折叠”收回；通知中心的操作区在靠角的一端（上方的角在列表上方，下方的角在列表下方），列表超出屏幕高度可滚动 |
| `notifyHideBody` | bool | | false | 隐藏通知正文；同时把通知窗口排除在截图和屏幕共享之外 |
| `notifyFullscreen` | bool | | false | 全屏应用在前（例如全屏视频、浏览器 F11）时也弹出通知卡片；游戏在前时不弹出 |
| `notifyListener` | bool | | true | 通过 UserNotificationListener 把其他应用的 Windows 通知显示为 WuYou 卡片（系统横幅仍会出现，除非用户在 Windows 里关闭该应用的横幅）；微信、QQ、飞书、企业微信、钉钉的通知由各自的开关决定 |
| `notifyWeChat` | bool | | true | 读取微信的会话列表（UI 自动化，只读），非免打扰会话有新的未读消息时显示卡片；窗口打开过一次后，关到托盘也能读到会话名与摘要；读不到时，微信为消息闪烁即显示“微信 · 新消息” |
| `wechatBlockOfficial` | bool | | false | 屏蔽微信公众号通知（设置里微信那一行开关旁的“屏蔽公众号”，微信通知打开时才可勾选）：会话列表里“公众号”“订阅号”“服务号”这几行有新消息时不显示卡片。微信的界面只给出会话的显示名，单独列成一个会话的服务号仍按普通会话提醒 |
| `wechatReadDb` | bool | | false | 微信消息详情（实验性）：默认关闭；开启后以只读方式在内存中读取微信 4.x 本地加密数据库获取会话名与消息预览（不写入磁盘、不注入或修改微信进程），作为 UI 自动化不可读时的补充；仅在 `notifyWeChat` 与 `bar` 均开启时生效 |
| `notifyFeishu` | bool | | true | 读取飞书自己的消息弹窗里的文字（UI 自动化，只读），同时显示为 WuYou 卡片 |
| `notifyQQ` | bool | | true | QQ 的消息：它的 Windows 通知；QQ 缩在托盘里闪烁却没有通知时，显示一张“QQ · 新消息”卡片 |
| `notifyWeCom` | bool | | true | 企业微信的消息：它的窗口或托盘图标闪烁时，显示一张“企业微信 · 新消息”卡片 |
| `notifyDingTalk` | bool | | true | 钉钉的消息：同上，“钉钉 · 新消息” |
| `attentionLight` | bool | | true | 应用请求注意（窗口或托盘图标闪烁，例如新消息）时，任务栏图标底板亮白色、运行圆点变白，直到切到该应用；指针停在该图标上或放大波及它时暂时隐藏 |
| `attentionBounce` | bool | | false | 应用开始请求注意时，任务栏图标跳动三下（与启动时的跳动相同）；指针停在该图标上时不跳 |
| `barBadges` | bool | | true | 在任务栏图标右上角显示未读消息角标（微信、网页应用及在标题中给出未读数的邮件和聊天软件） |
| `bar` | bool | | true | 玻璃任务栏模块：关闭时栏的窗口隐藏，开始菜单、托盘、控制中心、日历与通知中心随之关闭，通知来源停止接收（Windows 自己的横幅照常出现），`hideTaskbar` 与 `hideBanners` 不再生效；渲染线程继续为小组件与菜单绘制玻璃。与 `widgets`、`stageManager` 互不依赖 |
| `widgets` | bool | | true | 桌面小组件；布局由 Core 存于 `widgets.json`（D35）。中号时钟和中号数字时钟的世界时钟城市可在小组件右键菜单“更改城市…”里逐个换，存为该小组件的 `cities`（城市名数组，按显示顺序；没有这一项时用北京、东京、伦敦、纽约，数字时钟用后三个） |
| `widgetDisplayMode` | string | `all` / `desktop` | `all` | 桌面小组件的多显示器模式：`all`（默认，每个已连接显示器各自独立显示小组件，首次接入的显示器从桌面显示器复制初始布局与内容，之后独立维护，拔出隐藏保留、重连恢复）；`desktop`（仅在 `desktopDisplay` 指定的桌面显示器上显示，其余显示器的小组件隐藏保留） |
| `widgetsOnRight` | bool | | false | 小组件逻辑网格从右侧排布；切换时镜像现有列，不改写 `widgets.json` |
| `widgetBackdrop` | string | `desktop` / `wallpaper` | `desktop` | 小组件玻璃的背景：实时抓取桌面窗口，或直接读取壁纸图片（省电）；都不含上层窗口（D38） |
| `widgetMaterial` | string | `glass` / `dusk` / `color` | `glass` | 小组件的样子：玻璃（`materialWidgets`，没有时为全局材质；墨色随玻璃变化）；暮色（同一块玻璃压上 22% 的黑，文字与图标全白，单色）；原色（不渲染玻璃，不透明的白底与浅色模式强调色，天气小组件为随天气变化的天空渐变） |
| `widgetLocationMode` | string | `auto` / `manual` | `auto` | 小组件位置模式：`auto`（默认读取 Windows 位置信息，失败回退网络定位）；`manual`（使用手动选择或输入的位置，小组件的时钟与天气均以该位置为准） |
| `widgetLocationCountry` | string | | `""` | 手动选择的国家/地区名 |
| `widgetLocationRegion` | string | | `""` | 手动选择的省级行政区/州名 |
| `widgetLocationCity` | string | | `""` | 手动选择或输入的城市名 |
| `widgetLocationCoords` | string | | `""` | 手动选择位置的经纬度 `"lat,lon"`（手动输入未预设坐标的城市时可为空，核心按城市名地理编码查询天气与时区偏移） |
| `widgetLocationTimezone` | string | | `""` | 手动选择位置的 Windows 时区键名（如 `"China Standard Time"`、`"Tokyo Standard Time"`）；自定义输入城市可为空，核心优先按天气预报返回的 `utc_offset_seconds` 计算当地时间 |
| `stageManager` | bool | | false | 工作流：前台应用留在屏幕中间，其他应用的窗口先在后台拍下画面，再最小化（不激活），画面斜立在屏幕一侧；桌面小组件的网格在侧边那一侧让出侧边的宽度（常驻与悬停弹出都让），`widgetsOnRight` 保持用户的选择；关闭时收起的窗口画面从卡片飞回原位、窗口随之恢复，Core 退出时立即全部恢复。Core 把收起的窗口按显示器记在 `%LOCALAPPDATA%\WuYou\stage.json`（窗口句柄、应用键与分组），异常退出后再次启动时接回仍处于最小化的窗口 |
| `stageDisplayMode` | string | `all` / `desktop` | `desktop` | 工作流的多显示器模式：`all`（每个已连接显示器各自独立运行工作流，副屏断开时隐藏并还原该屏收起的窗口、重连后自动恢复独立工作流）；`desktop`（默认，仅在 `desktopDisplay` 指定的桌面显示器上运行） |
| `stageOnRight` | bool | | false | 工作流的窗口放在屏幕右侧；默认左侧 |
| `stageOuterEdge` | bool | | false | 多显示器横向拼接时，自动将每块工作流屏幕的侧边放在不邻接其他屏幕的外侧边缘；单屏、三屏中间屏或上下布局仍遵循 `stageOnRight` |
| `stageAutoHide` | bool | | false | 悬停弹出：工作流平时隐藏，指针碰到那一侧的屏幕边缘时才滑出；默认常驻：压在侧边位置上的普通窗口来到前台时挪到旁边；窗口最大化、被拖到上面或应用铺满整个屏幕时让开（指针碰到屏幕边缘时滑出） |
| `stageMinimize` | bool | | false | 窗口最小化到工作流：前面的窗口最小化后，它的画面直接飞进一侧的卡片（不播放系统的最小化动画），点卡片换回前面；默认关闭（最小化的窗口不进工作流） |
| `stageDragMerge` | bool | | true | 拖动窗口到侧边：按住标题栏拖动窗口并在侧边卡片上松开时，它加入那张卡片的一组，画面飞进卡片，前台的其他窗口不动；它是前台唯一的窗口时，卡片上的窗口和它一起放到前台；拖过分组时略微放大并显示强调色圆环。在侧边卡片旁边的空处松开时（整列卡片亮起强调色边框），它离开前台的这一组，单独成为一张卡片，其余窗口留在前台；以后点它的卡片，它回到拖动前的位置。`stageExcluded` 中的窗口不参与；默认开启 |
| `stageArrange` | bool | | true | 自动排列组合的窗口：用户把窗口放到一起（Shift + 点按、把卡片拖到台上、把窗口拖到卡片上、Ctrl+Alt+G）时，台上的窗口并排放置，互不遮挡：按窗口的形状、大小、所需的最小尺寸和原来的位置选出分栏或分行；拖动卡片时用明暗显示每个窗口将放到哪里。其中一个离开后，其余的重新排满；只剩一个时恢复它原来的位置和大小（包括最大化）。应用自己打开的新窗口也留在它打开的位置。关闭后窗口都留在原处 |
| `stageAdjust` | bool | | true | 组合的窗口共用边界（需要 `stageArrange`）：用户放大或缩小其中一个时，挨着这条边界的窗口实时跟着调整，直到各自的最小尺寸；拖到另一个窗口的位置上停留片刻，两者交换位置，松开后回到自己的位置。关闭后用户移动或改过大小的窗口留在原处，可以重叠 |
| `stageLive` | bool | | true | 窗口改变大小时实时显示其内容（最大化、还原、换位置、合并、随栏调整）：窗口短暂移到屏幕旁边（留 2 px 在屏幕内），由显卡把它此刻画出的画面按动画中的轮廓剪裁显示，落地时与窗口逐像素重合；关闭后改用静止画面。HDR 显示器、节能模式或“省电”性能档、四周都有其他屏幕、应用禁止截取时自动使用静止画面 |
| `stageInSpeed` | string | `fastest` / `fast` / `normal` / `slow` | `normal` | 窗口从侧边来到台上（以及在台上换位置）的速度：正常 480 ms 的 0.5 / 0.72 / 1 / 1.4 倍 |
| `stageOutSpeed` | string | `fastest` / `fast` / `normal` / `slow` | `normal` | 窗口收到侧边的速度：正常 440 ms 的 0.5 / 0.72 / 1 / 1.4 倍 |
| `stageAvoid` | bool | | true | 窗口避开工作流：常驻显示时，到前面的窗口若挡住侧边卡片的位置，就水平移到卡片旁边（最大化的窗口不动）；关闭后窗口位置不变，卡片在被挡住时自动收起，指针移到屏幕边缘再滑出 |
| `stageReserve` | bool | | true | 卡片保留屏幕边缘：常驻显示时，侧边卡片像任务栏一样占用自己那一侧的工作区，最大化的窗口停在卡片旁边，卡片始终可见；悬停弹出、关闭工作流或退出时归还；关闭后最大化的窗口盖住卡片 |
| `stageShortcut` | bool | | true | Ctrl+Alt+G：前台窗口独自留在台前，其余的收到一张卡片；只有它一个时，把最近收起的那一组带回它旁边。仅工作流打开时注册，已被别的程序占用时不生效 |
| `stageCloseButton` | bool | | true | 工作流卡片的关闭按钮：指针停在侧边的一组卡片上时，右上角出现一个叉号，点它关闭这一组的所有窗口（向窗口发送关闭命令，应用自己的保存提示照常出现）；默认开启 |
| `stageScrollWrap` | bool | | true | 工作流卡片循环滚动：滚动侧边卡片列表到最后一张时，继续回到第一张（向上滚动到第一张之前时回到最后一张）；关闭后在列表两端停住；默认开启 |
| `stageNotFullscreen` | bool | | true | 工作流动画层不被当成全屏程序：切换窗口组时的动画层（一个透明、置顶、穿透点击的窗口，动画结束后还会保留约一分钟）比屏幕底边短 1 像素，Windows 与其他应用就不会把它当成全屏程序（否则这段时间里 `SHQueryUserNotificationState` 报告忙碌，通知横幅被压住，Pulse 的 Ctrl+Ctrl 这类全屏时保持安静的快捷键不响应）；关闭后动画层铺满整个屏幕；默认开启 |
| `stageExcluded` | string[] | | Windows 截图工具 | 不参与工作流的应用名单：这些应用的窗口永远不会被工作流收起，任务栏菜单也不提供“添加到当前组”；每项可以是可执行文件名（如 `wechat.exe`，匹配任意安装路径）、完整应用键，或包名前缀（如 `microsoft.screensketch_`，按 AUMID 前缀匹配），以反斜杠结尾的文件夹路径匹配其中所有程序（设置中心“查找游戏”加入的 Steam、Epic 游戏即按安装文件夹；Xbox Game Bar 识别过的游戏按程序完整路径），不区分大小写。核心发现正在运行的游戏（游戏商店库目录里的程序、Game Bar 识别过的游戏；Wallpaper Engine 不算游戏）不在名单里时，会按同样的格式自动加入并保存；用户删掉的条目在该游戏下次运行时会再加回来。另外，占满整个屏幕的窗口（全屏游戏、全屏视频）无论是否在名单里都不会被收起。默认只包含 Windows 截图工具（SnippingTool / ScreenClippingHost / ScreenSketch 包），其他截图工具可在设置中心自行添加；清空名单即全部参与工作流 |
| `edgeDockApps` | string[] | 最多 16 项 | 空 | 停靠在屏幕边缘的应用（写法同 `stageExcluded`）：每个应用有一个窗口停在屏幕之外、工作流侧边的对侧，不占桌面空间，也不参与工作流；指针停在那一侧边缘时滑入，使用期间保持显示，之后滑出。多个应用轮流使用整条边：唤出最近用过的一个，旁边的图标或滚轮换成另一个。设置中心没有这一项：工作流开着时把窗口拖到那条边缘松开即停靠，任务栏图标的菜单也可以停靠和取消，把窗口从边缘拖开也会取消，用 X 关闭窗口（包括藏进托盘）同样取消，下次打开是普通窗口。窗口大小（停靠时的和停靠前的）记在数据目录的 `edge-dock.txt`。以管理员身份运行的窗口不能停靠；全屏应用在前时指针不会唤出 |
| `imeBubble` | bool | | true | 输入法泡泡：`imeStatus` 开启时，任务栏收起期间切换输入语言，新状态显示在文字光标下方的一个小玻璃圆泡里：它从光标处弹出（与弹出面板同一条 kPop），再次切换只在原处交叉淡变字形，最后一次切换 1 秒后收回光标；读不到系统光标的应用改为显示在屏幕底部居中、从屏幕底边弹出。全屏窗口在前时不弹；关闭时已在屏幕上的泡泡立即收起 |
| `imeStatus` | bool | | true | 任务栏在托盘与状态之间显示前台窗口的输入：中/あ/가（拉丁输入为 a/A，A 表示 CapsLock）。点击时，开着的输入法在中文和英文之间切换，否则切到下一种输入语言。探测由事件驱动（前台切换、输入法窗口的显示/隐藏、Shift/CapsLock/Win+Space/Ctrl+Space 按键），只在事件后读取一次，不轮询 |
| `hideTaskbar` | bool | | true | WuYou 运行时隐藏系统任务栏（并设为自动隐藏）；新安装默认开启，没有这一项的旧设置文件按关闭读取，关闭或退出时恢复（D37）。隐藏期间另有一个看护进程（`WuYou.exe --guard <pid>`）：WuYou 无论怎样结束（崩溃、被结束进程），它都立刻还原任务栏、自动隐藏设置和请勿打扰；WuYou 约 15 秒无响应时先显示任务栏 |
| `hideTaskbarKeepWindow` | bool | | false | `hideTaskbar` 的隐藏方式：开启时不隐藏系统任务栏的窗口，而是给它设一个空的窗口区域（看不见、点不到，`IsWindowVisible` 仍为真），输入法状态栏、加速球等按系统任务栏是否可见判断全屏的悬浮小工具就不会跟着消失（#153）；关闭、恢复或看护进程还原时清掉这个区域 |
| `windowPeek` | bool | | true | 速览窗口：指针停在任务栏窗口预览的某张画面上片刻，该窗口在原位置显示，同一显示器上的其他窗口被淡化；任务栏和预览留在上面，指针离开或点击后结束；最小化的窗口不速览 |
| `altTabSwitcher` | bool | | true | Alt+Tab 打开 WuYou 的窗口切换器（`ui/window_switcher.h`）而不是 Windows 自己的：屏幕中间一块玻璃，各窗口按最近使用的顺序显示实时画面（DWM 缩略图）和应用图标、标题；按住 Alt 时 Tab / Shift+Tab、方向键移动选择，Esc 取消，Delete 请求关闭选中的窗口，指针移到卡片上即选中、单击即切换；选择停留多久都不会速览或切换窗口，只有松开 Alt 才切换。按住 Alt 期间按下的键不会传给前面的应用，开始切换时发送一次占位键（0xE8），Alt 的松开因此不会激活应用的菜单栏，Alt+Shift 也不会切换输入语言。前台应用以管理员身份运行或无边框铺满屏幕（游戏、视频），或同时按着 Ctrl / Windows 键时，Alt+Tab 仍交给 Windows；游戏暂停期间关闭 |
| `winTabOverview` | bool | | true | Win+Tab 打开 WuYou 的窗口总览（`ui/window_overview.h`）而不是 Windows 的任务视图：指针所在屏幕上的窗口从各自的位置散开，按 Alt+Tab 的顺序排成几行（一样的缩放比例，尽量大），桌面在后面变暗；最小化的窗口在其中淡入。单击一个窗口，所有窗口回到原位，它来到最前（最小化的从格子里放大回原位）；Esc、再按 Win+Tab 或单击空处则全部回去、什么都不变。方向键、Tab 移动选择，Enter 切换，Delete、中键或标题行的 × 关闭窗口。上方的“虚拟桌面”按钮打开 Windows 自己的任务视图。Windows 键的松开被屏蔽，不会再打开开始菜单。前台应用以管理员身份运行时仍交给 Windows；前面是全屏游戏或视频时打开 Windows 的任务视图 |
| `switcherSpeed` | string | `fastest` / `fast` / `normal` / `slow` | `normal` | Alt+Tab 切换器的动画速度档位，和 `genieSpeed` 一样：卡片滑动、选择框移动、画面出现和选中的窗口飞回原位所用的时间分别为正常的 0.5 倍（`fastest`）、0.72 倍（`fast`）、1 倍（`normal`，默认）、1.4 倍（`slow`）；在“系统”设置页开启 `altTabSwitcher` 后可调节 |
| `overviewSpeed` | string | `fastest` / `fast` / `normal` / `slow` | `normal` | Win+Tab 总览的动画速度档位，倍数同 `switcherSpeed`：窗口散开、回到原位，关闭窗口后其余窗口靠拢和淡出所用的时间；触控板手指拖动时窗口仍然跟手，松手后的部分按此速度；在“系统”设置页开启 `winTabOverview` 后可调节 |
| `touchpadGestures` | bool | | true | 精确式触控板的三指、四指滑动像 macOS 一样跟手（`shell/touchpad_input.h`、`ui/desktop_gestures.h`）：三指（或四指）上滑，窗口随手指从原位铺开（Win+Tab 的总览；关闭了总览时松手打开 Windows 的任务视图）；总览打开时下滑，窗口随手指回到原位；其余时候下滑是“显示桌面”：每个窗口从屏幕中央向外滑出屏幕，松手后发送 Win+D，之后再上滑窗口滑回来。四指左右滑动，Windows 的虚拟桌面并排跟着手指移动，最左、最右一个之后有橡皮筋回弹，松手过半（或快速一划）就在图层下面发送 Ctrl+Win+方向键，Windows 切换完成后图层离开。三指左右滑动打开 Alt+Tab 切换器，手指每移动一段选中下一个窗口，抬起即切换。抬起时按位置和速度（投影到停止点）决定继续还是退回。开启期间 Windows 自己的三指、四指滑动（`HKCU\Software\Microsoft\Windows\CurrentVersion\PrecisionTouchPad` 的 `ThreeFingerSlideEnabled`、`FourFingerSlideEnabled`）设为 0，原值保存在 `HKCU\Software\WuYou\TouchpadSwipes`，关闭此项或退出时恢复（期间被用户改过的值不动）；若 Windows 要重新登录才读这两个值，在那之前它自己的滑动也会出现。前台是全屏游戏或以管理员身份运行的应用时不显示图层，抬起过半时直接执行 Windows 的对应操作 |
| `genieMinimize` | bool | | false | 最小化的神奇效果：窗口最小化时像 macOS 一样“倒进”它在任务栏上的图标（两侧向图标弯曲、画面滑入）；开启时最前面的窗口不播放系统自己的最小化动画，恢复窗口仍是系统动画；工作流接管的窗口不受影响 |
| `genieSpeed` | string | `fastest` / `fast` / `normal` / `slow` | `normal` | 最小化神奇效果速度档位：`fastest`（280 ms）、`fast`（400 ms）、`normal`（560 ms，默认）、`slow`（760 ms）；在“任务栏”设置页开启 `genieMinimize` 后可调节 |
| `performance` | string | `sparing` / `balanced` / `effects` | `balanced` | 效果与耗电：`sparing` 约每秒 60 帧、内存中保留更少的窗口画面；`balanced` 接电源时完整帧率，用电池或 Windows 节能模式时等同 `sparing`；`effects` 始终完整帧率与清晰度。`genieQuality` 为 `auto` 时跟随它 |
| `genieQuality` | string | `auto` / `efficient` / `sharp` | `auto` | 神奇效果的窗口画面清晰度：`efficient`（笔记本）后台窗口（包括已最小化的窗口）的画面缩小到最长边 2560 px 保存，画面缓存上限 128 MB；`sharp`（台式机）按屏幕原始分辨率保存（最高 8K），缓存上限 384 MB，4K 屏幕上从图标恢复窗口时不再发虚，没有画面时的替身也更清晰；`auto`（默认）在没有电池的电脑上按 `sharp`，有电池时按 `efficient`。在“任务栏”设置页开启 `genieMinimize` 后可调节 |
| `hideBanners` | bool | | true | 默认打开（版本 3 起，之前的文件迁移一次为打开），所有通知都只在 `notifyPlacement` 的位置以卡片出现；只在 WuYou 读得到 Windows 通知（`notifyListener` 且已授权）时生效，读不到时系统横幅照常出现。打开“请勿打扰”（仅闹钟）去掉系统横幅，通知仍显示为 WuYou 卡片；Windows 已是“仅优先”等更宽松的勿扰模式时也改为“仅闹钟”；自动播放（AutoPlay）的 U 盘通知能穿透勿扰，另关掉它自己的横幅开关（通知仍在通知中心并成为 WuYou 卡片）；而“弹出成功”（可安全移除硬件）的系统提示在勿扰下被整体拦截（连通知中心都不进），WuYou 监听卷设备事件自己弹出拔出卡片（能确认弹出时与直接拔出的文案不同，不受本设置影响，`bar` 开着就有）。设备扫描与卷标读取在后台进行，也识别报告为固定介质的 USB 移动硬盘；失败的扫描不视作所有设备已拔出。关闭或退出时恢复原来的模式和开关（D37） |
| `winKeyStart` | bool | | false | 单独按下 Win 键时打开 WuYou 的开始菜单，Windows 的开始菜单不出现。低级键盘钩子在单独的线程上先扣下 Win 键：后面跟了别的键（Win + E 等）就把两个键一起交给 Windows，单独松开则 Windows 始终没有收到它。前台是管理员权限的窗口时（补发的按键送不进去）不拦截。Win + L 由系统在钩子之前处理，不受影响。需要打开 `bar` |
| `remoteVisible` | bool | | false | “远程控制兼容”：WuYou 的窗口不再从屏幕采集（含 DXGI 桌面复制）中排除，UU 远程、ToDesk、向日葵等远控和录屏软件能看到任务栏、开始菜单和小组件；此时玻璃映出桌面壁纸，而不是实时的屏幕内容。切换后立即生效 |
| `pauseDuringGames` | bool | | false | “游戏期间暂停 WuYou”：检测到正在运行的已识别游戏（全屏 Direct3D 或已识别的游戏窗口）时自动挂起 WuYou 的任务栏、顶部菜单栏、Stage、小组件、正在播放监听、系统托盘接管（`trayHost`）、Windows 键接管与通知拦截并恢复 Windows 原生任务栏与横幅；在游戏进程退出（或从托盘菜单手动恢复）后自动重新启用。`explorerMode` 为 `off` 时，游戏期间资源管理器及其任务栏也会回来，游戏结束后再次关闭 |
| `winNumbers` | bool | | false | Win + 1…9、0 打开栏上第 1…10 个应用，和点按它一样（没开就启动，开着就切换过去）。与 `winKeyStart` 共用同一个键盘钩子；只开这一项时，单独按 Win 仍交给 Windows。带 Shift、Ctrl、Alt 的组合照常交给 Windows。需要打开 `bar` |
| `fastSearch` | bool | | true | 即时查找文件：`WuYouSearch.exe`（`rust/search`）随 WuYou 运行，开始菜单的搜索和文件管理器边输入边列出本机磁盘上的文件；不装服务、不要管理员权限，随 WuYou 退出 |
| `filesExplorer` | bool | | true | WuYou 自己打开文件夹时（Win+E、栏上的文件资源管理器、文件夹堆叠、菜单栏、开始菜单）用 `WuYouFiles.exe`（`rust/explorer`）；关闭或文件不存在时用 Windows 的文件资源管理器 |
| `filesDefault` | bool | | false | 桌面和其他程序打开的文件夹、磁盘也用它。只写当前用户的 `HKCU\Software\Classes\{Directory,Drive}\shell\open`，且为易失性键：关闭此项、退出 WuYou 时删除，注销后 Windows 自动忘记；已有其他文件管理器的设置时不动。其他程序直接让 Windows 资源管理器打开的窗口（如 Chrome 的“在文件夹中显示”）也由它接手：新窗口先不显示，读出文件夹和选中的文件，在 `WuYouFiles.exe` 里打开后关闭；“此电脑”、ZIP、手机等不是文件夹的位置和已经开着的窗口不动。需要打开 `filesExplorer` |
| `filesDialogs` | bool | | true | 其他程序的打开和保存对话框由 `WuYouFiles.exe` 显示：`WuYouDialogs.dll`（`native/dialogs`）只为当前用户代替系统的 `FileOpenDialog` 和 `FileSaveDialog`。写入 `HKCU\Software\Classes\CLSID` 的易失性键，关闭此项或退出 WuYou 时删除；已有其他程序的设置时不动。32 位程序、以管理员身份运行的程序和带有自定义按钮的对话框仍用 Windows 的。需要打开 `filesExplorer` |
| `taskManager` | bool | | true | Ctrl+Shift+Esc 和 WuYou 的菜单打开 `WuYouTasks.exe`（`rust/taskmanager`）；关闭或文件不存在时打开 Windows 的任务管理器 |
| `explorerMode` | enum | `normal` / `light` / `off` | light | WuYou 运行期间如何处理 Windows 资源管理器：`normal` 不处理；`light` 在输入停下时让它交还近期未用的内存。`off`（实验性）先显示自己的桌面，再结束资源管理器并接手它的工作（见 RUST.md）；改回、退出 WuYou、崩溃或无响应后恢复。第一次会询问，30 秒内没有回答就恢复，并把此项改为 `light`。未知值按 light 处理 |
| `startOnLogin` | bool | | true | 当前用户开机自启。正式安装每次启动时，若此值为开且未在任务管理器“启动应用”里被关闭，会按 `startupMode` 同步开机项并移除本安装的另一种模式旧项；关闭此项或卸载时同时移除本安装的登录任务与 Run 项，不触碰其他安装位置的开机项；开发构建不修改开机项 |
| `startupMode` | string | `task` / `run` | `task` | 开机自启方式：`run` 写入 `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` 下的 `WuYou` 项（Windows 要等登录稳定后才启动，可能晚几分钟；并检查 `StartupApproved\Run\WuYou`）；`task` 创建当前用户的标准权限计划任务 `WuYou Startup-<SID>`（默认，登录后立即启动，同样不触发 UAC 弹窗；无法创建时改用 `run` 的方式） |
| `autoUpdate` | bool | | true | 启动或运行时自动检查新版本并准备更新 |
| `pins` | array | | 见下 | 固定的应用，按顺序显示 |

`pins` 的每一项：`{"name": "显示名", "path": ".lnk / .exe 路径，可空", "args": "附加参数，可空", "aumid": "AppUserModelID，可空", "multipleWindows": false}`。`multipleWindows` 可省略，浏览器与 Windows 文件管理器默认允许新窗口，聊天、音乐及其他应用默认打开已有页面；中键与“打开新窗口”遵循此设置。浏览器仅按常用程序文件名识别（Chrome、Edge、Firefox、Brave、Opera、Vivaldi、Chromium），不扫描协议注册或按显示名推断。主窗口关闭到后台时，优先通过应用自己的托盘入口恢复；托盘入口不可达或无响应时，对非聊天应用重新启动，若仍未显示窗口则作为最后手段恢复其隐藏主窗口（聊天应用不重新启动，以免弹出其他账号的登录窗口）。识别同一应用时 `aumid` 优先，其次匹配启动器与实际程序；多个固定项共用的程序路径不作模糊归组。设置文件里**没有** `pins` 键时（首次运行），Core 导入用户当前 Windows 任务栏的固定项（`%APPDATA%\Microsoft\Internet Explorer\Quick Launch\User Pinned\TaskBar\*.lnk`），`get` 返回的 `current` / `saved` 中包含导入结果；保存后写入文件，之后不再导入。

开始菜单的排列不在设置文件里，而是 Core 自己保存在同一目录的 `start.json`：`{"version":2,"size":"medium","icon":"medium","tiles":[{"id":"应用 id","name":"名称"},{"id":"folder:1","name":"文件夹名","apps":[{"id":…,"name":…}]}]}`。`hidden` 是用户隐藏的应用 id（右键“隐藏”）：不出现在网格、文件夹和搜索里，只在“全部应用”末尾的“已隐藏”下面（右键开始菜单空白处“显示隐藏的应用”直接到那里），右键“取消隐藏”或“固定到开始菜单”恢复。`size` 与 `icon` 各有 `small` / `medium` / `large` / `xlarge` 四档，互不覆盖；新布局两者均默认 `medium`。菜单右上角握把只改变网格大小，空白处右键把“菜单大小”和“图标大小”分为两组；菜单大小组只列屏幕当前能容纳的档位，不能保证所有屏幕和图标档位下都能显示 13 × 6。屏幕放不下偏好网格时，实际显示临时降到能容纳的最大档，偏好保留，缩小图标后可恢复。

旧设置没有 `startSize` / `startIcon` 时，分别沿用 `start.json` 的 `size` / `icon`；旧的版本 2 布局缺少或无法识别某一项时，该项回退到 `medium`，因此没有独立图标设置的布局沿用 40 DIP 中号图标。保留版本 1（包括没有 `version`）原有兼容规则：有非空 `size` 时，旧 `large` 映射为现在的 `medium`，其他旧值映射为 `small`；没有非空 `size` 但有 `cols` / `rows` 时，列数 ≥ 9 或行数 ≥ 4 映射为 `medium`，否则为 `small`；两者都没有时保留默认 `medium`。版本 1 图标回退到 `medium`。Core 启动时将解析后的尺寸回填到缺失的设置键。

应用 id 是 AppsFolder 里的解析名（AUMID、已知文件夹路径）或快捷方式的完整路径。没有 `tiles` 键时，菜单显示 Windows 开始菜单的固定项；用户第一次拖动、建文件夹、固定或移除时，把当时的固定项复制进来，之后与 Windows 的固定项互不影响；右键空白处“恢复为 Windows 开始菜单的固定项”删去 `tiles`。已卸载的应用不显示。

预设只改材质键（transparency、blur、refraction、edge、dispersion、highlight、shadow、tint），不改布局与内容键。预设由 `BarSettings.cs` 的 `Liquid()` / `Frosted()` 定义，液态默认值与 `native/core/settings.h` 保持一致。

## 管道

- 名称：`\\.\pipe\WuYou.Core.<会话 ID>`；消息模式；拒绝远程客户端；Core 以 `FILE_FLAG_FIRST_PIPE_INSTANCE` 创建，其他进程无法预先占用名称。
- DACL：使用当前进程令牌的 `TokenUser` SID 构建 `D:P(A;;GA;;;<userSid>)(A;;GA;;;SY)(A;;GA;;;BA)` 安全描述符；以管理员身份（高完整性）运行时附加 `S:(ML;;NW;;;ME)` 标签，使同一 Windows 用户的普通与提权 `WuYou.Settings.exe` 均可连接，同时隔离其他本地用户与低完整性进程。
- Settings 连接后用 `GetNamedPipeServerProcessId` 核对对端的完整可执行路径，必须对应本分发目录的 WuYou.exe。不同安装位置不共用设置连接；另一实例已运行时明确提示，仍不支持两套任务栏并行。管道名称沿用内部标识 WuYou.Core。
- 同一时间只服务一个客户端。每条请求是一个 UTF-8 JSON 消息，对应一条回复。

| 请求 | 回复 | 行为 |
| --- | --- | --- |
| `{"op":"get"}` | `{"op":"state","protocol":1,"instanceId":"…","revision":1,"elevated":false,"saved":{…},"current":{…},"path":"…"}` | 已保存值与当前生效值（可能含未保存预览）、核心实例标识 `instanceId`、单调修订号 `revision`（从 1 起，每次 Core 自身修改或 `commit` 成功落盘后递增）以及当前核心是否以管理员权限运行（`elevated`） |
| `{"op":"quit"}` | `{"op":"ok"}` 或 `{"op":"error","message":…}` | 请核心退出（供普通权限设置窗口请求高权限核心退出时使用） |
| `{"op":"preview","settings":{…}}` | `{"op":"ok"}` | 只改内存，立即重绘；可只发部分键 |
| `{"op":"commit","instanceId":"…","expectedRevision":1,"settings":{…}}` | `{"op":"ok","instanceId":"…","revision":2,"warning":…}`（`warning` 可省）、`{"op":"conflict","instanceId":"…","revision":2,"saved":{…},"current":{…},"message":"settings changed since last read"}` 或 `{"op":"error","message":…}` | 仅当请求中的 `instanceId` 与 `expectedRevision`（若有）均与当前服务端一致时才写盘并递增 `revision`；否则拒绝覆盖并返回 `conflict` 与最新快照（旧客户端不带这两个字段时保持兼容）。文件已保存但自启修改失败时仍返回 `ok` 与 `warning`，界面接受保存快照并显示警告 |
| `{"op":"cancel"}` | `{"op":"ok"}` | 恢复到已保存值 |
| `{"op":"add-widget","kind":"clock","size":"small"}` | `{"op":"ok"}` 或 `{"op":"error","message":…}` | 添加小组件并保存布局；不改变设置预览租约 |
| `{"op":"pick-apps","for":"menubar"}` | `{"op":"ok","id":1}` 或 `{"op":"error","message":…}` | 在启动台里挑选应用（`for`：`menubar` 菜单栏上的应用，`stage` 工作流不管理的应用，`dock` 任务栏上的应用），复用给分区添加应用的选择界面；立即返回挑选的 `id`，结果用 `pick-result` 取 |
| `{"op":"pick-result","id":1}` | `{"op":"pending"}`、`{"op":"ok","apps":[{"name","path","args","aumid","exe","stageEntry"}…]}`、`{"op":"cancelled","apps":[]}` 或 `{"op":"error","message":"unknown pick"}` | 挑选的结果：还在挑选时为 `pending`；点“完成”后返回所选应用（原本已选的在前，其余按勾选顺序），每项含固定用的字段、程序路径 `exe`，以及工作流排除列表使用的 `stageEntry`（程序文件名，打包应用为包名前缀）；取消、按 Esc 或关闭启动台为 `cancelled`。结果只能取一次 |

客户端断开时若当前值与已保存值不同，Core 自动撤销预览（预览租约）。Settings 端拖动滑块时同一时间只有一个预览请求在途，返回后再发送最新状态，不积压。

短请求自进入客户端起有 5 秒总期限，包含等待信号量、写入、刷新和读取。超时会取消本连接、释放排队请求；窗口关闭也取消在途操作。连接中断后的提交不会自动退回离线写入或当作成功；重新连接并读取 state 后核对保存结果。回复上限为 1 MiB。

向 UI 发送 add-widget 内部消息前，把名称解析成 WidgetKind / WidgetSize 两个值类型；SendMessageTimeout 超时后不留下局部字符串指针。

Core 自己也会改设置（栏的右键菜单、控制中心里的开关，例如工作流），改后同样写入设置文件。Settings 监视这个文件，变化后用 `get` 重新读取：已保存值里变了的键同步到界面，用户在 Settings 里尚未保存的其他修改保留，并重新发送预览。

Core 未运行时，Settings 直接读写设置文件，Core 下次启动生效。

## Core 命令行

| 参数 | 作用 |
| --- | --- |
| （无） | 启动；若已在运行，则打开设置窗口 |
| `--exit` | 请正在运行的实例退出，最多等 10 秒（安装、升级用） |
| `--restore` | 恢复原来的 Windows：先询问，再结束 WuYou（卡死时强制结束），撤销它对 Windows 的全部改动并移除开机启动项，最后报告结果。没有实例在运行或上次崩溃后也可使用，可重复执行。返回 0 全部恢复，1 WuYou 仍在运行、未做任何改动，2 有一项未能恢复（见 core.log） |
| `--restore --quiet` | 同上，但不询问也不提示（卸载脚本用）；另一目录的实例正在运行时，只移除本目录自己的条目 |
| `--replace` | 启动时若同一目录已有实例在运行，先请求其退出并接管（如重启为管理员权限时使用） |
| `--development` / development.txt | 显式开发身份：不注册正式卸载项、快捷方式或 Windows 自启。本地 CMake / dotnet 构建默认也是开发身份；tools/build.ps1 -Development 输出至 dist/Development/WuYou，正式打包显式关闭开发编译标记 |
| `--ready-event <name>` | 更新启动握手；核心在 UI 消息循环和管道就绪后确认，设置中心在窗口加载后确认；更新保持核心运行时，设置中心还必须成功读取对应核心的 state |
| `--debug-capturable` | 仅开发：不排除捕获并冻结背景，用于截取真实画面；程序发送的按键视为手动按下（`tests/desktop-lab`） |
