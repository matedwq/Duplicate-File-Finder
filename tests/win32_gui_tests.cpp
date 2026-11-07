// Exercise the actual production window procedures and native common controls.
// No fake renderer, shell drive remapping, or user's saved preferences are used.
#define wWinMain dff_application_entry
#include "../src/win32/main.cpp"
#undef wWinMain
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>

namespace {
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
        Capture sorted(app.resultsView); sorted.save(artifacts/L"groups-sorted.bmp");
        check_band(sorted,0,peach); check_band(sorted,1,peach);
        check_band(sorted,2,white); check_band(sorted,3,white); check_band(sorted,4,white); check_band(sorted,5,peach);
        std::cout << "Native GUI regressions passed: expansion, lower-drive pixels, scrolling, 96-file group, band boundaries, sorting and selected identities\n";
    } catch(const std::exception& error) { std::cerr<<error.what()<<'\n'; result=1; }
    if(window) DestroyWindow(window);
    if(app.gdiplusToken) Gdiplus::GdiplusShutdown(app.gdiplusToken);
    CoUninitialize();
    std::error_code ec; std::filesystem::remove_all(root,ec);
    return result;
}
