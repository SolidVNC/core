// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/files/local_files.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <string_view>
#include <utility>

#include "solidvnc/base/disk_file.h"
#include "solidvnc/base/files.h"
#include "system.h"
#include "task_thread.h"

namespace solidvnc {
namespace {

/** The largest number of parts for the same file, if it comes more than one time at once. */
constexpr int kMaxParts = 16;

/** The largest number of files with the same name and a number. */
constexpr int kMaxCopies = 10000;

/**
 * Get the number for a part. Two files with the same source, name, size and
 * time have the same number, and no other files.
 * @param info    The file.
 * @param source  The person or the computer that sends the file.
 * @param copy    0, or a different value if the part is in use.
 * @return Eight digits.
 */
std::string partNumber(const FileInfo& info, const std::string& source, int copy) {
    const std::string text = source + '\n' + info.name + '\n' + std::to_string(info.size) + '\n' +
                             std::to_string(info.modified) + '\n' + std::to_string(copy);
    std::uint64_t hash = 0xCBF29CE484222325;  // FNV-1a
    for (const char c : text) hash = (hash ^ static_cast<unsigned char>(c)) * 0x100000001B3;
    char digits[9];
    std::snprintf(digits, sizeof digits, "%08lx", static_cast<unsigned long>((hash ^ hash >> 32) & 0xFFFFFFFF));
    return digits;
}

/** A file name in two parts. */
struct SplitName {
    std::string base;
    std::string extension;  ///< With its dot, or empty.
};

/**
 * Divide a name before its last dot.
 * @param name  The name without folders.
 */
SplitName splitName(const std::string& name) {
    const std::size_t dot = name.rfind('.');
    if (dot == std::string::npos || dot == 0) return {name, ""};
    return {name.substr(0, dot), name.substr(dot)};
}

#ifdef __MSDOS__
/**
 * Change a name to one that DOS can use.
 * @param name  The name of a file or a folder.
 */
std::string localName(const std::string& name) {
    const auto keep = [](std::string_view text, std::size_t length) {
        std::string result;
        for (const char c : text) {
            const bool letter = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
            if (result.size() == length) break;
            if (letter) result.push_back(c);
            else if (c >= 'a' && c <= 'z') result.push_back(static_cast<char>(c - 'a' + 'A'));
            else if (static_cast<unsigned char>(c) < 0x80 && c != '.') result.push_back('_');
        }
        return result;
    };
    const SplitName parts = splitName(name);
    const std::string base = keep(parts.base, 8);
    const std::string extension = keep(parts.extension, 3);
    return (base.empty() ? "_" : base) + (extension.empty() ? "" : "." + extension);
}

/** Get the name for the part of a file. */
std::string partName(const std::string&, const std::string& number) { return number + ".PRT"; }

/** Add a number to a name that is in use. */
std::string copyName(const std::string& name, int number) {
    const SplitName parts = splitName(name);
    const std::string end = "~" + std::to_string(number);
    return parts.base.substr(0, 8 - end.size()) + end + parts.extension;
}
#else
/** The system permits no longer name, in bytes. */
#ifdef SOLIDVNC_CLASSIC_MAC
constexpr std::size_t kMaxName = 31;
#else
constexpr std::size_t kMaxName = 255;
#endif

/**
 * Change a name to one that this system can use.
 * @param name  The name of a file or a folder.
 */
std::string localName(std::string name) {
#ifdef _WIN32
    for (char& c : name) {
        if (std::string_view("<>\"|?*").find(c) != std::string_view::npos) c = '_';
    }
#endif
#ifdef SOLIDVNC_CLASSIC_MAC
    // The system does not use UTF-8 for its names.
    for (char& c : name) {
        if (static_cast<unsigned char>(c) >= 0x80) c = '_';
    }
    if (name.size() > kMaxName) {
        const std::string extension = splitName(name).extension.substr(0, 8);
        name = name.substr(0, kMaxName - extension.size()) + extension;
    }
#endif
    return name;
}

/**
 * Get the name for the part of a file.
 * @param name    The name of the file.
 * @param number  The result of partNumber().
 */
std::string partName(const std::string& name, const std::string& number) {
    const std::string end = number + ".part";
    return name.size() + 1 + end.size() > kMaxName ? end : name + "." + end;
}

/**
 * Add a number to a name that is in use.
 * @param name    The name.
 * @param number  The number.
 */
std::string copyName(const std::string& name, int number) {
    const SplitName parts = splitName(name);
    const std::string end = " (" + std::to_string(number) + ")" + parts.extension;
#ifdef SOLIDVNC_CLASSIC_MAC
    if (parts.base.size() + end.size() > kMaxName) return parts.base.substr(0, kMaxName - end.size()) + end;
#endif
    return parts.base + end;
}
#endif

/**
 * Make the name of a local file safe for a different computer.
 * @param name  The name without folders.
 */
std::string nameToSend(std::string name) {
    for (char& c : name) {
#ifdef SOLIDVNC_CLASSIC_MAC
        if (static_cast<unsigned char>(c) >= 0x80) c = '_';  // It is not UTF-8.
#endif
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F || c == '\\' || c == ':') c = '_';
    }
    if (!name.empty() && (name.back() == '.' || name.back() == ' ')) name.back() = '_';
    return isSafeFileName(name) ? name : "_" + name;
}

/**
 * Remove the separators at the end of a path.
 * @param path  The path.
 */
std::string withoutEnd(std::string path) {
    while (path.size() > 1 && (path.back() == '/' || path.back() == joinPath("x", "")[1])) path.pop_back();
    return path;
}

/**
 * Add the files of a directory to a list.
 * @param path   The directory.
 * @param name   The name of the directory for the other computer.
 * @param files  The list.
 */
void addDirectory(const std::string& path, const std::string& name, std::vector<FileToSend>& files) {
    for (const DiskEntry& entry : listDirectory(path)) {
        const std::string entryPath = joinPath(path, entry.name);
        const std::string entryName = name + "/" + nameToSend(entry.name);
        if (entry.type == DiskEntryType::File) files.push_back({entryPath, entryName});
        // The limit of the names also stops an endless directory.
        else if (entry.type == DiskEntryType::Directory && isSafeFileName(entryName)) {
            addDirectory(entryPath, entryName, files);
        }
    }
}

}  // namespace

std::vector<FileToSend> filesToSend(const std::string& path) {
    std::vector<FileToSend> files;
    const std::string start = withoutEnd(path);
    const DiskEntry entry = diskEntry(start, true);
    if (entry.type == DiskEntryType::File) files.push_back({start, nameToSend(entry.name)});
    if (entry.type == DiskEntryType::Directory) addDirectory(start, nameToSend(entry.name), files);
    return files;
}

/** The part that uses the disk. Only the tasks of its thread use the members. */
class LocalFiles::Disk {
public:
    /**
     * Keep the directory.
     * @param directory       The directory for the received files.
     * @param printDirectory  The directory for the received print jobs.
     */
    Disk(std::string directory, std::string printDirectory)
        : directory_(std::move(directory)),
          printDirectory_(printDirectory.empty() ? directory_ : std::move(printDirectory)) {}

    /** Close all files. */
    ~Disk() {
        thread_.stop();
        while (!files_.empty()) close(files_.begin()->first, true);
    }

    /** Refer to FileDesk::start(). */
    void start(FileDeskListener& listener) {
        listener_ = &listener;
        thread_.start();
    }

    /**
     * Do a function in the thread of the disk.
     * @param task  The function. Its parameter is this object.
     */
    template <class Task>
    void post(Task task) {
        thread_.post([this, task = std::move(task)] { task(*this); });
    }

    /** Refer to FileDesk::receive(). */
    void receive(DeskNumber number, const FileInfo& info, const std::string& source) {
        std::string directory = info.print ? printDirectory_ : directory_;
        std::string_view name = info.name;
        for (std::size_t end; (end = name.find('/')) != std::string_view::npos; name.remove_prefix(end + 1)) {
            directory = joinPath(directory, localName(std::string(name.substr(0, end))));
            makeDirectory(directory);
            // A link could go to a directory that the user did not select.
            if (diskEntry(directory, false).type != DiskEntryType::Directory) {
                return listener_->onFailed(number, FileStop::NoAccess);
            }
        }
        auto open = std::make_unique<OpenFile>();
        open->info = info;
        open->directory = directory;
        open->name = localName(std::string(name));
        open->receives = true;
        // Other users of this computer must not read a printed document.
        const FileAccess access = info.print ? FileAccess::Owner : FileAccess::Default;
        bool good = false;
        for (int copy = 0; copy < kMaxParts && !good && !open->file.failedForSpace(); ++copy) {
            open->path = joinPath(directory, partName(open->name, partNumber(info, source, copy)));
            good = !isInUse(open->path) && open->file.open(open->path, DiskFile::Mode::Append, access);
        }
        if (!good) {
            return listener_->onFailed(number, open->file.failedForSpace() ? FileStop::DiskFull : FileStop::NoAccess);
        }
        open->length = open->file.size();
        if (open->length > info.size) {
            open->length = 0;
            open->file.truncate(0);
        }
        const std::uint64_t length = open->length;
        files_[number] = std::move(open);
        listener_->onWritten(number, length);
    }

    /** Refer to FileDesk::write(). */
    void write(DeskNumber number, const FileBlock& data) {
        OpenFile* const open = find(number);
        if (open == nullptr) return;
        if (!open->file.append(*data)) {
            return fail(number, open->file.failedForSpace() ? FileStop::DiskFull : FileStop::NoAccess);
        }
        open->length += data->size();
        listener_->onWritten(number, open->length);
    }

    /** Refer to FileDesk::finish(). */
    void finish(DeskNumber number) {
        OpenFile* const open = find(number);
        if (open == nullptr) return;
        if (open->length != open->info.size) return fail(number, FileStop::Other);
        if (!open->file.close()) return fail(number, FileStop::DiskFull);
        std::string path = joinPath(open->directory, open->name);
        bool renamed = renameToNewFile(open->path, path);
        for (int i = 1; !renamed && i < kMaxCopies && diskEntry(path, false).type != DiskEntryType::None; ++i) {
            path = joinPath(open->directory, copyName(open->name, i));
            renamed = renameToNewFile(open->path, path);
        }
        if (!renamed) return fail(number, FileStop::NoAccess);
        setModified(path, open->info.modified);
        files_.erase(number);
        listener_->onSaved(number, path);
    }

    /** Refer to FileDesk::open(). */
    void open(DeskNumber number, const std::string& path) {
        auto open = std::make_unique<OpenFile>();
        if (!open->file.open(path, DiskFile::Mode::Read)) return listener_->onFailed(number, FileStop::NoAccess);
        const DiskEntry entry = diskEntry(path, true);
        const FileInfo info{nameToSend(entry.name), open->file.size(), entry.modified};
        files_[number] = std::move(open);
        listener_->onOpened(number, info);
    }

    /** Refer to FileDesk::read(). */
    void read(DeskNumber number, std::uint64_t position, std::size_t count) {
        OpenFile* const open = find(number);
        if (open == nullptr) return;
        auto data = std::make_shared<std::vector<std::uint8_t>>(count);
        const auto length = open->file.read(position, *data);
        if (!length) return fail(number, FileStop::NoAccess);
        data->resize(*length);
        listener_->onRead(number, std::move(data));
    }

    /** Refer to FileDesk::close(). */
    void close(DeskNumber number, bool keepPart) {
        OpenFile* const open = find(number);
        if (open == nullptr) return;
        open->file.close();
        if (open->receives && (!keepPart || open->length == 0)) removeFile(open->path);
        files_.erase(number);
    }

private:
    /** An open file. Only a received file uses the other members. */
    struct OpenFile {
        DiskFile file;
        bool receives = false;
        FileInfo info;
        std::string directory;
        std::string name;         ///< The name of the complete file.
        std::string path;         ///< The path of the part.
        std::uint64_t length = 0; ///< The length of the part.
    };

    /**
     * Tell if a transfer writes a part now.
     * @param path  The path of the part.
     */
    bool isInUse(const std::string& path) const {
        return std::ranges::any_of(
            files_, [&](const auto& item) { return item.second->receives && item.second->path == path; });
    }

    /**
     * Find an open file.
     * @param number  The number.
     * @return The file, or null.
     */
    OpenFile* find(DeskNumber number) {
        const auto found = files_.find(number);
        return found == files_.end() ? nullptr : found->second.get();
    }

    /**
     * Close a file after a failure, and tell the listener. The part goes away.
     * @param number  The file.
     * @param reason  The cause.
     */
    void fail(DeskNumber number, FileStop reason) {
        close(number, false);
        listener_->onFailed(number, reason);
    }

    std::string directory_;
    std::string printDirectory_;
    FileDeskListener* listener_ = nullptr;
    std::map<DeskNumber, std::unique_ptr<OpenFile>> files_;
    TaskThread thread_;
};

LocalFiles::LocalFiles(std::string directory, std::string printDirectory)
    : disk_(std::make_unique<Disk>(std::move(directory), std::move(printDirectory))) {}
LocalFiles::~LocalFiles() = default;

void LocalFiles::start(FileDeskListener& listener) {
    disk_->start(listener);
    listener.onDeskChanged("user");  // The user of this program does not change.
}

void LocalFiles::receive(DeskNumber number, const FileInfo& info, const std::string& source) {
    disk_->post([number, info, source](Disk& disk) { disk.receive(number, info, source); });
}

void LocalFiles::write(DeskNumber number, FileBlock data) {
    disk_->post([number, data = std::move(data)](Disk& disk) { disk.write(number, data); });
}

void LocalFiles::finish(DeskNumber number) {
    disk_->post([number](Disk& disk) { disk.finish(number); });
}

void LocalFiles::open(DeskNumber number, const std::string& path) {
    disk_->post([number, path](Disk& disk) { disk.open(number, path); });
}

void LocalFiles::read(DeskNumber number, std::uint64_t position, std::size_t count) {
    disk_->post([number, position, count](Disk& disk) { disk.read(number, position, count); });
}

void LocalFiles::close(DeskNumber number, bool keepPart) {
    disk_->post([number, keepPart](Disk& disk) { disk.close(number, keepPart); });
}

}  // namespace solidvnc
