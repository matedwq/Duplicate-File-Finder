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
bool tree_path_within(const std::filesystem::path& path,const std::filesystem::path& parent) {
    auto child=path.begin();
    for(const auto& component:parent) {
        if(child==path.end() || _wcsicmp(child->c_str(),component.c_str())!=0) return false;
        ++child;
    }
    return true;
}
bool tree_path_hidden(std::filesystem::path path) {
    const auto attributes=GetFileAttributesW(path.c_str());
    if(attributes==INVALID_FILE_ATTRIBUTES || !(attributes&FILE_ATTRIBUTE_DIRECTORY)) return false;
    while(!path.empty()) {
        const auto value=GetFileAttributesW(path.c_str());
        if(value!=INVALID_FILE_ATTRIBUTES && (value&FILE_ATTRIBUTE_HIDDEN)) return true;
        const auto parent=path.parent_path();if(parent==path) break;path=parent;
    }
    return false;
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
    const auto* node=tree_node(item);
    for(const auto& [path,include]:app.hiddenTreeRules)
        if((!node || tree_path_within(path,node->path)) && include!=tree_included(item)) state=3;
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
    if(auto* node=tree_node(item)) std::erase_if(app.hiddenTreeRules,[&](const auto& rule) {return tree_path_within(rule.first,node->path);});
    else app.hiddenTreeRules.clear();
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
    if(message==WM_LBUTTONDOWN || message==WM_LBUTTONDBLCLK || message==WM_LBUTTONUP) {
        TVHITTESTINFO hit{};hit.pt={GET_X_LPARAM(l),GET_Y_LPARAM(l)};TreeView_HitTest(window,&hit);
        if(hit.hItem && (hit.flags&TVHT_ONITEMSTATEICON)) {
            if(message!=WM_LBUTTONUP) toggle_tree_check(hit.hItem);
            return 0;
        }
        if(message!=WM_LBUTTONUP && (hit.flags&(TVHT_ONITEMLABEL|TVHT_ONITEMICON))) app.treeCheckboxAction=false;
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
    // Windows provides themed unchecked, checked and mixed images for this
    // extended style. Do not combine it with TVS_CHECKBOXES (two states only).
    TreeView_SetExtendedStyle(app.tree,TVS_EX_PARTIALCHECKBOXES,TVS_EX_PARTIALCHECKBOXES);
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
    for(const auto& [path,include]:app.hiddenTreeRules) (include?plan.roots:plan.excluded).push_back(path);
    if(plan.roots.empty() && !app.treeCheckboxAction) {
        if(const auto* node=tree_node(TreeView_GetSelection(app.tree))) plan.roots.push_back(node->path);
    }
    return plan;
}
