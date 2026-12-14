// Exercise the actual production window procedures and native common controls.
// No fake renderer, shell drive remapping, or user's saved preferences are used.
#include <windows.h>
#include <string>
#include <vector>
namespace test_notifications {
inline bool automatic=false;
inline std::vector<std::wstring> messages;
int WINAPI show(HWND owner,LPCWSTR text,LPCWSTR title,UINT flags) {
    if(automatic) {messages.emplace_back(text);return IDOK;}
    return ::MessageBoxW(owner,text,title,flags);
}
}
// Record OS-owned informational notices in the scan test. All application
// dialogs, native controls and production window/worker handlers remain real.
#define MessageBoxW test_notifications::show
#define wWinMain dff_application_entry
#include "../src/win32/main.cpp"
#undef wWinMain
#undef MessageBoxW
#include <fstream>
#include <chrono>
#include <iostream>
#include <set>
#include <stdexcept>
#include <dbghelp.h>
#include <cstdio>
#include <functional>
#include "photo_fixtures.h"

namespace {
LONG WINAPI crash_report(EXCEPTION_POINTERS* exception) {
    const auto process = GetCurrentProcess();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);
    SymInitialize(process, nullptr, TRUE);
    std::fprintf(stderr, "Native exception %08lx at %p\n", exception->ExceptionRecord->ExceptionCode, exception->ExceptionRecord->ExceptionAddress);
    CONTEXT context = *exception->ContextRecord;
    STACKFRAME64 frame{};
#ifdef DFF_ARM64
    constexpr DWORD machine = IMAGE_FILE_MACHINE_ARM64;
    frame.AddrPC.Offset = context.Pc;
    frame.AddrStack.Offset = context.Sp;
    frame.AddrFrame.Offset = context.Fp;
#else
    constexpr DWORD machine = IMAGE_FILE_MACHINE_AMD64;
    frame.AddrPC.Offset = context.Rip;
    frame.AddrStack.Offset = context.Rsp;
    frame.AddrFrame.Offset = context.Rbp;
#endif
    frame.AddrPC.Mode = AddrModeFlat;
    frame.AddrStack.Mode = AddrModeFlat;
    frame.AddrFrame.Mode = AddrModeFlat;
    for (int i=0; i<24; ++i) {
        if (!StackWalk64(machine, process, GetCurrentThread(), &frame, &context, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr)) break;
        alignas(SYMBOL_INFO) char storage[sizeof(SYMBOL_INFO)+512]{};
        auto symbol = reinterpret_cast<SYMBOL_INFO*>(storage); symbol->SizeOfStruct = sizeof(SYMBOL_INFO); symbol->MaxNameLen = 511;
        DWORD64 offset{}; IMAGEHLP_LINE64 line{}; line.SizeOfStruct = sizeof(line); DWORD displacement{};
        if (SymFromAddr(process, frame.AddrPC.Offset, &offset, symbol)) std::fprintf(stderr, "  %s+%llu", symbol->Name, static_cast<unsigned long long>(offset));
        else std::fprintf(stderr, "  %llx", static_cast<unsigned long long>(frame.AddrPC.Offset));
        if (SymGetLineFromAddr64(process, frame.AddrPC.Offset, &displacement, &line)) std::fprintf(stderr, " (%s:%lu)", line.FileName, line.LineNumber);
        std::fprintf(stderr, "\n");
    }
    std::fflush(stderr); return EXCEPTION_EXECUTE_HANDLER;
}

void require_gui(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
void pump() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        if (message.message != WM_QUIT) { TranslateMessage(&message); DispatchMessageW(&message); }
    }
}
struct DialogAnswer {
    inline static DialogAnswer* current{};
    HWND owner{}; UINT_PTR timer{}; HHOOK hook{}; int response{};
    bool answered=false, unexpected=false, progressSeen=false, completionSeen=false;
    std::wstring question, report;
    std::function<void(HWND)> onProgress, onConfirm, onComplete;
    static std::wstring message_text(HWND dialog) {
        wchar_t text[4096]{};GetDlgItemTextW(dialog,IDC_DELETE_MESSAGE,text,4096);return text;
    }
    static LRESULT CALLBACK activate(int code,WPARAM w,LPARAM l) {
        if(code==HCBT_ACTIVATE && current && GetDlgItem(reinterpret_cast<HWND>(w),IDC_DELETE_BAR)) {
            current->progressSeen=true;
            try { if(current->onProgress) current->onProgress(reinterpret_cast<HWND>(w)); }
            catch(...) { current->unexpected=true;SendMessageW(reinterpret_cast<HWND>(w),WM_COMMAND,IDC_DELETE_STOP,0); }
        }
        return CallNextHookEx(nullptr,code,w,l);
    }
    static void CALLBACK respond(HWND owner, UINT, UINT_PTR timer, DWORD) {
        if (!current) return;
        const HWND dialog=GetLastActivePopup(owner);
        wchar_t klass[32]{}; GetClassNameW(dialog,klass,32);
        if (dialog==owner || std::wstring(klass)!=L"#32770") return;
        if(GetDlgItem(dialog,IDC_DELETE_BAR)) return;
        if(GetDlgItem(dialog,IDC_WORKERS)) {
            try { if(current->onComplete) current->onComplete(dialog); } catch(...) { current->unexpected=true; }
            KillTimer(owner,timer);PostMessageW(dialog,WM_COMMAND,IDCANCEL,0);return;
        }
        if(GetDlgItem(dialog,IDC_ABOUT_INFO)) {
            try { if(current->onComplete) current->onComplete(dialog); } catch(...) { current->unexpected=true; }
            KillTimer(owner,timer);PostMessageW(dialog,WM_COMMAND,IDOK,0);return;
        }
        const bool confirmation=GetDlgItem(dialog,IDC_DELETE_MESSAGE) && GetDlgItem(dialog,IDCANCEL);
        const bool complete=GetDlgItem(dialog,IDC_DELETE_MESSAGE) && !GetDlgItem(dialog,IDCANCEL);
        if(confirmation) {
            if(current->answered) return;
            current->question=message_text(dialog);current->answered=true;
            try { if(current->onConfirm) current->onConfirm(dialog); } catch(...) { current->unexpected=true; }
            PostMessageW(dialog,WM_COMMAND,current->response,0);
            if(current->response==IDCANCEL) KillTimer(owner,timer);
        } else {
            current->unexpected=current->unexpected || !complete;
            current->completionSeen=complete;current->report=message_text(dialog);
            try { if(current->onComplete) current->onComplete(dialog); } catch(...) { current->unexpected=true; }
            KillTimer(owner,timer);PostMessageW(dialog,WM_COMMAND,IDOK,0);
        }
    }
    DialogAnswer(HWND window,int answer):owner(window),response(answer) {
        current=this;timer=SetTimer(owner,0xdfd1,10,respond);
        require_gui(timer!=0,"Confirmation timer failed");
        hook=SetWindowsHookExW(WH_CBT,activate,nullptr,GetCurrentThreadId());
        require_gui(hook!=nullptr,"Dialog activation hook failed");
    }
    ~DialogAnswer() { KillTimer(owner,timer);UnhookWindowsHookEx(hook);current=nullptr; }
};
struct PopupProbe {
    inline static PopupProbe* current{};
    HWND owner{};UINT_PTR timer{};bool seen=false;
    static void CALLBACK dismiss(HWND owner,UINT,UINT_PTR timer,DWORD) {
        GUITHREADINFO info{sizeof(info)};
        if(current && GetGUIThreadInfo(GetCurrentThreadId(),&info) && (info.flags&GUI_INMENUMODE)) {
            current->seen=true;EndMenu();KillTimer(owner,timer);
        }
    }
    explicit PopupProbe(HWND window):owner(window) { current=this;timer=SetTimer(owner,0xdfd2,10,dismiss); }
    ~PopupProbe() { KillTimer(owner,timer);current=nullptr; }
};
struct Capture {
    int width{}, height{};
    HDC dc{}; HBITMAP bitmap{}; HGDIOBJ old{}; DWORD* pixels{};
    explicit Capture(HWND window) {
        RECT rect{}; GetClientRect(window, &rect); width = rect.right; height = rect.bottom;
        BITMAPINFO info{}; info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = width; info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32; info.bmiHeader.biCompression = BI_RGB;
        dc = CreateCompatibleDC(nullptr);
        bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, reinterpret_cast<void**>(&pixels), nullptr, 0);
        require_gui(dc && bitmap, "DIB allocation failed"); old = SelectObject(dc, bitmap);
        std::fill_n(pixels, width*height, 0x00ff00ff);
        wchar_t klass[32]{};GetClassNameW(window,klass,32);
        if(std::wstring(klass)==L"#32770" || std::wstring(klass)==className) {
            // Dialogs and our custom main window do not implement WM_PRINT.
            // Capture their actual displayed client, including native children.
            ShowWindow(window,SW_SHOWNOACTIVATE);
            RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_UPDATENOW|RDW_ALLCHILDREN);
            HDC source=GetDC(window);BitBlt(dc,0,0,width,height,source,0,0,SRCCOPY);ReleaseDC(window,source);
        } else {
            RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW);
            SendMessageW(window, WM_PRINT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT | PRF_ERASEBKGND | PRF_CHILDREN);
        }
        GdiFlush();
    }
    ~Capture() { SelectObject(dc, old); DeleteObject(bitmap); DeleteDC(dc); }
    COLORREF pixel(int x, int y) const {
        require_gui(x >= 0 && x < width && y >= 0 && y < height, "Sample outside control");
        auto v = pixels[y*width+x]; return RGB((v>>16)&255, (v>>8)&255, v&255);
    }
    void save(const std::filesystem::path& path) const {
        BITMAPFILEHEADER file{}; file.bfType = 0x4d42; file.bfOffBits = sizeof(file)+sizeof(BITMAPINFOHEADER);
        file.bfSize = file.bfOffBits + width*height*4;
        BITMAPINFOHEADER info{}; info.biSize = sizeof(info); info.biWidth = width; info.biHeight = -height;
        info.biPlanes = 1; info.biBitCount = 32; info.biCompression = BI_RGB;
        std::ofstream out(path, std::ios::binary); out.write(reinterpret_cast<const char*>(&file), sizeof(file));
        out.write(reinterpret_cast<const char*>(&info), sizeof(info)); out.write(reinterpret_cast<const char*>(pixels), width*height*4);
        require_gui(out.good(), "Screenshot write failed");
    }
};
void check_dialog_area(HWND dialog,int oldWidth,int oldHeight,double target=0.70) {
    RECT old{0,0,oldWidth,oldHeight};MapDialogRect(dialog,&old);
    AdjustWindowRectEx(&old,GetWindowLongW(dialog,GWL_STYLE),FALSE,GetWindowLongW(dialog,GWL_EXSTYLE));
    RECT current{};GetWindowRect(dialog,&current);
    const double ratio=static_cast<double>((current.right-current.left)*(current.bottom-current.top))/((old.right-old.left)*(old.bottom-old.top));
    require_gui(std::abs(ratio-target)<=0.035,"Dialog area differs from the requested change");
}
LRESULT CALLBACK count_text_updates(HWND window,UINT message,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR data) {
    if(message==WM_SETTEXT) ++*reinterpret_cast<int*>(data);
    return DefSubclassProc(window,message,w,l);
}
void click_tree_checkbox(HTREEITEM item) {
    TreeView_EnsureVisible(app.tree,item);pump();RECT row{};
    require_gui(TreeView_GetItemRect(app.tree,item,&row,FALSE),"Checkbox row missing");
    for(int x=0;x<400;++x) {
        TVHITTESTINFO hit{};hit.pt={x,(row.top+row.bottom)/2};TreeView_HitTest(app.tree,&hit);
        if(hit.hItem==item && (hit.flags&TVHT_ONITEMSTATEICON)) {
            SendMessageW(app.tree,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,hit.pt.y));
            SendMessageW(app.tree,WM_LBUTTONUP,0,MAKELPARAM(x,hit.pt.y));pump();return;
        }
    }
    throw std::runtime_error("Native checkbox hit target missing");
}
std::set<std::filesystem::path> checked_paths() {
    std::set<std::filesystem::path> paths;
    for (std::size_t i = 0; i < app.rows.size(); ++i) if (app.checked[i]) {
        auto row = app.rows[i]; paths.insert(app.results.groups[row.group].files[row.file].path);
    }
    return paths;
}
void check_band(const Capture& image, int index, COLORREF expected) {
    RECT row{}; require_gui(ListView_GetItemRect(app.resultsView, index, &row, LVIR_BOUNDS), "Row bounds unavailable");
    const auto actual = image.pixel(175, (row.top+row.bottom)/2);
    if (actual != expected) {
        std::cerr << "row " << index << " expected " << std::hex << expected << " got " << actual << std::dec << '\n';
        throw std::runtime_error("Native list did not paint duplicate group background");
    }
}
void check_label(const Capture& image, HTREEITEM item) {
    RECT row{}; require_gui(TreeView_GetItemRect(app.tree, item, &row, TRUE), "Drive bounds unavailable");
    require_gui(row.top >= 0 && row.bottom <= image.height, "Drive unexpectedly outside viewport");
    int ink = 0;
    for (int y = row.top+2; y < row.bottom-2; ++y) for (int x = row.left+2; x < std::min<LONG>(row.right,image.width); ++x) {
        const auto c = image.pixel(x,y);
        if (GetRValue(c)<160 && GetGValue(c)<160 && GetBValue(c)<160) ++ink;
    }
    require_gui(ink > 12, "Lower drive text was painted over by tree background");
}
}

#include "deletion_benchmark.h"
#include "column_width_tests.h"
#include "repeated_deletion_tests.h"
#include "scan_progress_tests.h"
#include "window_lifecycle_tests.h"
#include "language_startup_tests.h"

int main(int argc,char** argv) {
    SetUnhandledExceptionFilter(crash_report);
    std::cerr << std::unitbuf;
    const auto root = std::filesystem::temp_directory_path() / (L"dff_gui_"+std::to_wstring(GetCurrentProcessId()));
    const auto artifacts = std::filesystem::current_path() / L"gui-test-artifacts";
    HWND window{};
    int result = 0;
    try {
        std::filesystem::create_directories(root / "tree" / "nested" / "deep");
        const auto hierarchy=root/std::filesystem::path(u8"Выбор папок");
        for(const auto& name:{L"0.bin",L"a-selected/deep/a.bin",L"b-excluded/hidden.bin",L"b-excluded/inner/again.bin"}) {
            const auto file=hierarchy/name;std::filesystem::create_directories(file.parent_path());
            std::ofstream out(file,std::ios::binary);out<<"identical hierarchy contents";
        }
        std::filesystem::create_directories(artifacts);
        window = create_application_window(GetModuleHandleW(nullptr), false);
        require_gui(window, "Production window creation failed");
        MoveWindow(window, 0, 0, 1250, 760, TRUE); ShowWindow(window, SW_SHOWNOACTIVATE); pump();
        // Existing tree fixtures live below Windows' hidden AppData/TEMP.
        // The lifecycle test separately verifies the real default (false).
        if(!(argc>1 && (std::string(argv[1])=="--lifecycle" || std::string(argv[1])=="--languages"))) app.showHiddenFolders=true;

        if(argc>1 && std::string(argv[1])=="--assert-default-columns") {
            assert_default_columns(root);
        } else if(argc>1 && std::string(argv[1])=="--column-widths") {
            test_session_column_widths(root,window);
        } else if(argc>1 && std::string(argv[1])=="--benchmark-deletion") {
            benchmark_deletion_progress(root,window);
        } else if(argc>1 && std::string(argv[1])=="--languages") {
            test_language_startup(root,window,artifacts);
        } else if(argc>1 && std::string(argv[1])=="--lifecycle") {
            test_window_lifecycle(root,window,artifacts);
        } else if(argc>1 && std::string(argv[1])=="--scan-progress") {
            test_scan_progress(root,window,artifacts);
        } else if(argc>1 && std::string(argv[1])=="--repeat-photo-deletion") {
            test_repeated_photo_deletion(root,window);
        } else {
        LOGFONTW bodyFont{},headingFont{};
        GetObjectW(app.font,sizeof(bodyFont),&bodyFont);GetObjectW(app.titleFont,sizeof(headingFont),&headingFont);
        require_gui(std::wstring(bodyFont.lfFaceName)==L"Segoe UI" && bodyFont.lfHeight==-12,"Body font differs from the supplied Windows reference");
        require_gui(std::wstring(headingFont.lfFaceName)==L"Segoe UI" && headingFont.lfHeight==-16,"Heading font differs from the reference");
        for(HWND child:{app.tree,app.status,GetDlgItem(window,IDC_ALL_TYPES)})
            require_gui(reinterpret_cast<HFONT>(SendMessageW(child,WM_GETFONT,0,0))==app.font,"Visible main control retained the previous font");
        require_gui(TreeView_GetItemHeight(app.tree)>=22,"Tree directory spacing remains too tight");
        require_gui(app.options.workers==8,"Default: eight worker threads");
        require_gui(SendMessageW(GetDlgItem(window,IDC_ALL_TYPES),BM_GETCHECK,0,0)==BST_CHECKED,"Default: all file types");
        SendMessageW(window,WM_COMMAND,IDC_NEXT,0);
        require_gui(SendMessageW(GetDlgItem(window,IDC_IGNORE_MIN),BM_GETCHECK,0,0)==BST_UNCHECKED,"Default: minimum-size exclusion must be off");
        require_gui(!IsWindowEnabled(GetDlgItem(window,IDC_MIN_SIZE)),"Minimum-size edit must initially be disabled");
        SendMessageW(window,WM_COMMAND,IDC_NEXT,0);
        require_gui(SendMessageW(GetDlgItem(window,IDC_IGNORE_NAMES),BM_GETCHECK,0,0)==BST_CHECKED,"Default: ignore names");
        require_gui(SendMessageW(GetDlgItem(window,IDC_IGNORE_DATES),BM_GETCHECK,0,0)==BST_CHECKED,"Default: ignore dates");
        SendMessageW(window,WM_COMMAND,IDC_NEXT,0);
        require_gui(SendMessageW(GetDlgItem(window,IDC_DELETE_PERMANENT),BM_GETCHECK,0,0)==BST_CHECKED,"Default: permanent deletion");
        require_gui(SendMessageW(GetDlgItem(window,IDC_DELETE_RECYCLE),BM_GETCHECK,0,0)==BST_UNCHECKED,"Recycle is not default");
        for(int i=0;i<3;++i) SendMessageW(window,WM_COMMAND,IDC_BACK,0);

        std::cerr << "STAGE compact centered Settings dialog and common font\n";
        for(bool russian:{true,false}) {
            app.language=russian?Language::russian:Language::english;bool seen=false;
            DialogAnswer answer(window,IDCANCEL);
            answer.onComplete=[&](HWND dialog) {
                seen=true;check_dialog_area(dialog,335,170);
                RECT parent{},bounds{};GetWindowRect(window,&parent);GetWindowRect(dialog,&bounds);
                require_gui(std::abs((parent.left+parent.right)-(bounds.left+bounds.right))<=2 && std::abs((parent.top+parent.bottom)-(bounds.top+bounds.bottom))<=2,"Settings are not centered over the main window");
                for(int id:{IDC_SETTINGS_LANGUAGE_TEXT,IDC_LANGUAGE,IDC_SETTINGS_WORKERS_TEXT,IDC_WORKERS,IDC_SETTINGS_NOTE,IDOK,IDCANCEL})
                    require_gui(reinterpret_cast<HFONT>(SendDlgItemMessageW(dialog,id,WM_GETFONT,0,0))==app.font,"Settings control retained the previous font");
                require_gui(SendDlgItemMessageW(dialog,IDC_LANGUAGE,CB_GETCOUNT,0,0)==3 && SendDlgItemMessageW(dialog,IDC_LANGUAGE,CB_GETCURSEL,0,0)==(russian?1:0),"Settings language selector changed");
                require_gui(GetDlgItemInt(dialog,IDC_WORKERS,nullptr,FALSE)==8,"Settings worker count changed");
                int minimum=0,maximum=0;SendDlgItemMessageW(dialog,IDC_SPIN_WORKERS,UDM_GETRANGE32,reinterpret_cast<WPARAM>(&minimum),reinterpret_cast<LPARAM>(&maximum));
                require_gui(minimum==1 && maximum==128,"Compact settings changed the thread range");
                Capture(dialog).save(artifacts/(russian?L"settings-ru.bmp":L"settings-en.bmp"));
            };
            SendMessageW(window,WM_COMMAND,IDM_SETTINGS,0);
            require_gui(seen && !answer.unexpected,"Compact settings failed");
        }
        app.language=Language::russian;

        std::cerr << "STAGE centered MIT About dialog\n";
        for(bool russian:{true,false}) {
            app.language=russian?Language::russian:Language::english;bool seen=false;
            DialogAnswer answer(window,IDOK);
            answer.onComplete=[&](HWND dialog) {
                seen=true;
                require_gui(native_text(GetDlgItem(dialog,IDC_ABOUT_LICENSE))==dff_mit_license,"About license text mismatch");
                require_gui((GetWindowLongPtrW(GetDlgItem(dialog,IDC_ABOUT_LICENSE),GWL_STYLE)&ES_READONLY)!=0,"About license must be read-only");
                require_gui(SendDlgItemMessageW(dialog,IDC_ABOUT_LICENSE,EM_GETSEL,0,0)==0,"About license must not be selected on open");
                require_gui(GetFocus()==GetDlgItem(dialog,IDOK),"About initial focus must be OK");
                require_gui(native_text(GetDlgItem(dialog,IDC_ABOUT_DESCRIPTION))==(russian?L"Лицензия: MIT (код проекта)":L"License: MIT (project code)"),"About license type is missing or untranslated");
                require_gui(native_text(GetDlgItem(dialog,IDC_ABOUT_NOTICE)).empty(),"Unexpected About notice");
#ifdef DFF_ARM64
                require_gui(native_text(GetDlgItem(dialog,IDC_ABOUT_INFO))==L"Dublicate File Finder 0.4.13 ARM64","About ARM64 version mismatch");
#else
                require_gui(native_text(GetDlgItem(dialog,IDC_ABOUT_INFO))==L"Dublicate File Finder 0.4.13 AMD64","About AMD64 version mismatch");
#endif
                require_gui(native_text(GetDlgItem(dialog,IDC_ABOUT_AUTHOR))==(russian?L"Автор: matedwq":L"Author: matedwq"),"About author is missing or untranslated");
                RECT parent{},bounds{};GetWindowRect(window,&parent);GetWindowRect(dialog,&bounds);
                require_gui(std::abs((parent.left+parent.right)-(bounds.left+bounds.right))<=2 && std::abs((parent.top+parent.bottom)-(bounds.top+bounds.bottom))<=2,"About is not centered over its owner");
                Capture(dialog).save(artifacts/(russian?L"about-ru.bmp":L"about-en.bmp"));
            };
            SendMessageW(window,WM_COMMAND,IDM_ABOUT,0);
            require_gui(seen && !answer.unexpected,"MIT About dialog failed");
        }
        app.language=Language::russian;

        std::cerr << "STAGE tree context commands and refresh\n";
        HMENU treeMenu=create_tree_menu();
        wchar_t refreshLabel[100]{};
        GetMenuStringW(treeMenu,IDM_TREE_REFRESH,refreshLabel,100,MF_BYCOMMAND);
        require_gui(GetMenuItemCount(treeMenu)==5 && std::wstring(refreshLabel)==L"Обновить\tF5","Tree context menu missing commands or shortcut");
        DestroyMenu(treeMenu);
        {
            PopupProbe menu(window);NMHDR rightClick{app.tree,IDC_TREE,NM_RCLICK};
            SendMessageW(window,WM_NOTIFY,IDC_TREE,reinterpret_cast<LPARAM>(&rightClick));
            require_gui(menu.seen,"Right click did not open tree popup");
        }
        SendMessageW(window,WM_COMMAND,IDM_TREE_SELECT_ALL,0);
        require_gui(!selected_roots().empty(),"Select all did not check drives");
        SendMessageW(window,WM_COMMAND,IDM_TREE_SELECT_INVERT,0);
        require_gui(selected_roots().empty(),"Invert all must clear drive checks");
        auto realFolder=find_tree_path(root/L"tree");require_gui(realFolder,"Fixture path absent in native drive tree");
        TreeView_Expand(app.tree,realFolder,TVE_EXPAND);
        TreeView_SetCheckState(app.tree,realFolder,TRUE);TreeView_SelectItem(app.tree,realFolder);SetFocus(app.tree);
        require_gui(TreeView_GetSelection(app.tree)==realFolder && TreeView_GetCheckState(app.tree,realFolder),"Refresh fixture not selected");
        std::cerr<<"Refresh fixture state="<<std::hex<<TreeView_GetItemState(app.tree,realFolder,TVIS_STATEIMAGEMASK)<<std::dec<<'\n';
        std::filesystem::create_directory(root/L"tree"/L"new folder");
        std::filesystem::remove_all(root/L"tree"/L"nested");
        NMTVKEYDOWN key{};key.hdr.hwndFrom=app.tree;key.hdr.idFrom=IDC_TREE;key.hdr.code=TVN_KEYDOWN;key.wVKey=VK_F5;
        SendMessageW(window,WM_NOTIFY,IDC_TREE,reinterpret_cast<LPARAM>(&key));pump();
        realFolder=find_tree_path(root/L"tree");
        require_gui(realFolder,"Refreshed folder missing");
        require_gui(TreeView_GetSelection(app.tree)==realFolder,"Refresh lost highlighted folder");
        std::cerr<<"Refreshed state="<<std::hex<<TreeView_GetItemState(app.tree,realFolder,TVIS_STATEIMAGEMASK)<<std::dec<<'\n';
        require_gui(TreeView_GetCheckState(app.tree,realFolder),"Refresh lost checked folder");
        require_gui((TreeView_GetItemState(app.tree,realFolder,TVIS_EXPANDED)&TVIS_EXPANDED)!=0,"Refresh collapsed expanded folder");
        require_gui(find_tree_path(root/L"tree"/L"new folder") && !find_tree_path(root/L"tree"/L"nested"),"Refresh did not update filesystem children");
        SendMessageW(window,WM_COMMAND,IDM_TREE_SELECT_NONE,0);
        require_gui(selected_roots().empty() && !TreeView_GetSelection(app.tree),"Deselect all retained an implicit folder selection");
        std::filesystem::remove(root/L"tree"/L"new folder");
        std::filesystem::create_directories(root/L"tree"/L"nested"/L"deep");

        std::cerr << "STAGE cascading and partial folder selection\n";
        auto hierarchyNode=find_tree_path(hierarchy);require_gui(hierarchyNode,"Hierarchy fixture missing");
        const auto hierarchyPath=tree_node(hierarchyNode)->path;
        auto included=find_tree_path(hierarchyPath/L"a-selected"/L"deep");
        auto excluded=find_tree_path(hierarchyPath/L"b-excluded");
        TreeView_Expand(app.tree,hierarchyNode,TVE_EXPAND);
        click_tree_checkbox(hierarchyNode);
        require_gui(tree_check_state(hierarchyNode)==2 && tree_check_state(included)==2 && tree_check_state(excluded)==2,"Checking parent did not check loaded descendants");
        require_gui(!tree_node(excluded)->loaded,"Checking parent eagerly enumerated collapsed subfolders");
        TreeView_Expand(app.tree,excluded,TVE_EXPAND);pump();
        auto inner=find_tree_path(hierarchyPath/L"b-excluded"/L"inner");
        require_gui(inner && tree_check_state(inner)==2,"Newly expanded child did not inherit the checked parent");
        click_tree_checkbox(excluded);
        require_gui(tree_check_state(hierarchyNode)==3 && tree_check_state(excluded)==1 && tree_check_state(inner)==1,"Clearing child did not make parent partial or clear descendants");
        auto plan=selected_directories();
        require_gui(plan.roots==std::vector<std::filesystem::path>{hierarchyPath} && plan.excluded==std::vector<std::filesystem::path>{hierarchyPath/L"b-excluded"},"Partial selection lost exclusion boundaries");
        auto scan_hierarchy=[&](std::uint64_t count) {
            begin_scan();const auto deadline=GetTickCount64()+15000;
            while(app.working && GetTickCount64()<deadline) {pump();Sleep(5);}
            require_gui(!app.working && app.results.examined==count && app.results.groups.size()==1,"Partial selection scanned excluded files");
            SendMessageW(window,WM_COMMAND,IDC_SEARCH_AGAIN,0);pump();
        };
        scan_hierarchy(2);
        click_tree_checkbox(inner);
        require_gui(tree_check_state(excluded)==3 && tree_check_state(hierarchyNode)==3,"Nested re-inclusion did not retain partial ancestors");
        scan_hierarchy(3);
        {
            Capture partial(app.tree);partial.save(artifacts/L"tree-partial-selection.bmp");
            for(int i=0;i<partial.width*partial.height;++i)
                require_gui((partial.pixels[i]&0x00ffffff)!=0x00ff00ff,"Tree checkbox transparency leaked its mask color");
            RECT row{};
            require_gui(TreeView_GetItemRect(app.tree,hierarchyNode,&row,FALSE),
                        "Partial checkbox row is missing");
            const int centerY=(row.top+row.bottom)/2;
            int left=partial.width, right=0;
            for(int x=0;x<partial.width;++x) {
                TVHITTESTINFO hit{};
                hit.pt={x,centerY};
                TreeView_HitTest(app.tree,&hit);
                if(hit.hItem==hierarchyNode && (hit.flags&TVHT_ONITEMSTATEICON)) {
                    left=std::min(left,x);
                    right=x+1;
                }
            }
            int iconWidth{},iconHeight{};
            require_gui(ImageList_GetIconSize(TreeView_GetImageList(app.tree,TVSIL_STATE),
                                              &iconWidth,&iconHeight) && right-left>4 && iconHeight>4,
                        "Partial checkbox icon is missing");
            // Classic Windows uses a dark square on white. Windows 11 can
            // use a light dash on blue. Measure contrast inside the icon,
            // excluding the outer border so a solid fill still fails.
            const int inset=2;
            const int top=std::max(0,centerY-iconHeight/2+inset);
            const int bottom=std::min(partial.height,centerY+(iconHeight+1)/2-inset);
            int darkest=255,lightest=0;
            for(int y=top;y<bottom;++y) {
                for(int x=left+inset;x<right-inset;++x) {
                    const COLORREF color=partial.pixel(x,y);
                    const int brightness=(GetRValue(color)*2+GetGValue(color)*7+GetBValue(color))/10;
                    darkest=std::min(darkest,brightness);
                    lightest=std::max(lightest,brightness);
                }
            }
            require_gui(lightest-darkest>=48,"Partial checkbox mark has insufficient contrast");
        }
        refresh_tree();pump();
        hierarchyNode=find_tree_path(hierarchyPath);excluded=find_tree_path(hierarchyPath/L"b-excluded");inner=find_tree_path(hierarchyPath/L"b-excluded"/L"inner");
        require_gui(tree_check_state(hierarchyNode)==3 && tree_check_state(excluded)==3 && tree_check_state(inner)==2,"F5 lost a partial selection or nested re-inclusion");
        scan_hierarchy(3);
        TreeView_SelectItem(app.tree,inner);SendMessageW(app.tree,WM_KEYDOWN,VK_SPACE,0);pump();
        require_gui(tree_check_state(inner)==1 && tree_check_state(excluded)==1 && tree_check_state(hierarchyNode)==3,"Space did not clear child and update ancestors");
        click_tree_checkbox(hierarchyNode);
        require_gui(tree_check_state(hierarchyNode)==2 && tree_check_state(inner)==2 && tree_check_state(excluded)==2,"Clicking partial parent did not select the whole subtree");
        Capture(app.tree).save(artifacts/L"tree-all-selected.bmp");
        click_tree_checkbox(hierarchyNode);
        require_gui(tree_check_state(hierarchyNode)==1 && tree_check_state(inner)==1 && selected_roots().empty(),"Clearing parent retained descendants or implicitly selected its highlighted row");
        tree_selection(IDM_TREE_SELECT_NONE);

        std::cerr << "STAGE tree expansion\n";
        TreeView_DeleteAllItems(app.tree);
        const auto treeRoot = insert_tree(TVI_ROOT, L"Disk List", {}, true);
        const auto before = insert_tree(treeRoot, L"Drive Before (C:)", root / "before", false);
        const auto middle = insert_tree(treeRoot, L"Expandable Drive (D:)", root / "tree", false);
        const auto after = insert_tree(treeRoot, L"Drive After (E:)", root / "after", false);
        const auto last = insert_tree(treeRoot, L"Last Drive (Z:)", root / "last", false);
        TreeView_Expand(app.tree, treeRoot, TVE_EXPAND); pump();
        for (int cycle=0; cycle<4; ++cycle) {
            TreeView_Expand(app.tree, middle, TVE_EXPAND); pump();
            const auto nested = TreeView_GetChild(app.tree, middle); require_gui(nested, "Lazy folder loading failed");
            TreeView_Expand(app.tree, nested, TVE_EXPAND); pump();
            require_gui(TreeView_GetNextSibling(app.tree,middle)==after, "Drive sibling lost during expansion");
            Capture image(app.tree); image.save(artifacts/L"tree-expanded.bmp");
            check_label(image,before); check_label(image,after); check_label(image,last);
            TreeView_Expand(app.tree,middle,TVE_COLLAPSE); pump();
            Capture collapsed(app.tree); check_label(collapsed,after); check_label(collapsed,last);
        }
        // Push lower drives off screen, scroll to them, then collapse and repaint.
        for(int i=0;i<60;++i) insert_tree(middle,L"Extra Folder "+std::to_wstring(i),root/"unused",false);
        TreeView_Expand(app.tree,middle,TVE_EXPAND); TreeView_EnsureVisible(app.tree,last); pump();
        Capture scrolled(app.tree); scrolled.save(artifacts/L"tree-scrolled.bmp"); check_label(scrolled,last);
        TreeView_Expand(app.tree,middle,TVE_COLLAPSE); TreeView_EnsureVisible(app.tree,before); pump();
        Capture collapsed(app.tree); check_label(collapsed,after); check_label(collapsed,last);

        std::cerr << "STAGE Russian folder selection and complete GUI scans\n";
        const auto russianRoot = root / std::filesystem::path(u8"!Проверка русских папок");
        const auto russianFolder = russianRoot / std::filesystem::path(u8"Вложенная папка с пробелами");
        std::filesystem::create_directories(russianFolder);
        const auto original = russianFolder / std::filesystem::path(u8"Исходный файл ёж.bin");
        const auto duplicate = russianFolder / std::filesystem::path(u8"Другая копия №2.bin");
        const std::string payload="Small identical contents";
        for(const auto& path : {original,duplicate}) {
            std::ofstream out(path,std::ios::binary); out << payload;
            require_gui(out.good(),"Russian fixture write failed");
        }
        std::filesystem::last_write_time(original, std::filesystem::file_time_type::clock::now()-std::chrono::hours(24));
        const auto russianNode = insert_tree(treeRoot,L"!Проверка русских папок",russianRoot,false);
        TreeView_Expand(app.tree,russianNode,TVE_EXPAND); pump();
        const auto russianChild = TreeView_GetChild(app.tree,russianNode);
        require_gui(russianChild,"Russian folder did not expand");
        TVITEMW caption{}; wchar_t title[100]{}; caption.hItem=russianChild; caption.mask=TVIF_TEXT; caption.pszText=title; caption.cchTextMax=100;
        require_gui(TreeView_GetItem(app.tree,&caption) && std::wstring(title)==L"Вложенная папка с пробелами","Russian label was not preserved");
        TreeView_SelectItem(app.tree,russianChild); pump();
        require_gui(selected_roots()==std::vector<std::filesystem::path>{russianFolder},"Highlighted Russian folder was ignored");
        TreeView_SetCheckState(app.tree,before,TRUE);
        require_gui(selected_roots()==std::vector<std::filesystem::path>{root/"before"},"Checked folder must take priority over highlight");
        TreeView_SetCheckState(app.tree,before,FALSE);
        TreeView_SelectItem(app.tree,treeRoot);
        require_gui(selected_roots().empty(),"Disk List label must not implicitly select all drives");
        for(bool useCheckbox : {true,false}) {
            TreeView_SetCheckState(app.tree,russianChild,useCheckbox);
            TreeView_SelectItem(app.tree,useCheckbox ? treeRoot : russianChild);
            require_gui(selected_roots()==std::vector<std::filesystem::path>{russianFolder},"Russian root selection mismatch");
            begin_scan();
            const auto deadline=GetTickCount64()+15000;
            while(app.working && GetTickCount64()<deadline) { pump(); Sleep(5); }
            require_gui(!app.working,"Russian GUI scan timed out");
            require_gui(app.page==5 && app.results.examined==2 && app.results.unreadable==0 && app.results.groups.size()==1,"Russian GUI scan did not find both files");
            require_gui(app.results.groups[0].files.size()==2,"Russian duplicate group incomplete");
            require_gui(result_text(app.results.groups[0].files[0],1)==russianFolder.native(),"Russian result path was not preserved");
            SendMessageW(window,WM_COMMAND,IDC_SEARCH_AGAIN,0); pump();
        }
        TreeView_SetCheckState(app.tree,russianChild,FALSE);
        std::cerr << "Russian checkbox and highlighted-folder scans passed with different names and dates\n";

        std::cerr << "STAGE result groups\n";
        const auto files = root / "files"; std::filesystem::create_directories(files);
        for (int group=0; group<3; ++group) {
            const int count = group==0 ? 96 : group==1 ? 3 : 2;
            for (int i=0; i<count; ++i) {
                std::ofstream out(files/(std::string(1,static_cast<char>('a'+group))+std::to_string(i)+".bin"),std::ios::binary);
                const std::string data(128-group*32, static_cast<char>('A'+group)); out << data;
            }
        }
        dff::Options options; options.ignoreNames = options.ignoreDates = true;
        std::atomic_bool cancel{false}; app.results = dff::find_duplicates({files},options,cancel);
        require_gui(app.results.groups.size()==3,"GUI fixture did not contain three exact duplicate groups");
        rebuild_rows(); app.page=5; sort_results(); make_menu(); layout(); pump();
        require_gui(app.rows.size()==101 && app.resultsView,"Virtual list not initialized");
        const COLORREF peach=RGB(255,232,214), white=RGB(255,255,255);
        Capture first(app.resultsView); first.save(artifacts/L"groups-top.bmp");
        for(int i=0;i<6;++i) check_band(first,i,peach);
        ListView_EnsureVisible(app.resultsView,100,FALSE); pump();
        Capture boundary(app.resultsView); boundary.save(artifacts/L"groups-boundary.bmp");
        check_band(boundary,94,peach); check_band(boundary,95,peach);
        for(int i=96;i<99;++i)check_band(boundary,i,white);
        check_band(boundary,99,peach); check_band(boundary,100,peach);
        SendMessageW(GetDlgItem(window,IDC_SELECT_EACH),BM_CLICK,0,0); auto marked=checked_paths();
        auto check_top_original=[] {
            std::set<std::size_t> groups;
            for(std::size_t i=0;i<app.rows.size();++i) {
                const bool first=groups.insert(app.rows[i].group).second;
                require_gui(app.checked[i]==!first,"Select duplicates must leave the first displayed file unchecked");
            }
        };
        check_top_original();
        require_gui(marked.size()==98,"Select duplicates did not retain one copy per group");
        {
            PopupProbe menu(window);NMBCDROPDOWN arrow{};
            arrow.hdr={GetDlgItem(window,IDC_SELECT_EACH),IDC_SELECT_EACH,BCN_DROPDOWN};
            SendMessageW(window,WM_NOTIFY,IDC_SELECT_EACH,reinterpret_cast<LPARAM>(&arrow));
            require_gui(menu.seen && checked_paths()==marked,"Split arrow must open menu without changing selection");
        }
        SendMessageW(window,WM_COMMAND,IDM_SORT_NAME,0); SendMessageW(window,WM_COMMAND,IDM_SORT_DESCENDING,0); pump();
        require_gui(checked_paths()==marked,"Sorting moved checkmarks to different files");
        require_gui(app.results.groups[app.rows[0].group].files[app.rows[0].file].path.filename().native().front()==L'c',"Name sort did not reorder groups");
        std::cerr << "STAGE sorted capture\n";
        ListView_EnsureVisible(app.resultsView,0,FALSE);pump();
        Capture sorted(app.resultsView); sorted.save(artifacts/L"groups-sorted.bmp");
        std::cerr << "STAGE sorted bands\n";
        check_band(sorted,0,peach); check_band(sorted,1,peach);
        check_band(sorted,2,white); check_band(sorted,3,white); check_band(sorted,4,white); check_band(sorted,5,peach);
        // Re-select after changing the order: retain the current top row,
        // not the engine's original file index or the previous bottom row.
        SendMessageW(GetDlgItem(window,IDC_SELECT_EACH),BM_CLICK,0,0);check_top_original();
        marked=checked_paths();
        std::cerr << "STAGE confirmed deletion and result clearing\n";
        const auto foundBeforeDelete = duplicate_totals().first;
        {
            DialogAnswer answer(window,IDCANCEL);
            delete_selected();
            require_gui(answer.answered && !answer.unexpected,"Cancel confirmation was not handled");
        }
        require_gui(GetDlgItem(window,IDC_RESULTS) && !app.deletionFinished && app.deletedFiles==0,"Cancel must retain the result list");
        for(const auto& group:app.results.groups) for(const auto& file:group.files)
            require_gui(std::filesystem::exists(file.path),"Cancel deleted a file");
        {
            DialogAnswer answer(window,IDOK);
            answer.onConfirm=[&](HWND dialog) { check_dialog_area(dialog,300,110);Capture(dialog).save(artifacts/L"deletion-confirm.bmp"); };
            answer.onProgress=[&](HWND dialog) {
                wchar_t stop[32]{},path[2048]{};GetDlgItemTextW(dialog,IDC_DELETE_STOP,stop,32);GetDlgItemTextW(dialog,IDC_DELETE_PATH,path,2048);
                require_gui(std::wstring(stop)==L"Стоп" && std::wstring(path).find(L"Проверка: ")==0,"Progress dialog was not initialized or localized");
                check_dialog_area(dialog,226,94,1.10);
                auto* task=reinterpret_cast<DeletionTask*>(GetWindowLongPtrW(dialog,DWLP_USER));
                int writes=0;HWND pathControl=GetDlgItem(dialog,IDC_DELETE_PATH);
                SetWindowSubclass(pathControl,count_text_updates,1,reinterpret_cast<DWORD_PTR>(&writes));
                for(int i=0;i<10;++i) update_delete_progress(dialog,*task);
                RemoveWindowSubclass(pathControl,count_text_updates,1);
                require_gui(writes==0,"Unchanged progress repaints its filename");
                Capture(dialog).save(artifacts/L"deletion-progress.bmp");
            };
            answer.onComplete=[&](HWND dialog) { check_dialog_area(dialog,300,116);Capture(dialog).save(artifacts/L"deletion-complete.bmp"); };
            delete_selected();
            require_gui(answer.progressSeen && answer.completionSeen,"Deletion progress and completion dialogs missing");
            require_gui(answer.question.find(L"98")!=std::wstring::npos && answer.question.find(L"безвозвратно")!=std::wstring::npos,"Incorrect permanent confirmation");
            require_gui(answer.report.find(L"98 файлов из 98")!=std::wstring::npos,"Completion count incorrect");
            require_gui(answer.answered && !answer.unexpected,"Deletion confirmation was not handled");
        }
        require_gui(app.deletionFinished && app.deletedFiles==98 && app.deleteFailures==0,"Deletion totals incorrect");
        require_gui(duplicate_totals().first==foundBeforeDelete,"Found count must survive summary transition");
        require_gui(!app.resultsView && !GetDlgItem(window,IDC_RESULTS) && app.rows.empty() && app.checked.empty(),"Deleted result rows remain actionable");
        require_gui(GetDlgItem(window,IDC_RESULTS_SUMMARY) && GetDlgItem(window,IDC_SEARCH_AGAIN),"Deletion summary or restart missing");
        require_gui(!GetDlgItem(window,IDC_DELETE) && !GetDlgItem(window,IDC_SELECT_EACH),"Deletion actions remain after operation");
        require_gui(GetMenuItemCount(GetMenu(window))==3,"Stale result menus remain after deletion");
        for(const auto& group:app.results.groups) for(const auto& file:group.files)
            require_gui(std::filesystem::exists(file.path)==!marked.contains(file.path),"Unexpected file survived or original was removed");
        MoveWindow(window,0,0,1300,800,TRUE); pump();
        require_gui(!GetDlgItem(window,IDC_RESULTS),"Resize restored stale results");
        Capture deletedSummary(GetDlgItem(window,IDC_RESULTS_SUMMARY)); deletedSummary.save(artifacts/L"deletion-summary.bmp");
        require_gui(deletedSummary.pixel(10,35)==RGB(255,255,255),"Summary gap retained stale list pixels");
        SendMessageW(window,WM_COMMAND,IDC_SEARCH_AGAIN,0); pump();
        require_gui(app.page==0 && GetDlgItem(window,IDC_SEARCH),"Search again did not return to wizard");

        std::cerr << "STAGE partial deletion failure\n";
        const auto partial=root/L"partial-delete"; std::filesystem::create_directories(partial);
        const auto keep=partial/L"0-keep.bin", remove=partial/L"1-delete.bin", locked=partial/L"2-readonly.bin";
        for(const auto& file:{keep,remove,locked}) { std::ofstream out(file,std::ios::binary); out<<"same contents"; }
        struct RestoreAttributes {
            std::filesystem::path file; DWORD attributes;
            ~RestoreAttributes() { SetFileAttributesW(file.c_str(),attributes); }
        } restore{locked,GetFileAttributesW(locked.c_str())};
        require_gui(SetFileAttributesW(locked.c_str(),restore.attributes|FILE_ATTRIBUTE_READONLY),"Could not create readonly fixture");
        app.sortColumn=0;app.sortDescending=false;
        app.results=dff::find_duplicates({partial},options,cancel);
        app.resultsStale=false;app.deletionFinished=false;app.deletedFiles=0;app.deleteFailures=0;
        rebuild_rows();app.page=5;sort_results();make_menu();layout();select_results(IDM_RESULTS_SELECT_EACH);
        {
            DialogAnswer answer(window,IDOK);delete_selected();
            require_gui(answer.answered && !answer.unexpected && answer.progressSeen && answer.completionSeen,"Partial deletion dialogs failed");
            require_gui(answer.report.find(L"1 файлов из 2")!=std::wstring::npos && answer.report.find(L"Не удалось удалить: 1")!=std::wstring::npos,"Partial deletion message omitted errors");
        }
        require_gui(app.deletedFiles==1 && app.deleteFailures==1 && app.deletionFinished,"Partial deletion failure was not reported");
        require_gui(!GetDlgItem(window,IDC_RESULTS) && GetDlgItem(window,IDC_RESULTS_SUMMARY),"Partial deletion retained a stale list");
        require_gui(std::filesystem::exists(keep) && std::filesystem::exists(locked) && !std::filesystem::exists(remove),"Partial deletion changed unexpected files");
        Capture failedSummary(GetDlgItem(window,IDC_RESULTS_SUMMARY));failedSummary.save(artifacts/L"partial-deletion-summary.bmp");

        std::cerr << "STAGE stopping deletion and changed-file validation\n";
        const auto stoppedRoot=root/L"stopped-delete";std::filesystem::create_directories(stoppedRoot);
        const auto stopKeep=stoppedRoot/L"0-keep.bin", stopCopy=stoppedRoot/L"1-copy.bin";
        for(const auto& file:{stopKeep,stopCopy}) { std::ofstream out(file,std::ios::binary);out<<"stop fixture"; }
        auto prepare=[&] {
            app.results=dff::find_duplicates({stoppedRoot},options,cancel);
            app.resultsStale=false;app.deletionFinished=false;app.deletedFiles=0;app.deleteFailures=0;
            app.deletionStopped=false;app.deleteUnprocessed=0;
            rebuild_rows();app.page=5;sort_results();make_menu();layout();
            SendMessageW(GetDlgItem(window,IDC_SELECT_EACH),BM_CLICK,0,0);
        };
        prepare();
        {
            DialogAnswer answer(window,IDOK);
            answer.onProgress=[](HWND dialog) { SendMessageW(dialog,WM_COMMAND,IDC_DELETE_STOP,0); };
            delete_selected();
            require_gui(answer.progressSeen && !answer.completionSeen && !answer.unexpected,"Preparation cancellation must return to the existing list");
        }
        require_gui(app.deletionStopped && app.deletedFiles==0 && app.deleteUnprocessed==1,"Stop did not cancel queued deletion");
        require_gui(std::filesystem::exists(stopKeep) && std::filesystem::exists(stopCopy),"Stop removed a queued file");
        app.language=Language::english;prepare();
        {
            DialogAnswer answer(window,IDOK);
            answer.onProgress=[](HWND dialog) {
                wchar_t stop[32]{};GetDlgItemTextW(dialog,IDC_DELETE_STOP,stop,32);
                require_gui(std::wstring(stop)==L"Stop","English progress button missing");
                SendMessageW(dialog,WM_CLOSE,0,0);
            };
            delete_selected();
            require_gui(!answer.unexpected && answer.question.find(L"permanently delete 1")!=std::wstring::npos && !answer.completionSeen,"English preparation cancellation did not retain the list");
        }
        require_gui(app.deletionStopped && app.deletedFiles==0,"Closing progress did not stop deletion");
        app.language=Language::russian;
        prepare();
        {
            DialogAnswer answer(window,IDOK);
            answer.onConfirm=[&](HWND) { std::ofstream out(stopKeep,std::ios::app);out<<"changed"; };
            delete_selected();
            require_gui(answer.report.find(L"файл изменился")!=std::wstring::npos,"Changed survivor was not reported");
        }
        require_gui(app.deletedFiles==0 && std::filesystem::exists(stopCopy),"Deletion used a changed survivor");

        std::cerr << "STAGE captures cleanup\n";
        std::cout << "Native GUI regressions passed: expansion, lower-drive pixels, scrolling, 96-file group, band boundaries, sorting and selected identities\n";
        }
    } catch(const std::exception& error) { std::cerr<<error.what()<<'\n'; result=1; }
    std::cerr << "STAGE destroy window\n";
    if(window) DestroyWindow(window);
    release_application_resources();
    require_gui(app.images.empty(), "Image cache survived window teardown");
    std::cerr << "STAGE GDI shutdown\n";
    if(app.gdiplusToken) Gdiplus::GdiplusShutdown(app.gdiplusToken);
    CoUninitialize();
    std::error_code ec; std::filesystem::remove_all(root,ec);
    return result;
}
