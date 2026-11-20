void pump_for(DWORD milliseconds) {
    const auto end=GetTickCount64()+milliseconds;
    while(GetTickCount64()<end) {pump();Sleep(2);}
}
std::wstring scan_label(int id) {
    wchar_t text[32768]{};GetDlgItemTextW(app.window,id,text,32768);return text;
}
struct ScanNotice {
    const std::size_t start=test_notifications::messages.size();
    const bool previous=test_notifications::automatic;
    ScanNotice() {test_notifications::automatic=true;}
    ~ScanNotice() {test_notifications::automatic=previous;}
    std::size_t seen() const {return test_notifications::messages.size()-start;}
};

void wait_scan() {
    const auto end=GetTickCount64()+15000;
    while(app.working && GetTickCount64()<end) {pump();Sleep(2);}
    if(app.working) {app.cancel=true;app.scanControl.resume();}
    require_gui(!app.working,"Scan did not finish after resume/stop");
}
void test_scan_progress(const std::filesystem::path& root,HWND window,const std::filesystem::path& artifacts) {
    std::cerr<<"STAGE classic hint and scan fixtures\n";
    ScanNotice notice;
    const auto folder=root/L"scan-progress";
    const auto photos=photo_fixture::create(folder,false);
    LOGFONTW normal{},bold{};GetObjectW(app.referenceFont,sizeof(normal),&normal);GetObjectW(app.referenceBoldFont,sizeof(bold),&bold);
    require_gui(std::wstring(normal.lfFaceName)==L"Tahoma" && normal.lfHeight==-11 && bold.lfWeight==FW_BOLD && bold.lfHeight==normal.lfHeight,
        "Classic progress/hint fonts differ from the reference");
    // A fixed display fixture makes the typography and icon directly comparable
    // with the supplied 6402 / 401.98 MB reference, without creating 6403 files.
    app.results={};app.results.groups.resize(1);
    auto& group=app.results.groups[0];group.files.resize(6403);group.size=421506580;group.physicalCopies=2;
    app.deletionFinished=false;rebuild_rows();app.page=5;sort_results();make_menu();layout();pump();
    for(bool russian:{true,false}) {
        app.language=russian?Language::russian:Language::english;draw_page();pump();
        HWND hint=GetDlgItem(window,IDC_RESULTS_HINT);require_gui(hint!=nullptr,"Results hint missing");
        Capture picture(hint);picture.save(artifacts/(russian?L"hint-ru.bmp":L"hint-en.bmp"));
        int ink=0;
        for(int y=12;y<48;++y) for(int x=8;x<16;++x) {
            const auto c=picture.pixel(x,y);
            if(GetBValue(c)>GetRValue(c)+8 || GetRValue(c)<170) ++ink;
        }
        require_gui(ink>8,"Original hint icon is missing or retains its old large left margin");
    }
    app.results={};app.page=0;draw_page();
    set_tree_checked(TreeView_GetRoot(app.tree),false);
    const auto directory=find_tree_path(folder);require_gui(directory!=nullptr,"Scan fixture missing in native tree");
    // TEMP can use RUNNER~1 while native enumeration uses runneradmin. Compare
    // the same spelling selected from the tree, as the application does.
    const auto nativeFolder=tree_node(directory)->path;
    std::set<std::set<std::filesystem::path>> expected;
    for(const auto& group:photos.groups) {
        std::set<std::filesystem::path> paths;
        for(const auto& path:group) paths.insert(nativeFolder/path.lexically_relative(folder));
        expected.insert(std::move(paths));
    }
    TreeView_SelectItem(app.tree,directory);
    for(bool russian:{true,false}) {
        std::cerr<<"STAGE scan pause/resume language="<<russian<<'\n';
        app.language=russian?Language::russian:Language::english;app.options.workers=8;app.options.fileTypeFilter=false;
        app.page=0;draw_page();begin_scan();
        SendMessageW(GetDlgItem(window,IDC_SCAN_PAUSE),BM_CLICK,0,0);
        require_gui(app.working && app.scanPaused && app.scanControl.paused(),"Pause button did not pause the real scan");
        pump_for(150);
        const auto snapshot=app.progress;
        pump_for(150);
        require_gui(app.working && app.progress.stage==snapshot.stage && app.progress.completed==snapshot.completed && app.progress.bytesCompleted==snapshot.bytesCompleted,
            "Work continued while the UI reported a paused scan");
        // Visual reference fixture while the real worker is safely paused.
        auto sample=app.progress;sample.stage=dff::Stage::enumerating;sample.directoriesCompleted=909;sample.directoriesFound=9992;
        app.scanStarted=GetTickCount64()-61000;app.pauseStarted=GetTickCount64();app.pausedMs=0;
        display_progress(sample);pump();
        require_gui(scan_label(IDC_STATUS)==(russian?L"Приостановлено":L"Paused") && scan_label(IDC_SCAN_COUNT).find(L"909")!=std::wstring::npos &&
            scan_label(IDC_SCAN_COUNT).find(L"9 992")!=std::wstring::npos && scan_label(IDC_SCAN_ELAPSED).find(russian?L"0 ч 1 мин 1 сек":L"0 hr 1 min 1 sec")!=std::wstring::npos,
            "Paused captions, directory count or elapsed time differ from the reference");
        require_gui(SendDlgItemMessageW(window,IDC_PROGRESS,PBM_GETSTATE,0,0)==PBST_PAUSED,"Paused progress bar is not yellow");
        Capture pausedBar(GetDlgItem(window,IDC_PROGRESS));
        require_gui(pausedBar.pixel(2,pausedBar.height/2)==RGB(214,203,20),"Paused progress fill was not painted yellow");
        require_gui(!GetDlgItem(window,IDC_BACK) && !GetDlgItem(window,IDC_NEXT),"Wizard footer buttons remain on the classic progress page");
        RECT stage{},pause{},stop{},bar{};
        GetWindowRect(GetDlgItem(window,IDC_SCAN_STAGE),&stage);GetWindowRect(GetDlgItem(window,IDC_SCAN_PAUSE),&pause);
        GetWindowRect(GetDlgItem(window,IDC_STOP),&stop);GetWindowRect(GetDlgItem(window,IDC_PROGRESS),&bar);
        require_gui(pause.right<stop.left && pause.top<stage.bottom && pause.bottom>stage.top && bar.bottom<pause.top && stop.right==bar.right,
            "Pause/stop icons are not aligned beside the stage below the progress bar");
        Capture(window).save(artifacts/(russian?L"scan-paused-ru.bmp":L"scan-paused-en.bmp"));
        const auto elapsed=scan_elapsed_seconds();pump_for(100);
        require_gui(scan_elapsed_seconds()==elapsed,"Elapsed active time increased while paused");
        MoveWindow(window,0,0,1320,780,TRUE);pump();
        require_gui(app.scanPaused && scan_label(IDC_SCAN_PAUSE)==(russian?L"Возобновить":L"Resume"),"Resize lost the pause/resume state");
        SendMessageW(GetDlgItem(window,IDC_SCAN_PAUSE),BM_CLICK,0,0);
        require_gui(!app.scanPaused && !app.scanControl.paused(),"Resume did not release worker threads");
        wait_scan();
        std::cerr<<"STAGE scan resumed and completed language="<<russian<<'\n';
        require_gui(notice.seen()==0,"An unexpected notice interrupted pause/resume");
        std::set<std::set<std::filesystem::path>> found;
        for(const auto& result:app.results.groups) {
            std::set<std::filesystem::path> paths;for(const auto& file:result.files) paths.insert(file.path);found.insert(std::move(paths));
        }
        if(app.page!=5 || found!=expected || app.results.unreadable || app.results.examined!=photos.names)
            std::cerr<<"Resumed scan: page="<<app.page<<" files="<<app.results.examined<<" groups="<<found.size()<<" unreadable="<<app.results.unreadable<<" root="<<nativeFolder<<'\n';
        require_gui(app.page==5 && found==expected && !app.results.unreadable && app.results.examined==photos.names,"Resume changed complete PNG/JPG results");
        SendMessageW(window,WM_COMMAND,IDC_SEARCH_AGAIN,0);pump();
    }
    app.language=Language::russian;
    // Stop must work while the worker is paused. The normal cancellation notice
    // is recorded at the OS API boundary; its wording and completed UI state are checked.
    std::cerr<<"STAGE scan stop while paused\n";
    begin_scan();SendMessageW(GetDlgItem(window,IDC_SCAN_PAUSE),BM_CLICK,0,0);
    SendMessageW(GetDlgItem(window,IDC_STOP),BM_CLICK,0,0);wait_scan();
    require_gui(notice.seen()==1 && test_notifications::messages.back()==L"Поиск остановлен.","Scan cancellation notice is missing or has the wrong text");
    require_gui(app.results.cancelled && !app.scanControl.paused() && app.page==3,"Stop hung or returned partial duplicate groups from a paused scan");
    std::cerr<<"STAGE scan close while paused\n";
    app.page=0;draw_page();begin_scan();SendMessageW(GetDlgItem(window,IDC_SCAN_PAUSE),BM_CLICK,0,0);
    SendMessageW(window,WM_CLOSE,0,0);wait_scan();
    require_gui(!IsWindow(window) && !app.worker.joinable(),"Closing a paused scan hung the application");
    std::cout<<"Classic hint and scan progress passed: RU/EN, directory/byte counters, elapsed pause, native pause/resume/stop controls, resize and close while paused\n";
}
