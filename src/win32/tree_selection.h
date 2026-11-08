// Included inside the application namespace. A folder's include flag governs
// its own files and children that have not been loaded yet. The image is an
// aggregate of that flag and the loaded children, never the source of truth.
TreeNode* tree_node(HTREEITEM item) {
    TVITEMW info{};info.hItem=item;info.mask=TVIF_PARAM;
    return item && TreeView_GetItem(app.tree,&info) ? reinterpret_cast<TreeNode*>(info.lParam) : nullptr;
}
unsigned tree_check_state(HTREEITEM item) {
    return (TreeView_GetItemState(app.tree,item,TVIS_STATEIMAGEMASK)&TVIS_STATEIMAGEMASK)>>12;
}
bool tree_included(HTREEITEM item) {
    if(const auto* node=tree_node(item)) return node->include;
    return app.treeRootIncluded;
}
void paint_tree_check(HTREEITEM item,unsigned state) {
    const bool previous=std::exchange(app.updatingTreeChecks,true);
    TVITEMW info{};info.mask=TVIF_STATE;info.hItem=item;
    info.stateMask=TVIS_STATEIMAGEMASK;info.state=INDEXTOSTATEIMAGEMASK(state);
    TreeView_SetItem(app.tree,&info);app.updatingTreeChecks=previous;
}
void summarize_tree_check(HTREEITEM item) {
    const bool root=!tree_node(item);
    unsigned state=root?0:(tree_included(item)?2:1);
    for(auto child=TreeView_GetChild(app.tree,item);child;child=TreeView_GetNextSibling(app.tree,child)) {
        const auto next=tree_check_state(child);
        if(!state) state=next;
        else if(next!=state) state=3;
    }
    paint_tree_check(item,state?state:(tree_included(item)?2:1));
}
void summarize_tree_branch(HTREEITEM item) {
    for(auto child=TreeView_GetChild(app.tree,item);child;child=TreeView_GetNextSibling(app.tree,child)) summarize_tree_branch(child);
    summarize_tree_check(item);
}
void set_tree_subtree(HTREEITEM item,bool include) {
    if(auto* node=tree_node(item)) node->include=include;
    else app.treeRootIncluded=include;
    paint_tree_check(item,include?2:1);
    for(auto child=TreeView_GetChild(app.tree,item);child;child=TreeView_GetNextSibling(app.tree,child)) set_tree_subtree(child,include);
}
void set_tree_checked(HTREEITEM item,bool include) {
    if(!item) return;
    set_tree_subtree(item,include);
    for(auto parent=TreeView_GetParent(app.tree,item);parent;parent=TreeView_GetParent(app.tree,parent)) summarize_tree_check(parent);
}
void toggle_tree_check(HTREEITEM item) {
    if(!item || app.page>=4 || app.working || app.deleting) return;
    SetFocus(app.tree);TreeView_SelectItem(app.tree,item);
    set_tree_checked(item,tree_check_state(item)!=2);
    app.treeCheckboxAction=true;
}
LRESULT CALLBACK tree_input_proc(HWND window,UINT message,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR) {
    if(message==WM_LBUTTONDOWN || message==WM_LBUTTONDBLCLK) {
        TVHITTESTINFO hit{};hit.pt={GET_X_LPARAM(l),GET_Y_LPARAM(l)};TreeView_HitTest(window,&hit);
        if(hit.hItem && (hit.flags&TVHT_ONITEMSTATEICON)) {toggle_tree_check(hit.hItem);return 0;}
        if(hit.flags&(TVHT_ONITEMLABEL|TVHT_ONITEMICON)) app.treeCheckboxAction=false;
    }
    if(message==WM_KEYDOWN && w==VK_SPACE) {toggle_tree_check(TreeView_GetSelection(window));return 0;}
    if((message==TVM_SETITEMW || message==TVM_SETITEMA) && !app.updatingTreeChecks) {
        const auto* info=reinterpret_cast<const TVITEMW*>(l);
        if(info && (info->mask&TVIF_STATE) && (info->stateMask&TVIS_STATEIMAGEMASK)) {
            const auto state=(info->state&TVIS_STATEIMAGEMASK)>>12;
            if(state==1 || state==2) {
                const auto item=info->hItem;
                const auto result=DefSubclassProc(window,message,w,l);
                if(result) set_tree_checked(item,state==2);
                return result;
            }
        }
    }
    if(message==WM_NCDESTROY) RemoveWindowSubclass(window,tree_input_proc,1);
    return DefSubclassProc(window,message,w,l);
}
void create_tree_checks() {
    const int size=GetSystemMetrics(SM_CXSMICON);
    HIMAGELIST images=ImageList_Create(size,size,ILC_COLOR32,4,0);
    HDC screen=GetDC(app.tree),dc=CreateCompatibleDC(screen);
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=size;info.bmiHeader.biHeight=-size;
    info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
    DWORD* pixels{};
    HBITMAP bitmap=CreateDIBSection(screen,&info,DIB_RGB_COLORS,reinterpret_cast<void**>(&pixels),nullptr,0);
    auto old=SelectObject(dc,bitmap);
    const COLORREF mask=RGB(255,0,255);HBRUSH clear=CreateSolidBrush(mask);
    for(unsigned state=0;state<4;++state) {
        RECT rect{0,0,size,size};FillRect(dc,&rect,clear);
        if(state) {
            rect={1,1,size-1,size-1};
            DrawFrameControl(dc,&rect,DFC_BUTTON,DFCS_BUTTONCHECK|(state==2?DFCS_CHECKED:0));
            if(state==3) {rect={5,5,size-5,size-5};FillRect(dc,&rect,GetSysColorBrush(COLOR_WINDOWTEXT));}
        }
        GdiFlush();
        // GDI does not set alpha. Supply premultiplied ARGB explicitly so
        // state icons remain transparent under native and themed rendering.
        for(int i=0;i<size*size;++i) pixels[i]=(pixels[i]&0x00ffffff)==0x00ff00ff?0:(pixels[i]|0xff000000);
        ImageList_Add(images,bitmap,nullptr);
    }
    SelectObject(dc,old);DeleteObject(bitmap);DeleteObject(clear);DeleteDC(dc);ReleaseDC(app.tree,screen);
    const auto previous=TreeView_SetImageList(app.tree,images,TVSIL_STATE);
    if(previous) ImageList_Destroy(previous);
}
struct TreeSelectionPlan {
    std::vector<std::filesystem::path> roots,excluded;
};
void collect_tree_selection(HTREEITEM item,bool inherited,TreeSelectionPlan& plan) {
    if(const auto* node=tree_node(item)) {
        if(node->include!=inherited) (node->include?plan.roots:plan.excluded).push_back(node->path);
        inherited=node->include;
    }
    for(auto child=TreeView_GetChild(app.tree,item);child;child=TreeView_GetNextSibling(app.tree,child)) collect_tree_selection(child,inherited,plan);
}
TreeSelectionPlan selected_directories() {
    TreeSelectionPlan plan;
    if(auto root=TreeView_GetRoot(app.tree)) collect_tree_selection(root,false,plan);
    if(plan.roots.empty() && !app.treeCheckboxAction) {
        if(const auto* node=tree_node(TreeView_GetSelection(app.tree))) plan.roots.push_back(node->path);
    }
    return plan;
}
