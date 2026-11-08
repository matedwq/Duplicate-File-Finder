// Included by the native GUI test. Uses real temporary files and the same
// production deletion worker in both modes; preparation is outside the timer.
void benchmark_deletion_progress(const std::filesystem::path& root,HWND owner) {
    struct Sample { double wall{},cpu{}; };
    auto cpu_time=[] {
        FILETIME created{},exited{},kernel{},user{};
        GetProcessTimes(GetCurrentProcess(),&created,&exited,&kernel,&user);
        auto ticks=[](FILETIME t) { return (static_cast<std::uint64_t>(t.dwHighDateTime)<<32)|t.dwLowDateTime; };
        return static_cast<double>(ticks(kernel)+ticks(user))/10000.0;
    };
    int sequence=0;
    auto measure=[&](bool show,int count) {
        const auto directory=root/(L"benchmark-"+std::to_wstring(sequence++));
        std::filesystem::create_directory(directory);
        for(int i=0;i<=count;++i) {
            std::ofstream out(directory/(std::to_wstring(i)+L".bin"),std::ios::binary);out<<"same small file contents";
            require_gui(out.good(),"Benchmark fixture creation failed");
        }
        std::atomic_bool cancel{false};dff::Options options;
        const auto results=dff::find_duplicates({directory},options,cancel);
        require_gui(results.groups.size()==1 && results.groups[0].files.size()==static_cast<std::size_t>(count+1),"Benchmark duplicate fixture incomplete");
        const auto& files=results.groups[0].files;
        DeletionTask task;
        for(const auto& file:files) task.validate.push_back(&file);
        for(std::size_t i=1;i<files.size();++i) task.items.push_back({&files[i],&files[0]});
        pump();
        const auto cpuStart=cpu_time();const auto start=std::chrono::steady_clock::now();
        if(show) {
            require_gui(DialogBoxParamW(app.instance,MAKEINTRESOURCEW(IDD_DELETE_PROGRESS),owner,delete_progress_proc,reinterpret_cast<LPARAM>(&task))==IDOK,"Benchmark progress dialog failed");
        } else {
            task.worker=std::thread([&]{run_deletion(task);});task.worker.join();
        }
        const Sample sample{std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count(),cpu_time()-cpuStart};
        require_gui(task.removed.load()==static_cast<std::size_t>(count) && !task.failed.load() && !task.stopped,"Benchmark deletion incomplete");
        require_gui(std::filesystem::exists(files[0].path),"Benchmark deleted the original");
        std::filesystem::remove_all(directory);
        return sample;
    };
    // Warm up COM, common controls and the filesystem before measured pairs.
    measure(false,512);measure(true,512);
    std::vector<double> ratios;
    std::ofstream csv(std::filesystem::current_path()/L"gui-test-artifacts"/L"deletion-progress-benchmark.csv");
    csv<<"pair,without_ui_ms,with_ui_ms,wall_overhead_percent,without_ui_cpu_ms,with_ui_cpu_ms\n";
    for(int pair=0;pair<7;++pair) {
        Sample plain,visible;
        if(pair%2) {visible=measure(true,4096);plain=measure(false,4096);}
        else {plain=measure(false,4096);visible=measure(true,4096);}
        const auto ratio=visible.wall/plain.wall;ratios.push_back(ratio);
        csv<<pair+1<<','<<plain.wall<<','<<visible.wall<<','<<(ratio-1)*100<<','<<plain.cpu<<','<<visible.cpu<<'\n';
        std::cout<<"Deletion pair "<<pair+1<<": without UI="<<plain.wall<<" ms, with UI="<<visible.wall<<" ms, overhead="<<(ratio-1)*100<<"%\n";
    }
    std::sort(ratios.begin(),ratios.end());const auto median=ratios[ratios.size()/2];
    csv<<"median overhead percent,"<<(median-1)*100<<'\n';csv.close();
    std::cout<<"Median deletion progress overhead: "<<(median-1)*100<<"% (7 alternating pairs, 4096 files per run)\n";
    require_gui(median<=1.10,"Deletion progress exceeded the 10 percent overhead target");
}
