#include "duplicate_engine.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cwctype>
#include <condition_variable>
#include <deque>
#include <exception>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <unordered_map>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace dff {
void ScanControl::pause() { std::lock_guard lock(mutex_); paused_=true; }
void ScanControl::resume() {
    { std::lock_guard lock(mutex_); paused_=false; }
    changed_.notify_all();
}
bool ScanControl::checkpoint(const std::atomic_bool& cancel) {
    if(paused_.load()) {
        std::unique_lock lock(mutex_);
        while(paused_.load() && !cancel.load()) changed_.wait_for(lock,std::chrono::milliseconds(50));
    }
    return !cancel.load();
}
namespace {
bool proceed(const std::atomic_bool& cancel, ScanControl* control) {
    return control?control->checkpoint(cancel):!cancel.load();
}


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

// Capture the file identity as well as metadata; replacement files and hard links
// must not masquerade as separate stable copies.
bool snapshot(File& file) {
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesW(file.path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    HANDLE handle = CreateFileW(file.path.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION info{};
    const bool ok = GetFileInformationByHandle(handle, &info) != FALSE;
    CloseHandle(handle);
    if (!ok || (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) return false;
    file.device = info.dwVolumeSerialNumber;
    file.identity = (static_cast<std::uint64_t>(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
    file.created = (static_cast<std::int64_t>(info.ftCreationTime.dwHighDateTime) << 32) | info.ftCreationTime.dwLowDateTime;
    file.modified = (static_cast<std::int64_t>(info.ftLastWriteTime.dwHighDateTime) << 32) | info.ftLastWriteTime.dwLowDateTime;
    file.size = (static_cast<std::uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
#else
    struct stat info{};
    if (lstat(file.path.c_str(), &info) || !S_ISREG(info.st_mode)) return false;
    file.device = info.st_dev;
    file.identity = info.st_ino;
    file.modified = static_cast<std::int64_t>(info.st_mtim.tv_sec) * 1000000000 + info.st_mtim.tv_nsec;
    file.created = 0;
    file.size = info.st_size;
#endif
    return true;
}

bool is_link(const std::filesystem::path& path, std::error_code& ec) {
#ifdef _WIN32
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        ec = std::error_code(GetLastError(), std::system_category());
        return true;
    }
    return (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
    return std::filesystem::is_symlink(std::filesystem::symlink_status(path, ec));
#endif
}

using PathKey = std::filesystem::path::string_type;
PathKey path_key(const std::filesystem::path& path) {
#ifdef _WIN32
    auto key = path.lexically_normal().native();
    if (!key.empty()) CharLowerBuffW(key.data(), static_cast<DWORD>(key.size()));
    return key;
#else
    return path.lexically_normal().native();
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

std::optional<Signature> fingerprint(const File& file, bool sample, const std::atomic_bool& cancel, ScanControl* control, const std::function<void(std::uint64_t)>& readBytes = {}) {
    if (!proceed(cancel,control) || !unchanged(file)) return std::nullopt;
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
    while (left && proceed(cancel,control)) {
        auto want = static_cast<std::streamsize>(std::min<std::uint64_t>(left, buffer.size()));
        input.read(buffer.data(), want);
        if (input.gcount() != want) return std::nullopt;
        hash = append_hash(hash, buffer.data(), static_cast<std::size_t>(want));
        left -= static_cast<std::uint64_t>(want);
        if(readBytes) readBytes(static_cast<std::uint64_t>(want));
    }
    if (cancel.load()) return std::nullopt;
    if (!proceed(cancel,control)) return std::nullopt;
    if (sample && file.size > buffer.size()) {
        const auto endSize = std::min<std::uint64_t>(file.size-buffer.size(), buffer.size());
        input.clear();
        input.seekg(static_cast<std::streamoff>(file.size-endSize), std::ios::beg);
        input.read(buffer.data(), static_cast<std::streamsize>(endSize));
        if (input.gcount() != static_cast<std::streamsize>(endSize)) return std::nullopt;
        hash = append_hash(hash, buffer.data(), static_cast<std::size_t>(endSize));
    }
    if (!unchanged(file)) return std::nullopt;
    return hash;
}

std::optional<bool> same_file(const File& a, const File& b, const std::atomic_bool& cancel, ScanControl* control) {
    if (!proceed(cancel,control)) return std::nullopt;
    if (a.size != b.size) return false;
    if (!unchanged(a) || !unchanged(b)) return std::nullopt;
    std::ifstream left(a.path, std::ios::binary), right(b.path, std::ios::binary);
    if (!left || !right) return std::nullopt;
    std::array<char, 65536> lhs{}, rhs{};
    auto remaining = a.size;
    while (remaining && proceed(cancel,control)) {
        auto chunk = static_cast<std::streamsize>(std::min<std::uint64_t>(remaining, lhs.size()));
        left.read(lhs.data(), chunk);
        right.read(rhs.data(), chunk);
        if (left.gcount() != chunk || right.gcount() != chunk) return std::nullopt;
        if (!std::equal(lhs.begin(), lhs.begin()+chunk, rhs.begin())) return false;
        remaining -= static_cast<std::uint64_t>(chunk);
    }
    if (cancel.load()) return false;
    if (!unchanged(a) || !unchanged(b)) return std::nullopt;
    return true;
}

// jthread guarantees joining even when worker creation or a task throws.
template<class Function>
void parallel_for(std::size_t count, unsigned workers, std::atomic_bool& cancel, Function function, ScanControl* control) {
    if (!count) return;
    std::atomic_size_t index{0};
    std::atomic_bool failed{false};
    std::exception_ptr failure;
    std::mutex failureMutex;
    auto task = [&] {
        try {
            while (!failed.load() && proceed(cancel,control)) {
                const auto i = index.fetch_add(1);
                if (i >= count) break;
                function(i);
            }
        } catch (...) {
            std::lock_guard lock(failureMutex);
            if (!failure) failure = std::current_exception();
            failed = true;
            if(control) control->resume();
        }
    };
    {
        std::vector<std::jthread> pool;
        const auto concurrency = std::min<std::size_t>(std::clamp(workers, 1U, 128U), count);
        try {
            for (std::size_t worker = 1; worker < concurrency; ++worker) pool.emplace_back(task);
            task();
        } catch(...) {
            failed=true;
            if(control) control->resume();
            throw;
        }
    }
    if (failure) std::rethrow_exception(failure);
}

} // namespace

bool unchanged(const File& file) {
    File current{file.path};
    return snapshot(current) && current.size == file.size && current.modified == file.modified &&
        current.created == file.created && current.device == file.device && current.identity == file.identity;
}

Results find_duplicates(const std::vector<std::filesystem::path>& roots,
                        const Options& options,
                        std::atomic_bool& cancel,
                        ProgressCallback callback, ScanControl* control) {
    Results result;
    std::vector<File> files;
    std::atomic_uint64_t discovered{0}, unreadable{0}, directoriesCompleted{0}, directoriesFound{0}, bytesCompleted{0};
    std::uint64_t bytesTotal=0;
    std::mutex cbMutex;
    Progress lastProgress{};
    auto progress = [&](Stage stage, std::uint64_t done, std::uint64_t total, const std::filesystem::path& path = {}) {
        if (!proceed(cancel,control) || !callback) return;
        std::lock_guard lock(cbMutex);
        if (stage == lastProgress.stage) done = std::max(done, lastProgress.completed);
        auto currentPath=path.empty() && stage==lastProgress.stage?lastProgress.currentPath:path;
        lastProgress = {stage, done, total, discovered.load(), unreadable.load(),
            directoriesCompleted.load(),directoriesFound.load(),bytesCompleted.load(),bytesTotal,std::move(currentPath)};
        callback(lastProgress);
    };

    // Dynamic directory queue: every folder can be processed by any worker,
    // including when only one root directory was selected.
    std::mutex queueMutex, filesMutex;
    std::condition_variable ready;
    std::deque<std::filesystem::path> pending;
    std::set<PathKey> visited,excluded,knownDirectories;
    for(const auto& directory:options.excludedDirectories) {
        std::error_code ec;const auto absolute=std::filesystem::absolute(directory,ec);
        if(ec) throw std::filesystem::filesystem_error("Cannot resolve excluded directory",directory,ec);
        excluded.insert(path_key(absolute));
    }
    std::size_t active = 0;
    bool enumerationFailed = false;
    for (const auto& root : roots) {
        std::error_code ec;
        auto absolute = std::filesystem::absolute(root, ec);
        if (ec) { ++unreadable; continue; }
        pending.push_back(absolute.lexically_normal());
        if(std::filesystem::is_directory(absolute,ec) && !is_link(absolute,ec)) {
            auto key=path_key(absolute);
            if(!excluded.contains(key) && knownDirectories.insert(std::move(key)).second) ++directoriesFound;
        }
    }
    progress(Stage::enumerating, 0, 0);
    auto enumerate = [&](std::size_t) {
        try {
            for (;;) {
                if(!proceed(cancel,control)) return;
                std::filesystem::path path;
                {
                    std::unique_lock lock(queueMutex);
                    ready.wait_for(lock, std::chrono::milliseconds(50), [&] {
                        return cancel.load() || enumerationFailed || !pending.empty() || !active;
                    });
                    if (cancel.load() || enumerationFailed || (pending.empty() && !active)) return;
                    if (pending.empty()) continue;
                    path = std::move(pending.front()); pending.pop_front();
                    auto key=path_key(path);
                    if(excluded.contains(key) || !visited.insert(std::move(key)).second) continue;
                    ++active;
                }
                std::error_code ec;
                std::vector<std::filesystem::path> children, childDirectories;
                bool scannedDirectory=false;
                if (!is_link(path, ec) && !ec) {
                    if (std::filesystem::is_directory(path, ec)) {
                        scannedDirectory=true;
                        std::filesystem::directory_iterator it(path, ec), end;
                        while (!ec && it != end && proceed(cancel,control)) {
                            children.push_back(it->path());
                            std::error_code statusError;
                            if(it->is_directory(statusError) && !is_link(it->path(),statusError)) childDirectories.push_back(it->path());
                            it.increment(ec);
                        }
                    } else if (std::filesystem::is_regular_file(path, ec) && !ec) {
                        File file{path};
                        if (!snapshot(file)) ++unreadable;
                        else if (file.size >= options.minimumBytes && file.size <= options.maximumBytes && accepts_type(path, options)) {
                            {
                                std::lock_guard lock(filesMutex);
                                files.push_back(std::move(file));
                            }
                            const auto count = ++discovered;
                            if (count % 256 == 0) progress(Stage::enumerating, count, 0, path);
                        }
                    }
                }
                if (ec) ++unreadable;
                {
                    std::lock_guard lock(queueMutex);
                    for(const auto& child:childDirectories) {
                        auto key=path_key(child);
                        if(!excluded.contains(key) && knownDirectories.insert(std::move(key)).second) ++directoriesFound;
                    }
                    for (auto& child : children) pending.push_back(std::move(child));
                    --active;
                }
                ready.notify_all();
                if(scannedDirectory && ++directoriesCompleted%64==0) progress(Stage::enumerating,discovered.load(),0,path);
            }
        } catch (...) {
            { std::lock_guard lock(queueMutex); enumerationFailed = true; }
            ready.notify_all();
            throw;
        }
    };
    parallel_for(std::clamp(options.workers, 1U, 128U), options.workers, cancel, enumerate, control);
    // Retain every eligible name: hiding hard-link aliases makes a subsequent
    // scan "discover" another name of an otherwise deleted duplicate. Cache
    // content reads by physical snapshot, but keep paths for display/deletion.
    std::sort(files.begin(), files.end(), [](const File& a, const File& b) { return a.path < b.path; });
    using SnapshotKey = std::tuple<std::uint64_t, std::uint64_t, std::uint64_t, std::int64_t, std::int64_t>;
    std::map<SnapshotKey, std::size_t> sources;
    std::vector<std::size_t> contentSource(files.size());
    for (std::size_t i = 0; i < files.size(); ++i) {
        if(!proceed(cancel,control)) {result.cancelled=true;return result;}
        const auto& f = files[i];
        contentSource[i] = sources.try_emplace({f.device,f.identity,f.size,f.modified,f.created},i).first->second;
    }
    auto content_sources = [&](const std::vector<std::size_t>& paths) {
        std::vector<std::size_t> indices;
        indices.reserve(paths.size());
        for (const auto index : paths) indices.push_back(contentSource[index]);
        std::sort(indices.begin(), indices.end());
        indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
        return indices;
    };
    discovered = files.size();
    result.unreadable = unreadable.load();
    progress(Stage::enumerating, files.size(), files.size());
    result.examined = files.size();
    if (cancel.load()) { result.cancelled = true; result.unreadable = unreadable.load(); return result; }

    using Key = std::tuple<std::uint64_t, PathKey, std::int64_t, std::int64_t>;
    std::map<Key, std::vector<std::size_t>> byMetadata;
    for (std::size_t i = 0; i < files.size(); ++i) {
        if(!proceed(cancel,control)) {result.cancelled=true;return result;}
        const auto& f = files[i];
        byMetadata[{f.size, options.ignoreNames ? PathKey{} : path_key(f.path.filename()),
                    options.ignoreDates ? 0 : f.modified, options.ignoreDates ? 0 : f.created}].push_back(i);
    }
    std::erase_if(byMetadata, [&](const auto& entry) {
        const auto& members=entry.second;
        return std::none_of(members.begin()+1,members.end(),[&](std::size_t i) {
            return contentSource[i]!=contentSource[members.front()];
        });
    });
    std::vector<std::size_t> candidates;
    for (const auto& [key, members] : byMetadata)
        if (members.size() > 1) candidates.insert(candidates.end(), members.begin(), members.end());
    candidates = content_sources(candidates);

    std::atomic_uint64_t done{0};
    progress(Stage::sampling, 0, candidates.size());
    std::vector<std::optional<Signature>> sampled(files.size());
    parallel_for(candidates.size(), options.workers, cancel, [&](std::size_t n) {
        const auto index = candidates[n];
        sampled[index] = fingerprint(files[index], true, cancel, control);
        if (!sampled[index] && !cancel.load()) ++unreadable;
        const auto current = ++done;
        if (current % 256 == 0) progress(Stage::sampling, current, candidates.size(), files[index].path);
    }, control);
    if (cancel.load()) { result.cancelled = true; result.unreadable = unreadable.load(); return result; }

    progress(Stage::sampling, done.load(), candidates.size());
    std::vector<std::size_t> fullCandidates;
    for (const auto& [key, members] : byMetadata) {
        if (members.size() < 2) continue;
        std::unordered_map<Signature, std::vector<std::size_t>> partialGroups;
        for (const auto index : members)
            if (sampled[contentSource[index]]) partialGroups[*sampled[contentSource[index]]].push_back(index);
        for (auto& [hash, group] : partialGroups)
            if (group.size() > 1) fullCandidates.insert(fullCandidates.end(), group.begin(), group.end());
    }
    const auto fullSources = content_sources(fullCandidates);
    std::vector<std::optional<Signature>> hashed(files.size());
    done = 0;
    for(const auto index:fullSources) bytesTotal+=files[index].size;
    std::atomic<std::int64_t> nextBytesUpdate{0};
    auto reportBytes=[&](std::uint64_t count,const std::filesystem::path& path) {
        bytesCompleted.fetch_add(count,std::memory_order_relaxed);
        const auto now=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        auto next=nextBytesUpdate.load(std::memory_order_relaxed);
        if(now>=next && nextBytesUpdate.compare_exchange_strong(next,now+200)) progress(Stage::hashing,done.load(),fullSources.size(),path);
    };
    progress(Stage::hashing, 0, fullSources.size());
    parallel_for(fullSources.size(), options.workers, cancel, [&](std::size_t n) {
        const auto index = fullSources[n];
        hashed[index] = fingerprint(files[index], false, cancel, control, [&](std::uint64_t count) {reportBytes(count,files[index].path);});
        if (!hashed[index] && !cancel.load()) ++unreadable;
        const auto current = ++done;
        if (current % 128 == 0) progress(Stage::hashing, current, fullSources.size(), files[index].path);
    }, control);
    if (cancel.load()) { result.cancelled = true; result.unreadable = unreadable.load(); return result; }

    progress(Stage::hashing, done.load(), fullSources.size());
    using FullKey = std::tuple<Key, Signature>;
    std::map<FullKey, std::vector<std::size_t>> buckets;
    for (const auto index : fullCandidates) {
        if (!hashed[contentSource[index]]) continue;
        const auto& f = files[index];
        Key k = {f.size, options.ignoreNames ? PathKey{} : path_key(f.path.filename()),
                 options.ignoreDates ? 0 : f.modified, options.ignoreDates ? 0 : f.created};
        buckets[{std::move(k), *hashed[contentSource[index]]}].push_back(index);
    }
    struct VerifyBucket {
        std::vector<std::size_t> members;
        std::map<std::size_t, std::vector<std::size_t>> aliases;
    };
    std::vector<VerifyBucket> verifyBuckets;
    for (const auto& [key, members] : buckets) if (members.size() > 1) {
        VerifyBucket bucket;
        for (const auto index : members) bucket.aliases[contentSource[index]].push_back(index);
        // Several names of a single physical file alone do not waste space.
        if (bucket.aliases.size() < 2) continue;
        for (const auto& [source, paths] : bucket.aliases) bucket.members.push_back(paths.front());
        verifyBuckets.push_back(std::move(bucket));
    }
    // Flatten pair comparisons across buckets so even one very large duplicate
    // group can use the selected worker count. A hash collision is partitioned
    // separately below, always using byte comparisons.
    struct Pair { std::size_t first, second; };
    std::vector<Pair> pairs;
    std::vector<std::size_t> offsets;
    for (const auto& bucket : verifyBuckets) {
        const auto& members = bucket.members;
        offsets.push_back(pairs.size());
        for (std::size_t i = 1; i < members.size(); ++i) pairs.push_back({members.front(), members[i]});
    }
    std::vector<std::optional<bool>> matches(pairs.size());
    done = 0;
    progress(Stage::verifying, 0, pairs.size());
    parallel_for(pairs.size(), options.workers, cancel, [&](std::size_t n) {
        matches[n] = same_file(files[pairs[n].first], files[pairs[n].second], cancel, control);
        if (!matches[n] && !cancel.load()) ++unreadable;
        const auto current = ++done;
        if (current % 32 == 0) progress(Stage::verifying, current, pairs.size(), files[pairs[n].second].path);
    }, control);
    if (cancel.load()) { result.cancelled = true; result.unreadable = unreadable.load(); return result; }
    for (std::size_t n = 0; n < verifyBuckets.size(); ++n) {
        const auto& bucket = verifyBuckets[n];
        const auto& members = bucket.members;
        std::vector<std::vector<std::size_t>> exact{{members.front()}};
        // Collect already-proven members before recovering failed comparisons.
        // Some parallel comparisons may finish before the reference changes;
        // use their stable members to avoid splitting one duplicate group.
        for (std::size_t i = 1; i < members.size(); ++i) {
            const auto match = matches[offsets[n] + i - 1];
            if (match && *match) exact.front().push_back(members[i]);
        }
        for (std::size_t i = 1; i < members.size(); ++i) {
            if (!proceed(cancel,control)) { result.groups.clear(); result.cancelled = true; return result; }
            const auto match = matches[offsets[n] + i - 1];
            if (match && *match) continue;
            // A failed comparison may mean the common reference changed or
            // became unreadable, rather than this member. Still compare the
            // remaining candidates with independent references; otherwise one
            // bad file hides every readable duplicate in the bucket.
            if (!match && (!unchanged(files[members[i]]) ||
                !std::ifstream(files[members[i]].path,std::ios::binary).is_open())) continue;
            bool found = false;
            for (auto& group : exact) {
                for (const auto reference : group) {
                    const auto equal = same_file(files[reference], files[members[i]], cancel, control);
                    if (!equal) { ++unreadable; continue; }
                    if (*equal) found = true;
                    break;
                }
                if (found) { group.push_back(members[i]); break; }
            }
            if (!found) exact.push_back({members[i]});
        }
        for (const auto& group : exact) {
            Group out;
            std::set<std::pair<std::uint64_t,std::uint64_t>> physical;
            for (const auto index : group) {
                for (const auto alias : bucket.aliases.at(contentSource[index])) {
                    if (unchanged(files[alias])) {
                        out.files.push_back(files[alias]);
                        physical.emplace(files[alias].device,files[alias].identity);
                    } else ++unreadable;
                }
            }
            if (physical.size() < 2) continue;
            std::sort(out.files.begin(),out.files.end(),[](const File& a,const File& b) { return a.path<b.path; });
            out.size = out.files.front().size;
            out.physicalCopies = physical.size();
            result.groups.push_back(std::move(out));
        }
    }
    result.unreadable = unreadable.load();
    progress(Stage::verifying, done.load(), pairs.size());
    std::sort(result.groups.begin(), result.groups.end(), [](const Group& lhs, const Group& rhs) {
        if (lhs.size != rhs.size) return lhs.size > rhs.size;
        return lhs.files.front().path < rhs.files.front().path;
    });
    result.unreadable = unreadable.load();
    progress(Stage::finished, result.examined, result.examined);
    return result;
}

} // namespace dff
