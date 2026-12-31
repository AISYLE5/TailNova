// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "zip.hpp"
#include "progress.hpp"
#include "local_http.hpp"

namespace tn {
constexpr Deadline transferTimeoutMs = 24*60*60*1000;
constexpr unsigned collectorRetryMs = 10000;
constexpr unsigned collectorRetryMaxMs = 60000;
// One long-poll request rather than waking a collector periodically.
constexpr unsigned collectorWaitSeconds = 3600;

struct ReceiveNameError {};
struct InboxIdle {};
inline bool inboxReady(const Network& net){
    return net.hasAccount && (net.backend.empty() || net.backend=="Running") && validPeerKey(net.identity);
}
// Durable journal is scoped to the profile and stable core delivery ID.
vector<std::pair<string,string>> pendingReceipts(const string& identity);
void saveReceipt(const string& identity,const string& id,const string& data);
struct WaitingFile {string name;uint64_t size=0;string id;};
struct InboxPage {uint64_t revision=0;vector<WaitingFile> items;string next;bool incomplete=false;};
InboxPage parseInboxPage(string_view json);
bool validTaildropName(string_view name);
NativeString numberedReceiveName(const NativeString& name,unsigned n);
void randomBytes(unsigned char (&bytes)[16]);
string randomReceiveName();

struct Receipt {
    string id;
    NativeString directory,temp,target;
    FileStamp stamp,directoryStamp;
    bool committed=false;
};
using SaveReceipt=std::function<void(const Receipt&)>;
enum class Recovery { Retry, Published, Uncertain };
void receiveFileTransaction(const NativeString& directory,const NativeString& name,
                            const LocalProducer& body,Receipt receipt,const SaveReceipt& record);
Recovery recoverReceipt(const Receipt& receipt);
struct PreparedFile {
    NativeString path,name;
    bool directory=false;
    const string* png=nullptr;
    uint64_t length=0;
    FileStamp stamp;
    InputFile spool;
};
PreparedFile prepareFile(const NativeString&,bool multi,const std::function<void()>& check);
struct Recipient {string key;std::shared_ptr<SendProgress> progress;};
bool sendFileBatch(const Payload&,const Network&,const vector<Recipient>&);
struct InboxRun {string session;bool retry=false;};
bool collectInbox(const NativeString& directory,WatchCancel cancel,InboxRun& run);
} // namespace tn
