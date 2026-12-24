// SPDX-License-Identifier: BSD-3-Clause
#include "files.hpp"
#include "clipboard.hpp"
#include "protocol.hpp"
#include "progress.hpp"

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
    vector<OutgoingItem> items;
};
} // namespace

bool sendFiles(const Payload& item, const string& key,std::shared_ptr<SendProgress> progress) {
    // Validate every input before the first transfer. Reserve room for quotes,
    // switches, executable and destination in the Windows command line.
    vector<Batch> batches;
    size_t used = 0;
    for (const auto& raw : item.paths) {
        if(progress)progress->checkCancelled();
        auto [path, directory] = inspectPath(raw);
        if (directory) {
            auto& batch=batches.emplace_back();
            batch.folder = std::make_unique<Folder>(path);
            batch.items.push_back({batch.folder->name,{}});
            used = 0;
        } else {
            auto length = path.size() + 3;
            require(length <= 30000, tr(TN_TEXT("文件路径过长。"), TN_TEXT("File path is too long.")));
            if (!used || used + length > 30000) {
                batches.emplace_back();
                used = 0;
            }
            batches.back().items.push_back({fileLeaf(path),{}});
            batches.back().args.push_back(std::move(path));
            used += length;
        }
    }
    if (!item.png.empty()) {
        require(validPng(item.png), unreadableImage());
        auto& batch=batches.emplace_back();
        batch.png=&item.png;batch.items.push_back({imageName(),item.png.size()});
    }
    require(!batches.empty());
    std::unique_ptr<OutgoingWatch> watcher;
    string identity;bool official=false;size_t confirmed=0;
    for (auto& batch : batches) {
        if(progress)progress->checkCancelled();
        auto net = status();
        if(progress)progress->checkCancelled();
        auto peer = net.find(key);
        // Do not redirect a partially delivered selection to another device.
        if (!peer && &batch == &batches.front()) return false;
        require(peer);
        checkedAdapter(net, *peer);
        if(&batch==&batches.front()){
            identity=net.identity;official=net.official;
            if(progress){
                progress->target(peer->name);
                auto colon=peer->key.find(':');require(colon!=string::npos);
                try{watcher=std::make_unique<OutgoingWatch>(official,peer->key.substr(colon+1),progress);}
                catch(...){} // lack of progress observation never prevents a Taildrop send
            }
        }else require(net.identity==identity&&net.official==official,
            tr(TN_TEXT("发送期间连接内核或账号发生变化，请核对已收到的项目。"),TN_TEXT("Backend or account changed during sending. Check received items.")));
        if(watcher)watcher->start(confirmed+1,batch.items);
        else if(progress)progress->file(confirmed+1,batch.items.front().name,batch.items.front().knownSize);
        if (batch.folder || batch.png) {
            batch.args.push_back(TN_TEXT("--name"));
            batch.args.push_back(batch.items.front().name);
            batch.args.push_back(TN_TEXT("-"));
        }
        batch.args.push_back(nativeString(peer->ip + ":"));
        try {
            if(progress)progress->checkCancelled();
            runFileCp(batch.args, {batch.folder.get(), batch.png, net.official,progress.get()});
            confirmed+=batch.items.size();
            if(watcher)watcher->finish(confirmed);
            else if(progress)progress->confirmed(confirmed);
        } catch (const Error& error) {
            if (stopped() || (progress&&progress->cancelRequested()) || error.hasMessage()) throw;
            throw Error{tr(TN_TEXT("Taildrop 未完成传输。请先核对对方已收到的项目，再重试。"),
                           TN_TEXT("Taildrop did not finish. Check what the recipient received before retrying."))};
        }
    }
    return true;
}
} // namespace tn
