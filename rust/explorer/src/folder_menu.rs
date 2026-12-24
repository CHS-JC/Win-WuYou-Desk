//! The menu of the folder itself (right click on empty space), and where the switches in it are kept.

use super::*;

/// %LOCALAPPDATA%\WuYou\files\`name`. A switch is on when its file is there.
pub(super) fn setting_file(name: &str) -> PathBuf { wuyou_common::files_dir().join(name) }

/// The Recycle Bin, by the last part of its address.
pub(super) fn is_bin(p: &Path) -> bool { p.file_name().is_some_and(|n| n == BIN) }

/// A picture Windows can show as the wallpaper.
pub(super) fn is_wallpaper_image(p: &Path) -> bool {
    p.is_file() && p.extension().is_some_and(|e| matches!(e.to_string_lossy().to_lowercase().as_str(), "jpg" | "jpeg" | "png" | "bmp" | "gif" | "tif" | "tiff" | "jfif" | "heic" | "webp"))
}

pub(super) fn set_wallpaper(h: HWND, p: &Path) {
    use windows_sys::Win32::UI::WindowsAndMessaging::{SystemParametersInfoW, SPI_SETDESKWALLPAPER, SPIF_SENDCHANGE, SPIF_UPDATEINIFILE};
    let ok = unsafe { SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, w(&p.to_string_lossy()).as_ptr() as _, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE) } != 0;
    if !ok { warn(h, &std::io::Error::last_os_error().to_string()); }
}

/// The rows a folder's menu and the desktop's menu begin with: new, paste, terminals. `common_run` carries them out.
#[allow(unsafe_op_in_unsafe_fn)]
pub(super) unsafe fn common_rows(m: HMENU) -> newfile::Choices {
    let paste_lbl = t!("Вставить", "Paste", ja: "貼り付け", pt: "Colar", zh: "粘贴", es: "Pegar", de: "Einfügen", fr: "Coller", tr: "Yapıştır", tw: "貼上", uk: "Вставити");
    let new = CreatePopupMenu();
    let choices = newfile::populate(new);
    menu::submenu(m, "\u{E710}", new_label(), new);
    if sh::can_paste() { menu::item(m, 3, "\u{E77F}", paste_lbl, false); } else { menu::item_off(m, 3, "\u{E77F}", paste_lbl); }
    // Explorer's "Paste shortcut": a .lnk to each copied file or folder, right under Paste
    if sh::can_paste_link() && !in_zip() { menu::item(m, 48, "\u{E71B}", paste_shortcut_label(), false); } else { menu::item_off(m, 48, "\u{E71B}", paste_shortcut_label()); }
    if console_dir(&cur_dir()) {
        let term = CreatePopupMenu();
        menu::item(term, 17, "\u{E756}", t!("Открыть командную строку здесь", "Open cmd here", ja: "ここでコマンド プロンプトを開く", pt: "Abrir cmd aqui", zh: "在此处打开命令提示符", es: "Abrir cmd aquí", de: "Eingabeaufforderung hier öffnen", fr: "Ouvrir l’invite de commandes ici", tr: "cmd'yi burada aç", tw: "在此處開啟命令提示字元", uk: "Відкрити командний рядок тут"), false);
        menu::item(term, 33, "\u{E7EF}", cmd_admin_label(), false);
        menu::item(term, 34, "\u{E7EF}", ps_admin_label(), false);
        if wt().is_some() { menu::item(term, 18, "\u{E756}", term_label(), false); }
        if code().is_some() { menu::item(term, 19, "\u{E943}", code_label(), false); }
        menu::submenu(m, "\u{E756}", t!("Терминал", "Terminal", ja: "ターミナル", pt: "Terminal", zh: "在终端中打开", es: "Terminal", de: "Terminal", fr: "Terminal", tr: "Terminal", tw: "在終端機中開啟", uk: "Термінал"), term);
    }
    choices
}

/// A row of `common_rows` or "Properties" was picked in the menu of `dir`. False: the row is another one's.
pub(super) fn common_run(h: HWND, id: i32, dir: &PathBuf) -> bool {
    match id {
        3 => paste(h, dir),
        5 => properties(dir),
        17 => open_cmd(dir),
        18 => open_term(h, dir),
        19 => open_code(h, std::slice::from_ref(dir)),
        33 | 34 => { open_admin(h, dir, id == 34); return true; }
        48 => {
            let made = paste_shortcuts(h, dir);
            reload(h);
            if !desk() && !made.is_empty() { unsafe { select_paths(&made) }; }
            return true;
        }
        _ => return false,
    }
    reload(h);
    true
}

/// The toolbar's buttons a narrow window has no room for and the menu has no row for otherwise. False: there are none.
#[allow(unsafe_op_in_unsafe_fn)]
unsafe fn moved_rows(m: HMENU) -> bool {
    let (side, fwd) = ui::moved_into_menu();
    if fwd { menu::item(m, 61, "\u{E72A}", ui::fwd_label(), false); }
    if side { menu::item(m, 60, "\u{E946}", ui::side_label(), details::enabled()); }
    side || fwd
}

fn moved_run(h: HWND, id: i32) -> bool {
    match id {
        60 => unsafe { details::toggle(h) },
        61 => nav(h, false),
        _ => return false,
    }
    true
}

/// Right click on empty space: the folder's own menu.
#[allow(unsafe_op_in_unsafe_fn)]
pub(super) unsafe fn bg_menu(h: HWND, at: Option<POINT>) {
    if desk() { return desktop::menu(h, at); }
    if this_pc(&cur_dir()) {
        let menu = CreatePopupMenu();
        menu::item(menu, 1, "\u{E72C}", t!("Обновить", "Refresh", ja: "最新の情報に更新", pt: "Atualizar", zh: "刷新", es: "Actualizar", de: "Aktualisieren", fr: "Actualiser", tr: "Yenile", tw: "重新整理", uk: "Оновити"), false);
        if at.is_none() { moved_rows(menu); }
        match menu::track(h, menu) {
            1 => { ui::nav_refresh(); reload(h); }
            id => { moved_run(h, id); }
        }
        return;
    }
    let m = CreatePopupMenu();
    // One row per family: two kinds of "new", five ways to open a terminal here, six switches of how the desktop looks.
    // A column of nineteen equal rows is read from the top every time; each family is a submenu now.
    if at.is_none() && moved_rows(m) { menu::sep(m); }
    let choices = common_rows(m);
    menu::sep(m);
    let sort = CreatePopupMenu();
    let (col, asc) = (SORT_COL.load(Relaxed), SORT_ASC.load(Relaxed));
    // columns of sort_rows: 0 name, 1 modified, 2 type, 3 size
    let cols = [
        (0usize, "\u{E8D2}", t!("По имени", "Name", ja: "名前", pt: "Nome", zh: "名称", es: "Nombre", fr: "Nom", tr: "Ad", tw: "名稱", uk: "За назвою")),
        (1, "\u{E787}", t!("По дате изменения", "Date modified", ja: "更新日時", pt: "Data de modificação", zh: "修改日期", es: "Fecha de modificación", de: "Änderungsdatum", fr: "Date de modification", tr: "Değiştirilme tarihi", tw: "修改日期", uk: "За датою зміни")),
        (2, "\u{E7C3}", t!("По типу", "Type", ja: "種類", pt: "Tipo", zh: "类型", es: "Tipo", de: "Typ", tr: "Tür", tw: "類型", uk: "За типом")),
        (3, "\u{E9D9}", t!("По размеру", "Size", ja: "サイズ", pt: "Tamanho", zh: "大小", es: "Tamaño", de: "Größe", fr: "Taille", tr: "Boyut", tw: "大小", uk: "За розміром")),
    ];
    for (c, glyph, lbl) in cols { menu::item(sort, 20 + c, glyph, lbl, col == c); }
    menu::sep(sort);
    menu::item(sort, 30, "\u{E74A}", t!("По возрастанию", "Ascending", ja: "昇順", pt: "Crescente", zh: "升序", es: "Ascendente", de: "Aufsteigend", fr: "Croissant", tr: "Artan", tw: "遞增", uk: "За зростанням"), asc);
    menu::item(sort, 31, "\u{E74B}", t!("По убыванию", "Descending", ja: "降順", pt: "Decrescente", zh: "降序", es: "Descendente", de: "Absteigend", fr: "Décroissant", tr: "Azalan", tw: "遞減", uk: "За спаданням"), !asc);
    menu::sep(sort);
    menu::item(sort, 14, "\u{E8B7}", t!("Папки сверху", "Folders first", ja: "フォルダーを先頭に表示", pt: "Pastas primeiro", zh: "文件夹优先", es: "Carpetas primero", de: "Ordner zuerst", fr: "Dossiers en premier", tr: "Önce klasörler", tw: "資料夾優先", uk: "Теки зверху"), !mixed_marker().exists());
    if !this_pc(&cur_dir()) {
        let views = CreatePopupMenu();
        viewmode::append(views);
        menu::submenu(m, "\u{E890}", viewmode::title(), views);
    }
    menu::submenu(m, "\u{E8CB}", t!("Сортировка", "Sort by", ja: "並べ替え", pt: "Classificar por", zh: "排序方式", es: "Ordenar por", de: "Sortieren nach", fr: "Trier par", tr: "Sırala", tw: "排序方式", uk: "Сортування"), sort);
    menu::item(m, 15, "\u{E91B}", t!("Предпросмотр при наведении", "Preview on hover", ja: "ポイントしてプレビュー", pt: "Pré-visualizar ao passar o mouse", zh: "悬停预览", es: "Vista previa al pasar el ratón", de: "Vorschau beim Zeigen", fr: "Aperçu au survol", tr: "Üzerine gelince önizle", tw: "游標懸停預覽", uk: "Попередній перегляд при наведенні"), !preview::off_marker().exists());
    // the same switch as Ctrl+H, here because nobody finds the shortcut (#264)
    menu::item(m, 16, "\u{E7B3}", t!("Скрытые элементы", "Hidden items", ja: "隠しファイル", pt: "Itens ocultos", zh: "隐藏的项目", es: "Elementos ocultos", de: "Ausgeblendete Elemente", fr: "Éléments masqués", tr: "Gizli öğeler", tw: "隱藏的項目", uk: "Приховані елементи"), SHOW_HIDDEN.load(Relaxed));
    menu::item(m, 13, "\u{E81C}", t!("Группировать по дате", "Group by date", ja: "日付でグループ化", pt: "Agrupar por data", zh: "按日期分组", es: "Agrupar por fecha", de: "Nach Datum gruppieren", fr: "Grouper par date", tr: "Tarihe göre grupla", tw: "依日期分組", uk: "Групувати за датою"), group_on(&cur_dir()));
    menu::item(m, 32, "\u{E737}", t!("Все папки в одном окне", "All folders in one window", ja: "すべてのフォルダーを 1 つのウィンドウで", pt: "Todas as pastas em uma janela", zh: "所有文件夹使用同一窗口", es: "Todas las carpetas en una ventana", de: "Alle Ordner in einem Fenster", fr: "Tous les dossiers dans une seule fenêtre", tr: "Tüm klasörler tek pencerede", tw: "所有資料夾使用同一視窗", uk: "Усі теки в одному вікні"), single_marker().exists());
    menu::item(m, 47, "\u{E9D9}", t!("Автовычисление размеров папок", "Auto-calculate folder sizes", ja: "フォルダーサイズを自動計算", pt: "Calcular tamanho das pastas automaticamente", zh: "自动计算文件夹大小", es: "Calcular tamaño de carpetas automáticamente", de: "Ordnergrößen automatisch berechnen", fr: "Calculer automatiquement la taille des dossiers", tr: "Klasör boyutlarını otomatik hesapla", tw: "自動計算資料夾大小", ko: "폴더 크기 자동 계산", cs: "Automaticky počítat velikost složek", uk: "Автоматично обчислювати розміри тек"), auto_sizes_marker().exists());
    menu::sep(m);
    if can_calc_folder_sizes(&cur_dir()) && ST.with_borrow(|st| st.rows.iter().chain(st.hidden.iter().flatten()).any(|r| r.dir && !r.hdr)) {
        menu::item(m, 46, "\u{E9D9}", calc_all_sizes_label(), false);
    }
    menu::item(m, 4, "\u{E72C}", t!("Обновить", "Refresh", ja: "最新の情報に更新", pt: "Atualizar", zh: "刷新", es: "Actualizar", de: "Aktualisieren", fr: "Actualiser", tr: "Yenile", tw: "重新整理", uk: "Оновити"), false);
    menu::item(m, 5, "\u{E946}", t!("Свойства", "Properties", ja: "プロパティ", pt: "Propriedades", zh: "属性", es: "Propiedades", de: "Eigenschaften", fr: "Propriétés", tr: "Özellikler", tw: "內容", uk: "Властивості"), false);
    let id = menu::track_at(h, m, at);
    let dir = cur_dir();
    if moved_run(h, id) || choices.run(h, id) || common_run(h, id, &dir) { return; }
    match id {
        46 => { calc_dir_folder_sizes(h, false, None); return; }
        47 => {
            flip_marker(&auto_sizes_marker());
            if auto_sizes_marker().exists() {
                maybe_auto_calc_folder_sizes(h, &dir);
            } else {
                cancel_dir_sizes();
            }
            return;
        }
        50..=54 => return viewmode::pick(h, id as usize),
        16 => { SHOW_HIDDEN.fetch_xor(true, Relaxed); } // the reload below lists them
        20..=23 => SORT_COL.store(id as usize - 20, Relaxed), // the reload below sorts again
        30 | 31 => SORT_ASC.store(id == 30, Relaxed),
        13 => set_group(&dir, !group_on(&dir)),
        14 => flip_marker(&mixed_marker()),
        15 => flip_marker(&preview::off_marker()),
        32 => flip_marker(&single_marker()),
        _ => {}
    }
    if id != 0 { reload(h); }
    if id == 23 { calc_dir_folder_sizes(h, true, None); }
}
