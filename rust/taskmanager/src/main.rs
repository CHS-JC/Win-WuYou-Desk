//! WuYouTasks.exe [--tray] [/startup]: the task manager. Derived from WinRust (NOTICE.md).
#![windows_subsystem = "windows"]
#[macro_use]
extern crate wuyou_common;
mod app;
mod approved;
mod data;
mod draw;
mod gpu;
mod hw;
mod model;
mod net;
mod perf;
mod res;
mod single;
mod startup;
mod store;
mod suspect;
mod sys;
mod typeahead;
mod ui;

use app::*;
use data::*;
use model::*;
use native_windows_gui as nwg;
use std::{
    cell::{Cell, RefCell},
    collections::{HashMap, HashSet},
    rc::Rc,
    time::Instant,
};
use ui::*;
use winapi::um::winuser::*;

fn xy(l: isize) -> (i32, i32) {
    ((l & 0xFFFF) as i16 as i32, ((l >> 16) & 0xFFFF) as i16 as i32)
}

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    // Только один экземпляр: второй запуск (Ctrl+Shift+Esc, ярлык, «Параметры» → автозагрузка) поднимает уже
    // открытое окно. Из автозагрузки — молча выходим, чтобы вход в систему не открывал окно сам.
    // Мьютекс берём после перезапуска с правами администратора: иначе его держал бы промежуточный процесс.
    let title = t!("Диспетчер задач", "Task Manager", ja: "タスク マネージャー", pt: "Gerenciador de Tarefas", zh: "任务管理器", es: "Administrador de tareas", de: "Task-Manager", fr: "Gestionnaire des tâches", tr: "Görev Yöneticisi", tw: "工作管理員", uk: "Диспетчер завдань");
    if !single::claim() {
        if !args.iter().any(|a| a == "--tray") {
            single::activate_existing(title);
        }
        return;
    }
    // If it breaks, Ctrl+Shift+Esc must not stay without an answer: Windows' own Task Manager opens.
    std::panic::set_hook(Box::new(move |info| {
        let dir = store::dir();
        let _ = std::fs::create_dir_all(&dir);
        let _ = std::fs::write(dir.join("crash.log"), format!("{info}\n{}", std::backtrace::Backtrace::force_capture()));
        sys::start_windows_taskmgr();
    }));
    let hidden = args.iter().any(|a| a == "--tray");
    nwg::enable_visual_styles();
    nwg::init().expect("не удалось инициализировать Win32");
    let scale = nwg::scale_factor();
    let mut font = nwg::Font::default();
    nwg::Font::builder().family(wuyou_common::style::ui_face()).size(17).build(&mut font).unwrap();
    nwg::Font::set_global_default(Some(font));

    store::trim_history(10_080);
    let cfg = store::load();
    // `taskmgr /0 /startup` (так «Параметры» открывают автозагрузку) — сразу на эту страницу
    let startup_asked = args.iter().any(|a| a.eq_ignore_ascii_case("/startup"));
    let page = if startup_asked { Page::Startup } else { NAV.get(cfg.view).map_or(Page::Processes, |n| n.0) };

    // иконки из ресурса exe (id 1); если ресурса нет — системная
    let embed = nwg::EmbedResource::load(None).ok();
    let load_icon = |out: &mut nwg::Icon, size: (u32, u32)| {
        let ok = embed.as_ref().is_some_and(|e| nwg::Icon::builder().source_embed(Some(e)).source_embed_id(1).size(Some(size)).build(out).is_ok());
        if !ok {
            nwg::Icon::builder().source_system(Some(nwg::OemIcon::Information)).build(out).unwrap();
        }
    };
    let (mut icon_big, mut tray_icon) = (nwg::Icon::default(), nwg::Icon::default());
    load_icon(&mut icon_big, (32, 32));
    load_icon(&mut tray_icon, (16, 16));

    let mut win = nwg::Window::default();
    nwg::Window::builder()
        .flags(if hidden { nwg::WindowFlags::MAIN_WINDOW } else { nwg::WindowFlags::MAIN_WINDOW | nwg::WindowFlags::VISIBLE })
        .icon(Some(&icon_big))
        .size((cfg.size.0 as i32, cfg.size.1 as i32))
        .position(cfg.pos)
        .title(title)
        .build(&mut win)
        .unwrap();
    // метка окна: по ней второй запуск находит это окно, не открывая доступ к процессу (UAC-граница)
    if let Some(h) = win.handle.hwnd() {
        single::mark_window(h);
        single::ensure_on_screen(h);
    }
    let mut search = nwg::TextInput::default();
    nwg::TextInput::builder()
        .parent(&win)
        .placeholder_text(Some(t!("Введите имя, издателя или PID для поиска", "Type a name, publisher or PID to search", ja: "名前、発行元、または PID を入力して検索", pt: "Digite um nome, editor ou PID para pesquisar", zh: "输入名称、发布者或 PID 进行搜索", es: "Escribe un nombre, editor o PID para buscar", de: "Namen, Herausgeber oder PID zum Suchen eingeben", fr: "Saisissez un nom, un éditeur ou un PID pour rechercher", tr: "Aramak için ad, yayıncı veya PID yaz", tw: "輸入名稱、發行者或 PID 以搜尋", uk: "Введіть назву, видавця або PID для пошуку")))
        .flags(nwg::TextInputFlags::VISIBLE | nwg::TextInputFlags::TAB_STOP)
        .position((0, 0))
        .size((300, 20))
        .build(&mut search)
        .unwrap();
    // поле ввода окна «Запустить новую задачу»: контрол создаётся сразу, показывается по требованию
    let mut run_input = nwg::TextInput::default();
    nwg::TextInput::builder()
        .parent(&win)
        .placeholder_text(Some(t!("например, notepad.exe", "e.g. notepad.exe", ja: "例: notepad.exe", pt: "por exemplo, notepad.exe", zh: "例如 notepad.exe", tw: "例如 notepad.exe", uk: "наприклад, notepad.exe")))
        .flags(nwg::TextInputFlags::TAB_STOP)
        .position((0, 0))
        .size((200, 22))
        .build(&mut run_input)
        .unwrap();
    #[allow(deprecated)] // the plain WM_TIMER is all a 1-second refresh needs; AnimationTimer runs its own thread
    let mut timer = nwg::Timer::default();
    #[allow(deprecated)]
    nwg::Timer::builder().parent(&win).interval(1000).stopped(false).build(&mut timer).unwrap();
    let mut tray = nwg::TrayNotification::default();
    nwg::TrayNotification::builder().parent(&win).icon(Some(&tray_icon)).tip(Some(title)).build(&mut tray).unwrap();

    let ui = Ui {
        page,
        nav_open: false,
        th: theme(true),
        rows: vec![],
        sel: None,
        hold: None,
        hover_list: false,
        expanded: HashSet::new(),
        sorts: HashMap::from([(Page::Processes, (cfg.sort.min(7), cfg.desc))]),
        search: String::new(),
        hit: Hit::None,
        mouse: (0, 0),
        scroll: 0.0,
        drag: None,
        perf_sel: draw::PerfKind::Cpu,
        toast: None,
        tip: None,
        lay: None,
        last_click: None,
        col_drag: None,
        run: false,
    };
    let app = Rc::new(App {
        win,
        search,
        run_input,
        timer,
        tray,
        tray_icon,
        icon_big,
        data: RefCell::new(Data::new(cfg.clone())),
        ui: RefCell::new(ui),
        fonts: Fonts::new(scale),
        scale,
        edit_brush: Cell::new(0),
        search_rect: Cell::new(R::new(0, 0, 0, 0)),
        run_rect: Cell::new(R::new(0, 0, 0, 0)),
        last_tick: Cell::new(Instant::now()),
    });
    app.apply_theme();
    {
        let mut d = app.data.borrow_mut();
        match page {
            Page::Startup => d.load_startup(),
            Page::History => d.load_history(),
            _ => {}
        }
    }
    app.tick();
    app.apply_speed(); // сохранённая частота обновления (в том числе «Приостановлено»)

    let hwnd = app.win.handle.hwnd().unwrap();
    single::let_message_through(hwnd); // this window may be elevated

    // второй запуск присылает это сообщение: показать окно вместо второго диспетчера задач
    let activate_msg = single::activate_message();

    let a = app.clone();
    let _raw = nwg::bind_raw_event_handler(&app.win.handle, 0x10000, move |hwnd, msg, w, l| -> Option<isize> {
        match msg {
            WM_PAINT => {
                a.paint(hwnd);
                Some(0)
            }
            WM_SETTINGCHANGE | WM_THEMECHANGED => {
                a.refresh_system_theme();
                None
            }
            WM_ERASEBKGND => Some(1),
            WM_GETMINMAXINFO => unsafe {
                let mmi = &mut *(l as *mut MINMAXINFO);
                mmi.ptMinTrackSize = winapi::shared::windef::POINT { x: (860.0 * a.scale) as i32, y: (560.0 * a.scale) as i32 };
                Some(0)
            },
            WM_DISPLAYCHANGE => {
                single::ensure_on_screen(hwnd);
                None
            }
            WM_SIZE => {
                if w == SIZE_RESTORED {
                    single::ensure_on_screen(hwnd);
                }
                a.invalidate();
                None
            }
            WM_MOUSEMOVE => {
                let (x, y) = xy(l);
                a.on_mouse_move(hwnd, x, y);
                None
            }
            WM_MOUSELEAVE => {
                a.on_mouse_leave();
                None
            }
            WM_LBUTTONDOWN => {
                let (x, y) = xy(l);
                a.on_lbutton_down(hwnd, x, y);
                Some(0)
            }
            WM_LBUTTONUP => {
                a.on_lbutton_up();
                None
            }
            WM_RBUTTONUP => {
                let (x, y) = xy(l);
                a.on_rbutton_up(hwnd, x, y);
                Some(0)
            }
            WM_MOUSEWHEEL => {
                a.on_wheel(((w >> 16) & 0xFFFF) as i16);
                Some(0)
            }
            wuyou_common::touch::WM_GESTURENOTIFY => unsafe {
                wuyou_common::touch::allow_vertical_pan(hwnd as _);
                None
            },
            wuyou_common::touch::WM_GESTURE => unsafe {
                if let Some(steps) = wuyou_common::touch::vertical_pan_steps(hwnd as _, l, 24) {
                    if steps != 0 {
                        a.on_wheel((-steps).saturating_mul(120).clamp(i16::MIN as i32, i16::MAX as i32) as i16);
                    }
                    Some(0)
                } else {
                    None
                }
            },
            WM_KEYDOWN | WM_SYSKEYDOWN => {
                a.on_key(hwnd, w as u32);
                None
            }
            WM_TIMER if w == 77 => {
                a.on_tip_timer(hwnd);
                Some(0)
            }
            WM_CTLCOLOREDIT => unsafe {
                // поле поиска: цвета как у плашки в шапке
                let th = a.ui.borrow().th;
                winapi::um::wingdi::SetTextColor(w as _, th.text.c());
                winapi::um::wingdi::SetBkColor(w as _, th.panel.c());
                Some(a.edit_brush.get())
            },
            m if activate_msg != 0 && m == activate_msg => {
                a.show_window();
                Some(0)
            }
            WM_SETCURSOR => {
                // над границей колонки — курсор «тянуть влево-вправо», иначе обычная стрелка от nwg
                let over = matches!(a.ui.try_borrow().map(|u| u.hit), Ok(Hit::ColResize(_)));
                if over {
                    unsafe { SetCursor(LoadCursorW(std::ptr::null_mut(), IDC_SIZEWE)) };
                    Some(1)
                } else {
                    None
                }
            }
            _ => None,
        }
    })
    .unwrap();

    let a = app.clone();
    let _h = nwg::full_bind_event_handler(&app.win.handle, move |evt, data, handle| {
        use nwg::Event as E;
        match evt {
            E::OnWindowClose => {
                if let nwg::EventData::OnWindowClose(d) = data {
                    let (asked, to_tray) = { let c = &a.data.borrow().cfg; (c.tray_asked, c.to_tray) };
                    let to_tray = if asked { Some(to_tray) } else { a.ask_tray() };
                    if to_tray.is_none() {
                        d.close(false); // "Cancel": the window stays
                    } else if to_tray == Some(true) {
                        d.close(false);
                        a.save_settings();
                        a.win.set_visible(false);
                    } else {
                        a.quit();
                    }
                }
            }
            E::OnTimerTick => a.on_timer(),
            E::OnTextInput if handle == a.search.handle => a.on_search_changed(),
            E::OnMousePress(nwg::MousePressEvent::MousePressLeftUp) if handle == a.tray.handle => a.show_window(),
            E::OnContextMenu if handle == a.tray.handle => {
                let (x, y) = nwg::GlobalCursor::position();
                let items = a.tray_menu();
                if let Some(h) = a.win.handle.hwnd() {
                    if let Some(act) = a.show_menu(h, &items, x, y) {
                        a.do_act(act);
                    }
                }
            }
            _ => {}
        }
    });
    // started by a hotkey or another process: Windows may keep it behind the app in front (#272)
    if app.win.visible() {
        if let Some(h) = app.win.handle.hwnd() {
            wuyou_common::fg::force(h as _);
        }
    }

    // Enter — запустить, Esc — закрыть: клавиши приходят в поле ввода, до окна они не доходят
    let a = app.clone();
    let _run_keys = nwg::bind_raw_event_handler(&app.run_input.handle, 0x10001, move |_hwnd, msg, w, _l| -> Option<isize> {
        if msg != WM_KEYDOWN {
            return None;
        }
        match w as u32 {
            13 => {
                a.run_command();
                Some(0)
            }
            27 => {
                a.close_run_dialog();
                Some(0)
            }
            _ => None,
        }
    })
    .unwrap();
    nwg::dispatch_thread_events();
}
