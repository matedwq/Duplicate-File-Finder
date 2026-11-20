// Classic progress page and result hint, using the original captions/geometry.
constexpr UINT_PTR scanDisplayTimer=0xdf51;
void paint_scan_bar(HWND bar,HDC dc) {
    RECT rect{};GetClientRect(bar,&rect);
    auto brush=reinterpret_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    const auto old=SetDCBrushColor(dc,RGB(192,192,192));FillRect(dc,&rect,brush);
    InflateRect(&rect,-1,-1);SetDCBrushColor(dc,RGB(230,230,230));FillRect(dc,&rect,brush);
    const auto position=std::clamp<int>(static_cast<int>(SendMessageW(bar,PBM_GETPOS,0,0)),0,1000);
    rect.right=rect.left+MulDiv(rect.right-rect.left,position,1000);
    SetDCBrushColor(dc,app.scanPaused?RGB(214,203,20):RGB(46,179,39));FillRect(dc,&rect,brush);
    SetDCBrushColor(dc,old);
}
LRESULT CALLBACK scan_bar_proc(HWND window,UINT message,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR) {
    if(message==WM_PAINT) {PAINTSTRUCT paint{};HDC dc=BeginPaint(window,&paint);paint_scan_bar(window,dc);EndPaint(window,&paint);return 0;}
    if(message==WM_PRINTCLIENT) {paint_scan_bar(window,reinterpret_cast<HDC>(w));return 0;}
    if(message==WM_ERASEBKGND) return 1;
    if(message==WM_NCDESTROY) RemoveWindowSubclass(window,scan_bar_proc,2);
    return DefSubclassProc(window,message,w,l);
}
struct HintRun { std::wstring text; bool bold=false; };
std::vector<HintRun> result_hint_runs() {
    const auto [count,bytes]=duplicate_totals();
    return {{tr(L"Found ",L"Найдено ")},{format_count(count),true},
        {tr(L" duplicates ",L" дубликатов ")},{L"("+format_size(bytes)+L")",true},
        {tr(L". Select and delete one or more duplicates in each group, leaving at least one original file in every group.",
            L". Вы можете выбрать и удалить один или более дубликатов в каждой группе, оставив как минимум один (главный) файл в каждой группе.")}};
}
void draw_result_hint(HDC dc,RECT rect) {
    HBRUSH brush=CreateSolidBrush(RGB(255,255,243));FillRect(dc,&rect,brush);DeleteObject(brush);
    // AXHINTBARINFO is the original 50x36 asset. Its aspect ratio is preserved.
    draw_resource(dc,IDR_HINT_INFO,8,(rect.bottom-36)/2,50,36);
    rect.left=72;rect.right-=26;
    struct Piece {std::wstring text;bool bold;int x,y;};
    std::vector<Piece> pieces;
    TEXTMETRICW metrics{};SelectObject(dc,app.referenceFont);GetTextMetricsW(dc,&metrics);
    const int lineHeight=metrics.tmHeight+2,available=std::max(1L,rect.right-rect.left);
    int x=0,y=0;
    for(const auto& run:result_hint_runs()) {
        SelectObject(dc,run.bold?app.referenceBoldFont:app.referenceFont);
        std::size_t begin=0;
        while(begin<run.text.size()) {
            auto end=run.bold?run.text.size():run.text.find(L' ',begin);
            if(end==std::wstring::npos) end=run.text.size();
            else if(end<run.text.size()) ++end;
            auto word=run.text.substr(begin,end-begin);begin=end;
            SIZE extent{};GetTextExtentPoint32W(dc,word.c_str(),static_cast<int>(word.size()),&extent);
            if(x && x+extent.cx>available) {x=0;y+=lineHeight;}
            if(!x && word==L" ") continue;
            pieces.push_back({std::move(word),run.bold,x,y});x+=extent.cx;
        }
    }
    const int top=rect.top+std::max(0L,(rect.bottom-rect.top-y-lineHeight)/2);
    SetTextColor(dc,RGB(0,0,0));SetBkMode(dc,TRANSPARENT);
    for(const auto& piece:pieces) {
        SelectObject(dc,piece.bold?app.referenceBoldFont:app.referenceFont);
        ExtTextOutW(dc,rect.left+piece.x,top+piece.y,ETO_CLIPPED,&rect,piece.text.c_str(),static_cast<UINT>(piece.text.size()),nullptr);
    }
}
void draw_scan_button(const DRAWITEMSTRUCT& item) {
    HDC dc=item.hDC;RECT rect=item.rcItem;
    gradient(dc,rect,RGB(255,255,255),RGB(230,230,230));
    DrawEdge(dc,&rect,item.itemState&ODS_SELECTED?EDGE_SUNKEN:EDGE_RAISED,BF_RECT);
    const int offset=(item.itemState&ODS_SELECTED)?1:0;
    const int x=(rect.left+rect.right)/2+offset,y=(rect.top+rect.bottom)/2+offset;
    HBRUSH ink=CreateSolidBrush(item.itemState&ODS_DISABLED?RGB(165,165,165):RGB(75,75,75));
    if(item.CtlID==IDC_STOP) {RECT square{x-4,y-4,x+4,y+4};FillRect(dc,&square,ink);}
    else if(app.scanPaused) {
        auto oldBrush=SelectObject(dc,ink),oldPen=SelectObject(dc,GetStockObject(NULL_PEN));
        POINT triangle[]={{x-3,y-5},{x+3,y},{x-3,y+5}};Polygon(dc,triangle,3);
        SelectObject(dc,oldBrush);SelectObject(dc,oldPen);
    } else {
        RECT left{x-4,y-4,x-1,y+4},right{x+1,y-4,x+4,y+4};FillRect(dc,&left,ink);FillRect(dc,&right,ink);
    }
    DeleteObject(ink);
    if((item.itemState&ODS_FOCUS) && !(item.itemState&ODS_NOFOCUSRECT)) {InflateRect(&rect,-3,-3);DrawFocusRect(dc,&rect);}
}
std::uint64_t scan_elapsed_seconds(ULONGLONG now=GetTickCount64()) {
    if(!app.scanStarted) return 0;
    const auto end=app.scanPaused?app.pauseStarted:now;
    return end>=app.scanStarted+app.pausedMs?(end-app.scanStarted-app.pausedMs)/1000:0;
}
void set_scan_text(int id,const std::wstring& text) {
    HWND control=GetDlgItem(app.window,id);if(!control) return;
    std::wstring old(GetWindowTextLengthW(control)+1,L'\0');
    old.resize(GetWindowTextW(control,old.data(),static_cast<int>(old.size())));
    if(old!=text) SetWindowTextW(control,text.c_str());
}
void display_progress(const dff::Progress& progress) {
    app.progress=progress;if(app.page!=4) return;
    const bool enumerating=progress.stage==dff::Stage::enumerating;
    const bool sampling=progress.stage==dff::Stage::sampling;
    const auto location=app.cancel.load()?std::wstring(tr(L"Stopping...",L"Остановка...")):
        app.scanPaused?std::wstring(tr(L"Paused",L"Приостановлено")):
        progress.currentPath.empty()?std::wstring(tr(L"Scanning...",L"Поиск файлов...")):progress.currentPath.wstring();
    set_scan_text(IDC_STATUS,location);
    const auto stage=enumerating?tr(L"Scanning folders (step 1/3)",L"Поиск файлов (Этап 1 из 3)"):
        sampling?tr(L"Comparing file attributes (step 2/3)",L"Проверка заголовков (Этап 2 из 3)"):
        tr(L"Comparing file checksums (step 3/3)",L"Полная проверка (Этап 3 из 3)");
    set_scan_text(IDC_SCAN_STAGE,stage);
    const auto completed=enumerating?progress.directoriesCompleted:progress.completed;
    const auto total=enumerating?progress.directoriesFound:progress.total;
    std::wstring count=enumerating?tr(L"Scanning directory ",L"Отсканировано директорий "):tr(L"Processing file ",L"Отсканировано файлов ");
    count+=format_count(completed)+tr(L" out of ",L" из ")+format_count(total);
    if(progress.stage==dff::Stage::hashing && progress.bytesTotal)
        count+=L" — "+format_size(progress.bytesCompleted)+tr(L" out of ",L" из ")+format_size(progress.bytesTotal);
    set_scan_text(IDC_SCAN_COUNT,count);
    const auto seconds=scan_elapsed_seconds();
    set_scan_text(IDC_SCAN_ELAPSED,tr(L"Elapsed time: ",L"Прошло ")+std::to_wstring(seconds/3600)+tr(L" hr ",L" ч ")+
        std::to_wstring(seconds/60%60)+tr(L" min ",L" мин ")+std::to_wstring(seconds%60)+tr(L" sec",L" сек"));
    const auto numerator=progress.stage==dff::Stage::hashing && progress.bytesTotal?progress.bytesCompleted:completed;
    const auto denominator=progress.stage==dff::Stage::hashing && progress.bytesTotal?progress.bytesTotal:total;
    const double fraction=denominator?std::min(1.0,static_cast<double>(numerator)/denominator):0;
    int position=enumerating?static_cast<int>(fraction*332):sampling?333+static_cast<int>(fraction*332):
        progress.stage==dff::Stage::hashing?666+static_cast<int>(fraction*266):
        progress.stage==dff::Stage::verifying?933+static_cast<int>(fraction*66):1000;
    app.scanPosition=std::max(app.scanPosition,position);
    if(HWND bar=GetDlgItem(app.window,IDC_PROGRESS)) {
        const auto state=app.scanPaused?PBST_PAUSED:PBST_NORMAL;
        const bool changed=SendMessageW(bar,PBM_GETSTATE,0,0)!=state || SendMessageW(bar,PBM_GETPOS,0,0)!=app.scanPosition;
        SendMessageW(bar,PBM_SETSTATE,state,0);
        if(changed) {SendMessageW(bar,PBM_SETPOS,app.scanPosition,0);InvalidateRect(bar,nullptr,FALSE);}
    }
    const auto pauseLabel=app.scanPaused?tr(L"Resume",L"Возобновить"):tr(L"Pause",L"Пауза");
    set_scan_text(IDC_SCAN_PAUSE,pauseLabel);
    if(app.scanTips) {
        TOOLINFOW tip{sizeof(tip)};tip.hwnd=app.window;tip.uId=reinterpret_cast<UINT_PTR>(GetDlgItem(app.window,IDC_SCAN_PAUSE));
        tip.lpszText=const_cast<LPWSTR>(pauseLabel);SendMessageW(app.scanTips,TTM_UPDATETIPTEXTW,0,reinterpret_cast<LPARAM>(&tip));
    }
    if(app.status) SendMessageW(app.status,SB_SETTEXTW,0,reinterpret_cast<LPARAM>(app.scanPaused?tr(L"Paused",L"Приостановлено"):stage));
}
void build_scan_progress(int x,int y,int width) {
    for(int id:{IDC_SECTION_CAPTION,IDC_SECTION_LINE}) ShowWindow(GetDlgItem(app.window,id),SW_HIDE);
    control(0,L"STATIC",L"",SS_LEFT|SS_PATHELLIPSIS|SS_NOPREFIX,x,y+97,width,17,IDC_STATUS);
    HWND bar=control(0,PROGRESS_CLASSW,L"",PBS_SMOOTH,x,y+117,width,14,IDC_PROGRESS);
    SetWindowSubclass(bar,scan_bar_proc,2,0);
    SendMessageW(bar,PBM_SETRANGE32,0,1000);
    control(0,L"STATIC",L"",SS_LEFT|SS_NOPREFIX,x,y+142,width-60,17,IDC_SCAN_STAGE);
    control(0,L"STATIC",L"",SS_LEFT|SS_NOPREFIX,x,y+162,width,17,IDC_SCAN_COUNT);
    control(0,L"STATIC",L"",SS_LEFT|SS_NOPREFIX,x,y+182,width,17,IDC_SCAN_ELAPSED);
    button(IDC_SCAN_PAUSE,L"Pause",L"Пауза",x+width-45,y+141,20,20,BS_OWNERDRAW);
    button(IDC_STOP,L"Stop",L"Остановить",x+width-20,y+141,20,20,BS_OWNERDRAW);
    app.scanTips=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,
        CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,app.window,nullptr,app.instance,nullptr);
    if(app.scanTips) {
        app.controls.push_back(app.scanTips);
        for(int id:{IDC_SCAN_PAUSE,IDC_STOP}) {
            TOOLINFOW tip{sizeof(tip)};tip.uFlags=TTF_IDISHWND|TTF_SUBCLASS;tip.hwnd=app.window;
            tip.uId=reinterpret_cast<UINT_PTR>(GetDlgItem(app.window,id));
            tip.lpszText=const_cast<LPWSTR>(id==IDC_SCAN_PAUSE?tr(L"Pause",L"Пауза"):tr(L"Stop",L"Остановить"));
            SendMessageW(app.scanTips,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tip));
        }
    }
    for(int id:{IDC_SCAN_PAUSE,IDC_STOP}) EnableWindow(GetDlgItem(app.window,id),!app.cancel.load());
    for(int id:{IDC_STATUS,IDC_SCAN_STAGE,IDC_SCAN_COUNT,IDC_SCAN_ELAPSED})
        SendDlgItemMessageW(app.window,id,WM_SETFONT,reinterpret_cast<WPARAM>(app.referenceFont),FALSE);
    display_progress(app.progress);
}
void toggle_scan_pause() {
    if(!app.working || app.cancel.load()) return;
    if(app.scanPaused) {
        app.pausedMs+=GetTickCount64()-app.pauseStarted;app.scanPaused=false;app.scanControl.resume();
    } else {
        app.pauseStarted=GetTickCount64();app.scanPaused=true;app.scanControl.pause();
    }
    InvalidateRect(GetDlgItem(app.window,IDC_SCAN_PAUSE),nullptr,FALSE);
    display_progress(app.progress);
}
void stop_scan() {
    if(!app.working) return;
    app.cancel=true;
    if(app.scanPaused) {app.pausedMs+=GetTickCount64()-app.pauseStarted;app.scanPaused=false;}
    app.scanControl.resume();
    EnableWindow(GetDlgItem(app.window,IDC_SCAN_PAUSE),FALSE);EnableWindow(GetDlgItem(app.window,IDC_STOP),FALSE);
    display_progress(app.progress);
}
