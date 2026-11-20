// Observe actual native window messages, without replacing rendering/deletion.
struct LifecycleProbe {
    HWND main=app.window,tree=app.tree,status=app.status;
    int resizes=0,treeChanges=0,statusMoves=0,incompletePaints=0,pages=0;
    HHOOK hook{};inline static LifecycleProbe* current{};
    static LRESULT CALLBACK observe(HWND window,UINT message,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR data) {
        auto* self=reinterpret_cast<LifecycleProbe*>(data);
        if(window==self->main && message==WM_SIZE) ++self->resizes;
        if(window==self->tree && (message==WM_WINDOWPOSCHANGED || message==TVM_INSERTITEMW || message==TVM_DELETEITEM)) ++self->treeChanges;
        if(window==self->status && message==WM_WINDOWPOSCHANGED) ++self->statusMoves;
        if((message==WM_PAINT || message==WM_ERASEBKGND) && app.buildingPage) ++self->incompletePaints;
        return DefSubclassProc(window,message,w,l);
    }
    static LRESULT CALLBACK create(int code,WPARAM w,LPARAM l) {
        if(code==HCBT_CREATEWND && current) {
            const auto* info=reinterpret_cast<CBT_CREATEWNDW*>(l)->lpcs;
            if(info->hwndParent==current->main && reinterpret_cast<INT_PTR>(info->hMenu)==IDC_PAGE_TITLE) ++current->pages;
        }
        return CallNextHookEx(nullptr,code,w,l);
    }
    LifecycleProbe() {
        current=this;hook=SetWindowsHookExW(WH_CBT,create,nullptr,GetCurrentThreadId());require_gui(hook!=nullptr,"Lifecycle observation hook failed");
        for(auto window:{main,tree,status}) SetWindowSubclass(window,observe,81,reinterpret_cast<DWORD_PTR>(this));
    }
    ~LifecycleProbe() {for(auto window:{main,tree,status}) RemoveWindowSubclass(window,observe,81);UnhookWindowsHookEx(hook);current=nullptr;}
    void verify() {
        require_gui(resizes==0 && treeChanges==0 && statusMoves==0 && incompletePaints==0 && pages==1,
            "Completion resized the window, rebuilt the tree/status, painted an incomplete page or built the page repeatedly");
    }
};
std::set<std::wstring> child_names(HTREEITEM parent) {
    std::set<std::wstring> names;
    for(auto item=TreeView_GetChild(app.tree,parent);item;item=TreeView_GetNextSibling(app.tree,item))
        if(auto node=tree_node(item)) names.insert(node->path.filename().wstring());
    return names;
}
void reload_fixture_branch(HTREEITEM parent) {
    while(auto child=TreeView_GetChild(app.tree,parent)) TreeView_DeleteItem(app.tree,child);
    tree_node(parent)->loaded=false;load_children(parent);pump();
}
void test_window_lifecycle(const std::filesystem::path& root,HWND window,const std::filesystem::path& artifacts) {
    require_gui(!app.showHiddenFolders,"Hidden folders must be off by default");
    show_application_window(window);pump();require_gui(IsZoomed(window),"Default startup did not maximize the window");
    const auto folder=root/L"lifecycle-photos";const auto photos=photo_fixture::create(folder,false);
    const auto original=*photos.groups.begin()->begin();
    for(int i=0;i<90;++i) std::filesystem::copy_file(original,folder/(L"extra-"+std::to_wstring(i)+L".png"));
    const auto visibility=root/L"visibility";
    std::filesystem::create_directories(visibility/L"visible");std::filesystem::create_directories(visibility/L"hidden"/L"deep");
    require_gui(SetFileAttributesW((visibility/L"hidden").c_str(),FILE_ATTRIBUTE_HIDDEN),"Could not mark a real directory hidden");
    app.settingsFile=root/L"test-settings.ini";read_settings();require_gui(!app.showHiddenFolders,"Fresh INI did not default to hiding folders");
    auto branch=insert_tree(TreeView_GetRoot(app.tree),L"Visibility fixture",visibility,false);load_children(branch);
    require_gui(child_names(branch)==std::set<std::wstring>{L"visible"},"Default view includes a hidden directory");
    app.showHiddenFolders=true;reload_fixture_branch(branch);
    require_gui(child_names(branch)==std::set<std::wstring>{L"visible",L"hidden"},"Enabled hidden-folder view omits the directory");
    app.showHiddenFolders=false;reload_fixture_branch(branch);
    require_gui(child_names(branch)==std::set<std::wstring>{L"visible"},"Disabling hidden-folder view retained a hidden directory");
    for(bool russian:{true,false}) {
        app.language=russian?Language::russian:Language::english;
        {
            DialogAnswer answer(window,IDOK);
            answer.onComplete=[&](HWND dialog) {
                require_gui(IsDlgButtonChecked(dialog,IDC_SHOW_HIDDEN)==BST_UNCHECKED,"Settings checkbox does not show the default");
                Capture(dialog).save(artifacts/(russian?L"settings-hidden-ru.bmp":L"settings-hidden-en.bmp"));
                CheckDlgButton(dialog,IDC_SHOW_HIDDEN,BST_CHECKED);
                SendMessageW(dialog,WM_COMMAND,IDOK,0);
            };
            require_gui(DialogBoxParamW(app.instance,MAKEINTRESOURCEW(IDD_SETTINGS),window,settings_proc,0)==IDOK && !answer.unexpected,"Settings checkbox was not accepted");
        }
        app.showHiddenFolders=false;read_settings();require_gui(app.showHiddenFolders,"Hidden-folder preference was not persisted");
        app.showHiddenFolders=false;save_settings();read_settings();require_gui(!app.showHiddenFolders,"Disabled hidden-folder preference was not persisted");
    }
    {
        DialogAnswer answer(window,IDCANCEL);
        answer.onComplete=[](HWND dialog) {CheckDlgButton(dialog,IDC_SHOW_HIDDEN,BST_CHECKED);};
        DialogBoxParamW(app.instance,MAKEINTRESOURCEW(IDD_SETTINGS),window,settings_proc,0);
        require_gui(!app.showHiddenFolders,"Cancelling settings changed the hidden-folder preference");
    }
    // Use the real settings command: its refresh must expose the actual TEMP
    // hierarchy (including hidden AppData) and preserve the base menu handles.
    {
        DialogAnswer answer(window,IDOK);
        answer.onComplete=[](HWND dialog) {CheckDlgButton(dialog,IDC_SHOW_HIDDEN,BST_CHECKED);SendMessageW(dialog,WM_COMMAND,IDOK,0);};
        SendMessageW(window,WM_COMMAND,IDM_SETTINGS,0);pump();
    }
    require_gui(app.showHiddenFolders && find_tree_path(visibility/L"hidden"),"Applying the setting did not refresh the real tree");
    auto visibleParent=find_tree_path(visibility),hiddenChild=find_tree_path(visibility/L"hidden");
    set_tree_checked(visibleParent,true);set_tree_checked(hiddenChild,false);
    const auto before=selected_directories();
    app.showHiddenFolders=false;refresh_tree();
    const auto hiddenPlan=selected_directories();
    require_gui(before.roots==hiddenPlan.roots && before.excluded==hiddenPlan.excluded,"Hiding directories changed selected roots or exclusions");
    app.showHiddenFolders=true;refresh_tree();
    hiddenChild=find_tree_path(visibility/L"hidden");
    require_gui(hiddenChild && !tree_included(hiddenChild),"Revealing directories lost their previous exclusion");
    const auto directory=find_tree_path(folder);require_gui(directory!=nullptr,"Photo fixture is missing in native tree");
    set_tree_checked(TreeView_GetRoot(app.tree),false);TreeView_SelectItem(app.tree,directory);
    app.language=Language::russian;app.options.ignoreNames=app.options.ignoreDates=true;app.options.workers=8;
    const auto tree=app.tree,status=app.status;const auto rootItem=TreeView_GetRoot(tree),selected=TreeView_GetSelection(tree);
    const auto menu=app.menu;const std::array<HMENU,3> base{GetSubMenu(menu,0),GetSubMenu(menu,1),GetSubMenu(menu,GetMenuItemCount(menu)-1)};
    begin_scan();
    {
        LifecycleProbe probe;wait_scan();pump();probe.verify();
    }
    require_gui(app.page==5 && app.results.examined==photos.names+90 && app.results.groups.size()==8 && !app.results.unreadable,"Real scan did not complete with expected photos");
    require_gui(app.menu==menu && app.tree==tree && app.status==status && TreeView_GetRoot(tree)==rootItem && TreeView_GetSelection(tree)==selected,"Analysis replaced persistent windows/menu/tree state");
    for(int i=0;i<3;++i) require_gui(GetSubMenu(menu,i==2?GetMenuItemCount(menu)-1:i)==base[i],"Analysis replaced a base submenu");
    select_results(IDM_RESULTS_SELECT_EACH);
    const auto list=app.resultsView,header=ListView_GetHeader(list);const auto marked=checked_paths();const auto checks=app.checked;
    ListView_SetColumnWidth(list,0,273);ListView_SetColumnWidth(list,1,321);
    ListView_EnsureVisible(list,static_cast<int>(app.rows.size())-1,FALSE);pump();
    const auto widths=current_column_widths();const int top=ListView_GetTopIndex(list);
    {
        DialogAnswer answer(window,IDOK);
        answer.onProgress=[](HWND dialog) {SendMessageW(dialog,WM_COMMAND,IDC_DELETE_STOP,0);};
        delete_selected();
        require_gui(answer.progressSeen && !answer.completionSeen && !answer.unexpected,"Preparation cancel incorrectly produced completed-deletion UI");
    }
    require_gui(app.resultsView==list && ListView_GetHeader(list)==header && app.checked==checks && checked_paths()==marked && current_column_widths()==widths && ListView_GetTopIndex(list)==top,
        "Preparation cancellation lost the list, checkmarks, widths or scroll");
    require_gui(!app.resultsStale && !app.deletionFinished && IsWindowEnabled(GetDlgItem(window,IDC_DELETE)),"Preparation cancellation made the retained list unusable");
    for(const auto& group:app.results.groups) for(const auto& file:group.files) require_gui(std::filesystem::exists(file.path),"Preparation cancellation deleted a file");
    {
        LifecycleProbe probe;DialogAnswer answer(window,IDOK);delete_selected();pump();probe.verify();
        require_gui(answer.progressSeen && answer.completionSeen && !answer.unexpected,"Actual deletion did not complete");
    }
    require_gui(app.deletionFinished && app.deletedFiles==marked.size() && !app.deleteFailures && !app.resultsView && app.rows.empty(),"Actual deletion retained stale results or omitted files");
    require_gui(app.menu==menu && app.tree==tree && app.status==status && GetMenuItemCount(menu)==3 && TreeView_GetRoot(tree)==rootItem,"Deletion replaced persistent menu/tree/status");
    for(int i=0;i<3;++i) require_gui(GetSubMenu(menu,i)==base[i],"Deletion replaced a base submenu");
    std::cout<<"Window lifecycle passed: maximized startup, hidden-folder default/setting/persistence, preparation cancellation preserves the list, and scan/deletion completion paints once without relayout\n";
}
