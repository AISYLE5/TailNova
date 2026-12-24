// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "zip.hpp"
#include "progress.hpp"
#include "local_http.hpp"

namespace tn {
constexpr unsigned transferTimeoutMs = 3600000;
constexpr unsigned collectorRetryMs = 10000;
// One long-poll request rather than waking a collector periodically.
constexpr unsigned collectorWaitSeconds = 3600;

struct WaitingFile {string name;uint64_t size=0;};
vector<WaitingFile> parseWaitingFiles(string_view json);
bool validTaildropName(string_view name);
NativeString numberedReceiveName(const NativeString& name,unsigned n);
void randomBytes(unsigned char (&bytes)[16]);
string randomReceiveName();

// Native file handles reject a replaced file with links/reparse points.
InputFile openSendFile(const NativeString& path,uint64_t& size);
// Stage in the destination filesystem; apply quarantine and publish atomically
// without replacing an existing file. The body producer validates the pinned
// account and complete transfer before it returns.
void receiveFileAtomically(const NativeString& directory,const NativeString& name,
                           const LocalProducer& body,const std::function<void()>& beforePublish);
bool collectInbox(const NativeString& directory,bool official,WatchCancel cancel,
                  const std::function<bool()>& mayCollect={});
} // namespace tn
