// SPDX-License-Identifier: BSD-3-Clause
#include "files.hpp"
#include "clipboard.hpp"
#include "protocol.hpp"

namespace tn {
namespace {
NativeString imageName() {
    unsigned char bytes[16];
    randomBytes(bytes);
    string name = "Clipboard-";
    constexpr char hex[] = "0123456789abcdef";
    for (auto byte : bytes) {
        name += hex[byte >> 4];
        name += hex[byte & 15];
    }
    return nativeString(name + ".png");
}

struct Batch {
    PathList args{TN_TEXT("file"), TN_TEXT("cp"), TN_TEXT("--update-interval"), TN_TEXT("0")};
    std::unique_ptr<Folder> folder;
    const string* png = nullptr;
};
} // namespace

bool sendFiles(const Payload& item, const string& key) {
    // Validate every input before the first transfer. Reserve room for quotes,
    // switches, executable and destination in the Windows command line.
    vector<Batch> batches;
    size_t used = 0;
    for (const auto& raw : item.paths) {
        auto [path, directory] = inspectPath(raw);
        if (directory) {
            batches.emplace_back().folder = std::make_unique<Folder>(path);
            used = 0;
        } else {
            auto length = path.size() + 3;
            require(length <= 30000, tr(TN_TEXT("文件路径过长。"), TN_TEXT("File path is too long.")));
            if (!used || used + length > 30000) {
                batches.emplace_back();
                used = 0;
            }
            batches.back().args.push_back(std::move(path));
            used += length;
        }
    }
    if (!item.png.empty()) {
        require(validPng(item.png), unreadableImage());
        batches.emplace_back().png = &item.png;
    }
    require(!batches.empty());
    for (auto& batch : batches) {
        auto net = status();
        auto peer = net.find(key);
        // Do not redirect a partially delivered selection to another device.
        if (!peer && &batch == &batches.front()) return false;
        require(peer);
        checkedAdapter(net, *peer);
        if (batch.folder || batch.png) {
            batch.args.push_back(TN_TEXT("--name"));
            batch.args.push_back(batch.folder ? batch.folder->name : imageName());
            batch.args.push_back(TN_TEXT("-"));
        }
        batch.args.push_back(nativeString(peer->ip + ":"));
        try {
            runFileCp(batch.args, {batch.folder.get(), batch.png, net.official});
        } catch (const Error& error) {
            if (stopped() || error.hasMessage()) throw;
            throw Error{tr(TN_TEXT("Taildrop 未完成传输。请先核对对方已收到的项目，再重试。"),
                           TN_TEXT("Taildrop did not finish. Check what the recipient received before retrying."))};
        }
    }
    return true;
}
} // namespace tn
