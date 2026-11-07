#include "duplicate_engine.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cwctype>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <unordered_map>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace dff {
namespace {

std::wstring lowercase(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(), [](wchar_t c) { return std::towlower(c); });
    return value;
}

bool accepts_type(const std::filesystem::path& path, const Options& options) {
    if (!options.fileTypeFilter) return true;
    const auto extension = lowercase(path.extension().wstring());
    static const std::set<std::wstring> img = {L".jpg", L".jpeg", L".jfif", L".png", L".gif", L".bmp", L".tif", L".tiff", L".webp", L".heic", L".heif", L".avif", L".raw", L".dng", L".nef", L".cr2", L".arw"};
    static const std::set<std::wstring> aud = {L".mp3", L".wav", L".flac", L".aac", L".ogg", L".wma", L".m4a", L".ape"};
    static const std::set<std::wstring> vid = {L".mp4", L".mkv", L".mov", L".avi", L".wmv", L".mpeg", L".mpg", L".mts", L".m2ts", L".webm"};
    static const std::set<std::wstring> arc = {L".zip", L".rar", L".7z", L".tar", L".gz", L".cab", L".iso", L".bz2"};
    static const std::set<std::wstring> app = {L".exe", L".dll", L".msi", L".sys", L".com"};
    return ((options.fileTypes & images) && img.contains(extension)) ||
           ((options.fileTypes & audio) && aud.contains(extension)) ||
           ((options.fileTypes & video) && vid.contains(extension)) ||
           ((options.fileTypes & archives) && arc.contains(extension)) ||
           ((options.fileTypes & applications) && app.contains(extension));
}

void timestamps(File& file) {
    std::error_code error;
    const auto modified = std::filesystem::last_write_time(file.path, error);
    if (!error) file.modified = modified.time_since_epoch().count();
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (GetFileAttributesExW(file.path.c_str(), GetFileExInfoStandard, &info)) {
        file.created = (static_cast<std::int64_t>(info.ftCreationTime.dwHighDateTime) << 32) |
                       info.ftCreationTime.dwLowDateTime;
    }
#endif
}

using Signature = std::uint64_t;
constexpr Signature initial_hash = 14695981039346656037ULL;

Signature append_hash(Signature hash, const char* bytes, std::size_t size) {
    for (std::size_t i = 0; i < size; ++i) {
        hash ^= static_cast<unsigned char>(bytes[i]);
        hash *= 1099511628211ULL;
    }
    return hash;
}

std::optional<Signature> fingerprint(const File& file, bool sample, const std::atomic_bool& cancel) {
    std::ifstream input(file.path, std::ios::binary);
    if (!input) return std::nullopt;
    std::array<char, 65536> buffer{};
    Signature hash = initial_hash;
    // Both modes incorporate length to make accidental prefix matches less likely.
    for (unsigned shift = 0; shift < 64; shift += 8) {
        hash ^= (file.size >> shift) & 0xff;
        hash *= 1099511628211ULL;
    }
    std::uint64_t left = sample ? std::min<std::uint64_t>(file.size, buffer.size()) : file.size;
    while (left && !cancel.load()) {
        auto want = static_cast<std::streamsize>(std::min<std::uint64_t>(left, buffer.size()));
        input.read(buffer.data(), want);
        if (input.gcount() != want) return std::nullopt;
        hash = append_hash(hash, buffer.data(), static_cast<std::size_t>(want));
        left -= static_cast<std::uint64_t>(want);
    }
    if (cancel.load()) return std::nullopt;
    if (sample && file.size > buffer.size()) {
        const auto endSize = std::min<std::uint64_t>(file.size-buffer.size(), buffer.size());
        input.clear();
        input.seekg(static_cast<std::streamoff>(file.size-endSize), std::ios::beg);
        input.read(buffer.data(), static_cast<std::streamsize>(endSize));
        if (input.gcount() != static_cast<std::streamsize>(endSize)) return std::nullopt;
        hash = append_hash(hash, buffer.data(), static_cast<std::size_t>(endSize));
    }
    return hash;
}

bool same_file(const File& a, const File& b, const std::atomic_bool& cancel) {
    if (a.size != b.size) return false;
    std::ifstream left(a.path, std::ios::binary), right(b.path, std::ios::binary);
    if (!left || !right) return false;
    std::array<char, 65536> lhs{}, rhs{};
    auto remaining = a.size;
    while (remaining && !cancel.load()) {
        auto chunk = static_cast<std::streamsize>(std::min<std::uint64_t>(remaining, lhs.size()));
        left.read(lhs.data(), chunk);
        right.read(rhs.data(), chunk);
        if (left.gcount() != chunk || right.gcount() != chunk ||
            !std::equal(lhs.begin(), lhs.begin()+chunk, rhs.begin())) return false;
        remaining -= static_cast<std::uint64_t>(chunk);
    }
    if (cancel.load()) return false;
    // Do not report a match if either file has changed size during comparison.
    std::error_code ec1, ec2;
    auto s1 = std::filesystem::file_size(a.path, ec1);
    auto s2 = std::filesystem::file_size(b.path, ec2);
    return !ec1 && !ec2 && s1 == a.size && s2 == b.size;
}

template<class Function>
void parallel_for(std::size_t count, unsigned workers, std::atomic_bool& cancel, Function function) {
    if (!count) return;
    std::atomic_size_t index{0};
    std::vector<std::thread> pool;
    workers = std::min<unsigned>(std::clamp(workers, 1U, 128U), static_cast<unsigned>(count));
    pool.reserve(workers);
    for (unsigned worker = 0; worker < workers; ++worker) {
        pool.emplace_back([&] {
            while (!cancel.load()) {
                const auto i = index.fetch_add(1);
                if (i >= count) break;
                function(i);
            }
        });
    }
    for (auto& thread : pool) thread.join();
}

} // namespace

Results find_duplicates(const std::vector<std::filesystem::path>& roots,
                        const Options& options,
                        std::atomic_bool& cancel,
                        ProgressCallback callback) {
    Results result;
    std::vector<File> files;
    std::set<std::wstring> uniquePaths;
    std::mutex cbMutex;
    auto progress = [&](Stage stage, std::uint64_t done, std::uint64_t total) {
        if (!callback) return;
        std::lock_guard lock(cbMutex);
        callback({stage, done, total, files.size(), result.unreadable});
    };
    auto add = [&](const std::filesystem::path& path) {
        if (cancel.load()) return;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec) || ec ||
            std::filesystem::is_symlink(path, ec)) return;
        auto length = std::filesystem::file_size(path, ec);
        if (ec) { ++result.unreadable; return; }
        if (length < options.minimumBytes || length > options.maximumBytes || !accepts_type(path, options)) return;
        auto normalized = lowercase(path.lexically_normal().wstring());
        if (!uniquePaths.insert(std::move(normalized)).second) return;
        File file{path, length};
        timestamps(file);
        files.push_back(std::move(file));
        if ((files.size() % 256) == 0) progress(Stage::enumerating, files.size(), 0);
    };

    for (const auto& root : roots) {
        if (cancel.load()) break;
        std::error_code ec;
        if (std::filesystem::is_regular_file(root, ec)) { add(root); continue; }
        if (!std::filesystem::is_directory(root, ec)) { ++result.unreadable; continue; }
        std::filesystem::recursive_directory_iterator it(root, std::filesystem::directory_options::skip_permission_denied, ec), end;
        while (!cancel.load() && it != end) {
            if (ec) { ++result.unreadable; ec.clear(); }
            const auto entry = *it;
            if (entry.is_symlink(ec)) it.disable_recursion_pending();
            if (entry.is_regular_file(ec)) add(entry.path());
            it.increment(ec);
            if (ec) { ++result.unreadable; ec.clear(); }
        }
    }
    result.examined = files.size();
    if (cancel.load()) { result.cancelled = true; return result; }

    using Key = std::tuple<std::uint64_t, std::wstring, std::int64_t, std::int64_t>;
    std::map<Key, std::vector<std::size_t>> byMetadata;
    for (std::size_t i = 0; i < files.size(); ++i) {
        const auto& f = files[i];
        byMetadata[{f.size, options.ignoreNames ? L"" : lowercase(f.path.filename().wstring()),
                    options.ignoreDates ? 0 : f.modified, options.ignoreDates ? 0 : f.created}].push_back(i);
    }
    std::vector<std::size_t> candidates;
    for (const auto& [key, members] : byMetadata)
        if (members.size() > 1) candidates.insert(candidates.end(), members.begin(), members.end());

    std::atomic_uint64_t unreadable{result.unreadable}, done{0};
    std::vector<std::optional<Signature>> sampled(files.size());
    parallel_for(candidates.size(), options.workers, cancel, [&](std::size_t n) {
        const auto index = candidates[n];
        sampled[index] = fingerprint(files[index], true, cancel);
        if (!sampled[index] && !cancel.load()) ++unreadable;
        const auto current = ++done;
        if (current % 256 == 0) progress(Stage::sampling, current, candidates.size());
    });
    if (cancel.load()) { result.cancelled = true; return result; }

    std::vector<std::size_t> fullCandidates;
    for (const auto& [key, members] : byMetadata) {
        if (members.size() < 2) continue;
        std::unordered_map<Signature, std::vector<std::size_t>> partialGroups;
        for (const auto index : members) if (sampled[index]) partialGroups[*sampled[index]].push_back(index);
        for (auto& [hash, group] : partialGroups)
            if (group.size() > 1) fullCandidates.insert(fullCandidates.end(), group.begin(), group.end());
    }
    std::vector<std::optional<Signature>> hashed(files.size());
    done = 0;
    parallel_for(fullCandidates.size(), options.workers, cancel, [&](std::size_t n) {
        const auto index = fullCandidates[n];
        hashed[index] = fingerprint(files[index], false, cancel);
        if (!hashed[index] && !cancel.load()) ++unreadable;
        const auto current = ++done;
        if (current % 128 == 0) progress(Stage::hashing, current, fullCandidates.size());
    });
    if (cancel.load()) { result.cancelled = true; return result; }

    using FullKey = std::tuple<Key, Signature>;
    std::map<FullKey, std::vector<std::size_t>> buckets;
    for (const auto index : fullCandidates) {
        if (!hashed[index]) continue;
        const auto& f = files[index];
        Key k = {f.size, options.ignoreNames ? L"" : lowercase(f.path.filename().wstring()),
                 options.ignoreDates ? 0 : f.modified, options.ignoreDates ? 0 : f.created};
        buckets[{std::move(k), *hashed[index]}].push_back(index);
    }
    std::uint64_t totalToVerify = 0;
    for (const auto& [key, members] : buckets) if (members.size() > 1) totalToVerify += members.size();
    std::uint64_t verified = 0;
    for (const auto& [key, members] : buckets) {
        if (cancel.load()) { result.cancelled = true; return result; }
        if (members.size() < 2) continue;
        std::vector<std::vector<std::size_t>> exact;
        for (auto index : members) {
            bool matched = false;
            for (auto& group : exact) {
                if (same_file(files[group.front()], files[index], cancel)) {
                    group.push_back(index);
                    matched = true;
                    break;
                }
            }
            if (!matched) exact.push_back({index});
            if ((++verified % 32) == 0) progress(Stage::verifying, verified, totalToVerify);
        }
        for (const auto& group : exact) {
            if (group.size() < 2) continue;
            Group out;
            out.size = files[group.front()].size;
            for (const auto index : group) out.files.push_back(files[index]);
            result.groups.push_back(std::move(out));
        }
    }
    std::sort(result.groups.begin(), result.groups.end(), [](const Group& lhs, const Group& rhs) {
        if (lhs.size != rhs.size) return lhs.size > rhs.size;
        return lhs.files.front().path < rhs.files.front().path;
    });
    result.unreadable = unreadable.load();
    progress(Stage::finished, result.examined, result.examined);
    return result;
}

} // namespace dff
