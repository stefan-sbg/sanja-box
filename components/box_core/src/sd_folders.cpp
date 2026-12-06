#include "sd_folders.hpp"

#include <algorithm>

#include "file_names.hpp"

namespace sanja {

namespace {

std::string pathOf(const std::string& folder) { return "/" + folder; }

}  // namespace

bool SdFolders::contains(const std::string& folderPath, const std::string& name) {
    const auto entries = sdFiles_.list(folderPath);
    return std::any_of(entries.begin(), entries.end(), [&](const SdEntry& entry) { return sameName(entry.name, name); });
}

bool SdFolders::exists(const std::string& folder) {
    if (!isValidName(folder, kMaxFolderNameBytes)) return false;
    const auto root = sdFiles_.list("/");
    return std::any_of(root.begin(), root.end(),
                       [&](const SdEntry& entry) { return entry.isFolder && entry.name == folder; });
}

std::vector<SdFolderSummary> SdFolders::list() {
    std::vector<SdFolderSummary> folders;
    for (const auto& entry : sdFiles_.list("/")) {
        if (!entry.isFolder || !isVisible(entry)) continue;
        SdFolderSummary folder{entry.name, 0};
        for (const auto& inside : sdFiles_.list(pathOf(entry.name))) {
            if (isTrack(inside)) ++folder.tracks;
        }
        folders.push_back(folder);
    }
    std::sort(folders.begin(), folders.end(),
              [](const SdFolderSummary& a, const SdFolderSummary& b) { return fileNameLess(a.name, b.name); });
    return folders;
}

std::optional<std::vector<std::string>> SdFolders::files(const std::string& folder) {
    if (!exists(folder)) return std::nullopt;
    std::vector<std::string> names;
    for (const auto& entry : sdFiles_.list(pathOf(folder))) {
        if (!entry.isFolder && isVisible(entry)) names.push_back(entry.name);
    }
    std::sort(names.begin(), names.end(), fileNameLess);
    return names;
}

SdOutcome SdFolders::create(const std::string& folder) {
    if (!isValidName(folder, kMaxFolderNameBytes)) return SdOutcome::Invalid;
    if (contains("/", folder)) return SdOutcome::Exists;
    return sdFiles_.makeFolder(pathOf(folder)) ? SdOutcome::Ok : SdOutcome::Failed;
}

SdUploadStart SdFolders::startUpload(const std::string& folder, const std::string& file, std::size_t size,
                                     KeepAwake keepAwake) {
    if (!isValidName(file, kMaxFileNameBytes) || !endsWithMp3(file)) return {SdOutcome::Invalid, nullptr};
    if (!exists(folder)) return {SdOutcome::NotFound, nullptr};
    if (contains(pathOf(folder), file)) return {SdOutcome::Exists, nullptr};
    if (size > sdFiles_.freeBytes()) return {SdOutcome::NoSpace, nullptr};
    auto writer = sdFiles_.createFile(pathOf(folder) + "/" + file);
    if (!writer) return {SdOutcome::Failed, nullptr};
    return {SdOutcome::Ok, std::make_unique<SdUpload>(std::move(writer), size, std::move(keepAwake))};
}

SdOutcome SdUpload::receive(ByteSource& body) {
    if (!writer_) return SdOutcome::Failed;  // received already
    const auto writer = std::move(writer_);  // discards the file unless finished
    std::vector<std::uint8_t> buffer(kPieceBytes);
    std::size_t received = 0;
    for (;;) {
        const int n = body.read(buffer.data(), std::min(buffer.size(), size_ - received + 1));
        if (n < 0) return SdOutcome::Failed;
        if (n == 0) break;
        received += static_cast<std::size_t>(n);
        if (received > size_) return SdOutcome::Failed;
        if (!writer->write(reinterpret_cast<const char*>(buffer.data()), static_cast<std::size_t>(n))) {
            return SdOutcome::Failed;
        }
    }
    if (received != size_) return SdOutcome::Failed;
    return writer->finish() ? SdOutcome::Ok : SdOutcome::Failed;
}

std::uint64_t SdFolders::freeBytes() { return sdFiles_.freeBytes(); }

std::optional<std::string> SdFolders::filePath(const std::string& folder, const std::string& file) {
    if (!exists(folder)) return std::nullopt;
    for (const auto& entry : sdFiles_.list(pathOf(folder))) {
        if (!entry.isFolder && isVisible(entry) && entry.name == file) return pathOf(folder) + "/" + file;
    }
    return std::nullopt;
}

std::optional<std::string> SdFolders::folderPath(const std::string& folder) {
    if (!exists(folder)) return std::nullopt;
    return pathOf(folder);
}

SdOutcome SdFolders::remove(const std::string& path) { return sdFiles_.remove(path) ? SdOutcome::Ok : SdOutcome::Failed; }

}  // namespace sanja
