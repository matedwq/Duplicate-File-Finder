#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <exception>
#include <gdiplus.h>
#include <algorithm>
#include <atomic>
#include <array>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <cwchar>
#include <filesystem>
#include <memory>
#include <map>
#include <numeric>
#include <sstream>
#include <iomanip>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "resource.h"
#include "duplicate_engine.h"
#include "german_messages.h"
#include "license_text.h"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "shell32.lib")

namespace {

constexpr UINT WM_SCAN_PROGRESS = WM_APP + 1;
constexpr UINT WM_SCAN_DONE = WM_APP + 2;
constexpr int footerHeight = 61;
constexpr COLORREF blue = RGB(54, 93, 172);
constexpr COLORREF treeBackground = RGB(240, 245, 253);
constexpr wchar_t className[] = L"DublicateFileFinderWindow";

struct TreeNode {
    std::filesystem::path path;
    bool loaded = false;
    bool include = false;
};

struct Row {
    std::size_t group = 0;
    std::size_t file = 0;
    bool tinted = false;
};

enum class Language { english=0, russian=1, german=2 };
struct DeletionTask;

struct App {
    HINSTANCE instance{};
    HWND window{};
    HWND tree{};
    HWND status{};
    HWND resultsView{};
    HWND scanTips{};
    std::array<int,4> resultColumnWidths{};
    bool haveResultColumnWidths=false;
    HFONT font{};
    HFONT titleFont{};
    HFONT boldFont{};
    HFONT referenceFont{};
    HFONT referenceBoldFont{};
    HBRUSH background{};
    HMENU menu{};
    HMENU sortMenu{};
    std::vector<HWND> controls;
    bool buildingPage = false;
    unsigned redrawDepth=0;
    bool menuDirty=false,showHiddenFolders=false;
    Language menuLanguage=Language::english;
    bool updatingTreeChecks = false;
    bool treeRootIncluded = false;
    std::vector<std::pair<std::filesystem::path,bool>> hiddenTreeRules;
    bool treeCheckboxAction = false;
    std::vector<HBITMAP> pageIcons;
    int paneWidth = 520;
    bool hintVisible = true;
    int sortColumn = 2;
    bool sortDescending = true;
    std::uint64_t deletedFiles = 0;
    std::uint64_t deleteFailures = 0;
    bool deletionFinished = false;
    std::map<std::wstring, int> fileIcons;
    struct ImageAsset { IStream* stream{}; std::unique_ptr<Gdiplus::Bitmap> bitmap; };
    std::map<int, ImageAsset> images;
    bool draggingSplitter = false;
    bool resultsStale = false;
    std::string scanError;
    dff::Options options;
    dff::Results results;
    std::vector<Row> rows;
    std::vector<unsigned char> checked;
    std::atomic_bool cancel{false};
    dff::ScanControl scanControl;
    bool scanPaused=false;
    ULONGLONG scanStarted=0,pauseStarted=0,pausedMs=0;
    int scanPosition=0;
    std::thread worker;
    bool working = false;
    bool deleting = false;
    DeletionTask* activeDeletion = nullptr;
    bool deletionStopped = false;
    std::uint64_t deleteUnprocessed = 0;
    bool closeWhenDone = false;
    Language language=Language::english;
    int page = 0;
    int minUnit = 2;
    int maxUnit = 2;
    std::uint64_t minValue = 1;
    std::uint64_t maxValue = 1;
    bool filterMinimum = false;
    bool filterMaximum = false;
    bool recycle = false;
    dff::Progress progress;
    std::filesystem::path settingsFile;
    ULONG_PTR gdiplusToken = 0;
} app;

const wchar_t* tr(const wchar_t* english, const wchar_t* russian) {
    if(app.language==Language::russian) return russian;
    if(app.language==Language::german) if(const auto* text=german_message(english)) return text;
    return english;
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
    WritePrivateProfileStringW(L"General", L"Language", app.language==Language::russian?L"ru":app.language==Language::german?L"de":L"en", app.settingsFile.c_str());
    const auto workers = std::to_wstring(app.options.workers);
    WritePrivateProfileStringW(L"General", L"Workers", workers.c_str(), app.settingsFile.c_str());
    WritePrivateProfileStringW(L"General",L"ShowHiddenFolders",app.showHiddenFolders?L"1":L"0",app.settingsFile.c_str());
}

void read_settings() {
    wchar_t language[8]{};
    GetPrivateProfileStringW(L"General", L"Language", L"en", language, 8, app.settingsFile.c_str());
    app.language=_wcsicmp(language,L"ru")==0?Language::russian:_wcsicmp(language,L"de")==0?Language::german:Language::english;
    // Runtime defaults shown in the reference screenshots.
    app.options.fileTypeFilter = false;
    app.options.fileTypes = dff::images;
    app.options.workers = std::clamp<unsigned>(GetPrivateProfileIntW(L"General", L"Workers", 8, app.settingsFile.c_str()), 1, 128);
    app.showHiddenFolders=GetPrivateProfileIntW(L"General",L"ShowHiddenFolders",0,app.settingsFile.c_str())!=0;
}

void load_settings() {
    wchar_t folder[MAX_PATH]{};
    if (SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, folder) != S_OK)
        GetCurrentDirectoryW(MAX_PATH, folder);
    auto config = std::filesystem::path(folder) / L"Dublicate File Finder";
    CreateDirectoryW(config.c_str(), nullptr);
    app.settingsFile = config / L"settings.ini";
    read_settings();
}

int left_pane_width() {
    RECT rect{};
    GetClientRect(app.window, &rect);
    return std::clamp(app.paneWidth, 100, static_cast<int>(std::max(100L, rect.right - 603)));
}

void menu_text(HMENU menu,UINT item,bool position,const wchar_t* text) {
    MENUITEMINFOW info{sizeof(info)};info.fMask=MIIM_STRING;info.dwTypeData=const_cast<LPWSTR>(text);
    SetMenuItemInfoW(menu,item,position,&info);
}
void make_menu() {
    const bool initial=!app.menu,languageChanged=initial || app.menuLanguage!=app.language;
    bool changed=languageChanged;
    if(initial) {
        app.menu=CreateMenu();
        HMENU file=CreatePopupMenu(),settings=CreatePopupMenu(),help=CreatePopupMenu();
        AppendMenuW(file,MF_STRING,IDM_EXIT,tr(L"Exit",L"Выход"));
        AppendMenuW(settings,MF_STRING,IDM_SETTINGS,tr(L"Program Settings",L"Настройки программы"));
        AppendMenuW(help,MF_STRING,IDM_ABOUT,tr(L"About",L"О программе"));
        AppendMenuW(app.menu,MF_POPUP,reinterpret_cast<UINT_PTR>(file),tr(L"File",L"Файл"));
        AppendMenuW(app.menu,MF_POPUP,reinterpret_cast<UINT_PTR>(settings),tr(L"Settings",L"Настройки"));
        AppendMenuW(app.menu,MF_POPUP,reinterpret_cast<UINT_PTR>(help),tr(L"Help",L"Справка"));
        SetMenu(app.window,app.menu);
    }
    const bool results=app.page==5 && !app.results.groups.empty() && !app.deletionFinished;
    bool added=false;
    if(results && !app.sortMenu) {
        HMENU action=CreatePopupMenu(),view=CreatePopupMenu();app.sortMenu=CreatePopupMenu();
        for(int id:{IDM_RESULTS_SELECT_ALL,IDM_RESULTS_SELECT_NONE,IDM_RESULTS_SELECT_INVERT,IDM_RESULTS_SELECT_EACH}) AppendMenuW(action,MF_STRING,id,L"");
        AppendMenuW(action,MF_SEPARATOR,0,nullptr);AppendMenuW(action,MF_STRING,IDC_DELETE,L"");
        AppendMenuW(action,MF_SEPARATOR,0,nullptr);
        for(int id:{IDM_RESULTS_OPEN,IDM_RESULTS_FOLDER,IDM_RESULTS_PROPERTIES}) AppendMenuW(action,MF_STRING,id,L"");
        for(int i=0;i<4;++i) AppendMenuW(app.sortMenu,MF_STRING|(app.sortColumn==i?MF_CHECKED:0),IDM_SORT_NAME+i,L"");
        AppendMenuW(app.sortMenu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(app.sortMenu,MF_STRING|(!app.sortDescending?MF_CHECKED:0),IDM_SORT_ASCENDING,L"");
        AppendMenuW(app.sortMenu,MF_STRING|(app.sortDescending?MF_CHECKED:0),IDM_SORT_DESCENDING,L"");
        AppendMenuW(view,MF_POPUP,reinterpret_cast<UINT_PTR>(app.sortMenu),tr(L"Sort by",L"Сортировать по"));
        InsertMenuW(app.menu,2,MF_BYPOSITION|MF_POPUP,reinterpret_cast<UINT_PTR>(action),tr(L"Action",L"Действие"));
        InsertMenuW(app.menu,3,MF_BYPOSITION|MF_POPUP,reinterpret_cast<UINT_PTR>(view),tr(L"View",L"Вид"));
        added=changed=true;
    } else if(!results && app.sortMenu) {
        app.sortMenu=nullptr;
        for(int i=0;i<2;++i) {auto popup=GetSubMenu(app.menu,2);RemoveMenu(app.menu,2,MF_BYPOSITION);DestroyMenu(popup);}
        changed=true;
    }
    if(languageChanged) {
        menu_text(app.menu,0,true,tr(L"File",L"Файл"));menu_text(app.menu,1,true,tr(L"Settings",L"Настройки"));
        menu_text(app.menu,GetMenuItemCount(app.menu)-1,true,tr(L"Help",L"Справка"));
        menu_text(GetSubMenu(app.menu,0),IDM_EXIT,false,tr(L"Exit",L"Выход"));
        menu_text(GetSubMenu(app.menu,1),IDM_SETTINGS,false,tr(L"Program Settings",L"Настройки программы"));
        menu_text(GetSubMenu(app.menu,GetMenuItemCount(app.menu)-1),IDM_ABOUT,false,tr(L"About",L"О программе"));
        if(auto root=TreeView_GetRoot(app.tree)) {
            TVITEMW item{};item.hItem=root;item.mask=TVIF_TEXT;item.pszText=const_cast<LPWSTR>(tr(L"Disk List",L"Список дисков"));TreeView_SetItem(app.tree,&item);
        }
    }
    if(results && (languageChanged || added)) {
        menu_text(app.menu,2,true,tr(L"Action",L"Действие"));menu_text(app.menu,3,true,tr(L"View",L"Вид"));
        HMENU action=GetSubMenu(app.menu,2),view=GetSubMenu(app.menu,3);
        const int ids[]={IDM_RESULTS_SELECT_ALL,IDM_RESULTS_SELECT_NONE,IDM_RESULTS_SELECT_INVERT,IDM_RESULTS_SELECT_EACH,IDC_DELETE,IDM_RESULTS_OPEN,IDM_RESULTS_FOLDER,IDM_RESULTS_PROPERTIES};
        const wchar_t* en[]={L"Select All",L"Deselect All",L"Invert Selection",L"Select All Duplicates in Each Group",L"Delete Selected Files",L"Open",L"Explore Folder",L"Properties"};
        const wchar_t* ru[]={L"Выбрать всё",L"Отменить выбор",L"Инвертировать выбор",L"Выбрать все дубликаты в каждой группе",L"Удалить выбранные файлы",L"Открыть",L"Просмотреть папку...",L"Свойства"};
        for(int i=0;i<8;++i) menu_text(action,ids[i],false,tr(en[i],ru[i]));
        menu_text(view,0,true,tr(L"Sort by",L"Сортировать по"));
        const wchar_t* sortEn[]={L"Name",L"Path",L"Size",L"Date"},*sortRu[]={L"Имени",L"Пути",L"Размеру",L"Дате изменения"};
        for(int i=0;i<4;++i) menu_text(app.sortMenu,IDM_SORT_NAME+i,false,tr(sortEn[i],sortRu[i]));
        menu_text(app.sortMenu,IDM_SORT_ASCENDING,false,tr(L"Ascending",L"По возрастанию"));
        menu_text(app.sortMenu,IDM_SORT_DESCENDING,false,tr(L"Descending",L"По убыванию"));
    }
    app.menuLanguage=app.language;
    if(changed) {if(app.redrawDepth) app.menuDirty=true;else DrawMenuBar(app.window);}
}

// Page transitions never resize or re-enumerate the tree/status bar. Native
// controls are built while painting is suspended, then the right pane paints once.
struct PageUpdate {
    bool outer=false,visible=false,treeFrozen=false;
    explicit PageUpdate(bool treeChanged=false) {
        outer=app.redrawDepth++==0;if(!outer) return;
        visible=IsWindowVisible(app.window)!=FALSE;
        treeFrozen=treeChanged || (IsWindowEnabled(app.tree)!=FALSE)!=(app.page<4) || app.menuLanguage!=app.language;
        if(visible) {
            if(treeFrozen) SendMessageW(app.tree,WM_SETREDRAW,FALSE,0);
            SendMessageW(app.window,WM_SETREDRAW,FALSE,0);
        }
    }
    ~PageUpdate() {
        if(!outer) {--app.redrawDepth;return;}
        if(visible && IsWindow(app.window)) {
            SendMessageW(app.window,WM_SETREDRAW,TRUE,0);
            if(treeFrozen) {SendMessageW(app.tree,WM_SETREDRAW,TRUE,0);RedrawWindow(app.tree,nullptr,nullptr,RDW_INVALIDATE|RDW_NOERASE);}
            RECT rect{};GetClientRect(app.window,&rect);rect.left=left_pane_width()+3;rect.bottom-=22;
            RedrawWindow(app.window,&rect,nullptr,RDW_INVALIDATE|RDW_NOERASE|RDW_ALLCHILDREN);
        }
        if(app.menuDirty) {app.menuDirty=false;DrawMenuBar(app.window);}
        --app.redrawDepth;
    }
};
void refresh_page();

#include "tree_selection.h"

HTREEITEM insert_tree(HTREEITEM parent, const std::wstring& title, const std::filesystem::path& path, bool placeholder) {
    const bool included=parent==TVI_ROOT?app.treeRootIncluded:tree_included(parent);
    auto* node = placeholder ? nullptr : new TreeNode{path, false, included};
    TVINSERTSTRUCTW item{};
    item.hParent = parent;
    item.hInsertAfter = TVI_LAST;
    item.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_CHILDREN | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_STATE;
    item.item.pszText = const_cast<LPWSTR>(title.c_str());
    item.item.lParam = reinterpret_cast<LPARAM>(node);
    item.item.stateMask=TVIS_STATEIMAGEMASK;item.item.state=INDEXTOSTATEIMAGEMASK(included?2:1);
    // cChildren=0 on the root concealed its already-inserted drives: the
    // TreeView could not show an expand button even after TVE_EXPAND.
    item.item.cChildren = 1;
    SHFILEINFOW shellInfo{};
    if (!path.empty() && SHGetFileInfoW(path.c_str(), FILE_ATTRIBUTE_DIRECTORY,
            &shellInfo, sizeof(shellInfo), SHGFI_SYSICONINDEX | SHGFI_SMALLICON | (path == path.root_path() ? 0 : SHGFI_USEFILEATTRIBUTES))) {
        item.item.iImage = item.item.iSelectedImage = shellInfo.iIcon;
    } else {
        item.item.iImage = item.item.iSelectedImage = I_IMAGENONE;
    }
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
        if (it->is_directory(ec) && !it->is_symlink(ec)) {
            const auto attributes=GetFileAttributesW(it->path().c_str());
            if(app.showHiddenFolders || attributes==INVALID_FILE_ATTRIBUTES || !(attributes&FILE_ATTRIBUTE_HIDDEN)) folders.push_back(it->path());
        }
    }
    std::sort(folders.begin(), folders.end());
    for (const auto& folder : folders) insert_tree(parent, folder.filename().wstring(), folder, false);
}

void populate_tree() {
    const auto root = insert_tree(TVI_ROOT, tr(L"Disk List", L"Список дисков"), {}, true);
    wchar_t drives[1024]{};
    const DWORD length = GetLogicalDriveStringsW(1024, drives);
    if (length && length < 1024) {
        for (const wchar_t* p = drives; *p; p += wcslen(p)+1) {
            const auto type = GetDriveTypeW(p);
            if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE && type != DRIVE_REMOTE) continue;
            wchar_t label[256]{};
            GetVolumeInformationW(p, label, 256, nullptr, nullptr, nullptr, nullptr, 0);
            std::wstring title = (label[0] ? std::wstring(label) : std::wstring(tr(L"Local Disk", L"Локальный диск"))) + L" (" + std::wstring(p, 2) + L")";
            insert_tree(root, title, p, false);
        }
    }
    TreeView_Expand(app.tree, root, TVE_EXPAND);

}

void create_tree() {
    app.tree = CreateWindowExW(0, WC_TREEVIEWW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | TVS_LINESATROOT |
        TVS_HASBUTTONS | TVS_SHOWSELALWAYS,
        0, 0, left_pane_width()-1, 460, app.window, reinterpret_cast<HMENU>(IDC_TREE), app.instance, nullptr);
    create_tree_checks();
    SetWindowSubclass(app.tree,tree_input_proc,1,0);
    SendMessageW(app.tree, WM_SETFONT, reinterpret_cast<WPARAM>(app.font), TRUE);
    // Match the reference tree's looser vertical spacing (22 px at 96 DPI).
    HDC treeDC=GetDC(app.tree);
    const int rowHeight=MulDiv(22,GetDeviceCaps(treeDC,LOGPIXELSY),96);
    ReleaseDC(app.tree,treeDC);
    TreeView_SetItemHeight(app.tree,rowHeight);
    TreeView_SetBkColor(app.tree, treeBackground);
    TreeView_SetTextColor(app.tree, RGB(37, 45, 54));
    SHFILEINFOW sysListInfo{};
    auto sysList = reinterpret_cast<HIMAGELIST>(SHGetFileInfoW(L"C:\\", FILE_ATTRIBUTE_DIRECTORY,
        &sysListInfo, sizeof(sysListInfo), SHGFI_SYSICONINDEX | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES));
    if (sysList) TreeView_SetImageList(app.tree, sysList, TVSIL_NORMAL);
    populate_tree();
}

void sync_page();
void layout();
void draw_page();

template<class Visitor>
void visit_tree(HTREEITEM item,const Visitor& visitor) {
    if(!item) return;
    visitor(item);
    for(auto child=TreeView_GetChild(app.tree,item);child;child=TreeView_GetNextSibling(app.tree,child)) visit_tree(child,visitor);
}

HTREEITEM find_tree_path(const std::filesystem::path& path) {
    // TEMP and shell paths may contain 8.3 components, whereas enumeration
    // supplies long names. Compare the same native spelling at each level.
    auto normalized=path;
    const auto length=GetLongPathNameW(path.c_str(),nullptr,0);
    if(length) {
        std::wstring full(length,L'\0');
        const auto written=GetLongPathNameW(path.c_str(),full.data(),length);
        if(written && written<length) {full.resize(written);normalized=full;}
    }
    std::vector<std::filesystem::path> parts;
    for(auto p=normalized;!p.empty();) {
        parts.push_back(p);const auto parent=p.parent_path();if(parent==p) break;p=parent;
    }
    std::reverse(parts.begin(),parts.end());
    auto current=TreeView_GetRoot(app.tree);
    for(const auto& part:parts) {
        load_children(current);HTREEITEM found{};
        for(auto child=TreeView_GetChild(app.tree,current);child;child=TreeView_GetNextSibling(app.tree,child)) {
            const auto* node=tree_node(child);
            if(node && _wcsicmp(node->path.c_str(),part.c_str())==0) { found=child;break; }
        }
        if(!found) return nullptr;current=found;
    }
    return current;
}

bool tree_commands_enabled() { return app.page<4 && !app.working && !app.deleting; }

void refresh_tree(bool fromSettings=false) {
    if(app.working || app.deleting || (!fromSettings && !tree_commands_enabled())) return;
    sync_page();
    PageUpdate redraw(true);
    const auto root=TreeView_GetRoot(app.tree);
    const bool checkboxAction=app.treeCheckboxAction;
    const bool selectedRoot=TreeView_GetSelection(app.tree)==root;
    const bool hadFocus=GetFocus()==app.tree;
    std::vector<std::filesystem::path> expandedPaths;
    std::filesystem::path selected;
    if(auto* node=tree_node(TreeView_GetSelection(app.tree))) selected=node->path;
    visit_tree(root,[&](HTREEITEM item) {
        if(const auto* node=tree_node(item)) {
            if(TreeView_GetItemState(app.tree,item,TVIS_EXPANDED)&TVIS_EXPANDED) expandedPaths.push_back(node->path);
        }
    });
    auto rules=std::move(app.hiddenTreeRules);app.hiddenTreeRules.clear();
    visit_tree(root,[&](HTREEITEM item) {
        if(const auto* node=tree_node(item)) {
            const auto parent=TreeView_GetParent(app.tree,item);
            if(node->include!=tree_included(parent)) rules.emplace_back(node->path,node->include);
        }
    });
    // Refresh items in the existing native control. Keeping its initialized
    // checkbox image list also preserves the native focus and scroll machinery.
    TreeView_DeleteAllItems(app.tree);
    populate_tree();
    std::sort(expandedPaths.begin(),expandedPaths.end(),[](const auto& a,const auto& b) {
        return std::distance(a.begin(),a.end())<std::distance(b.begin(),b.end());
    });
    std::sort(rules.begin(),rules.end(),[](const auto& a,const auto& b) {
        return std::distance(a.first.begin(),a.first.end())<std::distance(b.first.begin(),b.first.end());
    });
    std::vector<std::pair<std::filesystem::path,bool>> hiddenRules;
    for(const auto& [path,include]:rules) {
        if(auto item=find_tree_path(path)) set_tree_checked(item,include);
        else if(!app.showHiddenFolders && tree_path_hidden(path)) hiddenRules.emplace_back(path,include);
    }
    app.hiddenTreeRules=std::move(hiddenRules);
    for(const auto& path:expandedPaths) if(auto item=find_tree_path(path)) TreeView_Expand(app.tree,item,TVE_EXPAND);
    summarize_tree_branch(TreeView_GetRoot(app.tree));
    TreeView_SelectItem(app.tree,selectedRoot?TreeView_GetRoot(app.tree):selected.empty()?nullptr:find_tree_path(selected));
    app.treeCheckboxAction=checkboxAction;
    make_menu();draw_page();if(hadFocus) SetFocus(app.tree);
}

void tree_selection(int command) {
    if(!tree_commands_enabled()) return;
    const auto root=TreeView_GetRoot(app.tree);
    if(command==IDM_TREE_SELECT_INVERT) {
        app.treeRootIncluded=!app.treeRootIncluded;
        for(auto& [path,include]:app.hiddenTreeRules) include=!include;
        visit_tree(root,[&](HTREEITEM item) {if(auto* node=tree_node(item)) node->include=!node->include;});
        summarize_tree_branch(root);
    } else set_tree_checked(root,command==IDM_TREE_SELECT_ALL);
    if(command==IDM_TREE_SELECT_NONE) TreeView_SelectItem(app.tree,nullptr);
    app.treeCheckboxAction=true;
}

HMENU create_tree_menu() {
    const UINT state=MF_STRING|(tree_commands_enabled()?0:MF_GRAYED);
    HMENU menu=CreatePopupMenu();
    AppendMenuW(menu,state,IDM_TREE_SELECT_ALL,tr(L"Select All",L"Выбрать все"));
    AppendMenuW(menu,state,IDM_TREE_SELECT_NONE,tr(L"Deselect All",L"Отменить выбор"));
    AppendMenuW(menu,state,IDM_TREE_SELECT_INVERT,tr(L"Invert Selection",L"Инвертировать выбор"));
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,state,IDM_TREE_REFRESH,tr(L"Refresh\tF5",L"Обновить\tF5"));
    return menu;
}

void show_tree_menu(POINT point) {
    HMENU menu=create_tree_menu();
    TrackPopupMenu(menu,TPM_LEFTALIGN|TPM_RIGHTBUTTON,point.x,point.y,0,app.window,nullptr);DestroyMenu(menu);
}

std::vector<std::filesystem::path> selected_roots() { return selected_directories().roots; }

void add_type_icon(int index, int x, int y) {
    HRSRC resource = FindResourceW(app.instance, MAKEINTRESOURCEW(IDR_TYPE_IMAGES + index), RT_RCDATA);
    if (!resource) return;
    const auto size = SizeofResource(app.instance, resource);
    auto bytes = static_cast<const BYTE*>(LockResource(LoadResource(app.instance, resource)));
    IStream* stream = SHCreateMemStream(bytes, size);
    if (!stream) return;
    HBITMAP bitmap{};
    {
        Gdiplus::Bitmap image(stream);
        image.GetHBITMAP(Gdiplus::Color(255, 255, 255), &bitmap);
    }
    stream->Release();
    if (!bitmap) return;
    auto icon = control(0, L"STATIC", L"", SS_BITMAP, x, y, 16, 16, 620 + index);
    SendMessageW(icon, STM_SETIMAGE, IMAGE_BITMAP, reinterpret_cast<LPARAM>(bitmap));
    app.pageIcons.push_back(bitmap);
}

void sync_page() {
    if (app.buildingPage || app.controls.empty()) return;
    const int markers[] = {IDC_SOME_TYPES, IDC_MIN_SIZE, IDC_IGNORE_NAMES, IDC_DELETE_RECYCLE};
    if (app.page < 4 && !GetDlgItem(app.window, markers[app.page])) return;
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
    return {left_pane_width() + 38, 63, client.right - 35, client.bottom - footerHeight - 8};
}

void remember_result_columns() {
    if(!app.resultsView || !IsWindow(app.resultsView)) return;
    if(Header_GetItemCount(ListView_GetHeader(app.resultsView))!=4) return;
    for(int i=0;i<4;++i) app.resultColumnWidths[i]=ListView_GetColumnWidth(app.resultsView,i);
    app.haveResultColumnWidths=true;
}

void update_sort_indicators() {
    if(app.resultsView) {
        HWND header=ListView_GetHeader(app.resultsView);
        for(int i=0;i<4;++i) {
            HDITEMW item{};item.mask=HDI_FORMAT;
            if(!Header_GetItem(header,i,&item)) continue;
            const int previous=item.fmt;
            item.fmt&=~(HDF_SORTUP|HDF_SORTDOWN);
            if(i==app.sortColumn) item.fmt|=app.sortDescending?HDF_SORTDOWN:HDF_SORTUP;
            if(item.fmt!=previous) Header_SetItem(header,i,&item);
        }
    }
    if(app.sortMenu) {
        for(int i=0;i<4;++i)
            CheckMenuItem(app.sortMenu,IDM_SORT_NAME+i,MF_BYCOMMAND|(i==app.sortColumn?MF_CHECKED:MF_UNCHECKED));
        CheckMenuItem(app.sortMenu,IDM_SORT_ASCENDING,MF_BYCOMMAND|(!app.sortDescending?MF_CHECKED:MF_UNCHECKED));
        CheckMenuItem(app.sortMenu,IDM_SORT_DESCENDING,MF_BYCOMMAND|(app.sortDescending?MF_CHECKED:MF_UNCHECKED));
    }
}

void list_result_columns(HWND view) {
    const wchar_t* namesEn[] = {L"Name", L"Path", L"Size", L"Last Modified"};
    const wchar_t* namesRu[] = {L"Имя", L"Путь", L"Размер", L"В последний раз изменён"};
    RECT bounds{}; GetClientRect(view, &bounds);
    const int widths[] = {200, static_cast<int>(std::max(150L, bounds.right-467)), 100, 150};
    for (int i = 0; i < 4; ++i) {
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
        col.pszText = const_cast<LPWSTR>(tr(namesEn[i],namesRu[i]));
        col.cx = app.haveResultColumnWidths ? app.resultColumnWidths[i] : widths[i];
        col.iSubItem = i;
        ListView_InsertColumn(view, i, &col);
    }
    update_sort_indicators();
}

void rebuild_rows() {
    app.rows.clear();
    for (std::size_t i = 0; i < app.results.groups.size(); ++i)
        for (std::size_t j = 0; j < app.results.groups[i].files.size(); ++j)
            app.rows.push_back({i, j, (i % 2) == 0});
    app.checked.assign(app.rows.size(), 0);
}

std::wstring format_size(std::uint64_t bytes) {
    static const wchar_t* units[] = {L"B", L"KB", L"MB", L"GB", L"TB", L"PB"};
    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024 && unit < 5) { value /= 1024; ++unit; }
    std::wostringstream out;
    out.imbue(std::locale::classic());
    if (unit) out << std::fixed << std::setprecision(2) << value;
    else out << bytes;
    auto number = out.str();
    if (app.language!=Language::english) std::replace(number.begin(), number.end(), L'.', L',');
    return number + L" " + units[unit];
}

std::wstring format_count(std::uint64_t count) {
    auto text = std::to_wstring(count);
    for (std::size_t i = text.size(); i > 3; i -= 3) text.insert(i-3,1,app.language==Language::german?L'.':L' ');
    return text;
}

std::pair<std::uint64_t, std::uint64_t> duplicate_totals() {
    std::uint64_t count = 0, bytes = 0;
    // Called on the GUI thread only after the worker has joined.
    for (const auto& group : app.results.groups) {
        count += group.files.size()-1;
        bytes += group.size * (group.physicalCopies-1);
    }
    return {count, bytes};
}

void draw_resource(HDC dc, int id, int x, int y, int width = 0, int height = 0) {
    auto [it, inserted] = app.images.try_emplace(id);
    auto& asset = it->second;
    if (inserted) {
        const auto resource = FindResourceW(app.instance, MAKEINTRESOURCEW(id), RT_RCDATA);
        if (resource) {
            const auto size = SizeofResource(app.instance, resource);
            auto bytes = static_cast<const BYTE*>(LockResource(LoadResource(app.instance, resource)));
            asset.stream = SHCreateMemStream(bytes, size);
            if (asset.stream) asset.bitmap = std::make_unique<Gdiplus::Bitmap>(asset.stream);
        }
    }
    if (!asset.bitmap || asset.bitmap->GetLastStatus() != Gdiplus::Ok) return;
    if (!width) width = static_cast<int>(asset.bitmap->GetWidth());
    if (!height) height = static_cast<int>(asset.bitmap->GetHeight());
    Gdiplus::Graphics graphics(dc);
    graphics.DrawImage(asset.bitmap.get(), x, y, width, height);
}

void gradient(HDC dc, RECT rect, COLORREF top, COLORREF bottom) {
    TRIVERTEX vertices[2] = {
        {rect.left, rect.top, static_cast<COLOR16>(GetRValue(top)<<8), static_cast<COLOR16>(GetGValue(top)<<8), static_cast<COLOR16>(GetBValue(top)<<8), 0xffff},
        {rect.right, rect.bottom, static_cast<COLOR16>(GetRValue(bottom)<<8), static_cast<COLOR16>(GetGValue(bottom)<<8), static_cast<COLOR16>(GetBValue(bottom)<<8), 0xffff}
    };
    GRADIENT_RECT mesh{0, 1};
    GradientFill(dc, vertices, 2, &mesh, 1, GRADIENT_FILL_RECT_V);
}

#include "scan_display.h"

void draw_classic_control(DRAWITEMSTRUCT* item) {
    const auto dc = item->hDC;
    RECT rect = item->rcItem;
    SetBkMode(dc, TRANSPARENT);
    auto oldFont = SelectObject(dc, app.font);
    SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    if(item->CtlID==IDC_SCAN_PAUSE || (item->CtlID==IDC_STOP && app.page==4)) {
        draw_scan_button(*item);
    } else if(item->CtlID==IDC_SECTION_LINE) {
        FillRect(dc,&rect,app.background);
        RECT edge{rect.left,rect.top,rect.right,rect.top+1};FillRect(dc,&edge,GetSysColorBrush(COLOR_3DSHADOW));
    } else if (item->CtlID == IDC_SECTION_BAR) {
        FillRect(dc, &rect, GetSysColorBrush(COLOR_3DFACE));
        RECT bottom{rect.left,rect.bottom-1,rect.right,rect.bottom};
        FillRect(dc,&bottom,GetSysColorBrush(COLOR_3DSHADOW));
    } else if (item->CtlID == IDC_SEARCH_AGAIN) {
        gradient(dc, rect, RGB(242, 247, 252), RGB(207, 222, 238));
        draw_resource(dc, IDR_SEARCH_AGAIN, 9, 5);
        rect.left += 29;
        DrawTextW(dc, tr(L"Search Again", L"Искать снова"), -1, &rect, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        if (item->itemState & ODS_FOCUS) DrawFocusRect(dc, &item->rcItem);
    } else if (item->CtlID == IDC_CLOSE_HINT) {
        HBRUSH brush = CreateSolidBrush(RGB(255, 255, 243)); FillRect(dc, &rect, brush); DeleteObject(brush);
        draw_resource(dc, IDR_HINT_CLOSE, 1, 1);
    } else if (item->CtlID == IDC_RESULTS_HINT) {
        draw_result_hint(dc,rect);
    } else if (item->CtlID == IDC_RESULTS_SUMMARY) {
        FillRect(dc, &rect, app.background);
        RECT header{0, 0, rect.right, 26};
        gradient(dc, header, RGB(73, 153, 239), RGB(48, 128, 211));
        HBRUSH arrow = CreateSolidBrush(RGB(48, 128, 211));
        auto oldBrush = SelectObject(dc, arrow); auto oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
        POINT points[] = {{18,25},{34,25},{26,33}}; Polygon(dc, points, 3);
        SelectObject(dc, oldBrush); SelectObject(dc, oldPen); DeleteObject(arrow);
        SetTextColor(dc, RGB(255,255,255)); header.left += 12;
        SelectObject(dc, app.boldFont);
        DrawTextW(dc, tr(L"Results", L"Результаты"), -1, &header, DT_SINGLELINE | DT_VCENTER);
        SelectObject(dc, app.font);
        const auto [count, bytes] = duplicate_totals();
        const std::wstring values[] = {format_count(app.results.examined), format_count(count), format_count(app.deletedFiles)};
        const wchar_t* en[] = {L"Files scanned", L"Duplicates found", L"Duplicates deleted"};
        const wchar_t* ru[] = {L"Просканировано файлов", L"Найдено дубликатов", L"Удалено дубликатов"};
        for (int i = 0; i < 3; ++i) {
            RECT row{0, 51+i*27, rect.right, 78+i*27};
            HBRUSH brush = CreateSolidBrush(i%2 ? RGB(255,255,255) : RGB(229,239,251));
            FillRect(dc, &row, brush); DeleteObject(brush);
            SetTextColor(dc, RGB(0,0,0)); row.left = 25;
            DrawTextW(dc, tr(en[i],ru[i]), -1, &row, DT_SINGLELINE | DT_VCENTER);
            row.left = 215;
            SelectObject(dc, app.boldFont);
            DrawTextW(dc, values[i].c_str(), -1, &row, DT_SINGLELINE | DT_VCENTER);
            SelectObject(dc, app.font);
        }
    }
    SelectObject(dc, oldFont);
}

void draw_tree_watermark(HDC dc) {
    RECT rect{}; GetClientRect(app.tree, &rect);
    int contentBottom = 0;
    for (auto node = TreeView_GetFirstVisible(app.tree); node; node = TreeView_GetNextVisible(app.tree, node)) {
        RECT row{};
        // Never guess an empty area when native layout is incomplete.
        if (!TreeView_GetItemRect(app.tree, node, &row, FALSE)) return;
        contentBottom = row.bottom;
        if (row.bottom >= rect.bottom) return;
    }
    const int saved = SaveDC(dc);
    IntersectClipRect(dc, 0, contentBottom, rect.right, rect.bottom);
    // The native tree already painted its background. Filling here can erase
    // siblings moved by expansion; overlay only the transparent watermark.
    draw_resource(dc, IDR_TREE_BACKGROUND, rect.right-218, rect.bottom-300);
    RestoreDC(dc, saved);
}

void sort_results() {
    if (app.page != 5 || app.working || app.deletionFinished) return;
    // Keep selected/focused files by identity when virtual row indices move.
    const int topIndex=app.resultsView?ListView_GetTopIndex(app.resultsView):0;
    const int horizontal=app.resultsView?GetScrollPos(app.resultsView,SB_HORZ):0;
    const UINT states[]={LVIS_SELECTED,LVIS_FOCUSED};
    std::array<int,2> oldIndices{-1,-1},newIndices{-1,-1};
    std::array<Row,2> retained{};
    for(int i=0;i<2;++i) {
        const int index=app.resultsView?ListView_GetNextItem(app.resultsView,-1,i?LVNI_FOCUSED:LVNI_SELECTED):-1;
        if(index>=0 && static_cast<std::size_t>(index)<app.rows.size()) {oldIndices[i]=index;retained[i]=app.rows[index];}
    }
    struct MarkedRow { Row row; unsigned char checked; };
    std::vector<MarkedRow> sorted;
    for (std::size_t i = 0; i < app.rows.size(); ++i) sorted.push_back({app.rows[i], app.checked[i]});
    auto compare = [&](const dff::File& a, const dff::File& b) {
        if (app.sortColumn == 2 && a.size != b.size) return a.size < b.size ? -1 : 1;
        if (app.sortColumn == 3 && a.modified != b.modified) return a.modified < b.modified ? -1 : 1;
        if (app.sortColumn < 2) {
            const auto left = app.sortColumn == 0 ? a.path.filename().wstring() : a.path.parent_path().wstring();
            const auto right = app.sortColumn == 0 ? b.path.filename().wstring() : b.path.parent_path().wstring();
            const int value = _wcsicmp(left.c_str(), right.c_str()); if (value) return value;
        }
        return a.path < b.path ? -1 : a.path > b.path ? 1 : 0;
    };
    std::stable_sort(sorted.begin(), sorted.end(), [&](const MarkedRow& a, const MarkedRow& b) {
        int order;
        if (a.row.group != b.row.group) {
            order = compare(app.results.groups[a.row.group].files.front(), app.results.groups[b.row.group].files.front());
            if (!order) order = a.row.group < b.row.group ? -1 : 1;
        } else order = compare(app.results.groups[a.row.group].files[a.row.file], app.results.groups[b.row.group].files[b.row.file]);
        return app.sortDescending ? order > 0 : order < 0;
    });
    if(app.resultsView) SendMessageW(app.resultsView,WM_SETREDRAW,FALSE,0);
    bool tinted = true;
    for (std::size_t i = 0; i < sorted.size(); ++i) {
        if (i && sorted[i].row.group != sorted[i-1].row.group) tinted = !tinted;
        app.rows[i] = sorted[i].row; app.rows[i].tinted = tinted; app.checked[i] = sorted[i].checked;
        for(int state=0;state<2;++state) if(oldIndices[state]>=0 && retained[state].group==app.rows[i].group && retained[state].file==app.rows[i].file)
            newIndices[state]=static_cast<int>(i);
    }
    if(app.resultsView) {
        for(int i=0;i<2;++i) if(oldIndices[i]>=0 && oldIndices[i]!=newIndices[i]) ListView_SetItemState(app.resultsView,oldIndices[i],0,states[i]);
        for(int i=0;i<2;++i) if(newIndices[i]>=0 && oldIndices[i]!=newIndices[i]) ListView_SetItemState(app.resultsView,newIndices[i],states[i],states[i]);
    }
    update_sort_indicators();
    if(app.resultsView) {
        SendMessageW(app.resultsView,WM_SETREDRAW,TRUE,0);
        // Restoring a focused row can scroll a virtual list. Keep the user's
        // viewport, even when the retained file moved outside that viewport.
        RECT row{};int vertical=0;
        if(ListView_GetItemRect(app.resultsView,0,&row,LVIR_BOUNDS))
            vertical=(topIndex-ListView_GetTopIndex(app.resultsView))*(row.bottom-row.top);
        const int dx=horizontal-GetScrollPos(app.resultsView,SB_HORZ);
        if(dx || vertical) ListView_Scroll(app.resultsView,dx,vertical);
        InvalidateRect(app.resultsView,nullptr,FALSE);
    }
}

void selection_popup(HWND anchor) {
    RECT rect{}; GetWindowRect(anchor, &rect);
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, IDM_RESULTS_SELECT_ALL, tr(L"Select All", L"Выбрать всё"));
    AppendMenuW(menu, MF_STRING, IDM_RESULTS_SELECT_NONE, tr(L"Deselect All", L"Отменить выбор"));
    AppendMenuW(menu, MF_STRING, IDM_RESULTS_SELECT_INVERT, tr(L"Invert Selection", L"Инвертировать выбор"));
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_RESULTS_SELECT_EACH, tr(L"Select All Duplicates in Each Group", L"Выбрать все дубликаты в каждой группе"));
    TrackPopupMenu(menu, TPM_LEFTALIGN | TPM_TOPALIGN, rect.left, rect.bottom, 0, app.window, nullptr);
    DestroyMenu(menu);
}

void delete_popup(HWND anchor) {
    RECT rect{}; GetWindowRect(anchor, &rect);
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | (app.recycle ? MF_CHECKED : 0), IDM_DELETE_RECYCLE, tr(L"To Recycle Bin", L"В корзину"));
    AppendMenuW(menu, MF_STRING | (!app.recycle ? MF_CHECKED : 0), IDM_DELETE_PERMANENT, tr(L"Permanently", L"Безвозвратно"));
    TrackPopupMenu(menu, TPM_LEFTALIGN | TPM_TOPALIGN, rect.left, rect.bottom, 0, app.window, nullptr);
    DestroyMenu(menu);
}

void draw_page() {
    if (app.buildingPage) return;
    app.buildingPage = true;
    // Resizing and page changes can recreate this control.
    // Capture actual widths before destruction; retain them only in memory.
    remember_result_columns();
    app.scanTips=nullptr;
    for (const HWND hwnd : app.controls) DestroyWindow(hwnd);
    app.controls.clear();
    for (const HBITMAP icon : app.pageIcons) DeleteObject(icon);
    app.pageIcons.clear();
    app.resultsView = nullptr;
    if((IsWindowEnabled(app.tree)!=FALSE)!=(app.page<4)) EnableWindow(app.tree,app.page<4);
    const auto treeColor=app.page<4?RGB(37,45,54):GetSysColor(COLOR_GRAYTEXT);
    if(TreeView_GetTextColor(app.tree)!=treeColor) TreeView_SetTextColor(app.tree,treeColor);
    RECT toolbarClient{}; GetClientRect(app.window, &toolbarClient);
    if (app.page == 5) control(0, L"BUTTON", tr(L"Search Again", L"Искать снова"), BS_OWNERDRAW | WS_TABSTOP, left_pane_width()+4, 2, 120, 26, IDC_SEARCH_AGAIN);
    const auto rect = center_rect();
    const int x = rect.left, y = rect.top, width = std::max(360L, rect.right-rect.left);
    const wchar_t* titleEn[] = {
        L"Find Duplicate Files",
        L"Select Search Criteria",
        L"Select Search Criteria",
        L"Select Delete Criteria",
        L"Scanning for Duplicate Files",
        L"Duplicates Found"
    };
    const wchar_t* titleRu[] = {
        L"Найти дубликаты файлов",
        L"Условия поиска",
        L"Условия поиска",
        L"Условия удаления",
        L"Идет поиск дублирующихся файлов",
        L"Найденные дубликаты"
    };
    auto title = control(0, L"STATIC", tr(titleEn[app.page],titleRu[app.page]),
                         SS_LEFT, x, y, width, 23, IDC_PAGE_TITLE);
    SendMessageW(title, WM_SETFONT, reinterpret_cast<WPARAM>(app.titleFont), TRUE);
    const wchar_t* infoEn[] = {
        L"This program will find duplicate files on your computer, so that you will be able to delete the copies you don't need and free up some disk space.",
        L"These options allow to ignore files that are smaller or larger than the preset size value. This may improve the speed of duplicates search.",
        L"These search parameters allow to look for duplicates ignoring file names and dates. When these options are selected, the search will look for duplicates by file content.",
        L"This option allows to select the method of file removal.",
        L"The program is looking for duplicate files in the selected locations. This may take a few minutes.",
        L"Review duplicate groups before deleting any files."
    };
    const wchar_t* infoRu[] = {
        L"Программа может найти дубликаты файлов на вашем компьютере. Удалив те из них, в которых вы не нуждаетесь, вы сможете высвободить место на жестком диске.",
        L"Данные опции позволяют игнорировать файлы, размеры которых меньше или больше заданных значений. При этом может увеличиться скорость поиска дубликатов.",
        L"Данные параметры поиска позволяют искать дубликаты, игнорируя имена и даты файлов. При выборе данных опций, поиск дубликатов будет производиться по содержимому файлов.",
        L"Данная опция позволяет выбрать метод удаления файлов.",
        L"Программа ищет дублирующиеся файлы в выбранных разделах. Это может занять несколько минут...",
        L"Перед удалением проверьте найденные группы дубликатов."
    };
    control(0, L"STATIC", tr(infoEn[app.page],infoRu[app.page]),
            SS_LEFT, x, y+45, width, app.page==4?36:54, IDC_PAGE_INFO);

    const wchar_t* subtitleEn[] = {
        L"Select which types of duplicate files should be found:",
        L"Select the file sizes to be ignored:",
        L"Select additional search parameters:",
        L"Select how the program will delete files:",
        L"Search progress:",
        L"The following identical files were found:"
    };
    const wchar_t* subtitleRu[] = {
        L"Выберите среди файлов каких типов программа должна искать дубликаты:",
        L"Выберите игнорируемые размеры файлов:",
        L"Выберите дополнительные параметры поиска:",
        L"Выберите каким образом программа будет удалять файлы:",
        L"Ход поиска:",
        L"Найденные одинаковые файлы:"
    };
    // Match the original label/splitter spacing at 96 DPI (5 px after the label).
    constexpr int ruleOffset=124,captionHeight=17,captionGap=5,bandOffset=9,bandHeight=13;
    control(0, L"STATIC", tr(subtitleEn[app.page],subtitleRu[app.page]),
            SS_LEFT, x, y+ruleOffset-captionGap-captionHeight, width, captionHeight, IDC_SECTION_CAPTION);
    control(0, L"STATIC", L"", SS_OWNERDRAW, x, y+ruleOffset, width-1, 1, IDC_SECTION_LINE);

    if (app.page < 4) control(0, L"STATIC", L"", SS_OWNERDRAW, x, y+ruleOffset+bandOffset, width-1, bandHeight, IDC_SECTION_BAR);
    if (app.page == 0) {
        checked(button(IDC_ALL_TYPES, L"Look for all file types", L"Среди файлов всех типов", x+20, y+178, width-35, 17, BS_AUTORADIOBUTTON | WS_GROUP), !app.options.fileTypeFilter);
        checked(button(IDC_SOME_TYPES, L"Look for these file types only", L"Среди только этих типов файлов", x+20, y+210, width-35, 17, BS_AUTORADIOBUTTON), app.options.fileTypeFilter);
        const int ids[] = {IDC_TYPE_IMAGES, IDC_TYPE_AUDIO, IDC_TYPE_VIDEO, IDC_TYPE_ARCHIVES, IDC_TYPE_APPS};
        const wchar_t* en[] = {L"Images", L"Audio files", L"Video files", L"Archives", L"Applications"};
        const wchar_t* ru[] = {L"Рисунки", L"Аудио файлы", L"Видео файлы", L"Архивы", L"Приложения"};
        for (int i = 0; i < 5; ++i) {
            add_type_icon(i, x+35, y+241+i*24);
            HWND h = button(ids[i], en[i], ru[i], x+57, y+241+i*24, 255, 17);
            checked(h, (app.options.fileTypes & (1U << i)) != 0);
            EnableWindow(h, app.options.fileTypeFilter);
        }
    } else if (app.page == 1) {
        HWND lo = button(IDC_IGNORE_MIN, L"Ignore files smaller than", L"Игнорировать файлы, размер которых менее", x+20, y+178, 281, 17);
        checked(lo, app.filterMinimum);
        HWND min = control(WS_EX_CLIENTEDGE, L"EDIT", std::to_wstring(app.minValue).c_str(), WS_BORDER | ES_NUMBER | WS_TABSTOP,
                            x+307, y+178, 81, 21, IDC_MIN_SIZE);
        HWND minUnit = control(0, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
                            x+410, y+178, 65, 100, IDC_MIN_UNIT);
        HWND hi = button(IDC_IGNORE_MAX, L"Ignore files larger than", L"Игнорировать файлы, размер которых более", x+20, y+248, 281, 17);
        checked(hi, app.filterMaximum);
        HWND max = control(WS_EX_CLIENTEDGE, L"EDIT", std::to_wstring(app.maxValue).c_str(), WS_BORDER | ES_NUMBER | WS_TABSTOP,
                            x+307, y+248, 81, 21, IDC_MAX_SIZE);
        HWND maxUnit = control(0, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
                            x+410, y+248, 65, 100, IDC_MAX_UNIT);
        for (const HWND combo : {minUnit, maxUnit}) {
            for (const wchar_t* unit : {tr(L"Bytes", L"Байт"), tr(L"KB", L"КБ"), tr(L"MB", L"МБ"), tr(L"GB", L"ГБ")}) SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(unit));
        }
        SendMessageW(minUnit, CB_SETCURSEL, app.minUnit, 0);
        SendMessageW(maxUnit, CB_SETCURSEL, app.maxUnit, 0);
        EnableWindow(min, app.filterMinimum); EnableWindow(minUnit, app.filterMinimum);
        EnableWindow(max, app.filterMaximum); EnableWindow(maxUnit, app.filterMaximum);
        control(0, L"STATIC", tr(L"If this option is enabled, duplicates search will only look at files larger than the size specified above.", L"Если опция включена, то поиск дубликатов будет производиться среди файлов, размеры которых больше указанного выше размера."), SS_LEFT, x+38, y+208, width-76, 30, 612);
        control(0, L"STATIC", tr(L"If this option is enabled, duplicates search will only look at files smaller than the size specified above.", L"Если опция включена, то поиск дубликатов будет производиться среди файлов, размеры которых меньше указанного выше размера."), SS_LEFT, x+38, y+278, width-76, 30, 613);
    } else if (app.page == 2) {
        checked(button(IDC_IGNORE_NAMES, L"Ignore File Names", L"Игнорировать имена", x+20, y+191, width-40, 17), app.options.ignoreNames);
        control(0, L"STATIC", tr(L"If this option is enabled, duplicates search will not take into account file name matches.",
                                  L"Если опция включена, то при поиске дубликатов не будет учитываться совпадение имен файлов."),
                SS_LEFT, x+38, y+221, width-76, 30, 610);
        checked(button(IDC_IGNORE_DATES, L"Ignore File Dates", L"Игнорировать даты", x+20, y+261, width-40, 17), app.options.ignoreDates);
        control(0, L"STATIC", tr(L"If this option is enabled, duplicates search will not take into account file creation/modification date matches.",
                                  L"Если опция включена, то при поиске дубликатов не будет учитываться совпадение даты создания/изменения файлов."),
                SS_LEFT, x+38, y+291, width-76, 30, 611);
    } else if (app.page == 3) {
        checked(button(IDC_DELETE_RECYCLE, L"To Recycle Bin", L"В корзину", x+20, y+178, width-40, 17, BS_AUTORADIOBUTTON | WS_GROUP), app.recycle);
        control(0, L"STATIC", tr(L"If this option is selected, files will be sent to the Recycle Bin, and you will be able to restore them later",
                                  L"Если выбрана данная опция, то файлы будут удаляться в Корзину, и вы сможете восстановить их в дальнейшем."),
                SS_LEFT, x+38, y+208, width-76, 30, 612);
        checked(button(IDC_DELETE_PERMANENT, L"Permanently", L"Безвозвратно", x+20, y+248, width-40, 17, BS_AUTORADIOBUTTON), !app.recycle);
        control(0, L"STATIC", tr(L"If this option is selected, files will be deleted permanently and you will not be able to restore them later.",
                                  L"Если выбрана данная опция, то файлы будут удаляться безвозвратно, и вы не сможете их восстановить в дальнейшем."),
                SS_LEFT, x+38, y+278, width-76, 30, 613);
    } else if (app.page == 4) {
        build_scan_progress(x,y,width);
    } else if (app.page == 5) {
        for (int id : {IDC_SECTION_CAPTION, IDC_SECTION_LINE}) ShowWindow(GetDlgItem(app.window, id), SW_HIDE);
        if (app.results.groups.empty() || app.deletionFinished) {
            if (app.deletionFinished) {
                SetWindowTextW(title, app.deletionStopped ? tr(L"Deletion stopped", L"Удаление остановлено") : app.deleteFailures ? tr(L"Deletion completed with errors", L"Удаление завершено с ошибками") : tr(L"Deletion completed", L"Удаление завершено"));
                const auto detail = tr(L"Files deleted: ", L"Удалено файлов: ") + format_count(app.deletedFiles) +
                    tr(L". Could not delete: ", L". Не удалось удалить: ") + format_count(app.deleteFailures) +
                    tr(L". Not processed: ", L". Не обработано: ") + format_count(app.deleteUnprocessed) +
                    tr(L". Search again to refresh results.", L". Для обновления результатов запустите поиск заново.");
                set_text(IDC_PAGE_INFO, detail.c_str());
            } else {
                SetWindowTextW(title, tr(L"No Duplicate Files Found", L"Дубликаты не найдены"));
                set_text(IDC_PAGE_INFO, tr(L"No duplicate files were found in the specified folders. Try changing your search parameters.",
                L"В указанных папках дублирующихся файлов не найдено. Попробуйте изменить параметры поиска."));
            }
            control(0, L"STATIC", L"", SS_OWNERDRAW, x, y+100, width, 134, IDC_RESULTS_SUMMARY);
        } else {
            for (int id : {IDC_PAGE_TITLE, IDC_PAGE_INFO}) ShowWindow(GetDlgItem(app.window, id), SW_HIDE);
            const int listX = left_pane_width() + 3;
            RECT client{}; GetClientRect(app.window, &client);
            const int hintHeight = app.hintVisible ? 60 : 0;
            const int listHeight = std::max(100L, client.bottom - 30 - 71 - hintHeight);
            app.resultsView = control(0, WC_LISTVIEWW, L"", LVS_REPORT | LVS_SHOWSELALWAYS | LVS_OWNERDATA | LVS_OWNERDRAWFIXED | LVS_SINGLESEL | LVS_SHAREIMAGELISTS,
                listX, 30, client.right-listX, listHeight, IDC_RESULTS);
            ListView_SetExtendedListViewStyle(app.resultsView, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_CHECKBOXES);
            ListView_SetCallbackMask(app.resultsView, LVIS_STATEIMAGEMASK);
            SHFILEINFOW info{};
            auto icons = reinterpret_cast<HIMAGELIST>(SHGetFileInfoW(L".txt", FILE_ATTRIBUTE_NORMAL, &info, sizeof(info), SHGFI_SYSICONINDEX | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES));
            if (icons) ListView_SetImageList(app.resultsView, icons, LVSIL_SMALL);
            list_result_columns(app.resultsView);
            ListView_SetItemCountEx(app.resultsView, static_cast<int>(std::min<std::size_t>(app.rows.size(), INT_MAX)), LVSICF_NOSCROLL);
            if (app.hintVisible) {
                control(0, L"STATIC", L"", SS_OWNERDRAW, listX, 30+listHeight, client.right-listX, hintHeight, IDC_RESULTS_HINT);
                control(0, L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, client.right-20, 34+listHeight, 16, 16, IDC_CLOSE_HINT);
            }
            button(IDC_SELECT_EACH, L"Select", L"Выбрать", listX+12, client.bottom-58, 90, 23, BS_SPLITBUTTON);
            auto remove = button(IDC_DELETE, L"Delete Selected Files", L"Удалить выбранные файлы", listX+110, client.bottom-58, 190, 23, BS_SPLITBUTTON);
            EnableWindow(remove, !app.resultsStale);
        }
    }

    if (app.page < 4) {
        RECT client{}; GetClientRect(app.window, &client);
        const int bottom = client.bottom - 58, start = left_pane_width() + 16;
        HWND back = button(IDC_BACK, L"< Back", L"< Назад", start, bottom, 88, 23, BS_PUSHBUTTON);
        EnableWindow(back, app.page > 0 && app.page < 4);
        HWND next = button(IDC_NEXT, L"Next >", L"Далее >", start+96, bottom, 88, 23, BS_PUSHBUTTON);
        EnableWindow(next, app.page < 3);
        button(IDC_SEARCH, L"Search", L"Поиск", start+192, bottom, 88, 23, BS_PUSHBUTTON);
    }

    app.buildingPage = false;
}

void layout() {
    if (!app.window) return;
    RECT rc{}; GetClientRect(app.window, &rc);
    if (app.tree) MoveWindow(app.tree, 0, 0, left_pane_width()-1, std::max(150L, rc.bottom-22), TRUE);
    if (app.status) MoveWindow(app.status, 0, rc.bottom-22, rc.right, 22, TRUE);
    draw_page();
    InvalidateRect(app.window, nullptr, TRUE);
}

void refresh_page() {
    PageUpdate redraw;
    make_menu();draw_page();
}
void restart_search() {
    if(app.page!=5 || app.working || app.deleting) return;
    app.page=0;refresh_page();
    if(IsWindowVisible(app.window)) SetFocus(GetDlgItem(app.window,app.options.fileTypeFilter?IDC_SOME_TYPES:IDC_ALL_TYPES));
}


void begin_scan() {
    if (app.working || app.deleting) return;
    auto selection=selected_directories();
    auto roots=std::move(selection.roots);
    app.options.excludedDirectories=std::move(selection.excluded);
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
    app.scanControl.resume();app.scanPaused=false;app.pausedMs=0;app.pauseStarted=0;app.scanPosition=0;
    app.scanStarted=GetTickCount64();
    app.cancel = false;
    app.working = true;
    app.resultsStale = false;
    app.deletedFiles = 0;
    app.deleteFailures = 0;
    app.deletionFinished = false;
    app.deletionStopped = false;
    app.deleteUnprocessed = 0;
    app.hintVisible = true;
    app.scanError.clear();
    app.page = 4;
    refresh_page();
    SetTimer(app.window,scanDisplayTimer,500,nullptr);
    const auto options = app.options;
    app.worker = std::thread([roots = std::move(roots), options] {
      try {
        app.results = dff::find_duplicates(roots, options, app.cancel, [](const dff::Progress& progress) {
            auto* copy = new dff::Progress(progress);
            if (!PostMessageW(app.window, WM_SCAN_PROGRESS, 0, reinterpret_cast<LPARAM>(copy))) delete copy;
        }, &app.scanControl);
      } catch (const std::exception& error) { app.scanError = error.what(); }
        catch (...) { app.scanError = "Unknown scan error"; }
        PostMessageW(app.window, WM_SCAN_DONE, 0, 0);
    });
}

void on_scan_done() {
    KillTimer(app.window,scanDisplayTimer);app.scanControl.resume();app.scanPaused=false;
    if (app.worker.joinable()) app.worker.join();
    app.working = false;
    if (app.status) SendMessageW(app.status, SB_SETTEXTW, 0,
        reinterpret_cast<LPARAM>(tr(L"Ready", L"Готово")));
    if (app.closeWhenDone) { DestroyWindow(app.window); return; }
    if (!app.scanError.empty()) {
        app.page = 3; refresh_page();
        notify(L"Search failed. Check that the selected locations are available and try fewer worker threads.",
               L"Ошибка поиска. Проверьте доступность выбранных папок и попробуйте уменьшить число потоков.", MB_ICONERROR);
        return;
    }
    if (app.results.cancelled) {
        app.page = 3;
        refresh_page();
        notify(L"Search cancelled.", L"Поиск остановлен.");
        return;
    }
    rebuild_rows();
    app.page = 5;
    sort_results();
    const auto [count, bytes] = duplicate_totals();
    const auto status = app.results.groups.empty() ? std::wstring(tr(L"Ready", L"Готово")) : format_size(bytes) + tr(L" in ", L" в ") + format_count(count) + tr(L" duplicates", L" дубликатах");
    SendMessageW(app.status, SB_SETTEXTW, 0, reinterpret_cast<LPARAM>(status.c_str()));
    refresh_page();

    if (app.results.unreadable) {
        const auto detail = std::to_wstring(app.results.unreadable) +
            tr(L" files or directories could not be read.", L" файлов или папок не удалось прочитать.");
        MessageBoxW(app.window, detail.c_str(), L"Dublicate File Finder", MB_OK | MB_ICONWARNING);
    }
}

void select_results(int mode) {
    if (app.page != 5 || !app.resultsView) return;
    std::vector<bool> seen(app.results.groups.size(),false);
    for (std::size_t i = 0; i < app.rows.size(); ++i) {
        const auto row = app.rows[i];
        switch (mode) {
        case IDM_RESULTS_SELECT_EACH:
            // Keep the first displayed file in each group, regardless of sort.
            app.checked[i] = seen[row.group];seen[row.group]=true;break;
        case IDM_RESULTS_SELECT_ALL: app.checked[i] = true; break;
        case IDM_RESULTS_SELECT_NONE: app.checked[i] = false; break;
        case IDM_RESULTS_SELECT_INVERT: app.checked[i] = !app.checked[i]; break;
        }
    }
    ListView_RedrawItems(app.resultsView, 0, static_cast<int>(app.rows.size())-1);
}

// Keep the dialog templates' geometry while applying the same visible font
// as the main window. The template font remains only the DLU sizing basis.
void apply_dialog_font(HWND dialog) {
    EnumChildWindows(dialog,[](HWND child,LPARAM font)->BOOL {
        SendMessageW(child,WM_SETFONT,static_cast<WPARAM>(font),TRUE);return TRUE;
    },reinterpret_cast<LPARAM>(app.font));
}

#include "deletion_dialogs.h"

void delete_selected() {
    if (app.working || app.deleting || app.page != 5 || app.resultsStale) return;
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
    const std::wstring question = app.recycle
        ? tr(L"You are about to move ", L"Вы собираетесь удалить в корзину ")+std::to_wstring(selected.size())+tr(L" files to the Recycle Bin. Continue?",L" файлов. Продолжить?")
        : tr(L"You are about to permanently delete ",L"Вы собираетесь удалить безвозвратно ")+std::to_wstring(selected.size())+tr(L" files. You will not be able to recover them later. Continue?",L" файлов. Вы не сможете восстановить их в дальнейшем. Продолжить?");
    if(DialogBoxParamW(app.instance,MAKEINTRESOURCEW(IDD_DELETE_CONFIRM),app.window,delete_message_proc,reinterpret_cast<LPARAM>(question.c_str()))!=IDOK) return;
    DeletionTask task;task.recycle=app.recycle;
    std::vector<const dff::File*> keepers(app.results.groups.size(),nullptr);
    for(std::size_t i=0;i<app.rows.size();++i) if(!app.checked[i]) {
        const auto row=app.rows[i];if(!keepers[row.group]) keepers[row.group]=&app.results.groups[row.group].files[row.file];
    }
    for(std::size_t i=0;i<app.rows.size();++i) if(app.checked[i]) {
        const auto row=app.rows[i];task.items.push_back({&app.results.groups[row.group].files[row.file],keepers[row.group]});
    }
    for(std::size_t group=0;group<perGroup.size();++group) if(perGroup[group])
        for(const auto& file:app.results.groups[group].files) task.validate.push_back(&file);
    app.resultsStale=true;app.deleting=true;app.activeDeletion=&task;
    const auto result=DialogBoxParamW(app.instance,MAKEINTRESOURCEW(IDD_DELETE_PROGRESS),app.window,delete_progress_proc,reinterpret_cast<LPARAM>(&task));
    if(task.worker.joinable()) task.worker.join();
    app.activeDeletion=nullptr;app.deleting=false;
    if(app.closeWhenDone) { DestroyWindow(app.window);return; }
    if(result==-1) { app.resultsStale=false;notify(L"Could not open deletion progress.",L"Не удалось открыть окно удаления.",MB_ICONERROR);return; }
    if(task.stopped && task.completed.load()==0 && !task.validationFailed && !task.startFailed) {
        app.resultsStale=false;app.deletionStopped=true;app.deleteUnprocessed=task.items.size();
        return; // No delete was attempted: keep the same list, checkmarks and viewport.
    }
    app.deletedFiles+=task.removed.load();app.deleteFailures=task.failed.load();
    app.deletionStopped=task.stopped;app.deleteUnprocessed=task.items.size()-task.completed.load();
    app.deletionFinished = true;
    // Keep the search statistics, but discard every actionable list row. No
    // stale file can be opened or selected after a completed deletion attempt.
    app.rows.clear();
    app.checked.clear();
    refresh_page();
    const auto status = tr(L"Files deleted: ", L"Удалено файлов: ") + format_count(app.deletedFiles) +
        tr(L"; failed: ", L"; не удалось: ") + format_count(app.deleteFailures);
    SendMessageW(app.status, SB_SETTEXTW, 0, reinterpret_cast<LPARAM>(status.c_str()));
    std::wstring report=tr(L"Duplicate deletion ",L"Удаление дубликатов ")+
        std::wstring(task.stopped?tr(L"stopped.",L"остановлено."):tr(L"completed.",L"завершено."));
    report+=tr(L" Deleted ",L" Было удалено ")+std::to_wstring(task.removed.load())+tr(L" files out of ",L" файлов из ")+std::to_wstring(task.items.size())+tr(L" selected. ",L" выбранных. ");
    if(task.removed.load()) report+=task.recycle?tr(L"Files were moved to the Recycle Bin.",L"Файлы перемещены в корзину."):tr(L"Files were permanently deleted and cannot be recovered.",L"Файлы удалены безвозвратно, вы не сможете восстановить их.");
    else report+=tr(L"No files were deleted.",L"Файлы не удалены.");
    if(app.deleteFailures) report+=tr(L" Could not delete: ",L" Не удалось удалить: ")+std::to_wstring(app.deleteFailures)+L".";
    if(app.deleteUnprocessed) report+=tr(L" Not processed: ",L" Не обработано: ")+std::to_wstring(app.deleteUnprocessed)+L".";
    if(task.validationFailed) report+=tr(L" A file changed after the search. Search again before deleting.",L" После поиска файл изменился. Выполните поиск заново.");
    if(task.startFailed) report+=tr(L" The deletion operation could not be completed.",L" Не удалось завершить операцию удаления.");
    DialogBoxParamW(app.instance,MAKEINTRESOURCEW(IDD_DELETE_COMPLETE),app.window,delete_message_proc,reinterpret_cast<LPARAM>(report.c_str()));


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
    const auto& path = app.results.groups[row.group].files[row.file].path;
    if (doubleClick) ShellExecuteW(app.window, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    else if ((hit.flags & LVHT_ONITEMSTATEICON) && static_cast<std::size_t>(index) < app.checked.size()) {
        app.checked[index] = !app.checked[index];
        ListView_RedrawItems(app.resultsView, index, index);
    }
}

INT_PTR CALLBACK settings_proc(HWND dialog, UINT message, WPARAM w, LPARAM) {
    switch (message) {
    case WM_INITDIALOG: {
        apply_dialog_font(dialog);center_dialog(dialog);
        SetWindowTextW(dialog, tr(L"Program Settings", L"Настройки программы"));
        SetDlgItemTextW(dialog, IDC_SETTINGS_GENERAL, tr(L"General", L"Общие"));
        SetDlgItemTextW(dialog, IDC_SETTINGS_LANGUAGE_TEXT, tr(L"Language:", L"Язык интерфейса:"));
        SetDlgItemTextW(dialog, IDC_SETTINGS_WORKERS_TEXT, tr(L"Worker threads (1-128):", L"Рабочие потоки (1–128):"));
        SetDlgItemTextW(dialog, IDC_SETTINGS_NOTE,
            tr(L"Threads are used for folder traversal, hashing, and byte comparison.",
               L"Потоки используются для обхода папок, хеширования и побайтового сравнения."));
        SetDlgItemTextW(dialog,IDC_SHOW_HIDDEN,tr(L"Show hidden folders",L"Показывать скрытые папки"));
        CheckDlgButton(dialog,IDC_SHOW_HIDDEN,app.showHiddenFolders?BST_CHECKED:BST_UNCHECKED);
        SetDlgItemTextW(dialog, IDCANCEL, tr(L"Cancel", L"Отмена"));
        HWND language = GetDlgItem(dialog, IDC_LANGUAGE);
        for(const auto* name:{L"English",L"Русский",L"Deutsch"}) SendMessageW(language,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name));
        SendMessageW(language,CB_SETCURSEL,static_cast<WPARAM>(app.language),0);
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
            app.showHiddenFolders=IsDlgButtonChecked(dialog,IDC_SHOW_HIDDEN)==BST_CHECKED;
            app.options.workers = value;
            app.language=static_cast<Language>(std::clamp<LRESULT>(SendMessageW(GetDlgItem(dialog,IDC_LANGUAGE),CB_GETCURSEL,0,0),0,2));
            save_settings();
            EndDialog(dialog, IDOK);
            return TRUE;
        }
        if (LOWORD(w) == IDCANCEL) { EndDialog(dialog, IDCANCEL); return TRUE; }
        break;
    }
    return FALSE;
}

INT_PTR CALLBACK about_proc(HWND dialog, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_INITDIALOG) {
        apply_dialog_font(dialog);center_dialog(dialog);
        SetWindowTextW(dialog, tr(L"About", L"О программе"));
        SetDlgItemTextW(dialog, IDC_ABOUT_AUTHOR, tr(L"Author: matedwq", L"Автор: matedwq"));
        SetDlgItemTextW(dialog, IDC_ABOUT_DESCRIPTION, tr(L"License: MIT (project code)", L"Лицензия: MIT (код проекта)"));
        SetDlgItemTextW(dialog, IDC_ABOUT_NOTICE, tr(L"Third-party resources and text are excluded from MIT.", L"Сторонние ресурсы и тексты не подпадают под MIT."));
        SendDlgItemMessageW(dialog, IDC_ABOUT_INFO, WM_SETFONT, reinterpret_cast<WPARAM>(app.titleFont), TRUE);
        SetDlgItemTextW(dialog, IDC_ABOUT_LICENSE, dff_mit_license);
        SetFocus(GetDlgItem(dialog, IDOK));
        SendDlgItemMessageW(dialog, IDC_ABOUT_LICENSE, EM_SETSEL, 0, 0);
        SendDlgItemMessageW(dialog, IDC_ABOUT_LICENSE, EM_SCROLLCARET, 0, 0);
        return FALSE;
    }
    if (message == WM_PAINT) {
        PAINTSTRUCT paint{}; HDC dc = BeginPaint(dialog, &paint);
        paint_dialog_background(dialog, dc); EndPaint(dialog, &paint); return TRUE;
    }
    if (message == WM_CTLCOLORSTATIC) {
        auto dc = reinterpret_cast<HDC>(w);
        SetBkColor(dc, RGB(255,255,255));
        if (reinterpret_cast<HWND>(l) == GetDlgItem(dialog, IDC_ABOUT_INFO)) SetTextColor(dc, blue);
        return reinterpret_cast<INT_PTR>(app.background);
    }
    if (message == WM_COMMAND && (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL)) {
        EndDialog(dialog, LOWORD(w)); return TRUE;
    }
    if (message == WM_CLOSE) { EndDialog(dialog, IDCANCEL); return TRUE; }
    return FALSE;
}

void show_results_menu(POINT pt) {
    HMENU popup = CreatePopupMenu();
    AppendMenuW(popup, MF_STRING, IDM_RESULTS_SELECT_EACH,
                tr(L"Select Duplicates in Each Group", L"Выбрать все дубликаты в каждой группе"));
    AppendMenuW(popup, MF_STRING, IDM_RESULTS_SELECT_ALL, tr(L"Select All", L"Выбрать всё"));
    AppendMenuW(popup, MF_STRING, IDM_RESULTS_SELECT_NONE, tr(L"Deselect All", L"Отменить выбор"));
    AppendMenuW(popup, MF_STRING, IDM_RESULTS_SELECT_INVERT, tr(L"Invert Selection", L"Инвертировать выбор"));
    AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(popup, MF_STRING, IDM_RESULTS_OPEN, tr(L"Open", L"Открыть"));
    AppendMenuW(popup, MF_STRING, IDM_RESULTS_FOLDER, tr(L"Explore Folder", L"Просмотреть папку..."));
    AppendMenuW(popup, MF_STRING, IDM_RESULTS_PROPERTIES, tr(L"Properties", L"Свойства"));
    SetForegroundWindow(app.window);
    TrackPopupMenu(popup, TPM_RIGHTBUTTON, pt.x, pt.y, 0, app.window, nullptr);
    DestroyMenu(popup);
}

void result_action(int action) {
    if (!app.resultsView) return;
    const int index = ListView_GetNextItem(app.resultsView, -1, LVNI_SELECTED);
    if (index < 0 || static_cast<std::size_t>(index) >= app.rows.size()) return;
    const auto row = app.rows[index];
    const auto& path = app.results.groups[row.group].files[row.file].path;
    if (action == IDM_RESULTS_FOLDER) {
        const auto args = L"/select,\"" + path.wstring() + L"\"";
        ShellExecuteW(app.window, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
    } else if (action == IDM_RESULTS_PROPERTIES) {
        SHELLEXECUTEINFOW info{sizeof(info)};
        info.fMask = SEE_MASK_INVOKEIDLIST;
        info.hwnd = app.window; info.lpVerb = L"properties";
        info.lpFile = path.c_str(); info.nShow = SW_SHOWNORMAL;
        ShellExecuteExW(&info);
    } else ShellExecuteW(app.window, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

int file_icon(const dff::File& file) {
    const auto extension = file.path.extension().wstring();
    auto [icon, inserted] = app.fileIcons.try_emplace(extension, 0);
    if (inserted) {
        SHFILEINFOW shell{};
        if (SHGetFileInfoW(extension.c_str(), FILE_ATTRIBUTE_NORMAL, &shell, sizeof(shell),
                SHGFI_SYSICONINDEX | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES)) icon->second = shell.iIcon;
    }
    return icon->second;
}

std::wstring result_text(const dff::File& file, int column) {
    if (column == 0) return file.path.filename().wstring();
    if (column == 1) return file.path.parent_path().wstring();
    if (column == 2) return format_size(file.size);
    if (column == 3) {
        FILETIME stamp{static_cast<DWORD>(file.modified), static_cast<DWORD>(static_cast<std::uint64_t>(file.modified)>>32)};
        FILETIME local{}; SYSTEMTIME time{};
        if (FileTimeToLocalFileTime(&stamp, &local) && FileTimeToSystemTime(&local, &time)) {
            wchar_t date[40]{};
            swprintf_s(date, L"%02u.%02u.%04u %02u:%02u:%02u", time.wDay, time.wMonth,
                time.wYear, time.wHour, time.wMinute, time.wSecond);
            return date;
        }
    }
    return {};
}

void fill_virtual_row(NMLVDISPINFOW* info) {
    if (info->item.iItem < 0 || static_cast<std::size_t>(info->item.iItem) >= app.rows.size()) return;
    const Row row = app.rows[info->item.iItem];
    const auto& file = app.results.groups[row.group].files[row.file];
    if (info->item.mask & LVIF_IMAGE) info->item.iImage = file_icon(file);
    if (info->item.mask & LVIF_STATE) {
        info->item.stateMask = LVIS_STATEIMAGEMASK;
        info->item.state = INDEXTOSTATEIMAGEMASK(app.checked[info->item.iItem] ? 2 : 1);
    }
    if (info->item.mask & LVIF_TEXT) {
        static thread_local std::wstring buffer;
        buffer = result_text(file, info->item.iSubItem);
        info->item.pszText = buffer.data();
    }
}

void draw_result_row(DRAWITEMSTRUCT* item) {
    if (item->itemID == static_cast<UINT>(-1) || item->itemID >= app.rows.size()) return;
    const auto index = static_cast<std::size_t>(item->itemID);
    const auto row = app.rows[index];
    const auto& file = app.results.groups[row.group].files[row.file];
    const HDC dc = item->hDC;
    const int saved = SaveDC(dc);
    const bool selected = (item->itemState & ODS_SELECTED) != 0;
    const bool active = GetFocus() == app.resultsView;
    const COLORREF background = selected ? GetSysColor(active ? COLOR_HIGHLIGHT : COLOR_3DFACE)
        : row.tinted ? RGB(255,232,214) : RGB(255,255,255);
    HBRUSH brush = CreateSolidBrush(background); FillRect(dc, &item->rcItem, brush); DeleteObject(brush);
    SelectObject(dc, app.font); SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, selected && active ? GetSysColor(COLOR_HIGHLIGHTTEXT) : GetSysColor(COLOR_WINDOWTEXT));
    const auto header = ListView_GetHeader(app.resultsView);
    for (int column = 0; column < Header_GetItemCount(header); ++column) {
        RECT bounds{};
        if (!Header_GetItemRect(header, column, &bounds)) continue;
        MapWindowPoints(header, app.resultsView, reinterpret_cast<POINT*>(&bounds), 2);
        bounds.top = item->rcItem.top; bounds.bottom = item->rcItem.bottom;
        RECT clip{};
        if (!IntersectRect(&clip, &bounds, &item->rcItem)) continue;
        const int columnDc = SaveDC(dc); IntersectClipRect(dc, clip.left, clip.top, clip.right, clip.bottom);
        if (column == 0) {
            const int checkSize = std::min<int>(13, bounds.bottom-bounds.top-2);
            RECT check{bounds.left+3, bounds.top+(bounds.bottom-bounds.top-checkSize)/2,
                       bounds.left+3+checkSize, bounds.top+(bounds.bottom-bounds.top-checkSize)/2+checkSize};
            DrawFrameControl(dc, &check, DFC_BUTTON, DFCS_BUTTONCHECK | (app.checked[index] ? DFCS_CHECKED : 0));
            const int iconX = check.right+3;
            const int iconSize = GetSystemMetrics(SM_CYSMICON);
            if (auto icons = ListView_GetImageList(app.resultsView, LVSIL_SMALL))
                ImageList_Draw(icons, file_icon(file), dc, iconX, bounds.top+(bounds.bottom-bounds.top-iconSize)/2, ILD_TRANSPARENT);
            bounds.left = iconX + GetSystemMetrics(SM_CXSMICON)+3;
        } else bounds.left += 6;
        bounds.right -= 5;
        const auto text = result_text(file, column);
        DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &bounds,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        RestoreDC(dc, columnDc);
    }
    if (selected && active && (item->itemState & ODS_FOCUS)) DrawFocusRect(dc, &item->rcItem);
    RestoreDC(dc, saved);
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM w, LPARAM l) {
    switch (message) {
    case WM_CREATE:
        app.window = window;
        app.font = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FF_DONTCARE, L"Segoe UI");
        app.boldFont = CreateFontW(-12, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FF_DONTCARE, L"Segoe UI");
        app.titleFont = CreateFontW(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                   OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FF_DONTCARE, L"Segoe UI");
        app.referenceFont=CreateFontW(-11,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,FF_DONTCARE,L"Tahoma");
        app.referenceBoldFont=CreateFontW(-11,0,0,0,FW_BOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,FF_DONTCARE,L"Tahoma");
        app.background = CreateSolidBrush(RGB(255, 255, 255));
        create_tree();
        app.status = CreateWindowExW(0, STATUSCLASSNAMEW, L"",
            WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, window,
            reinterpret_cast<HMENU>(IDC_GLOBAL_STATUS), app.instance, nullptr);
        SendMessageW(app.status, WM_SETFONT, reinterpret_cast<WPARAM>(app.font), TRUE);
        SendMessageW(app.status, SB_SETTEXTW, 0, reinterpret_cast<LPARAM>(tr(L"Ready", L"Готово")));
        make_menu(); layout();
        return 0;
    case WM_SIZE:
        if (app.tree && w != SIZE_MINIMIZED && !app.redrawDepth) { sync_page(); layout(); }
        return 0;
    case WM_GETMINMAXINFO: {
        auto* dimensions = reinterpret_cast<MINMAXINFO*>(l);
        dimensions->ptMinTrackSize = {820, 579};
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT paint{}; HDC dc = BeginPaint(window, &paint);
        RECT client{}; GetClientRect(window, &client);
        const int divider = left_pane_width();
        RECT body{divider, 0, client.right, client.bottom-22}; FillRect(dc, &body, app.background);
        if (app.page == 5 && (app.results.groups.empty() || app.deletionFinished)) draw_resource(dc, IDR_PAGE_WATERMARK, client.right-571, client.bottom-22-397);
        gradient(dc, {divider+3, 0, client.right, 30}, RGB(245,249,253), RGB(207,222,239));
        if (app.page < 4 || (app.page==5 && !app.results.groups.empty() && !app.deletionFinished)) {
            RECT footer{divider+3, client.bottom-71, client.right, client.bottom-22}; FillRect(dc, &footer, GetSysColorBrush(COLOR_3DFACE));
            RECT line{divider+3, client.bottom-72, client.right, client.bottom-71}; FillRect(dc, &line, GetSysColorBrush(COLOR_3DSHADOW));
        }
        RECT splitter{divider, 0, divider+3, client.bottom-22}; FillRect(dc, &splitter, GetSysColorBrush(COLOR_3DFACE));
        DrawEdge(dc, &splitter, EDGE_ETCHED, BF_LEFT | BF_RIGHT);
        EndPaint(window, &paint); return 0;
    }
    case WM_MEASUREITEM:
        if (w == IDC_RESULTS) {
            auto* item = reinterpret_cast<MEASUREITEMSTRUCT*>(l);
            HDC dc = GetDC(window); auto old = SelectObject(dc, app.font);
            TEXTMETRICW metrics{}; GetTextMetricsW(dc, &metrics);
            item->itemHeight = std::max<int>(GetSystemMetrics(SM_CYSMICON), metrics.tmHeight) + 2;
            SelectObject(dc, old); ReleaseDC(window, dc); return TRUE;
        }
        break;
    case WM_DRAWITEM:
        if (w == IDC_RESULTS) draw_result_row(reinterpret_cast<DRAWITEMSTRUCT*>(l));
        else draw_classic_control(reinterpret_cast<DRAWITEMSTRUCT*>(l));
        return TRUE;
    case WM_CTLCOLOREDIT:
        break;
    case WM_LBUTTONDOWN:
        if (GET_X_LPARAM(l) >= left_pane_width()-2 && GET_X_LPARAM(l) <= left_pane_width()+4) {
            app.draggingSplitter = true; SetCapture(window); return 0;
        }
        break;
    case WM_MOUSEMOVE:
        if (app.draggingSplitter) {
            app.paneWidth = GET_X_LPARAM(l); sync_page(); layout(); InvalidateRect(window, nullptr, TRUE); return 0;
        }
        break;
    case WM_LBUTTONUP:
        if (app.draggingSplitter) { app.draggingSplitter = false; ReleaseCapture(); return 0; }
        break;
    case WM_CTLCOLORSTATIC:
        SetBkColor(reinterpret_cast<HDC>(w), RGB(255,255,255));
        if (reinterpret_cast<HWND>(l) == GetDlgItem(window, IDC_PAGE_TITLE))
            SetTextColor(reinterpret_cast<HDC>(w), blue);
        return reinterpret_cast<LRESULT>(app.background);
    case WM_CONTEXTMENU: {
        POINT point{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
        if(reinterpret_cast<HWND>(w)==app.tree) {
            if(point.x==-1 && point.y==-1) {point={20,20};ClientToScreen(app.tree,&point);}
            show_tree_menu(point);return 0;
        }
        break;
    }
    case WM_KEYDOWN:
        if(w==VK_F5) { refresh_tree();return 0; }
        break;
    case WM_NOTIFY: {
        auto* hdr = reinterpret_cast<NMHDR*>(l);
        if (hdr->code == BCN_DROPDOWN) {
            if (hdr->idFrom == IDC_SELECT_EACH) selection_popup(hdr->hwndFrom);
            if (hdr->idFrom == IDC_DELETE) delete_popup(hdr->hwndFrom);
            return 0;
        }
        if (hdr->idFrom == IDC_TREE) {
            if(hdr->code==TVN_SELCHANGEDW) app.treeCheckboxAction=false;
            if(hdr->code==NM_RCLICK) {POINT point{};GetCursorPos(&point);show_tree_menu(point);return TRUE;}
            if(hdr->code==TVN_KEYDOWN && reinterpret_cast<NMTVKEYDOWN*>(l)->wVKey==VK_F5) {PostMessageW(window,WM_COMMAND,IDM_TREE_REFRESH,0);return TRUE;}
            if (hdr->code == NM_CUSTOMDRAW) {
                auto* draw = reinterpret_cast<NMTVCUSTOMDRAW*>(l);
                if (draw->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYPOSTPAINT;
                if (draw->nmcd.dwDrawStage == CDDS_POSTPAINT) draw_tree_watermark(draw->nmcd.hdc);
                return CDRF_DODEFAULT;
            }
            if (hdr->code == TVN_ITEMEXPANDINGW) {
                auto* event = reinterpret_cast<NMTREEVIEWW*>(l);
                if (event->action == TVE_EXPAND) load_children(event->itemNew.hItem);
            } else if (hdr->code == TVN_ITEMEXPANDEDW) {
                // Expansion moves native rows using cached pixels. Repaint after
                // layout completes so lower drives and the watermark stay correct.
                RedrawWindow(app.tree, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE);
            } else if (hdr->code == TVN_DELETEITEMW) {
                auto* event = reinterpret_cast<NMTREEVIEWW*>(l);
                delete reinterpret_cast<TreeNode*>(event->itemOld.lParam);
            }
        } else if (hdr->idFrom == IDC_RESULTS) {
            if (hdr->code == LVN_COLUMNCLICK) {
                const int column = reinterpret_cast<NMLISTVIEW*>(l)->iSubItem;
                app.sortDescending = app.sortColumn == column ? !app.sortDescending : column >= 2;
                app.sortColumn = column; sort_results(); return 0;
            }
            if (hdr->code == LVN_GETDISPINFOW) fill_virtual_row(reinterpret_cast<NMLVDISPINFOW*>(l));
            else if (hdr->code == NM_CLICK) results_click(false);
            else if (hdr->code == NM_DBLCLK) results_click(true);
            else if (hdr->code == LVN_KEYDOWN && reinterpret_cast<NMLVKEYDOWN*>(l)->wVKey == VK_SPACE) {
                const int index = ListView_GetNextItem(app.resultsView, -1, LVNI_FOCUSED);
                if (index >= 0 && static_cast<std::size_t>(index) < app.checked.size()) {
                    app.checked[index] = !app.checked[index];
                    ListView_RedrawItems(app.resultsView, index, index);
                }
            }
            else if (hdr->code == NM_RCLICK) {
                POINT point{}; GetCursorPos(&point); show_results_menu(point);
            }
        }
        return 0;
    }
    case WM_COMMAND: {
        const int id = LOWORD(w);
        if (app.deleting && id != IDM_EXIT) return 0;
        switch (id) {
        case IDM_TREE_SELECT_ALL: case IDM_TREE_SELECT_NONE: case IDM_TREE_SELECT_INVERT:
            tree_selection(id);return 0;
        case IDM_TREE_REFRESH: refresh_tree();return 0;
        case IDM_EXIT: SendMessageW(window, WM_CLOSE, 0, 0); return 0;
        case IDM_SETTINGS:
            if (app.working) { notify(L"Wait for the scan to complete or stop it first.", L"Дождитесь завершения сканирования или остановите его."); return 0; }
            {
                const bool hidden=app.showHiddenFolders;
                if(DialogBoxParamW(app.instance,MAKEINTRESOURCEW(IDD_SETTINGS),window,settings_proc,0)==IDOK) {
                    sync_page();
                    if(hidden!=app.showHiddenFolders) refresh_tree(true);else refresh_page();
                }
            }
            return 0;
        case IDM_ABOUT:
            DialogBoxParamW(app.instance, MAKEINTRESOURCEW(IDD_ABOUT), window, about_proc, 0);
            return 0;
        case IDC_BACK:
            if (app.page > 0 && app.page < 4) { sync_page(); --app.page; draw_page(); }
            return 0;
        case IDC_NEXT:
            if (app.page == 5) restart_search();
            else if (app.page < 3) { sync_page(); ++app.page; draw_page(); }
            else if (app.page == 3) { sync_page(); begin_scan(); }
            return 0;
        case IDC_SEARCH:
            if (app.page == 5) { restart_search(); return 0; }
            if (app.page < 4) { sync_page(); begin_scan(); }
            return 0;
        case IDC_SCAN_PAUSE:
            if(HIWORD(w)==BN_CLICKED) toggle_scan_pause();
            return 0;
        case IDC_STOP:
            if(HIWORD(w)!=BN_CLICKED) return 0;
            if (app.working) stop_scan();
            else SendMessageW(window, WM_CLOSE, 0, 0);
            return 0;
        case IDC_SELECT_EACH: select_results(IDM_RESULTS_SELECT_EACH); return 0;
        case IDM_RESULTS_SELECT_EACH: case IDM_RESULTS_SELECT_ALL:
        case IDM_RESULTS_SELECT_NONE: case IDM_RESULTS_SELECT_INVERT:
            select_results(id); return 0;
        case IDC_DELETE: delete_selected(); return 0;
        case IDM_DELETE_RECYCLE: case IDM_DELETE_PERMANENT:
            app.recycle = id == IDM_DELETE_RECYCLE; delete_selected(); return 0;
        case IDC_CLOSE_HINT:
            app.hintVisible = false; draw_page(); return 0;
        case IDC_SEARCH_AGAIN:
            if(HIWORD(w)==BN_CLICKED) restart_search();
            return 0;
        case IDM_SORT_NAME: case IDM_SORT_PATH: case IDM_SORT_SIZE: case IDM_SORT_DATE:
            app.sortColumn = id-IDM_SORT_NAME; sort_results(); return 0;
        case IDM_SORT_ASCENDING: case IDM_SORT_DESCENDING:
            app.sortDescending = id == IDM_SORT_DESCENDING; sort_results(); return 0;
        case IDM_RESULTS_OPEN: case IDM_RESULTS_FOLDER: case IDM_RESULTS_PROPERTIES:
            result_action(id); return 0;
        case IDC_ALL_TYPES: case IDC_SOME_TYPES:
            if (HIWORD(w) != BN_CLICKED) return 0;
            sync_page(); app.options.fileTypeFilter = id == IDC_SOME_TYPES; draw_page(); return 0;
        case IDC_IGNORE_MIN: case IDC_IGNORE_MAX:
            if (HIWORD(w) != BN_CLICKED) return 0;
            sync_page(); draw_page(); return 0;
        default:
            if (id >= IDC_TYPE_IMAGES && id <= IDC_TYPE_APPS && HIWORD(w) == BN_CLICKED) sync_page();
            if (id == IDC_IGNORE_NAMES || id == IDC_IGNORE_DATES || id == IDC_DELETE_RECYCLE || id == IDC_DELETE_PERMANENT) sync_page();
            return 0;
        }
    }
    case WM_SCAN_PROGRESS: {
        std::unique_ptr<dff::Progress> progress(reinterpret_cast<dff::Progress*>(l));
        if (progress && app.working) app.progress=*progress;
        return 0;
    }
    case WM_TIMER:
        if(w==scanDisplayTimer && app.working) {display_progress(app.progress);return 0;}
        break;
    case WM_SCAN_DONE: on_scan_done(); return 0;
    case WM_CLOSE:
        if (app.deleting && app.activeDeletion) {
            app.closeWhenDone = true; app.activeDeletion->cancel = true; return 0;
        }
        if (app.working) {
            app.closeWhenDone = true;
            stop_scan();
            return 0;
        }
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        app.cancel=true;app.scanControl.resume();KillTimer(window,scanDisplayTimer);
        if (app.worker.joinable()) app.worker.join();
        if(app.tree) {
            const auto checks=TreeView_SetImageList(app.tree,nullptr,TVSIL_STATE);
            if(checks) ImageList_Destroy(checks);
        }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}

void release_application_resources() {
    // WM_DESTROY precedes destruction of all child controls on Windows. Keep
    // fonts and cached images alive until DestroyWindow has fully returned;
    // a child can still paint and recreate cache entries during teardown.
    for (const auto bitmap : app.pageIcons) DeleteObject(bitmap);
    app.pageIcons.clear();
    if (app.titleFont) DeleteObject(std::exchange(app.titleFont, nullptr));
    if (app.boldFont) DeleteObject(std::exchange(app.boldFont, nullptr));
    if(app.referenceFont) DeleteObject(std::exchange(app.referenceFont,nullptr));
    if(app.referenceBoldFont) DeleteObject(std::exchange(app.referenceBoldFont,nullptr));
    if (app.font) DeleteObject(std::exchange(app.font, nullptr));
    if (app.background) DeleteObject(std::exchange(app.background, nullptr));
    for (auto& [id, asset] : app.images) {
        asset.bitmap.reset();
        if (asset.stream) { asset.stream->Release(); asset.stream = nullptr; }
    }
    app.images.clear();
}

} // namespace

HWND create_application_window(HINSTANCE instance, bool readSettings = true) {
    app.instance = instance;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return nullptr;
    Gdiplus::GdiplusStartupInput gdiplusInput;
    Gdiplus::GdiplusStartup(&app.gdiplusToken, &gdiplusInput, nullptr);
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_TREEVIEW_CLASSES | ICC_LISTVIEW_CLASSES |
        ICC_PROGRESS_CLASS | ICC_UPDOWN_CLASS | ICC_STANDARD_CLASSES | ICC_BAR_CLASSES};
    InitCommonControlsEx(&controls);
    if (readSettings) load_settings();
    WNDCLASSEXW klass{sizeof(klass)};
    klass.style = CS_HREDRAW | CS_VREDRAW;
    klass.lpfnWndProc = window_proc;
    klass.hInstance = instance;
    klass.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_MAIN));
    klass.hIconSm = klass.hIcon;
    klass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    klass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);
    klass.lpszClassName = className;
    if (!RegisterClassExW(&klass)) return nullptr;
    HWND window = CreateWindowExW(0, className, L"Dublicate File Finder",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, 1100, 720,
        nullptr, nullptr, instance, nullptr);
    return window;
}

void show_application_window(HWND window) {
    ShowWindow(window,SW_SHOWMAXIMIZED);
    if(!IsZoomed(window)) ShowWindow(window,SW_MAXIMIZE);
    UpdateWindow(window);
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    HWND window = create_application_window(instance);
    if (!window) return 1;
    show_application_window(window);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if(message.message==WM_KEYDOWN && message.wParam==VK_F5 && (message.hwnd==window || IsChild(window,message.hwnd))) {refresh_tree();continue;}
        if (IsDialogMessageW(window, &message)) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    release_application_resources();
    Gdiplus::GdiplusShutdown(app.gdiplusToken);
    CoUninitialize();
    return static_cast<int>(message.wParam);
}
