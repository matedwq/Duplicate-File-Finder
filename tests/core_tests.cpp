#include "duplicate_engine.h"

#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <set>
#include <future>
#include "photo_fixtures.h"

using namespace dff;
namespace fs = std::filesystem;

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message); // Also runs in Release builds.
}

struct Fixture {
    fs::path root = fs::temp_directory_path() / ("dff_test_" + std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    Fixture() { fs::create_directories(root); }
    ~Fixture() { std::error_code ec; fs::remove_all(root, ec); }
    void write(const fs::path& name, std::string_view value) {
        fs::create_directories((root / name).parent_path());
        std::ofstream out(root / name, std::ios::binary);
        out.write(value.data(), static_cast<std::streamsize>(value.size()));
        require(out.good(), "Fixture write failed");
    }
};

using Groups = std::set<std::set<fs::path>>;
Groups normalized(const Results& results) {
    Groups out;
    for (const auto& group : results.groups) {
        std::set<fs::path> paths;
        for (const auto& file : group.files) {
            require(unchanged(file), "Returned file snapshot is stale");
            paths.insert(file.path);
        }
        require(paths.size() > 1, "Singleton or duplicate path in a group");
        out.insert(std::move(paths));
    }
    return out;
}

void repeated_photo_tests() {
    std::atomic_bool cancel{false};
    for(bool links:{false,true}) for(unsigned workers:{1U,8U,128U}) {
        Fixture fixture;
        const auto photos=photo_fixture::create(fixture.root,links);
        Options options;options.workers=workers;options.fileTypeFilter=true;options.fileTypes=images;
        for(int pass=0;pass<3;++pass) {
            const auto found=find_duplicates({fixture.root},options,cancel);
            require(!found.cancelled && !found.unreadable && found.examined==photos.names,"Photo scan skipped a stable eligible path");
            require(normalized(found)==photos.groups,"Repeated photo scans differ from the independently known complete groups");
        }
        const auto found=find_duplicates({fixture.root},options,cancel);
        for(const auto& group:found.groups) {
            require(group.physicalCopies>=2,"Hard links alone must not be reported as wasted physical copies");
            for(std::size_t i=1;i<group.files.size();++i) {
                require(fs::remove(group.files[i].path),"Photo copy was not deleted");
                require(unchanged(group.files.front()),"Removing an alias invalidated the surviving original");
            }
        }
        for(int pass=0;pass<2;++pass) {
            const auto clean=find_duplicates({fixture.root},options,cancel);
            require(clean.groups.empty() && !clean.unreadable && clean.examined==photos.groups.size(),"Photo duplicates reappeared after removing the selected copies");
        }
    }
    Fixture named;
    named.write("a-original.png","same named image");named.write("c/same.jpg","same named image");
    fs::create_directories(named.root/"b");fs::create_hard_link(named.root/"a-original.png",named.root/"b/same.jpg");
    Options options;options.ignoreNames=false;
    const auto found=find_duplicates({named.root},options,cancel);
    require(normalized(found)==Groups{{named.root/"b/same.jpg",named.root/"c/same.jpg"}},"An alias matching the name filter was hidden by a differently named hard link");
    fs::remove(named.root/"c/same.jpg");options.ignoreNames=true;
    require(find_duplicates({named.root},options,cancel).groups.empty(),"Aliases of one physical file alone became duplicates");
    for(unsigned workers:{1U,8U,128U}) {
        Fixture changedAnchor;
        const std::string bytes(reinterpret_cast<const char*>(photo_fixture::png),sizeof(photo_fixture::png));
        for(const auto* path:{"a.png","b.png","c.png"}) changedAnchor.write(path,bytes);
        options.workers=workers;
        bool changed=false;
        const auto remaining=find_duplicates({changedAnchor.root},options,cancel,[&](const Progress& p) {
            if(p.stage==Stage::verifying && p.completed==0 && !changed) {
                changed=true;changedAnchor.write("a.png","changed during verification");
            }
        });
        require(changed && remaining.unreadable>0 && normalized(remaining)==Groups{{changedAnchor.root/"b.png",changedAnchor.root/"c.png"}},
            "A changed reference file hid other stable identical photos");
        Fixture halfway;
        std::set<fs::path> stable;
        for(int i=0;i<81;++i) {
            const auto path=fs::path("photo-"+std::to_string(1000+i)+".png");halfway.write(path,bytes);
            if(i) stable.insert(halfway.root/path);
        }
        changed=false;
        const auto joined=find_duplicates({halfway.root},options,cancel,[&](const Progress& p) {
            if(p.stage==Stage::verifying && p.completed>=32 && !changed) {
                changed=true;halfway.write("photo-1000.png","changed halfway through verification");
            }
        });
        require(changed && joined.unreadable>0 && normalized(joined)==Groups{stable},
            "A reference changing mid-verification split one stable group into several groups");
    }
    std::cout<<"Repeated PNG/JPG scans and deletion passed with ordinary copies and hard links at 1/8/128 workers\n";
}

void pause_tests() {
    Fixture fixture;const auto photos=photo_fixture::create(fixture.root,false);
    std::atomic_bool cancel{false};Options options;
    for(unsigned workers:{1U,8U,128U}) for(auto stage:{Stage::enumerating,Stage::sampling,Stage::hashing,Stage::verifying}) {
        options.workers=workers;ScanControl control;std::atomic_bool reached{false};
        auto task=std::async(std::launch::async,[&] {
            return find_duplicates({fixture.root},options,cancel,[&](const Progress& p) {
                if(p.stage==stage && !reached.load()) {control.pause();reached=true;}
            },&control);
        });
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while(!reached.load() && std::chrono::steady_clock::now()<deadline && task.wait_for(std::chrono::milliseconds(1))!=std::future_status::ready) {}
        const bool held=reached.load() && control.paused() && task.wait_for(std::chrono::milliseconds(70))==std::future_status::timeout;
        control.resume();
        const auto result=task.get();
        require(held && !result.cancelled && normalized(result)==photos.groups,"Pause/resume lost files or did not suspend a scan stage");
    }
    for(bool stop:{false,true}) {
        options.workers=8;ScanControl control;std::atomic_bool reached{false};std::atomic_uint64_t bytes{0};
        auto task=std::async(std::launch::async,[&] {
            return find_duplicates({fixture.root},options,cancel,[&](const Progress& p) {
                bytes=p.bytesCompleted;
                if(p.stage==Stage::hashing && p.bytesCompleted && !reached.load()) {control.pause();reached=true;}
            },&control);
        });
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while(!reached.load() && std::chrono::steady_clock::now()<deadline && task.wait_for(std::chrono::milliseconds(1))!=std::future_status::ready) {}
        std::this_thread::sleep_for(std::chrono::milliseconds(80));const auto frozen=bytes.load();
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        const bool held=reached.load() && bytes.load()==frozen && task.wait_for(std::chrono::milliseconds(1))==std::future_status::timeout;
        if(stop) cancel=true;else control.resume();
        const bool ended=task.wait_for(std::chrono::seconds(5))==std::future_status::ready;
        if(!ended) {cancel=true;control.resume();}
        const auto result=task.get();cancel=false;
        require(held && ended && result.cancelled==stop,"I/O did not pause between chunks, or cancelling a paused scan hung");
        if(!stop) require(normalized(result)==photos.groups,"Mid-file resume changed duplicate results");
    }
    std::uint64_t directories=1;
    for(const auto& entry:fs::recursive_directory_iterator(fixture.root)) if(entry.is_directory()) ++directories;
    Progress last{};
    const auto result=find_duplicates({fixture.root},options,cancel,[&](const Progress& p){last=p;});
    require(last.directoriesCompleted==directories && last.directoriesFound==directories && last.bytesTotal>0 && last.bytesCompleted==last.bytesTotal,
        "Directory or byte progress counters are inaccurate");
    require(result.examined==photos.names,"Progress instrumentation skipped files");
    ScanControl failureControl;std::atomic_bool injected{false};
    auto failure=std::async(std::launch::async,[&] {
        try {
            find_duplicates({fixture.root},options,cancel,[&](const Progress& p) {
                if(p.stage==Stage::hashing && p.bytesCompleted && !injected.exchange(true)) {
                    failureControl.pause();throw std::runtime_error("paused worker failure");
                }
            },&failureControl);
        } catch(const std::runtime_error&) {return true;}
        return false;
    });
    const bool recovered=failure.wait_for(std::chrono::seconds(5))==std::future_status::ready;
    if(!recovered) {cancel=true;failureControl.resume();}
    const bool propagated=failure.get();cancel=false;
    require(recovered && propagated,"A worker exception left paused peer threads waiting forever");
    std::cout<<"Pause/resume passed for enumeration, sampling, hashing and verification at 1/8/128 workers; chunk pause, cancellation and progress counters passed\n";
}

void tests() {
    pause_tests();
    repeated_photo_tests();
    Fixture f;
    f.write("a.bin", "same binary contents");
    f.write("nested/b.bin", "same binary contents");
    f.write("c.bin", "different! contents");
    f.write("z.bin", "different! contents");
    f.write("empty1", ""); f.write("empty2", "");
    std::atomic_bool cancel{false};
    Options options;
    options.ignoreNames = options.ignoreDates = true;
    options.workers = 4;
    auto result = find_duplicates({f.root}, options, cancel);
    require(!result.cancelled && result.examined == 6, "Basic enumeration");
    require(result.groups.size() == 3, "Basic duplicate groups");
    for (const auto& group : result.groups) require(group.files.size() == 2, "Basic group size");
    const auto expected = normalized(result);
    for (unsigned workers : {0U, 1U, 2U, 128U, 999U}) {
        options.workers = workers;
        const auto r = find_duplicates({f.root, f.root / "nested", f.root / ".", f.root / "a.bin"}, options, cancel);
        require(r.examined == 6 && normalized(r) == expected, "Overlapping roots / worker bounds");
    }
    {
        Fixture subset;
        for(const auto& name:{"own.bin","a/a.bin","b/hidden.bin","b/inner/again.bin","b-extra/visible.bin"}) subset.write(name,"same selected contents");
        Options selected;selected.excludedDirectories={subset.root/"b"};
        for(unsigned workers:{1U,128U}) {
            selected.workers=workers;
            const auto pruned=find_duplicates({subset.root},selected,cancel);
            require(pruned.examined==3 && pruned.groups.size()==1,"Excluded subtree was scanned or similarly named sibling was excluded");
            const auto nested=find_duplicates({subset.root,subset.root/"b"/"inner"},selected,cancel);
            require(nested.examined==4 && nested.groups.size()==1,"Nested explicitly selected root was not re-included");
            for(const auto& file:nested.groups.front().files) require(file.path!=subset.root/"b"/"hidden.bin","Excluded parent file leaked into a nested re-inclusion");
        }
    }
    options.minimumBytes = 1;
    require(find_duplicates({f.root}, options, cancel).examined == 4, "Minimum size filter");
    options.maximumBytes = 1;
    require(find_duplicates({f.root}, options, cancel).groups.empty(), "Maximum size filter");
    options.maximumBytes = UINT64_MAX;
    options.ignoreNames = false;
    require(find_duplicates({f.root}, options, cancel).groups.empty(), "Name matching");
    options.ignoreNames = true;
    options.minimumBytes = 0;
    options.fileTypeFilter = true;
    options.fileTypes = images;
    f.write("one.PNG", "image contents"); f.write("two.jpg", "image contents");
    require(find_duplicates({f.root}, options, cancel).groups.size() == 1, "File type filter");
    options.fileTypes = 0;
    require(find_duplicates({f.root}, options, cancel).examined == 0, "Empty type filter");
    options.fileTypeFilter = false;
    cancel = true;
    require(find_duplicates({f.root}, options, cancel).cancelled, "Pre-cancelled search");
    cancel = false;
    require(find_duplicates({f.root / "missing"}, options, cancel).unreadable == 1, "Missing root reporting");

    Fixture many;
    for (int i = 0; i < 320; ++i)
        many.write(fs::path("dir" + std::to_string(i % 16)) / (std::to_string(i) + ".bin"),
                   "group" + std::to_string(i % 7));
    options.workers = 1;
    const auto baseline = find_duplicates({many.root}, options, cancel);
    require(baseline.examined == 320 && baseline.groups.size() == 7, "Large single-root fixture");
    options.workers = 128;
    unsigned stages = 0;
    Progress previous{};
    const auto concurrent = find_duplicates({many.root}, options, cancel, [&](const Progress& progress) {
        if (progress.stage == previous.stage) require(progress.completed >= previous.completed, "Progress regressed");
        previous = progress;
        stages |= 1U << static_cast<unsigned>(progress.stage);
    });
    require(normalized(concurrent) == normalized(baseline), "Deterministic parallel groups");
    require(stages == 31, "All progress stages announced");
    const auto aborted = find_duplicates({many.root}, options, cancel, [&](const Progress& p) {
        if (p.stage == Stage::hashing) cancel = true;
    });
    require(aborted.cancelled && aborted.groups.empty(), "Cancellation between stages");
    cancel = false;
    bool caught = false;
    try {
        find_duplicates({many.root}, options, cancel, [](const Progress& p) {
            if (p.stage == Stage::enumerating && p.completed >= 256) throw std::runtime_error("callback failure");
        });
    } catch (const std::runtime_error&) { caught = true; }
    require(caught, "Worker exception propagation");

    Fixture links;
    links.write("original", "linked file contents"); links.write("copy", "linked file contents");
    std::error_code ec;
    fs::create_hard_link(links.root / "original", links.root / "hardlink", ec);
    require(!ec, "Could not create hardlink fixture");
    fs::create_directory_symlink(links.root, links.root / "loop", ec);
    // Windows CI may lack the symlink privilege; hard links are still required.
    const bool haveSymlink = !ec;
    auto linked = find_duplicates({links.root}, options, cancel);
    require(linked.examined == 3 && linked.groups.size() == 1 && linked.groups[0].files.size()==3 && linked.groups[0].physicalCopies==2,
        "All eligible hard-link names must be visible, with physical copies counted once");
    if (haveSymlink) require(find_duplicates({links.root / "loop"}, options, cancel).examined == 0, "Explicit symlink root skipped");

    Fixture changed;
    changed.write("first", std::string(200000, 'a'));
    changed.write("second", std::string(200000, 'a'));
    auto changedResult = find_duplicates({changed.root}, options, cancel, [&](const Progress& p) {
        if (p.stage == Stage::hashing && p.completed == 0) changed.write("second", "changed");
    });
    require(changedResult.groups.empty() && changedResult.unreadable > 0, "Changed file cannot become a duplicate");
    const File saved = linked.groups.front().files.front();
    fs::remove(saved.path);
    require(!unchanged(saved), "Deleted snapshot must be stale");

    Fixture sample;
    std::string large(200000, 'x');
    sample.write("a", large); sample.write("b", large);
    large[100000] = 'y'; sample.write("c", large); // same sampled prefix and suffix
    auto exact = find_duplicates({sample.root}, options, cancel);
    require(exact.groups.size() == 1 && exact.groups.front().files.size() == 2, "Full content differs beyond samples");

    Fixture dates;
    dates.write("left/same.bin", "same"); dates.write("right/same.bin", "same");
    fs::last_write_time(dates.root / "left/same.bin", fs::file_time_type::clock::now() - std::chrono::hours(24));
    options.ignoreDates = false;
    require(find_duplicates({dates.root}, options, cancel).groups.empty(), "Dates affect matching");
    options.ignoreDates = true; options.ignoreNames = false;
    require(find_duplicates({dates.root}, options, cancel).groups.size() == 1, "Same names across folders");

    Fixture unicode;
    unicode.write(fs::path(u8"папка/файл.bin"), "unicode contents");
    unicode.write(fs::path(u8"другая/копия.bin"), "unicode contents");
    options.ignoreNames = true;
    require(find_duplicates({unicode.root}, options, cancel).groups.size() == 1, "Unicode paths");
}

int main() {
    try { tests(); std::cout << "All duplicate engine scenarios passed\n"; }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
