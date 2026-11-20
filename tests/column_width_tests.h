// Native controls and production window handlers; no settings file is read or
// written. A separate process verifies that widths do not survive a restart.
void show_column_results(const std::filesystem::path& root) {
    const auto folder=root/L"column-fixture";std::filesystem::create_directories(folder);
    for(const auto* name:{L"a.bin",L"b.bin"}) {
        std::ofstream out(folder/name,std::ios::binary);out<<"column fixture duplicate contents";
    }
    std::atomic_bool cancel{false};dff::Options options;
    app.results=dff::find_duplicates({folder},options,cancel);
    require_gui(app.results.groups.size()==1,"Column fixture scan failed");
    app.resultsStale=false;app.deletionFinished=false;
    rebuild_rows();app.page=5;sort_results();make_menu();layout();pump();
    require_gui(app.resultsView!=nullptr,"Column result list missing");
}
std::array<int,4> current_column_widths() {
    std::array<int,4> widths{};
    for(int i=0;i<4;++i) widths[i]=ListView_GetColumnWidth(app.resultsView,i);
    return widths;
}
void assert_default_columns(const std::filesystem::path& root) {
    show_column_results(root);
    RECT client{};GetClientRect(app.resultsView,&client);
    const std::array<int,4> expected{200,static_cast<int>(std::max(150L,client.right-467)),100,150};
    require_gui(current_column_widths()==expected,"A fresh process did not start with default column widths");
}
void click_sort_header(int column) {
    HWND header=ListView_GetHeader(app.resultsView);RECT rect{};
    require_gui(Header_GetItemRect(header,column,&rect),"Sort header item missing");
    const LPARAM point=MAKELPARAM((rect.left+rect.right)/2,(rect.top+rect.bottom)/2);
    SendMessageW(header,WM_LBUTTONDOWN,MK_LBUTTON,point);
    SendMessageW(header,WM_LBUTTONUP,0,point);pump();
    require_gui(app.sortColumn==column,"Clicking the native header did not sort results");
}
void verify_default_columns_in_new_process() {
    wchar_t executable[32768]{};
    require_gui(GetModuleFileNameW(nullptr,executable,32768)!=0,"Cannot locate GUI test executable");
    std::wstring command=L"\""+std::wstring(executable)+L"\" --assert-default-columns";
    STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION child{};
    require_gui(CreateProcessW(executable,command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&child),"Could not launch a fresh column-width test process");
    const auto deadline=GetTickCount64()+20000;
    while(WaitForSingleObject(child.hProcess,0)==WAIT_TIMEOUT && GetTickCount64()<deadline) {
        MsgWaitForMultipleObjects(1,&child.hProcess,FALSE,25,QS_ALLINPUT);pump();
    }
    DWORD code=1;GetExitCodeProcess(child.hProcess,&code);
    if(code==STILL_ACTIVE) {TerminateProcess(child.hProcess,1);WaitForSingleObject(child.hProcess,1000);}
    CloseHandle(child.hThread);CloseHandle(child.hProcess);
    require_gui(code==0,"Column widths leaked into the next process, or its default-width check failed");
}
struct SortWindowProbe {
    HWND main{},list{};
    int resizes=0,destroyed=0;
    static LRESULT CALLBACK observe(HWND window,UINT message,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR data) {
        auto* self=reinterpret_cast<SortWindowProbe*>(data);
        if(window==self->main && message==WM_SIZE) ++self->resizes;
        if(window==self->list && message==WM_DESTROY) ++self->destroyed;
        return DefSubclassProc(window,message,w,l);
    }
    explicit SortWindowProbe(HWND owner):main(owner),list(app.resultsView) {
        SetWindowSubclass(main,observe,77,reinterpret_cast<DWORD_PTR>(this));
        SetWindowSubclass(list,observe,77,reinterpret_cast<DWORD_PTR>(this));
    }
    ~SortWindowProbe() {
        RemoveWindowSubclass(main,observe,77);
        if(IsWindow(list)) RemoveWindowSubclass(list,observe,77);
    }
};
void test_in_place_sort(const std::filesystem::path& root,HWND window) {
    const auto folder=root/L"column-fixture";
    for(int i=0;i<80;++i) {
        const auto sub=folder/(i%2?L"alpha":L"beta");std::filesystem::create_directories(sub);
        std::ofstream out(sub/(L"extra-"+std::to_wstring(i)+L".bin"),std::ios::binary);out<<"column fixture duplicate contents";
    }
    show_column_results(root);
    select_results(IDM_RESULTS_SELECT_EACH);const auto marked=checked_paths();
    ListView_SetItemState(app.resultsView,0,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
    const auto selected=app.rows[0];
    ListView_EnsureVisible(app.resultsView,static_cast<int>(app.rows.size())-1,FALSE);
    ListView_Scroll(app.resultsView,31,0);pump();
    const int vertical=GetScrollPos(app.resultsView,SB_VERT),horizontal=GetScrollPos(app.resultsView,SB_HORZ);
    require_gui(vertical>0 && horizontal>0,"Sort regression fixture is not scrolled");
    HWND list=app.resultsView,header=ListView_GetHeader(list),again=GetDlgItem(window,IDC_SEARCH_AGAIN);
    HMENU menu=app.menu,sortMenu=app.sortMenu;
    const auto widths=current_column_widths();
    SortWindowProbe probe(window);
    auto check=[&] {
        require_gui(app.resultsView==list && ListView_GetHeader(list)==header && GetDlgItem(window,IDC_SEARCH_AGAIN)==again && app.menu==menu && app.sortMenu==sortMenu,"Sorting rebuilt controls or menu and caused flicker");
        require_gui(probe.resizes==0 && probe.destroyed==0,"Sorting relaid out the main window or destroyed the result list");
        require_gui(current_column_widths()==widths && checked_paths()==marked,"In-place sorting changed widths or selected duplicates");
        if(GetScrollPos(list,SB_VERT)!=vertical || GetScrollPos(list,SB_HORZ)!=horizontal)
            std::cerr<<"Viewport expected "<<horizontal<<','<<vertical<<" got "<<GetScrollPos(list,SB_HORZ)<<','<<GetScrollPos(list,SB_VERT)<<'\n';
        require_gui(GetScrollPos(list,SB_VERT)==vertical && GetScrollPos(list,SB_HORZ)==horizontal,"Sorting changed the viewport");
        for(UINT flag:{LVNI_SELECTED,LVNI_FOCUSED}) {
            const int index=ListView_GetNextItem(list,-1,flag);
            require_gui(index>=0 && app.rows[index].group==selected.group && app.rows[index].file==selected.file,"Sorting moved the highlighted or focused state to a different file");
        }
        for(int i=0;i<4;++i) {
            HDITEMW item{};item.mask=HDI_FORMAT;Header_GetItem(header,i,&item);
            const int expected=i==app.sortColumn?(app.sortDescending?HDF_SORTDOWN:HDF_SORTUP):0;
            require_gui((item.fmt&(HDF_SORTUP|HDF_SORTDOWN))==expected,"Header sort arrow is stale");
            require_gui(static_cast<bool>(GetMenuState(sortMenu,IDM_SORT_NAME+i,MF_BYCOMMAND)&MF_CHECKED)==(i==app.sortColumn),"Sort-menu column check is stale");
        }
        const int direction=app.sortDescending?IDM_SORT_DESCENDING:IDM_SORT_ASCENDING;
        require_gui(GetMenuState(sortMenu,direction,MF_BYCOMMAND)&MF_CHECKED,"Sort-menu direction check is stale");
    };
    for(int column:{0,1,0,1}) {click_sort_header(column);check();}
    for(int command:{IDM_SORT_SIZE,IDM_SORT_DATE,IDM_SORT_ASCENDING,IDM_SORT_DESCENDING}) {
        SendMessageW(window,WM_COMMAND,command,0);pump();check();
    }
}
struct RestartProbe {
    HWND owner{},tree{};
    int resizes=0,treeChanges=0,intermediatePaints=0,pages=0;
    HHOOK hook{};
    inline static RestartProbe* current{};
    static LRESULT CALLBACK observe(HWND window,UINT message,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR data) {
        auto* self=reinterpret_cast<RestartProbe*>(data);
        if(window==self->owner && message==WM_SIZE) ++self->resizes;
        if(window==self->tree && (message==TVM_INSERTITEMW || message==TVM_DELETEITEM || message==TVM_EXPAND || message==WM_WINDOWPOSCHANGED)) ++self->treeChanges;
        // A synchronous final paint (e.g. from DrawMenuBar) is fine once all
        // new controls exist. Detect paints while the page is incomplete.
        if((message==WM_PAINT || message==WM_ERASEBKGND) && app.page==0 &&
           (app.buildingPage || !GetDlgItem(self->owner,IDC_ALL_TYPES))) {
            ++self->intermediatePaints;
            std::cerr<<"Restart intermediate paint: tree="<<(window==self->tree)<<" message="<<message<<" building="<<app.buildingPage<<'\n';
        }
        return DefSubclassProc(window,message,w,l);
    }
    static LRESULT CALLBACK creating(int code,WPARAM w,LPARAM l) {
        if(code==HCBT_CREATEWND && current) {
            const auto* create=reinterpret_cast<CBT_CREATEWNDW*>(l)->lpcs;
            if(create->hwndParent==current->owner && reinterpret_cast<INT_PTR>(create->hMenu)==IDC_PAGE_TITLE) ++current->pages;
        }
        return CallNextHookEx(nullptr,code,w,l);
    }
    explicit RestartProbe(HWND window):owner(window),tree(app.tree) {
        current=this;hook=SetWindowsHookExW(WH_CBT,creating,nullptr,GetCurrentThreadId());
        require_gui(hook!=nullptr,"Restart observation hook failed");
        SetWindowSubclass(owner,observe,78,reinterpret_cast<DWORD_PTR>(this));
        SetWindowSubclass(tree,observe,78,reinterpret_cast<DWORD_PTR>(this));
    }
    ~RestartProbe() {
        RemoveWindowSubclass(owner,observe,78);RemoveWindowSubclass(tree,observe,78);
        UnhookWindowsHookEx(hook);current=nullptr;
    }
};
void test_restart_without_refresh(const std::filesystem::path& root,HWND window) {
    const auto folder=root/L"restart-tree";
    for(int i=0;i<45;++i) std::filesystem::create_directories(folder/(L"child-"+std::to_wstring(i)));
    const auto parent=find_tree_path(folder);
    require_gui(parent!=nullptr,"Restart tree fixture missing");
    TreeView_Expand(app.tree,parent,TVE_EXPAND);
    set_tree_checked(parent,true);
    const auto excluded=TreeView_GetChild(app.tree,parent);
    set_tree_checked(excluded,false);TreeView_SelectItem(app.tree,excluded);
    const auto last=find_tree_path(folder/L"child-9");
    TreeView_SelectSetFirstVisible(app.tree,last);pump();
    for(int outcome=0;outcome<3;++outcome) {
        show_column_results(root);
        if(outcome) {
            if(outcome==1) {app.results.groups.clear();app.rows.clear();app.checked.clear();}
            else {app.deletionFinished=true;app.deletedFiles=1;}
            make_menu();layout();pump();
        }
        struct Item {HTREEITEM handle;UINT state;bool included;};
        std::vector<Item> items;
        visit_tree(TreeView_GetRoot(app.tree),[&](HTREEITEM item) {
            items.push_back({item,TreeView_GetItemState(app.tree,item,TVIS_STATEIMAGEMASK|TVIS_EXPANDED),tree_included(item)});
        });
        const auto first=TreeView_GetFirstVisible(app.tree),selected=TreeView_GetSelection(app.tree);
        const auto plan=selected_directories();
        const auto menu=app.menu;
        const std::array<HMENU,3> submenus{GetSubMenu(menu,0),GetSubMenu(menu,1),GetSubMenu(menu,GetMenuItemCount(menu)-1)};
        const auto added=folder/(L"new-after-results-"+std::to_wstring(outcome));
        std::filesystem::create_directory(added);
        {
            RestartProbe probe(window);
            SendMessageW(window,WM_COMMAND,IDC_SEARCH_AGAIN,0);
            require_gui(probe.intermediatePaints==0,"Restart painted an intermediate empty window");
            pump();
            require_gui(probe.resizes==0 && probe.treeChanges==0 && probe.pages==1,"Restart relaid out the window, refreshed the tree or rebuilt the page repeatedly");
        }
        require_gui(app.page==0 && !app.resultsView && IsWindowEnabled(app.tree),"Restart did not restore the search page");
        require_gui(app.menu==menu && GetMenuItemCount(menu)==3 && !app.sortMenu,"Restart replaced the menu or left results commands visible");
        for(int i=0;i<3;++i) require_gui(GetSubMenu(menu,i)==submenus[i],"Restart recreated a persistent submenu");
        require_gui(TreeView_GetCount(app.tree)==items.size() && TreeView_GetFirstVisible(app.tree)==first && TreeView_GetSelection(app.tree)==selected,"Restart changed directory items, scroll or selection");
        for(const auto& item:items) require_gui(TreeView_GetItemState(app.tree,item.handle,TVIS_STATEIMAGEMASK|TVIS_EXPANDED)==item.state && tree_included(item.handle)==item.included,"Restart changed checks or expansion");
        const auto after=selected_directories();
        require_gui(plan.roots==after.roots && plan.excluded==after.excluded,"Restart changed search inclusions/exclusions");
        bool found=false;
        for(auto child=TreeView_GetChild(app.tree,parent);child;child=TreeView_GetNextSibling(app.tree,child))
            if(tree_node(child)->path==added) found=true;
        require_gui(!found,"Restart implicitly re-enumerated directories");
    }
    SendMessageW(window,WM_KEYDOWN,VK_F5,0);pump();
    require_gui(find_tree_path(folder/L"new-after-results-2")!=nullptr,"Explicit F5 no longer refreshes directories");
}
void test_session_column_widths(const std::filesystem::path& root,HWND window) {
    assert_default_columns(root);
    const std::array<int,4> custom{271,297,111,187};
    for(int i=0;i<4;++i) require_gui(ListView_SetColumnWidth(app.resultsView,i,custom[i]),"Could not resize a native column");
    auto check=[&](const std::array<int,4>& expected) {
        require_gui(current_column_widths()==expected,"Session column widths reverted after sorting or rebuilding the list");
    };
    test_in_place_sort(root,window);check(custom);
    for(int column:{0,1,0,1}) {click_sort_header(column);check(custom);}
    SendMessageW(window,WM_COMMAND,IDM_SORT_SIZE,0);pump();check(custom);
    SendMessageW(window,WM_COMMAND,IDM_SORT_DESCENDING,0);pump();check(custom);
    MoveWindow(window,0,0,1450,800,TRUE);pump();check(custom);
    const int divider=left_pane_width();
    SendMessageW(window,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(divider,100));
    SendMessageW(window,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(divider+35,100));
    SendMessageW(window,WM_LBUTTONUP,0,MAKELPARAM(divider+35,100));pump();check(custom);
    app.language=app.language==Language::russian?Language::english:Language::russian;make_menu();layout();pump();check(custom);
    ListView_SetColumnWidth(app.resultsView,2,0);
    const std::array<int,4> collapsed{271,297,0,187};
    click_sort_header(0);check(collapsed);
    SendMessageW(window,WM_COMMAND,IDC_SEARCH_AGAIN,0);pump();
    require_gui(app.page==0 && !app.resultsView,"Repeat search did not leave the result list");
    test_restart_without_refresh(root,window);
    show_column_results(root);check(collapsed);
    verify_default_columns_in_new_process();
    check(collapsed);
    std::cout<<"Column widths, in-place sorting and batched restart passed: stable controls/menu, viewport, selection, tree state, explicit F5, collapsed column and a fresh process\n";
}
