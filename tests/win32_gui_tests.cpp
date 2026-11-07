// Exercise the actual production window procedures and native common controls.
// No fake renderer, shell drive remapping, or user's saved preferences are used.
#define wWinMain dff_application_entry
#include "../src/win32/main.cpp"
#undef wWinMain
#include <fstream>
#include <chrono>
#include <iostream>
#include <set>
#include <stdexcept>
#include <dbghelp.h>
#include <cstdio>

namespace {
LONG WINAPI crash_report(EXCEPTION_POINTERS* exception) {
    const auto process = GetCurrentProcess();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);
    SymInitialize(process, nullptr, TRUE);
    std::fprintf(stderr, "Native exception %08lx at %p\n", exception->ExceptionRecord->ExceptionCode, exception->ExceptionRecord->ExceptionAddress);
    CONTEXT context = *exception->ContextRecord;
    STACKFRAME64 frame{};
    frame.AddrPC.Offset = context.Rip; frame.AddrPC.Mode = AddrModeFlat;
    frame.AddrStack.Offset = context.Rsp; frame.AddrStack.Mode = AddrModeFlat;
    frame.AddrFrame.Offset = context.Rbp; frame.AddrFrame.Mode = AddrModeFlat;
    for (int i=0; i<24; ++i) {
        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, GetCurrentThread(), &frame, &context, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr)) break;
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
        RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW);
        SendMessageW(window, WM_PRINT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT | PRF_ERASEBKGND | PRF_CHILDREN);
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

int main() {
    SetUnhandledExceptionFilter(crash_report);
    std::cerr << std::unitbuf;
    const auto root = std::filesystem::temp_directory_path() / (L"dff_gui_"+std::to_wstring(GetCurrentProcessId()));
    const auto artifacts = std::filesystem::current_path() / L"gui-test-artifacts";
    HWND window{};
    int result = 0;
    try {
        std::filesystem::create_directories(root / "tree" / "nested" / "deep");
        std::filesystem::create_directories(artifacts);
        window = create_application_window(GetModuleHandleW(nullptr), false);
        require_gui(window, "Production window creation failed");
        MoveWindow(window, 0, 0, 1250, 760, TRUE); ShowWindow(window, SW_SHOWNOACTIVATE); pump();

        require_gui(SendMessageW(GetDlgItem(window,IDC_ALL_TYPES),BM_GETCHECK,0,0)==BST_CHECKED,"Default: all file types");
        SendMessageW(window,WM_COMMAND,IDC_NEXT,0); SendMessageW(window,WM_COMMAND,IDC_NEXT,0);
        require_gui(SendMessageW(GetDlgItem(window,IDC_IGNORE_NAMES),BM_GETCHECK,0,0)==BST_CHECKED,"Default: ignore names");
        require_gui(SendMessageW(GetDlgItem(window,IDC_IGNORE_DATES),BM_GETCHECK,0,0)==BST_CHECKED,"Default: ignore dates");
        SendMessageW(window,WM_COMMAND,IDC_NEXT,0);
        require_gui(SendMessageW(GetDlgItem(window,IDC_DELETE_PERMANENT),BM_GETCHECK,0,0)==BST_CHECKED,"Default: permanent deletion");
        require_gui(SendMessageW(GetDlgItem(window,IDC_DELETE_RECYCLE),BM_GETCHECK,0,0)==BST_UNCHECKED,"Recycle is not default");
        for(int i=0;i<3;++i) SendMessageW(window,WM_COMMAND,IDC_BACK,0);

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
        const std::string payload(1024*1024+17,'R');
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
        select_results(IDM_RESULTS_SELECT_EACH); const auto marked=checked_paths();
        require_gui(marked.size()==98,"Select duplicates did not retain one copy per group");
        SendMessageW(window,WM_COMMAND,IDM_SORT_NAME,0); SendMessageW(window,WM_COMMAND,IDM_SORT_DESCENDING,0); pump();
        require_gui(checked_paths()==marked,"Sorting moved checkmarks to different files");
        require_gui(app.results.groups[app.rows[0].group].files[app.rows[0].file].path.filename().native().front()==L'c',"Name sort did not reorder groups");
        std::cerr << "STAGE sorted capture\n";
        Capture sorted(app.resultsView); sorted.save(artifacts/L"groups-sorted.bmp");
        std::cerr << "STAGE sorted bands\n";
        check_band(sorted,0,peach); check_band(sorted,1,peach);
        check_band(sorted,2,white); check_band(sorted,3,white); check_band(sorted,4,white); check_band(sorted,5,peach);
        std::cerr << "STAGE captures cleanup\n";
        std::cout << "Native GUI regressions passed: expansion, lower-drive pixels, scrolling, 96-file group, band boundaries, sorting and selected identities\n";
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
