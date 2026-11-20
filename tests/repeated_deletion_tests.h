// Real PNG/JPG streams, real NTFS hard links, the production deletion worker
// and (at the user's default eight workers) the actual deletion dialogs.
void test_repeated_photo_deletion(const std::filesystem::path& root,HWND window) {
    std::atomic_bool cancel{false};
    const auto lockedRoot=root/L"locked-reference";std::filesystem::create_directories(lockedRoot);
    for(const auto* name:{L"a.png",L"b.png",L"c.png"}) {
        std::ofstream out(lockedRoot/name,std::ios::binary);
        out.write(reinterpret_cast<const char*>(photo_fixture::png),sizeof(photo_fixture::png));
    }
    struct HeldFile {HANDLE handle=INVALID_HANDLE_VALUE;~HeldFile(){if(handle!=INVALID_HANDLE_VALUE) CloseHandle(handle);}} locked;
    dff::Options lockedOptions;lockedOptions.workers=8;
    const auto withoutAnchor=dff::find_duplicates({lockedRoot},lockedOptions,cancel,[&](const dff::Progress& p) {
        if(p.stage==dff::Stage::verifying && p.completed==0 && locked.handle==INVALID_HANDLE_VALUE) {
            locked.handle=CreateFileW((lockedRoot/L"a.png").c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr);
            require_gui(locked.handle!=INVALID_HANDLE_VALUE,"Could not lock the reference photo after hashing");
        }
    });
    require_gui(withoutAnchor.unreadable>0 && withoutAnchor.groups.size()==1 && withoutAnchor.groups[0].files.size()==2 &&
        withoutAnchor.groups[0].files[0].path.filename()==L"b.png" && withoutAnchor.groups[0].files[1].path.filename()==L"c.png",
        "One locked reference photo hid other readable identical photos");
    CloseHandle(locked.handle);locked.handle=INVALID_HANDLE_VALUE;
    for(bool links:{false,true}) for(unsigned workers:{1U,8U,128U}) {
        const auto folder=root/(std::wstring(links?L"linked-":L"ordinary-")+std::to_wstring(workers));
        const auto photos=photo_fixture::create(folder,links);
        dff::Options options;options.workers=workers;options.fileTypeFilter=true;options.fileTypes=dff::images;
        auto check=[&](const dff::Results& found) {
            std::set<std::set<std::filesystem::path>> actual;
            for(const auto& group:found.groups) {
                std::set<std::filesystem::path> paths;
                for(const auto& file:group.files) paths.insert(file.path);
                actual.insert(std::move(paths));
            }
            require_gui(!found.cancelled && !found.unreadable && found.examined==photos.names && actual==photos.groups,
                "Windows photo scan omitted a stable PNG/JPG copy or alias");
        };
        app.results=dff::find_duplicates({folder},options,cancel);check(app.results);
        check(dff::find_duplicates({folder},options,cancel));
        app.resultsStale=false;app.deletionFinished=false;app.deletedFiles=0;app.recycle=false;
        app.sortColumn=1;app.sortDescending=links;
        rebuild_rows();app.page=5;sort_results();make_menu();layout();pump();
        SendMessageW(GetDlgItem(window,IDC_SELECT_EACH),BM_CLICK,0,0);
        const auto marked=checked_paths();
        require_gui(marked.size()==photos.names-photos.groups.size(),"Photo selection did not retain exactly one path per group");
        std::set<std::filesystem::path> keepers;
        std::uint64_t physicalDuplicates=0;
        for(const auto& group:app.results.groups) physicalDuplicates+=group.physicalCopies-1;
        require_gui(duplicate_totals().first==marked.size(),"Alias-aware duplicate count is incorrect");
        std::uint64_t expectedBytes=0;
        for(const auto& group:app.results.groups) expectedBytes+=group.size*(group.physicalCopies-1);
        require_gui(duplicate_totals().second==expectedBytes && physicalDuplicates<=marked.size(),"Disk-space estimate counted aliases as physical copies");
        for(const auto& group:app.results.groups) for(const auto& file:group.files)
            if(!marked.contains(file.path)) keepers.insert(file.path);
        if(workers==8) {
            DialogAnswer answer(window,IDOK);delete_selected();
            require_gui(answer.answered && answer.progressSeen && answer.completionSeen && !answer.unexpected,"Photo deletion dialogs did not complete");
            require_gui(app.deletedFiles==marked.size() && !app.deleteFailures && !app.deleteUnprocessed,"Photo deletion did not remove all selected names");
        } else {
            DeletionTask task;
            std::vector<const dff::File*> retained(app.results.groups.size());
            for(std::size_t i=0;i<app.rows.size();++i) if(!app.checked[i]) {
                const auto row=app.rows[i];retained[row.group]=&app.results.groups[row.group].files[row.file];
            }
            for(const auto& group:app.results.groups) for(const auto& file:group.files) task.validate.push_back(&file);
            for(std::size_t i=0;i<app.rows.size();++i) if(app.checked[i]) {
                const auto row=app.rows[i];task.items.push_back({&app.results.groups[row.group].files[row.file],retained[row.group]});
            }
            run_deletion(task);
            require_gui(task.removed.load()==marked.size() && !task.failed.load() && !task.validationFailed && !task.startFailed,"Production photo deletion left a selected path behind");
        }
        for(const auto& path:marked) require_gui(!std::filesystem::exists(path),"A successfully deleted photo path still exists");
        for(const auto& path:keepers) require_gui(std::filesystem::exists(path),"Photo deletion removed a keeper");
        for(int pass=0;pass<2;++pass) {
            const auto clean=dff::find_duplicates({folder},options,cancel);
            require_gui(clean.groups.empty() && !clean.unreadable && clean.examined==photos.groups.size(),"New photo duplicates appeared after successful deletion");
        }
        std::cout<<"PNG/JPG cycle passed: links="<<links<<", workers="<<workers<<", deleted="<<marked.size()<<'\n';
    }
}
