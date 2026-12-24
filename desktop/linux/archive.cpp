// SPDX-License-Identifier: BSD-3-Clause
#include "../common/zip.hpp"
#include "../common/progress.hpp"
#include <algorithm>
#include <cerrno>
#include <dirent.h>
#include <filesystem>
#include <sys/stat.h>

namespace tn {
std::pair<string, bool> inspectPath(const string& raw) {
    require(!raw.empty() && raw.find('\0') == string::npos, "文件路径无效。");
    std::error_code ec;
    auto path = std::filesystem::absolute(std::filesystem::path(raw), ec).lexically_normal();
    require(!ec && !path.empty(), "文件路径无效。");
    string result = path.generic_string();
    while (result.size() > 1 && result.back() == '/') result.pop_back();
    struct stat st{};
    require(::lstat(result.c_str(), &st) == 0, tr("无法访问文件。", "Cannot access the file."));
    require(!S_ISLNK(st.st_mode), tr("无法发送链接。", "Links are unsupported."));
    require(S_ISDIR(st.st_mode) || S_ISREG(st.st_mode),
            tr("只能发送普通文件或文件夹。", "Only regular files and folders can be sent."));
    return {std::move(result), S_ISDIR(st.st_mode)};
}

static uint32_t dosTime(time_t mtime) {
    struct tm t{};
    localtime_r(&mtime, &t);
    int year = std::clamp(t.tm_year + 1900, 1980, 2107);
    uint16_t date = uint16_t(((year - 1980) << 9) | ((t.tm_mon + 1) << 5) | t.tm_mday);
    uint16_t time = uint16_t((t.tm_hour << 11) | (t.tm_min << 5) | (t.tm_sec >> 1));
    return (uint32_t(date) << 16) | time;
}

void writeAll(int fd, const void* data, size_t size) {
    auto p = static_cast<const char*>(data);
    while (size) {
        require(!stopped(), tr("操作已取消。", "Cancelled."));
        waitFd(fd, POLLOUT);
        ssize_t n = ::write(fd, p, size);
        if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
        require(n > 0, tr("写入传输管道失败。", "Cannot write the transfer pipe."));
        p += n;
        size -= size_t(n);
    }
}

void enumerateChildren(const string& dir, const string& prefix, vector<Entry>& entries,SendProgress* progress) {
    struct stat current{};
    require(::lstat(dir.c_str(), &current) == 0 && S_ISDIR(current.st_mode),
            tr("文件夹在打包期间发生了变化。", "The folder changed while packing."));
    DIR* raw = ::opendir(dir.c_str());
    require(raw != nullptr, tr("无法读取要发送的文件夹。", "Cannot read the folder."));
    Finally closed{[&] { ::closedir(raw); }};
    struct stat opened{};
    require(::fstat(dirfd(raw), &opened) == 0 && opened.st_ino == current.st_ino &&
                opened.st_dev == current.st_dev,
            tr("文件夹在打包期间发生了变化。", "The folder changed while packing."));
    while (true) {
        errno = 0;
        auto* item = ::readdir(raw);
        if (!item) {
            require(errno == 0, tr("无法读取要发送的文件夹。", "Cannot read the folder."));
            break;
        }
        require(!stopped(), tr("操作已取消。", "Cancelled."));
        if(progress)progress->checkCancelled();
        string child = item->d_name;
        if (child == "." || child == "..") continue;
        require(g_utf8_validate(child.data(), gssize(child.size()), nullptr),
                tr("文件名不是有效的 UTF-8，无法打包。", "A filename is not valid UTF-8."));
        struct stat st{};
        require(::fstatat(dirfd(raw), child.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0, tr("无法读取要发送的文件夹。", "Cannot read the folder."));
        require(!S_ISLNK(st.st_mode),
                tr("文件夹包含链接，已取消打包。", "Cannot pack folders containing links."));
        bool directory = S_ISDIR(st.st_mode);
        require(directory || S_ISREG(st.st_mode),
                tr("文件夹包含不支持的特殊文件。", "The folder contains a special file."));
        appendEntry(entries, prefix, child, directory);
    }
}

Folder::Folder(const string& root) {
    require(root != "/" && root.starts_with('/'), tr("不能发送整个根目录。", "Cannot send the filesystem root."));
    auto leaf = std::filesystem::path(root).filename().string();
    require(!leaf.empty() && validUtf8(leaf), tr("请选择具体文件夹。", "Select a concrete folder."));
    parent = root.substr(0, root.size() - leaf.size());
    name = leaf + ".zip";
    require(name.size() <= 65535, tr("文件夹名称过长。", "Folder name is too long."));
}

InputFile openEntry(const Folder& folder, Entry& e) {
    int flags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW | (e.directory ? O_DIRECTORY : O_NONBLOCK);
    Fd file(::open(folder.pathFor(e).c_str(), flags));
    require(bool(file), tr("无法读取要打包的文件。", "Cannot read a file while packing."));
    struct stat st{};
    require(::fstat(file.get(), &st) == 0 && !S_ISLNK(st.st_mode) && S_ISDIR(st.st_mode) == e.directory &&
                S_ISREG(st.st_mode) == !e.directory,
            tr("文件夹在打包期间发生了变化。", "The folder changed while packing."));
    e.timestamp = dosTime(st.st_mtime);
    e.size = e.directory ? 0 : uint64_t(st.st_size);
    e.modified=uint64_t(st.st_mtim.tv_sec)*1000000000ULL+st.st_mtim.tv_nsec;
    e.changed=uint64_t(st.st_ctim.tv_sec)*1000000000ULL+st.st_ctim.tv_nsec;
    return file;
}

void verifyEntry(InputFile& file,const Entry& e) {
    struct stat st{};
    require(::fstat(file.get(),&st)==0&&S_ISREG(st.st_mode)&&uint64_t(st.st_size)==e.size&&
        uint64_t(st.st_mtim.tv_sec)*1000000000ULL+st.st_mtim.tv_nsec==e.modified&&
        uint64_t(st.st_ctim.tv_sec)*1000000000ULL+st.st_ctim.tv_nsec==e.changed,
        tr("文件在打包期间发生了变化。","A file changed while packing."));
}

size_t readEntry(InputFile& file, unsigned char* data, size_t size) {
    ssize_t count;
    do {
        count = ::read(file.get(), data, size);
    } while (count < 0 && errno == EINTR && !stopped());
    require(count >= 0, tr("无法读取要打包的文件。", "Cannot read a file while packing."));
    return size_t(count);
}
} // namespace tn
