#include "duplicate_engine.h"

#include <cassert>
#include <fstream>
#include <iostream>

using namespace dff;

int main() {
    const auto root = std::filesystem::temp_directory_path() / "dublicate_file_finder_test";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root / "nested");
    auto write = [&](const std::filesystem::path& path, std::string_view value) {
        std::ofstream out(path, std::ios::binary);
        out.write(value.data(), static_cast<std::streamsize>(value.size()));
    };
    write(root / "a.bin", "same binary contents");
    write(root / "nested" / "b.bin", "same binary contents");
    write(root / "c.bin", "different! contents");
    write(root / "z.bin", "different! contents");
    write(root / "empty1", "");
    write(root / "empty2", "");

    std::atomic_bool cancelled{false};
    Options options;
    options.ignoreNames = true;
    options.ignoreDates = true;
    options.workers = 4;
    const auto result = find_duplicates({root}, options, cancelled);
    assert(!result.cancelled && result.examined == 6);
    assert(result.groups.size() == 3);
    for (const auto& group : result.groups) assert(group.files.size() == 2);

    options.minimumBytes = 1;
    const auto noEmpty = find_duplicates({root}, options, cancelled);
    assert(noEmpty.examined == 4 && noEmpty.groups.size() == 2);

    options.ignoreNames = false;
    const auto namesMatter = find_duplicates({root}, options, cancelled);
    assert(namesMatter.groups.empty());

    cancelled = true;
    const auto aborted = find_duplicates({root}, options, cancelled);
    assert(aborted.cancelled);

    std::filesystem::remove_all(root, ec);
    std::cout << "duplicate engine tests passed\n";
}
