// Included inside the application namespace, after the classic drawing helpers.
constexpr UINT WM_DELETE_START = WM_APP + 20;
constexpr UINT WM_DELETE_DONE = WM_APP + 21;
constexpr UINT deletionRefreshMs = 500;
constexpr std::size_t deletionPublishBatch = 64;

struct DeletionTask {
    struct Item { const dff::File* file{}; const dff::File* keeper{}; };
    std::vector<Item> items;
    std::vector<const dff::File*> validate;
    std::atomic_bool cancel{false}, done{false}, validating{true};
    std::atomic_size_t completed{0}, validated{0}, removed{0}, failed{0};
    // GUI-only cache; the worker publishes numeric snapshots, never filenames.
    std::size_t shownCount=static_cast<std::size_t>(-1);
    bool shownChecking=false;
    int shownPosition=-1;
    std::thread worker;
    HWND dialog{};
    bool recycle=false, stopped=false, validationFailed=false, startFailed=false;
};

void center_dialog(HWND dialog) {
    RECT parent{}, bounds{}; GetWindowRect(GetParent(dialog), &parent); GetWindowRect(dialog, &bounds);
    SetWindowPos(dialog,nullptr,parent.left+(parent.right-parent.left-(bounds.right-bounds.left))/2,
        parent.top+(parent.bottom-parent.top-(bounds.bottom-bounds.top))/2,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    SendMessageW(dialog, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(LoadIconW(app.instance,MAKEINTRESOURCEW(IDI_MAIN))));
}

void paint_dialog_background(HWND dialog,HDC dc) {
    RECT rect{}; GetClientRect(dialog,&rect); FillRect(dc,&rect,GetSysColorBrush(COLOR_3DFACE));
    HWND button=GetDlgItem(dialog,IDC_DELETE_STOP);
    if(!button) button=GetDlgItem(dialog,IDOK);
    RECT footer{};GetWindowRect(button,&footer);MapWindowPoints(nullptr,dialog,reinterpret_cast<POINT*>(&footer),2);
    rect.bottom=footer.top-12;FillRect(dc,&rect,app.background);
}

INT_PTR CALLBACK delete_message_proc(HWND dialog,UINT message,WPARAM w,LPARAM l) {
    if(message==WM_INITDIALOG) {
        apply_dialog_font(dialog);
        SetDlgItemTextW(dialog,IDC_DELETE_MESSAGE,reinterpret_cast<const wchar_t*>(l));
        // Error and cancellation details may need more lines than the normal
        // success notification. Grow the body rather than clipping the report.
        HWND label=GetDlgItem(dialog,IDC_DELETE_MESSAGE);
        RECT bounds{};GetWindowRect(label,&bounds);MapWindowPoints(nullptr,dialog,reinterpret_cast<POINT*>(&bounds),2);
        RECT text{0,0,bounds.right-bounds.left,0};HDC dc=GetDC(label);
        auto font=SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(label,WM_GETFONT,0,0)));
        DrawTextW(dc,reinterpret_cast<const wchar_t*>(l),-1,&text,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);
        SelectObject(dc,font);ReleaseDC(label,dc);
        const int extra=std::max(0L,text.bottom-(bounds.bottom-bounds.top));
        if(extra) {
            SetWindowPos(label,nullptr,0,0,bounds.right-bounds.left,bounds.bottom-bounds.top+extra,SWP_NOMOVE|SWP_NOZORDER);
            for(int id:{IDOK,IDCANCEL}) if(HWND button=GetDlgItem(dialog,id)) {
                RECT r{};GetWindowRect(button,&r);MapWindowPoints(nullptr,dialog,reinterpret_cast<POINT*>(&r),2);
                SetWindowPos(button,nullptr,r.left,r.top+extra,0,0,SWP_NOSIZE|SWP_NOZORDER);
            }
            RECT r{};GetWindowRect(dialog,&r);
            SetWindowPos(dialog,nullptr,0,0,r.right-r.left,r.bottom-r.top+extra,SWP_NOMOVE|SWP_NOZORDER);
        }
        center_dialog(dialog);
        SetDlgItemTextW(dialog,IDOK,L"OK");
        if(GetDlgItem(dialog,IDCANCEL)) SetDlgItemTextW(dialog,IDCANCEL,tr(L"Cancel",L"Отмена"));
        SendDlgItemMessageW(dialog,IDC_DELETE_INFO_ICON,STM_SETICON,reinterpret_cast<WPARAM>(LoadIconW(nullptr,IDI_INFORMATION)),0);
        return TRUE;
    }
    if(message==WM_PAINT) { PAINTSTRUCT paint{};HDC dc=BeginPaint(dialog,&paint);paint_dialog_background(dialog,dc);EndPaint(dialog,&paint);return TRUE; }
    if(message==WM_CTLCOLORSTATIC) { SetBkColor(reinterpret_cast<HDC>(w),RGB(255,255,255));return reinterpret_cast<INT_PTR>(app.background); }
    if(message==WM_COMMAND && (LOWORD(w)==IDOK || LOWORD(w)==IDCANCEL)) { EndDialog(dialog,LOWORD(w));return TRUE; }
    if(message==WM_CLOSE) { EndDialog(dialog,IDCANCEL);return TRUE; }
    return FALSE;
}

void run_deletion(DeletionTask& task) noexcept {
    const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    std::size_t validated=0,completed=0,removedCount=0,failedCount=0;
    try {
        for(const auto* file:task.validate) {
            if(task.cancel.load(std::memory_order_relaxed)) { task.stopped=true;break; }
            if(!dff::unchanged(*file)) { task.validationFailed=true;break; }
            if(++validated % deletionPublishBatch == 0) task.validated.store(validated,std::memory_order_relaxed);
        }
        task.validated.store(validated,std::memory_order_relaxed);
        if(!task.stopped && !task.validationFailed) {
            task.validating=false;
            for(const auto& item:task.items) {
                if(task.cancel.load(std::memory_order_relaxed)) { task.stopped=true;break; }
                bool removed=false;
                if(dff::unchanged(*item.file) && dff::unchanged(*item.keeper)) {
                    if(task.recycle && SUCCEEDED(initialized)) {
                        std::wstring multi=item.file->path.native();multi.push_back(L'\0');multi.push_back(L'\0');
                        SHFILEOPSTRUCTW operation{};operation.hwnd=task.dialog;operation.wFunc=FO_DELETE;
                        operation.pFrom=multi.c_str();operation.fFlags=FOF_ALLOWUNDO|FOF_NOCONFIRMATION|FOF_SILENT|FOF_NOERRORUI;
                        removed=SHFileOperationW(&operation)==0 && !operation.fAnyOperationsAborted;
                    } else if(!task.recycle) removed=DeleteFileW(item.file->path.c_str())!=FALSE;
                }
                if(removed) ++removedCount;else ++failedCount;
                if(++completed % deletionPublishBatch == 0) task.completed.store(completed,std::memory_order_relaxed);
            }
        }
    } catch(...) { task.startFailed=true; }
    task.validated.store(validated,std::memory_order_relaxed);
    task.completed.store(completed,std::memory_order_relaxed);
    task.removed.store(removedCount,std::memory_order_relaxed);
    task.failed.store(failedCount,std::memory_order_relaxed);
    if(SUCCEEDED(initialized)) CoUninitialize();
    task.done=true;
    if(task.dialog) PostMessageW(task.dialog,WM_DELETE_DONE,0,0);
}

void update_delete_progress(HWND dialog,DeletionTask& task) {
    const bool checking=task.validating.load();
    const auto total=checking?task.validate.size():task.items.size();
    const auto count=checking?task.validated.load(std::memory_order_relaxed):task.completed.load(std::memory_order_relaxed);
    if(count==task.shownCount && checking==task.shownChecking) return;
    task.shownCount=count;task.shownChecking=checking;
    // Arrays and file records remain immutable until the worker has joined.
    // Show one sampled name per timer tick, not one copied string per file.
    std::wstring path;
    if(total) {
        const auto index=std::min(count,total-1);
        const auto* file=checking?task.validate[index]:task.items[index].file;
        if(checking) path=tr(L"Checking: ",L"Проверка: ");
        path+=file->path.native();
    }
    SetDlgItemTextW(dialog,IDC_DELETE_PATH,path.c_str());
    const int position=total?static_cast<int>(std::min<std::size_t>(1000,count*1000/total)):0;
    if(position!=task.shownPosition) {
        SendDlgItemMessageW(dialog,IDC_DELETE_BAR,PBM_SETPOS,position,0);
        task.shownPosition=position;
    }
}

INT_PTR CALLBACK delete_progress_proc(HWND dialog,UINT message,WPARAM w,LPARAM l) {
    auto* task=reinterpret_cast<DeletionTask*>(GetWindowLongPtrW(dialog,DWLP_USER));
    if(message==WM_INITDIALOG) {
        task=reinterpret_cast<DeletionTask*>(l);task->dialog=dialog;SetWindowLongPtrW(dialog,DWLP_USER,l);
        apply_dialog_font(dialog);
        center_dialog(dialog);SetDlgItemTextW(dialog,IDC_DELETE_STOP,tr(L"Stop",L"Стоп"));
        SendDlgItemMessageW(dialog,IDC_DELETE_BAR,PBM_SETRANGE32,0,1000);
        update_delete_progress(dialog,*task);
        SetTimer(dialog,1,deletionRefreshMs,nullptr);PostMessageW(dialog,WM_DELETE_START,0,0);return TRUE;
    }
    if(message==WM_DELETE_START && task) {
        UpdateWindow(dialog);
        try { task->worker=std::thread([task]{run_deletion(*task);}); }
        catch(...) { task->startFailed=true;task->done=true;PostMessageW(dialog,WM_DELETE_DONE,0,0); }
        return TRUE;
    }
    if((message==WM_DELETE_DONE || message==WM_TIMER) && task) {
        if(task->done.load()) {
            if(task->worker.joinable()) task->worker.join();
            KillTimer(dialog,1);EndDialog(dialog,IDOK);
        } else update_delete_progress(dialog,*task);
        return TRUE;
    }
    if((message==WM_COMMAND && (LOWORD(w)==IDC_DELETE_STOP || LOWORD(w)==IDCANCEL)) || message==WM_CLOSE) {
        if(task) task->cancel=true;
        EnableWindow(GetDlgItem(dialog,IDC_DELETE_STOP),FALSE);
        SetDlgItemTextW(dialog,IDC_DELETE_STOP,tr(L"Stopping...",L"Остановка..."));return TRUE;
    }
    if(message==WM_PAINT) { PAINTSTRUCT paint{};HDC dc=BeginPaint(dialog,&paint);paint_dialog_background(dialog,dc);EndPaint(dialog,&paint);return TRUE; }
    if(message==WM_CTLCOLORSTATIC) { SetBkColor(reinterpret_cast<HDC>(w),RGB(255,255,255));return reinterpret_cast<INT_PTR>(app.background); }
    if(message==WM_DRAWITEM && w==IDC_DELETE_BANNER) {
        const auto* item=reinterpret_cast<DRAWITEMSTRUCT*>(l);const auto dc=item->hDC;const int saved=SaveDC(dc);RECT rect=item->rcItem;
        gradient(dc,rect,RGB(15,117,199),RGB(0,74,140));
        HPEN pen=CreatePen(PS_SOLID,1,RGB(43,134,200));auto old=SelectObject(dc,pen);
        for(int offset: {16,40,47,73}) {MoveToEx(dc,rect.right-offset-35,0,nullptr);LineTo(dc,rect.right-offset,rect.bottom);}
        SelectObject(dc,old);DeleteObject(pen);SelectObject(dc,app.boldFont);SetTextColor(dc,RGB(255,255,255));SetBkMode(dc,TRANSPARENT);rect.left+=12;
        DrawTextW(dc,tr(L"Deleting selected files",L"Удаляются выбранные файлы"),-1,&rect,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
        RestoreDC(dc,saved);return TRUE;
    }
    return FALSE;
}
