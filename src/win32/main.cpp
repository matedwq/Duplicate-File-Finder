#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <gdiplus.h>
#include <algorithm>
#include <atomic>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <cwchar>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "resource.h"
#include "duplicate_engine.h"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "shell32.lib")

namespace {

constexpr UINT WM_SCAN_PROGRESS = WM_APP + 1;
constexpr UINT WM_SCAN_DONE = WM_APP + 2;
constexpr int leftWidth = 248;
constexpr int footerHeight = 61;
constexpr COLORREF blue = RGB(34, 91, 142);
constexpr wchar_t className[] = L"DublicateFileFinderWindow";

struct TreeNode {
    std::filesystem::path path;
    bool loaded = false;
};

struct Row {
    std::size_t group = 0;
    std::size_t file = 0;
};

struct App {
    HINSTANCE instance{};
    HWND window{};
    HWND tree{};
    HWND status{};
    HWND resultsView{};
    HWND preview{};
    HFONT font{};
    HFONT titleFont{};
    HBRUSH background{};
    HMENU menu{};
    std::vector<HWND> controls;
    dff::Options options;
    dff::Results results;
    std::vector<Row> rows;
    std::vector<unsigned char> checked;
    std::atomic_bool cancel{false};
    std::thread worker;
    bool working = false;
    bool closeWhenDone = false;
    bool russian = true;
    int page = 0;
    int minUnit = 0;
    int maxUnit = 2;
    std::uint64_t minValue = 1;
    std::uint64_t maxValue = 1;
    bool filterMinimum = false;
    bool filterMaximum = false;
    bool recycle = true;
    dff::Progress progress;
    std::filesystem::path settingsFile;
    std::wstring previewPath;
    ULONG_PTR gdiplusToken = 0;
} app;

const wchar_t* tr(const wchar_t* english, const wchar_t* russian) {
    return app.russian ? russian : english;
}

void notify(const wchar_t* english, const wchar_t* russian, UINT icon = MB_ICONINFORMATION) {
    MessageBoxW(app.window, tr(english, russian), L"Dublicate File Finder", MB_OK | icon);
}

HWND control(DWORD ex, const wchar_t* klass, const wchar_t* label, DWORD style,
             int x, int y, int w, int h, int id, HWND parent = nullptr) {
    HWND handle = CreateWindowExW(ex, klass, label, style | WS_CHILD | WS_VISIBLE,
                                  x, y, w, h, parent ? parent : app.window,
                                  reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), app.instance, nullptr);
    if (handle) {
        SendMessageW(handle, WM_SETFONT, reinterpret_cast<WPARAM>(app.font), TRUE);
        if (!parent) app.controls.push_back(handle);
    }
    return handle;
}

HWND button(int id, const wchar_t* english, const wchar_t* russian, int x, int y,
            int w, int h, DWORD style = BS_AUTOCHECKBOX) {
    return control(0, L"BUTTON", tr(english, russian), WS_TABSTOP | style,
                   x, y, w, h, id);
}

void checked(HWND hwnd, bool on) {
    if (hwnd) SendMessageW(hwnd, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
}

bool is_checked(int id) {
    HWND hwnd = GetDlgItem(app.window, id);
    return hwnd && SendMessageW(hwnd, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

int combo_selection(int id) {
    auto hwnd = GetDlgItem(app.window, id);
    return hwnd ? static_cast<int>(SendMessageW(hwnd, CB_GETCURSEL, 0, 0)) : 0;
}

std::uint64_t read_number(int id, std::uint64_t fallback) {
    wchar_t raw[48]{};
    GetDlgItemTextW(app.window, id, raw, 48);
    wchar_t* end{};
    const auto val = _wcstoui64(raw, &end, 10);
    return end != raw && !*end ? val : fallback;
}

std::uint64_t units_to_bytes(std::uint64_t value, int unit) {
    for (int i = 0; i < unit; ++i) {
        if (value > UINT64_MAX / 1024) return UINT64_MAX;
        value *= 1024;
    }
    return value;
}

void set_text(int id, const wchar_t* text) {
    if (HWND h = GetDlgItem(app.window, id)) SetWindowTextW(h, text);
}

void save_settings() {
    WritePrivateProfileStringW(L"General", L"Language", app.russian ? L"ru" : L"en", app.settingsFile.c_str());
    const auto workers = std::to_wstring(app.options.workers);
    WritePrivateProfileStringW(L"General", L"Workers", workers.c_str(), app.settingsFile.c_str());
}

void load_settings() {
    wchar_t folder[MAX_PATH]{};
    if (SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, folder) != S_OK)
        GetCurrentDirectoryW(MAX_PATH, folder);
    auto config = std::filesystem::path(folder) / L"Dublicate File Finder";
    CreateDirectoryW(config.c_str(), nullptr);
    app.settingsFile = config / L"settings.ini";
    wchar_t language[8]{};
    GetPrivateProfileStringW(L"General", L"Language", L"ru", language, 8, app.settingsFile.c_str());
    app.russian = _wcsicmp(language, L"en") != 0;
    app.options.workers = std::clamp<unsigned>(GetPrivateProfileIntW(L"General", L"Workers", 4, app.settingsFile.c_str()), 1, 128);
}

void make_menu() {
    if (app.menu) { SetMenu(app.window, nullptr); DestroyMenu(app.menu); }
    app.menu = CreateMenu();
    HMENU file = CreatePopupMenu(), settings = CreatePopupMenu(), help = CreatePopupMenu();
    AppendMenuW(file, MF_STRING, IDM_EXIT, tr(L"Exit", L"Выход"));
    AppendMenuW(settings, MF_STRING, IDM_SETTINGS, tr(L"Program Settings", L"Настройки программы"));
    AppendMenuW(help, MF_STRING, IDM_ABOUT, tr(L"About", L"О программе"));
    AppendMenuW(app.menu, MF_POPUP, reinterpret_cast<UINT_PTR>(file), tr(L"File", L"Файл"));
    AppendMenuW(app.menu, MF_POPUP, reinterpret_cast<UINT_PTR>(settings), tr(L"Settings", L"Настройки"));
    AppendMenuW(app.menu, MF_POPUP, reinterpret_cast<UINT_PTR>(help), tr(L"Help", L"Справка"));
    SetMenu(app.window, app.menu);
    DrawMenuBar(app.window);
    if (app.tree) {
        auto root = TreeView_GetRoot(app.tree);
        if (root) {
            TVITEMW item{};
            item.hItem = root;
            item.mask = TVIF_TEXT;
            item.pszText = const_cast<LPWSTR>(tr(L"Computer", L"Компьютер"));
            TreeView_SetItem(app.tree, &item);
        }
    }
}

HTREEITEM insert_tree(HTREEITEM parent, const std::wstring& title, const std::filesystem::path& path, bool placeholder) {
    auto* node = placeholder ? nullptr : new TreeNode{path, false};
    TVINSERTSTRUCTW item{};
    item.hParent = parent;
    item.hInsertAfter = TVI_LAST;
    item.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_CHILDREN;
    item.item.pszText = const_cast<LPWSTR>(title.c_str());
    item.item.lParam = reinterpret_cast<LPARAM>(node);
    item.item.cChildren = placeholder ? 0 : 1;
    return TreeView_InsertItem(app.tree, &item);
}

void load_children(HTREEITEM parent) {
    TVITEMW item{};
    item.mask = TVIF_PARAM;
    item.hItem = parent;
    if (!TreeView_GetItem(app.tree, &item)) return;
    auto* node = reinterpret_cast<TreeNode*>(item.lParam);
    if (!node || node->loaded) return;
    node->loaded = true;
    std::error_code ec;
    std::vector<std::filesystem::path> folders;
    for (std::filesystem::directory_iterator it(node->path, std::filesystem::directory_options::skip_permission_denied, ec), end;
         it != end && !ec; it.increment(ec)) {
        if (it->is_directory(ec) && !it->is_symlink(ec)) folders.push_back(it->path());
    }
    std::sort(folders.begin(), folders.end());
    for (const auto& folder : folders) insert_tree(parent, folder.filename().wstring(), folder, false);
}

void create_tree() {
    app.tree = CreateWindowExW(WS_EX_CLIENTEDGE, WC_TREEVIEWW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | TVS_HASLINES | TVS_LINESATROOT |
        TVS_HASBUTTONS | TVS_CHECKBOXES | TVS_SHOWSELALWAYS,
        4, 5, leftWidth-9, 460, app.window, reinterpret_cast<HMENU>(IDC_TREE), app.instance, nullptr);
    SendMessageW(app.tree, WM_SETFONT, reinterpret_cast<WPARAM>(app.font), TRUE);
    const auto root = insert_tree(TVI_ROOT, tr(L"Computer", L"Компьютер"), {}, true);
    wchar_t drives[1024]{};
    const DWORD length = GetLogicalDriveStringsW(1024, drives);
    if (length && length < 1024) {
        for (const wchar_t* p = drives; *p; p += wcslen(p)+1) {
            const auto type = GetDriveTypeW(p);
            if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE && type != DRIVE_REMOTE) continue;
            wchar_t label[256]{};
            GetVolumeInformationW(p, label, 256, nullptr, nullptr, nullptr, nullptr, 0);
            std::wstring title = label[0] ? std::wstring(label)+L" ("+p+L")" : p;
            insert_tree(root, title, p, false);
        }
    }
    TreeView_Expand(app.tree, root, TVE_EXPAND);
    TreeView_SetItemState(app.tree, root, 0, TVIS_STATEIMAGEMASK);
}

void collect_checked(HTREEITEM parent, std::vector<std::filesystem::path>& output) {
    for (HTREEITEM item = TreeView_GetChild(app.tree, parent); item;
         item = TreeView_GetNextSibling(app.tree, item)) {
        TVITEMW info{};
        info.hItem = item;
        info.mask = TVIF_PARAM;
        if (!TreeView_GetItem(app.tree, &info)) continue;
        auto* node = reinterpret_cast<TreeNode*>(info.lParam);
        if (node && TreeView_GetCheckState(app.tree, item)) output.push_back(node->path);
        else collect_checked(item, output);
    }
}

void sync_page() {
    if (app.page == 0) {
        app.options.fileTypeFilter = is_checked(IDC_SOME_TYPES);
        unsigned types = 0;
        if (is_checked(IDC_TYPE_IMAGES)) types |= dff::images;
        if (is_checked(IDC_TYPE_AUDIO)) types |= dff::audio;
        if (is_checked(IDC_TYPE_VIDEO)) types |= dff::video;
        if (is_checked(IDC_TYPE_ARCHIVES)) types |= dff::archives;
        if (is_checked(IDC_TYPE_APPS)) types |= dff::applications;
        app.options.fileTypes = types;
    } else if (app.page == 1) {
        app.filterMinimum = is_checked(IDC_IGNORE_MIN);
        app.filterMaximum = is_checked(IDC_IGNORE_MAX);
        app.minValue = read_number(IDC_MIN_SIZE, app.minValue);
        app.maxValue = read_number(IDC_MAX_SIZE, app.maxValue);
        app.minUnit = combo_selection(IDC_MIN_UNIT);
        app.maxUnit = combo_selection(IDC_MAX_UNIT);
    } else if (app.page == 2) {
        app.options.ignoreNames = is_checked(IDC_IGNORE_NAMES);
        app.options.ignoreDates = is_checked(IDC_IGNORE_DATES);
    } else if (app.page == 3) {
        app.recycle = is_checked(IDC_DELETE_RECYCLE);
    }
}

RECT center_rect() {
    RECT client{};
    GetClientRect(app.window, &client);
    return {leftWidth + 17, 12, client.right - 17, client.bottom - footerHeight-8};
}

void list_result_columns(HWND view) {
    const wchar_t* namesEn[] = {L"Name", L"Path", L"Size", L"Last Modified"};
    const wchar_t* namesRu[] = {L"Имя", L"Путь", L"Размер", L"Изменён"};
    const int widths[] = {224, 280, 100, 130};
    for (int i = 0; i < 4; ++i) {
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
        col.pszText = const_cast<LPWSTR>(app.russian ? namesRu[i] : namesEn[i]);
        col.cx = widths[i];
        col.iSubItem = i;
        ListView_InsertColumn(view, i, &col);
    }
}

void rebuild_rows() {
    app.rows.clear();
    for (std::size_t i = 0; i < app.results.groups.size(); ++i)
        for (std::size_t j = 0; j < app.results.groups[i].files.size(); ++j)
            app.rows.push_back({i, j});
    app.checked.assign(app.rows.size(), 0);
}

void draw_page() {
    for (const HWND hwnd : app.controls) DestroyWindow(hwnd);
    app.controls.clear();
    app.resultsView = nullptr;
    app.preview = nullptr;
    const auto rect = center_rect();
    const int x = rect.left, y = rect.top, width = std::max(400L, rect.right-rect.left);
    const wchar_t* titleEn[] = {L"Find Duplicate Files", L"Select File Sizes", L"Additional Search Criteria",
        L"Select Delete Criteria", L"Scanning for Duplicate Files", L"Duplicates Found"};
    const wchar_t* titleRu[] = {L"Поиск дубликатов файлов", L"Выбор размеров файлов", L"Дополнительные параметры поиска",
        L"Критерии удаления", L"Поиск дубликатов файлов", L"Найденные дубликаты"};
    auto title = control(0, L"STATIC", app.russian ? titleRu[app.page] : titleEn[app.page],
                         SS_LEFT, x, y, width, 36, IDC_PAGE_TITLE);
    SendMessageW(title, WM_SETFONT, reinterpret_cast<WPARAM>(app.titleFont), TRUE);
    const wchar_t* infoEn[] = {
        L"This program will find duplicate files on your computer so you can delete unneeded copies and free up disk space.",
        L"Select the file sizes to be ignored:",
        L"These parameters let you search for duplicates regardless of their names and dates.",
        L"Select how the program will delete files:",
        L"The program is looking for duplicate files in the selected locations. This may take a few minutes.",
        L"Review duplicate groups before deleting any files."
    };
    const wchar_t* infoRu[] = {
        L"Программа найдёт одинаковые файлы на выбранных дисках, чтобы вы могли удалить ненужные копии.",
        L"Выберите размеры файлов, которые следует игнорировать:",
        L"Эти параметры позволяют искать дубликаты независимо от их названий и дат.",
        L"Выберите способ удаления файлов:",
        L"Программа ищет дубликаты в выбранных папках. Это может занять несколько минут.",
        L"Перед удалением проверьте найденные группы дубликатов."
    };
    control(0, L"STATIC", app.russian ? infoRu[app.page] : infoEn[app.page],
            SS_LEFT, x, y+43, width-10, 48, IDC_PAGE_INFO);

    if (app.page == 0) {
        checked(button(IDC_ALL_TYPES, L"Look for all file types", L"Искать все типы файлов", x+15, y+106, width-35, 24, BS_AUTORADIOBUTTON | WS_GROUP), !app.options.fileTypeFilter);
        checked(button(IDC_SOME_TYPES, L"Look for these file types only", L"Искать только следующие типы файлов", x+15, y+144, width-35, 24, BS_AUTORADIOBUTTON), app.options.fileTypeFilter);
        const int ids[] = {IDC_TYPE_IMAGES, IDC_TYPE_AUDIO, IDC_TYPE_VIDEO, IDC_TYPE_ARCHIVES, IDC_TYPE_APPS};
        const wchar_t* en[] = {L"Images", L"Audio files", L"Video files", L"Archives", L"Applications"};
        const wchar_t* ru[] = {L"Изображения", L"Аудиофайлы", L"Видеофайлы", L"Архивы", L"Приложения"};
        for (int i = 0; i < 5; ++i) {
            HWND h = button(ids[i], en[i], ru[i], x+46, y+184+i*33, 255, 24);
            checked(h, (app.options.fileTypes & (1U << i)) != 0);
            EnableWindow(h, app.options.fileTypeFilter);
        }
    } else if (app.page == 1) {
        HWND lo = button(IDC_IGNORE_MIN, L"Ignore files smaller than", L"Игнорировать файлы меньше", x+20, y+110, 300, 24);
        checked(lo, app.filterMinimum);
        HWND min = control(WS_EX_CLIENTEDGE, L"EDIT", std::to_wstring(app.minValue).c_str(), WS_BORDER | ES_NUMBER | WS_TABSTOP,
                            x+48, y+145, 110, 25, IDC_MIN_SIZE);
        HWND minUnit = control(0, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
                            x+170, y+145, 117, 100, IDC_MIN_UNIT);
        HWND hi = button(IDC_IGNORE_MAX, L"Ignore files larger than", L"Игнорировать файлы больше", x+20, y+210, 300, 24);
        checked(hi, app.filterMaximum);
        HWND max = control(WS_EX_CLIENTEDGE, L"EDIT", std::to_wstring(app.maxValue).c_str(), WS_BORDER | ES_NUMBER | WS_TABSTOP,
                            x+48, y+245, 110, 25, IDC_MAX_SIZE);
        HWND maxUnit = control(0, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
                            x+170, y+245, 117, 100, IDC_MAX_UNIT);
        for (const HWND combo : {minUnit, maxUnit}) {
            for (const wchar_t* unit : {L"Bytes", L"KB", L"MB", L"GB"}) SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(unit));
        }
        SendMessageW(minUnit, CB_SETCURSEL, app.minUnit, 0);
        SendMessageW(maxUnit, CB_SETCURSEL, app.maxUnit, 0);
        EnableWindow(min, app.filterMinimum); EnableWindow(minUnit, app.filterMinimum);
        EnableWindow(max, app.filterMaximum); EnableWindow(maxUnit, app.filterMaximum);
    } else if (app.page == 2) {
        checked(button(IDC_IGNORE_NAMES, L"Ignore File Names", L"Игнорировать имена файлов", x+20, y+120, width-40, 30), app.options.ignoreNames);
        control(0, L"STATIC", tr(L"Find equal file contents even when file names are different.",
                                  L"Искать одинаковое содержимое даже при различии имён файлов."),
                SS_LEFT, x+42, y+153, width-80, 44, 610);
        checked(button(IDC_IGNORE_DATES, L"Ignore File Dates", L"Игнорировать даты файлов", x+20, y+216, width-40, 30), app.options.ignoreDates);
        control(0, L"STATIC", tr(L"Find duplicates regardless of creation and modification dates.",
                                  L"Искать совпадения независимо от даты создания и изменения."),
                SS_LEFT, x+42, y+249, width-80, 44, 611);
    } else if (app.page == 3) {
        checked(button(IDC_DELETE_RECYCLE, L"To Recycle Bin", L"В корзину", x+20, y+120, width-40, 26, BS_AUTORADIOBUTTON | WS_GROUP), app.recycle);
        control(0, L"STATIC", tr(L"Files can be restored from the Windows Recycle Bin.",
                                  L"Файлы можно будет восстановить из корзины Windows."),
                SS_LEFT, x+45, y+153, width-60, 40, 612);
        checked(button(IDC_DELETE_PERMANENT, L"Permanently", L"Безвозвратно", x+20, y+217, width-40, 26, BS_AUTORADIOBUTTON), !app.recycle);
        control(0, L"STATIC", tr(L"Files are deleted without a recovery option. Use with care.",
                                  L"Файлы удаляются без возможности восстановления. Будьте осторожны."),
                SS_LEFT, x+45, y+250, width-60, 40, 613);
    } else if (app.page == 4) {
        HWND progress = control(0, PROGRESS_CLASSW, L"", PBS_SMOOTH, x+20, y+135, width-50, 26, IDC_PROGRESS);
        SendMessageW(progress, PBM_SETRANGE32, 0, 1000);
        control(0, L"STATIC", L"", SS_LEFT, x+20, y+185, width-50, 35, IDC_STATUS);
        if (app.progress.total) SendMessageW(progress, PBM_SETPOS, app.progress.completed * 1000 / app.progress.total, 0);
    } else if (app.page == 5) {
        const int availableHeight = std::max(160L, rect.bottom-y-144);
        const int listWidth = std::max(350, width-202);
        app.resultsView = control(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
            LVS_REPORT | LVS_SHOWSELALWAYS | LVS_OWNERDATA | LVS_SINGLESEL,
            x+2, y+100, listWidth, availableHeight, IDC_RESULTS);
        ListView_SetExtendedListViewStyle(app.resultsView, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_CHECKBOXES);
        list_result_columns(app.resultsView);
        ListView_SetItemCountEx(app.resultsView, static_cast<int>(std::min<std::size_t>(app.rows.size(), INT_MAX)), LVSICF_NOSCROLL);
        app.preview = control(WS_EX_CLIENTEDGE, L"STATIC", L"", SS_OWNERDRAW,
            x+listWidth+8, y+100, 182, availableHeight, IDC_PREVIEW);
        button(IDC_SELECT_EACH, L"Select Duplicates in Each Group", L"Выделить дубликаты в каждой группе",
               x+2, y+availableHeight+111, 260, 27, BS_PUSHBUTTON);
        button(IDC_DELETE, L"Delete Selected Files", L"Удалить выбранные файлы",
               x+270, y+availableHeight+111, 200, 27, BS_PUSHBUTTON);
        control(0, L"STATIC", L"", SS_LEFT, x+2, y+availableHeight+145, width-20, 25, IDC_STATUS);
        auto summary = std::to_wstring(app.results.groups.size()) +
             tr(L" duplicate groups, ", L" групп дубликатов, ") +
             std::to_wstring(app.rows.size()) + tr(L" files", L" файлов");
        set_text(IDC_STATUS, summary.c_str());
    }

    RECT client{}; GetClientRect(app.window, &client);
    const int bottom = client.bottom - 48;
    HWND back = button(IDC_BACK, L"< Back", L"< Назад", client.right-316, bottom, 92, 30, BS_PUSHBUTTON);
    EnableWindow(back, app.page > 0 && app.page < 4);
    const wchar_t* nextEn = app.page == 3 ? L"Search" : app.page == 5 ? L"Search Again" : L"Next >";
    const wchar_t* nextRu = app.page == 3 ? L"Поиск" : app.page == 5 ? L"Искать снова" : L"Далее >";
    HWND next = button(IDC_NEXT, nextEn, nextRu, client.right-215, bottom, 108, 30, BS_PUSHBUTTON);
    EnableWindow(next, app.page != 4);
    button(IDC_STOP, app.page == 4 ? L"Stop" : L"Cancel", app.page == 4 ? L"Остановить" : L"Отмена",
           client.right-98, bottom, 86, 30, BS_PUSHBUTTON);
}

void layout() {
    if (!app.window) return;
    RECT rc{}; GetClientRect(app.window, &rc);
    if (app.tree) MoveWindow(app.tree, 5, 5, leftWidth-12, std::max(150L, rc.bottom-12), TRUE);
    draw_page();
}

void display_progress(const dff::Progress& progress) {
    app.progress = progress;
    if (app.page != 4) return;
    const wchar_t* en[] = {L"Counting files", L"Comparing file samples", L"Calculating hashes", L"Verifying duplicates", L"Finished"};
    const wchar_t* ru[] = {L"Подсчёт файлов", L"Сравнение фрагментов", L"Вычисление хешей", L"Побайтовая проверка", L"Готово"};
    std::wstring status = (app.russian ? ru : en)[static_cast<int>(progress.stage)];
    status += L" — " + std::to_wstring(progress.completed);
    if (progress.total) status += L" / " + std::to_wstring(progress.total);
    set_text(IDC_STATUS, status.c_str());
    if (progress.total) {
        auto pos = static_cast<int>((progress.completed * 1000) / progress.total);
        if (HWND bar = GetDlgItem(app.window, IDC_PROGRESS)) SendMessageW(bar, PBM_SETPOS, pos, 0);
    }
}

void begin_scan() {
    std::vector<std::filesystem::path> roots;
    const auto mainRoot = TreeView_GetRoot(app.tree);
    if (mainRoot) collect_checked(mainRoot, roots);
    if (roots.empty()) {
        notify(L"Select at least one drive or folder in the left panel.",
               L"Выберите хотя бы один диск или папку в левой панели.", MB_ICONWARNING);
        return;
    }
    if (app.options.fileTypeFilter && !app.options.fileTypes) {
        notify(L"Select at least one file type.", L"Выберите хотя бы один тип файлов.", MB_ICONWARNING);
        return;
    }
    app.options.minimumBytes = app.filterMinimum ? units_to_bytes(app.minValue, app.minUnit) : 0;
    app.options.maximumBytes = app.filterMaximum ? units_to_bytes(app.maxValue, app.maxUnit) : UINT64_MAX;
    if (app.options.minimumBytes > app.options.maximumBytes) {
        notify(L"Minimum file size exceeds maximum file size.",
               L"Минимальный размер файла превышает максимальный.", MB_ICONWARNING);
        return;
    }
    app.progress = {};
    app.cancel = false;
    app.working = true;
    app.page = 4;
    draw_page();
    app.worker = std::thread([roots = std::move(roots)] {
        app.results = dff::find_duplicates(roots, app.options, app.cancel, [](const dff::Progress& progress) {
            auto* copy = new dff::Progress(progress);
            if (!PostMessageW(app.window, WM_SCAN_PROGRESS, 0, reinterpret_cast<LPARAM>(copy))) delete copy;
        });
        PostMessageW(app.window, WM_SCAN_DONE, 0, 0);
    });
}

void on_scan_done() {
    if (app.worker.joinable()) app.worker.join();
    app.working = false;
    if (app.closeWhenDone) { DestroyWindow(app.window); return; }
    if (app.results.cancelled) {
        app.page = 3;
        draw_page();
        notify(L"Search cancelled.", L"Поиск остановлен.");
        return;
    }
    rebuild_rows();
    app.page = 5;
    draw_page();
    if (app.results.groups.empty()) notify(L"No duplicate files found.", L"Дубликаты не найдены.");
    if (app.results.unreadable) {
        const auto detail = std::to_wstring(app.results.unreadable) +
            tr(L" files or directories could not be read.", L" файлов или папок не удалось прочитать.");
        MessageBoxW(app.window, detail.c_str(), L"Dublicate File Finder", MB_OK | MB_ICONWARNING);
    }
}

void select_results(int mode) {
    if (app.page != 5) return;
    for (std::size_t i = 0; i < app.rows.size(); ++i) {
        const auto row = app.rows[i];
        switch (mode) {
        case IDM_RESULTS_SELECT_EACH: app.checked[i] = row.file != 0; break;
        case IDM_RESULTS_SELECT_ALL: app.checked[i] = true; break;
        case IDM_RESULTS_SELECT_NONE: app.checked[i] = false; break;
        case IDM_RESULTS_SELECT_INVERT: app.checked[i] = !app.checked[i]; break;
        }
    }
    ListView_RedrawItems(app.resultsView, 0, static_cast<int>(app.rows.size())-1);
}

void delete_selected() {
    if (app.working || app.page != 5) return;
    std::vector<std::filesystem::path> selected;
    std::vector<std::size_t> perGroup(app.results.groups.size(), 0);
    for (std::size_t i = 0; i < app.rows.size(); ++i) {
        if (!app.checked[i]) continue;
        const Row row = app.rows[i];
        ++perGroup[row.group];
        selected.push_back(app.results.groups[row.group].files[row.file].path);
    }
    if (selected.empty()) {
        notify(L"No files selected.", L"Файлы не выбраны.", MB_ICONWARNING);
        return;
    }
    for (std::size_t i = 0; i < perGroup.size(); ++i) {
        if (perGroup[i] == app.results.groups[i].files.size()) {
            notify(L"At least one copy must remain in every duplicate group. Deselect a file in each fully selected group.",
                   L"В каждой группе должна остаться хотя бы одна копия. Снимите выделение с одного файла в полностью выбранной группе.", MB_ICONWARNING);
            return;
        }
    }
    const std::wstring question = tr(L"Delete selected files? ", L"Удалить выбранные файлы? ") +
        std::to_wstring(selected.size()) +
        (app.recycle ? tr(L" (to Recycle Bin)", L" (в корзину)") :
                       tr(L" (PERMANENTLY)", L" (БЕЗВОЗВРАТНО)"));
    if (MessageBoxW(app.window, question.c_str(), L"Dublicate File Finder",
                    MB_YESNO | (app.recycle ? MB_ICONQUESTION : MB_ICONWARNING) | MB_DEFBUTTON2) != IDYES) return;
    std::size_t removed = 0;
    for (const auto& path : selected) {
        if (app.recycle) {
            std::wstring multi = path.wstring();
            multi.push_back(L'\0'); multi.push_back(L'\0');
            SHFILEOPSTRUCTW operation{};
            operation.hwnd = app.window;
            operation.wFunc = FO_DELETE;
            operation.pFrom = multi.c_str();
            operation.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT;
            if (SHFileOperationW(&operation) == 0 && !operation.fAnyOperationsAborted) ++removed;
        } else if (DeleteFileW(path.c_str())) {
            ++removed;
        }
    }
    const auto message = std::to_wstring(removed) + tr(L" files deleted. Search again to refresh results.",
                                                     L" файлов удалено. Запустите поиск снова для обновления списка.");
    MessageBoxW(app.window, message.c_str(), L"Dublicate File Finder", MB_OK | MB_ICONINFORMATION);
    // The list is deliberately not modified: scanning again is required before further deletion.
    for (auto& flag : app.checked) flag = 0;
    EnableWindow(GetDlgItem(app.window, IDC_DELETE), FALSE);
    if (app.resultsView) ListView_RedrawItems(app.resultsView, 0, static_cast<int>(app.rows.size())-1);
}

void results_click(bool doubleClick) {
    if (!app.resultsView) return;
    LVHITTESTINFO hit{};
    DWORD pos = GetMessagePos();
    hit.pt = {GET_X_LPARAM(pos), GET_Y_LPARAM(pos)};
    ScreenToClient(app.resultsView, &hit.pt);
    int index = ListView_HitTest(app.resultsView, &hit);
    if (index < 0 || static_cast<std::size_t>(index) >= app.rows.size()) return;
    const Row row = app.rows[index];
    app.previewPath = app.results.groups[row.group].files[row.file].path.wstring();
    if (app.preview) InvalidateRect(app.preview, nullptr, TRUE);
    if (doubleClick) ShellExecuteW(app.window, L"open", app.previewPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    else if ((hit.flags & LVHT_ONITEMSTATEICON) && static_cast<std::size_t>(index) < app.checked.size()) {
        app.checked[index] = !app.checked[index];
        ListView_RedrawItems(app.resultsView, index, index);
    }
}

void draw_preview(DRAWITEMSTRUCT* info) {
    RECT rect = info->rcItem;
    FillRect(info->hDC, &rect, reinterpret_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
    if (app.previewPath.empty()) return;
    Gdiplus::Graphics graphics(info->hDC);
    Gdiplus::Image image(app.previewPath.c_str());
    if (image.GetLastStatus() == Gdiplus::Ok && image.GetWidth() && image.GetHeight()) {
        const float scale = std::min(static_cast<float>(rect.right-rect.left-12) / image.GetWidth(),
                                     static_cast<float>(rect.bottom-rect.top-70) / image.GetHeight());
        if (scale > 0.0f) {
            int w = static_cast<int>(image.GetWidth() * scale);
            int h = static_cast<int>(image.GetHeight() * scale);
            graphics.DrawImage(&image, rect.left+((rect.right-rect.left)-w)/2, rect.top+8, w, h);
        }
    }
    const auto name = std::filesystem::path(app.previewPath).filename().wstring();
    RECT textRect{rect.left+8, rect.bottom-55, rect.right-8, rect.bottom-5};
    DrawTextW(info->hDC, name.c_str(), -1, &textRect, DT_CENTER | DT_WORDBREAK | DT_END_ELLIPSIS);
}

INT_PTR CALLBACK settings_proc(HWND dialog, UINT message, WPARAM w, LPARAM) {
    switch (message) {
    case WM_INITDIALOG: {
        SetWindowTextW(dialog, tr(L"Program Settings", L"Настройки программы"));
        SetDlgItemTextW(dialog, IDC_SETTINGS_GENERAL, tr(L"General", L"Общие"));
        SetDlgItemTextW(dialog, IDC_SETTINGS_LANGUAGE_TEXT, tr(L"Language:", L"Язык интерфейса:"));
        SetDlgItemTextW(dialog, IDC_SETTINGS_WORKERS_TEXT, tr(L"Worker threads (1-128):", L"Рабочие потоки (1–128):"));
        SetDlgItemTextW(dialog, IDC_SETTINGS_NOTE,
            tr(L"Thread count affects file reading and comparison speed.",
               L"Количество потоков влияет на скорость чтения и сравнения файлов."));
        SetDlgItemTextW(dialog, IDCANCEL, tr(L"Cancel", L"Отмена"));
        HWND language = GetDlgItem(dialog, IDC_LANGUAGE);
        SendMessageW(language, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Русский"));
        SendMessageW(language, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"English"));
        SendMessageW(language, CB_SETCURSEL, app.russian ? 0 : 1, 0);
        SetDlgItemInt(dialog, IDC_WORKERS, app.options.workers, FALSE);
        HWND spin = GetDlgItem(dialog, IDC_SPIN_WORKERS);
        SendMessageW(spin, UDM_SETBUDDY, reinterpret_cast<WPARAM>(GetDlgItem(dialog, IDC_WORKERS)), 0);
        SendMessageW(spin, UDM_SETRANGE32, 1, 128);
        return TRUE;
    }
    case WM_COMMAND:
        if (LOWORD(w) == IDOK) {
            BOOL valid{};
            UINT value = GetDlgItemInt(dialog, IDC_WORKERS, &valid, FALSE);
            if (!valid || value < 1 || value > 128) {
                MessageBoxW(dialog, tr(L"Enter a worker count from 1 to 128.", L"Укажите количество потоков от 1 до 128."),
                            L"Dublicate File Finder", MB_ICONWARNING);
                return TRUE;
            }
            app.options.workers = value;
            app.russian = SendMessageW(GetDlgItem(dialog, IDC_LANGUAGE), CB_GETCURSEL, 0, 0) == 0;
            save_settings();
            EndDialog(dialog, IDOK);
            return TRUE;
        }
        if (LOWORD(w) == IDCANCEL) { EndDialog(dialog, IDCANCEL); return TRUE; }
        break;
    }
    return FALSE;
}

INT_PTR CALLBACK about_proc(HWND dialog, UINT message, WPARAM w, LPARAM) {
    if (message == WM_INITDIALOG) {
        SetWindowTextW(dialog, tr(L"About", L"О программе"));
        SetDlgItemTextW(dialog, IDC_ABOUT_DESCRIPTION,
            tr(L"Independent duplicate file finder for Windows x64",
               L"Независимая программа поиска дубликатов для Windows x64"));
        return TRUE;
    }
    if (message == WM_COMMAND && (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL)) {
        EndDialog(dialog, LOWORD(w)); return TRUE;
    }
    return FALSE;
}

void show_results_menu(POINT pt) {
    HMENU popup = CreatePopupMenu();
    AppendMenuW(popup, MF_STRING, IDM_RESULTS_SELECT_EACH,
                tr(L"Select Duplicates in Each Group", L"Выделить дубликаты в каждой группе"));
    AppendMenuW(popup, MF_STRING, IDM_RESULTS_SELECT_ALL, tr(L"Select All", L"Выделить всё"));
    AppendMenuW(popup, MF_STRING, IDM_RESULTS_SELECT_NONE, tr(L"Deselect All", L"Снять выделение"));
    AppendMenuW(popup, MF_STRING, IDM_RESULTS_SELECT_INVERT, tr(L"Invert Selection", L"Обратить выделение"));
    SetForegroundWindow(app.window);
    TrackPopupMenu(popup, TPM_RIGHTBUTTON, pt.x, pt.y, 0, app.window, nullptr);
    DestroyMenu(popup);
}

void fill_virtual_row(NMLVDISPINFOW* info) {
    if (info->item.iItem < 0 || static_cast<std::size_t>(info->item.iItem) >= app.rows.size()) return;
    const Row row = app.rows[info->item.iItem];
    const auto& file = app.results.groups[row.group].files[row.file];
    if (info->item.mask & LVIF_STATE) {
        info->item.stateMask = LVIS_STATEIMAGEMASK;
        info->item.state = INDEXTOSTATEIMAGEMASK(app.checked[info->item.iItem] ? 2 : 1);
    }
    if (info->item.mask & LVIF_TEXT) {
        static thread_local std::wstring buffer;
        switch (info->item.iSubItem) {
        case 0:
            buffer = file.path.filename().wstring();
            if (row.file == 0) buffer = L"[" + std::to_wstring(row.group+1) + L"] " + buffer;
            break;
        case 1: buffer = file.path.parent_path().wstring(); break;
        case 2: buffer = std::to_wstring(file.size); break;
        case 3: {
            WIN32_FILE_ATTRIBUTE_DATA attributes{};
            FILETIME localTime{};
            SYSTEMTIME time{};
            if (GetFileAttributesExW(file.path.c_str(), GetFileExInfoStandard, &attributes) &&
                FileTimeToLocalFileTime(&attributes.ftLastWriteTime, &localTime) &&
                FileTimeToSystemTime(&localTime, &time)) {
                wchar_t date[40]{};
                swprintf_s(date, L"%02u.%02u.%04u %02u:%02u", time.wDay, time.wMonth,
                           time.wYear, time.wHour, time.wMinute);
                buffer = date;
            } else buffer.clear();
            break;
        }
        default: buffer.clear(); break;
        }
        info->item.pszText = buffer.data();
    }
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM w, LPARAM l) {
    switch (message) {
    case WM_CREATE:
        app.window = window;
        app.font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FF_DONTCARE, L"Tahoma");
        app.titleFont = CreateFontW(-23, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                   OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FF_DONTCARE, L"Tahoma");
        app.background = CreateSolidBrush(RGB(255, 255, 255));
        create_tree(); make_menu(); layout();
        return 0;
    case WM_SIZE:
        if (app.tree && w != SIZE_MINIMIZED) layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* dimensions = reinterpret_cast<MINMAXINFO*>(l);
        dimensions->ptMinTrackSize = {900, 590};
        return 0;
    }
    case WM_CTLCOLOREDIT:
        break;
    case WM_CTLCOLORSTATIC:
        SetBkColor(reinterpret_cast<HDC>(w), RGB(255,255,255));
        return reinterpret_cast<LRESULT>(app.background);
    case WM_DRAWITEM:
        if (w == IDC_PREVIEW) { draw_preview(reinterpret_cast<DRAWITEMSTRUCT*>(l)); return TRUE; }
        break;
    case WM_NOTIFY: {
        auto* hdr = reinterpret_cast<NMHDR*>(l);
        if (hdr->idFrom == IDC_TREE) {
            if (hdr->code == TVN_ITEMEXPANDINGW) {
                auto* event = reinterpret_cast<NMTREEVIEWW*>(l);
                if (event->action == TVE_EXPAND) load_children(event->itemNew.hItem);
            } else if (hdr->code == TVN_DELETEITEMW) {
                auto* event = reinterpret_cast<NMTREEVIEWW*>(l);
                delete reinterpret_cast<TreeNode*>(event->itemOld.lParam);
            }
        } else if (hdr->idFrom == IDC_RESULTS) {
            if (hdr->code == LVN_GETDISPINFOW) fill_virtual_row(reinterpret_cast<NMLVDISPINFOW*>(l));
            else if (hdr->code == NM_CLICK) results_click(false);
            else if (hdr->code == NM_DBLCLK) results_click(true);
            else if (hdr->code == NM_RCLICK) {
                POINT point{}; GetCursorPos(&point); show_results_menu(point);
            }
        }
        return 0;
    }
    case WM_COMMAND: {
        const int id = LOWORD(w);
        switch (id) {
        case IDM_EXIT: SendMessageW(window, WM_CLOSE, 0, 0); return 0;
        case IDM_SETTINGS:
            if (app.working) { notify(L"Wait for the scan to complete or stop it first.", L"Дождитесь завершения сканирования или остановите его."); return 0; }
            if (DialogBoxParamW(app.instance, MAKEINTRESOURCEW(IDD_SETTINGS), window, settings_proc, 0) == IDOK) {
                sync_page(); make_menu(); layout();
            }
            return 0;
        case IDM_ABOUT:
            DialogBoxParamW(app.instance, MAKEINTRESOURCEW(IDD_ABOUT), window, about_proc, 0);
            return 0;
        case IDC_BACK:
            if (app.page > 0 && app.page < 4) { sync_page(); --app.page; draw_page(); }
            return 0;
        case IDC_NEXT:
            if (app.page == 5) { app.page = 0; draw_page(); }
            else if (app.page < 3) { sync_page(); ++app.page; draw_page(); }
            else if (app.page == 3) { sync_page(); begin_scan(); }
            return 0;
        case IDC_STOP:
            if (app.working) app.cancel = true;
            else SendMessageW(window, WM_CLOSE, 0, 0);
            return 0;
        case IDC_SELECT_EACH: case IDM_RESULTS_SELECT_EACH: case IDM_RESULTS_SELECT_ALL:
        case IDM_RESULTS_SELECT_NONE: case IDM_RESULTS_SELECT_INVERT:
            select_results(id == IDC_SELECT_EACH ? IDM_RESULTS_SELECT_EACH : id); return 0;
        case IDC_DELETE: delete_selected(); return 0;
        case IDC_ALL_TYPES: case IDC_SOME_TYPES:
            sync_page(); app.options.fileTypeFilter = id == IDC_SOME_TYPES; draw_page(); return 0;
        case IDC_IGNORE_MIN: case IDC_IGNORE_MAX:
            sync_page(); draw_page(); return 0;
        default:
            if (id >= IDC_TYPE_IMAGES && id <= IDC_TYPE_APPS && HIWORD(w) == BN_CLICKED) sync_page();
            if (id == IDC_IGNORE_NAMES || id == IDC_IGNORE_DATES || id == IDC_DELETE_RECYCLE || id == IDC_DELETE_PERMANENT) sync_page();
            return 0;
        }
    }
    case WM_SCAN_PROGRESS: {
        std::unique_ptr<dff::Progress> progress(reinterpret_cast<dff::Progress*>(l));
        if (progress) display_progress(*progress);
        return 0;
    }
    case WM_SCAN_DONE: on_scan_done(); return 0;
    case WM_CLOSE:
        if (app.working) {
            app.closeWhenDone = true;
            app.cancel = true;
            return 0;
        }
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        if (app.worker.joinable()) app.worker.join();
        if (app.titleFont) DeleteObject(app.titleFont);
        if (app.font) DeleteObject(app.font);
        if (app.background) DeleteObject(app.background);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    app.instance = instance;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    Gdiplus::GdiplusStartupInput gdiplusInput;
    Gdiplus::GdiplusStartup(&app.gdiplusToken, &gdiplusInput, nullptr);
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_TREEVIEW_CLASSES | ICC_LISTVIEW_CLASSES |
        ICC_PROGRESS_CLASS | ICC_UPDOWN_CLASS | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    load_settings();
    WNDCLASSEXW klass{sizeof(klass)};
    klass.style = CS_HREDRAW | CS_VREDRAW;
    klass.lpfnWndProc = window_proc;
    klass.hInstance = instance;
    klass.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_MAIN));
    klass.hIconSm = klass.hIcon;
    klass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    klass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);
    klass.lpszClassName = className;
    if (!RegisterClassExW(&klass)) return 2;
    HWND window = CreateWindowExW(0, className, L"Dublicate File Finder 0.1.0 x64",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, 1024, 680,
        nullptr, nullptr, instance, nullptr);
    if (!window) return 3;
    ShowWindow(window, show);
    UpdateWindow(window);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    Gdiplus::GdiplusShutdown(app.gdiplusToken);
    CoUninitialize();
    return static_cast<int>(message.wParam);
}
