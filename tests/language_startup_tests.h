std::wstring native_text(HWND window) {
    std::wstring value(GetWindowTextLengthW(window)+1,L'\0');
    value.resize(GetWindowTextW(window,value.data(),static_cast<int>(value.size())));return value;
}
void verify_startup_rules(HWND window) {
    HWND band=GetDlgItem(window,IDC_SECTION_BAR),line=GetDlgItem(window,IDC_SECTION_LINE),caption=GetDlgItem(window,IDC_SECTION_CAPTION);
    require_gui(band && line && caption,"Startup separators or caption are missing");
    RECT bounds{};GetClientRect(band,&bounds);
    HDC dc=GetDC(band);
    const auto top=GetPixel(dc,1,0),bottom=GetPixel(dc,1,bounds.bottom-1),inside=GetPixel(dc,1,bounds.bottom/2);
    ReleaseDC(band,dc);
    require_gui(top==GetSysColor(COLOR_3DFACE) && inside==top && bottom==GetSysColor(COLOR_3DSHADOW),
        "The grey band has an extra top outline or is missing its bottom outline");
    dc=GetDC(line);const auto rule=GetPixel(dc,1,0);ReleaseDC(line,dc);
    require_gui(rule==GetSysColor(COLOR_3DSHADOW),"First-paint thin rule blends into the background");
    RECT text{},edge{};GetWindowRect(caption,&text);GetWindowRect(line,&edge);
    require_gui(text.bottom==edge.top-5,"Caption has not been raised clear of the separator");
    RedrawWindow(band,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_UPDATENOW);
    dc=GetDC(band);
    const bool same=GetPixel(dc,1,0)==top && GetPixel(dc,1,bounds.bottom-1)==bottom;
    ReleaseDC(band,dc);require_gui(same,"Separator appearance changes after repaint");
}
void test_language_startup(const std::filesystem::path& root,HWND window,const std::filesystem::path& artifacts) {
    require_gui(app.language==Language::english && native_text(GetDlgItem(window,IDC_ALL_TYPES))==L"Look for all file types",
        "A fresh application did not start in English");
    SetWindowPos(window,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);pump();
    verify_startup_rules(window);Capture(window).save(artifacts/L"startup-en.bmp");
    app.settingsFile=root/L"language-test.ini";
    read_settings();require_gui(app.language==Language::english,"A missing language setting did not default to English");
    for(const auto& value:std::vector<std::pair<const wchar_t*,Language>>{{L"ru",Language::russian},{L"de",Language::german},{L"en",Language::english},{L"unknown",Language::english}}) {
        WritePrivateProfileStringW(L"General",L"Language",value.first,app.settingsFile.c_str());
        read_settings();require_gui(app.language==value.second,"Saved language was overwritten or an unknown language did not fall back to English");
    }
    const HMENU menu=app.menu;
    {
        DialogAnswer answer(window,IDOK);
        answer.onComplete=[&](HWND dialog) {
            require_gui(SendDlgItemMessageW(dialog,IDC_LANGUAGE,CB_GETCOUNT,0,0)==3,"Language selector does not contain three languages");
            SendDlgItemMessageW(dialog,IDC_LANGUAGE,CB_SETCURSEL,2,0);SendMessageW(dialog,WM_COMMAND,IDOK,0);
        };
        SendMessageW(window,WM_COMMAND,IDM_SETTINGS,0);pump();
        require_gui(!answer.unexpected && app.language==Language::german,"Selecting Deutsch in settings did not apply German");
    }
    app.language=Language::english;read_settings();require_gui(app.language==Language::german,"German was not persisted");
    require_gui(app.menu==menu,"Language change replaced the root menu");
    wchar_t fileMenu[80]{};GetMenuStringW(menu,0,fileMenu,80,MF_BYPOSITION);
    require_gui(std::wstring(fileMenu)==L"Datei","German menu remained in English/Russian");
    for(const auto language:{Language::english,Language::russian,Language::german}) {
        app.language=language;app.page=0;refresh_page();pump();verify_startup_rules(window);
    }
    app.language=Language::german;
    const wchar_t* titles[]={L"Dateiduplikate suchen",L"Suchkriterien auswählen",L"Suchkriterien auswählen",L"Löschmethode auswählen"};
    for(int page=0;page<4;++page) {
        app.page=page;refresh_page();pump();
        require_gui(native_text(GetDlgItem(window,IDC_PAGE_TITLE))==titles[page],"A German wizard page is untranslated");
        if(page==0) require_gui(native_text(GetDlgItem(window,IDC_ALL_TYPES))==L"Alle Dateitypen durchsuchen","German file types are untranslated");
        if(page==2) require_gui(native_text(GetDlgItem(window,IDC_IGNORE_NAMES))==L"Dateinamen ignorieren","German search options are untranslated");
        if(page==3) require_gui(native_text(GetDlgItem(window,IDC_DELETE_PERMANENT))==L"Unwiderruflich","German deletion options are untranslated");
        Capture(window).save(artifacts/(L"wizard-de-"+std::to_wstring(page)+L".bmp"));
    }
    {
        DialogAnswer answer(window,IDCANCEL);bool seen=false;
        answer.onComplete=[&](HWND dialog) {
            seen=true;require_gui(native_text(dialog)==L"Programmeinstellungen" && native_text(GetDlgItem(dialog,IDC_SHOW_HIDDEN))==L"Versteckte Ordner anzeigen" &&
                SendDlgItemMessageW(dialog,IDC_LANGUAGE,CB_GETCURSEL,0,0)==2,"German settings are untranslated or language selection is stale");
            Capture(dialog).save(artifacts/L"settings-de.bmp");
        };
        SendMessageW(window,WM_COMMAND,IDM_SETTINGS,0);require_gui(seen && !answer.unexpected,"German settings dialog failed");
    }
    {
        DialogAnswer answer(window,IDOK);bool seen=false;
        answer.onComplete=[&](HWND dialog) {
            seen=true;
            require_gui(native_text(dialog)==L"Über das Programm" && native_text(GetDlgItem(dialog,IDC_ABOUT_AUTHOR))==L"Autor: matedwq","German About title or author is incorrect");
#ifdef DFF_ARM64
            constexpr auto architecture = L" ARM64";
#else
            constexpr auto architecture = L" AMD64";
#endif
            require_gui(native_text(GetDlgItem(dialog,IDC_ABOUT_INFO)).ends_with(architecture) &&
                        native_text(GetDlgItem(dialog,IDC_ABOUT_DESCRIPTION))==L"Lizenz: MIT (Projektcode)" &&
                        native_text(GetDlgItem(dialog,IDC_ABOUT_LICENSE))==dff_mit_license &&
                        SendDlgItemMessageW(dialog,IDC_ABOUT_LICENSE,EM_GETSEL,0,0)==0,
                        "About build architecture or German description is incorrect");
            require_gui(native_text(GetDlgItem(dialog,IDC_ABOUT_NOTICE)).empty(),"Unexpected German About notice");
            Capture(dialog).save(artifacts/L"about-de.bmp");
        };
        SendMessageW(window,WM_COMMAND,IDM_ABOUT,0);require_gui(seen && !answer.unexpected,"German About dialog failed");
    }
    require_gui(format_count(6402)==L"6.402" && format_size(421506580)==L"401,98 MB","German number formatting is inconsistent");
    const auto folder=root/L"german-photos";const auto photos=photo_fixture::create(folder,false);
    app.page=0;app.showHiddenFolders=true;refresh_tree();
    auto item=find_tree_path(folder);require_gui(item!=nullptr,"German scan fixture missing in native tree");
    set_tree_checked(TreeView_GetRoot(app.tree),false);TreeView_SelectItem(app.tree,item);
    ScanNotice notices;
    begin_scan();SendMessageW(window,WM_COMMAND,IDC_SCAN_PAUSE,0);pump_for(100);
    require_gui(app.working && app.scanPaused && scan_label(IDC_STATUS)==L"Angehalten","German pause did not pause the real search");
    auto sample=app.progress;sample.stage=dff::Stage::enumerating;sample.directoriesCompleted=909;sample.directoriesFound=9992;
    display_progress(sample);pump();
    require_gui(scan_label(IDC_SCAN_COUNT).find(L"9.992")!=std::wstring::npos && scan_label(IDC_SCAN_STAGE)==L"Ordner durchsuchen (Schritt 1 von 3)","German scan counters/stage are untranslated");
    Capture(window).save(artifacts/L"scan-paused-de.bmp");
    SendMessageW(window,WM_COMMAND,IDC_SCAN_PAUSE,0);wait_scan();
    require_gui(notices.seen()==0 && app.results.examined==photos.names && app.results.groups.size()==8,"German language changed the search result");
    for(int column=0;column<4;++column) {
        wchar_t title[100]{};LVCOLUMNW info{};info.mask=LVCF_TEXT;info.pszText=title;info.cchTextMax=100;
        ListView_GetColumn(app.resultsView,column,&info);
        const wchar_t* expected[]={L"Name",L"Pfad",L"Größe",L"Zuletzt geändert"};
        require_gui(std::wstring(title)==expected[column],"German result column is untranslated");
    }
    select_results(IDM_RESULTS_SELECT_EACH);Capture(window).save(artifacts/L"results-de.bmp");
    {
        DialogAnswer answer(window,IDOK);
        answer.onConfirm=[&](HWND dialog) {require_gui(DialogAnswer::message_text(dialog).find(L"Unwiderruflich zu löschende Dateien:")==0,"German confirmation is untranslated");Capture(dialog).save(artifacts/L"delete-confirm-de.bmp");};
        answer.onProgress=[&](HWND dialog) {require_gui(native_text(GetDlgItem(dialog,IDC_DELETE_STOP))==L"Stopp" && native_text(GetDlgItem(dialog,IDC_DELETE_PATH)).find(L"Prüfung: ")==0,"German deletion progress is untranslated");Capture(dialog).save(artifacts/L"delete-progress-de.bmp");};
        answer.onComplete=[&](HWND dialog) {require_gui(DialogAnswer::message_text(dialog).find(L"Löschen der Duplikate abgeschlossen.")==0,"German completion is untranslated");Capture(dialog).save(artifacts/L"delete-complete-de.bmp");};
        delete_selected();require_gui(!answer.unexpected && answer.progressSeen && answer.completionSeen && !app.deleteFailures,"German deletion cycle failed");
    }
    require_gui(app.deletedFiles==photos.names-photos.groups.size(),"German language changed deletion selection");
    std::cout<<"Languages and startup rules passed: English default, saved EN/RU/DE, German wizard/menus/dialogs/scan/delete and identical first-paint/repaint separator edges\n";
}
