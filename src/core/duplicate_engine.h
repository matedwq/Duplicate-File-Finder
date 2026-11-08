#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace dff {

enum FileKind : unsigned {
    images = 1U, audio = 2U, video = 4U, archives = 8U, applications = 16U,
    all_types = images | audio | video | archives | applications
};

enum class Stage { enumerating, sampling, hashing, verifying, finished };

struct Options {
    bool ignoreNames = true;
    bool ignoreDates = true;
    bool fileTypeFilter = false;
    unsigned fileTypes = all_types;
    std::uint64_t minimumBytes = 0;
    std::uint64_t maximumBytes = UINT64_MAX;
    unsigned workers = 8;
    // Prune these directory boundaries during traversal. An explicit root
    // nested inside a pruned directory may re-include that smaller subtree.
    std::vector<std::filesystem::path> excludedDirectories;
};

struct File {
    std::filesystem::path path;
    std::uint64_t size = 0;
    std::int64_t modified = 0;
    std::int64_t created = 0;
    std::uint64_t device = 0;
    std::uint64_t identity = 0;
};

struct Group {
    std::vector<File> files;
    std::uint64_t size = 0;
};

struct Progress {
    Stage stage = Stage::enumerating;
    std::uint64_t completed = 0;
    std::uint64_t total = 0;
    std::uint64_t filesFound = 0;
    std::uint64_t unreadable = 0;
};

struct Results {
    std::vector<Group> groups;
    std::uint64_t examined = 0;
    std::uint64_t unreadable = 0;
    bool cancelled = false;
};

using ProgressCallback = std::function<void(const Progress&)>;

// Revalidate an enumeration snapshot before acting on a result.
bool unchanged(const File& file);

Results find_duplicates(const std::vector<std::filesystem::path>& roots,
                        const Options& options,
                        std::atomic_bool& cancel,
                        ProgressCallback callback = {});

} // namespace dff
