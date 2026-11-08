#include "duplicate_engine.h"

#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <set>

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

void tests() {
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
    require(linked.examined == 2 && linked.groups.size() == 1, "Hard links count as one physical file");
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
