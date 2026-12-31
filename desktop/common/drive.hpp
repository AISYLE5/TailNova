// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "network.hpp"
#include <functional>

namespace tn {
struct DriveShare {
    string name,path,who;
    bool operator==(const DriveShare&)const=default;
};
bool validShareName(string_view);
vector<DriveShare> parseDriveShares(string_view);
string driveJsonString(string_view);
string driveShareKey(const DriveShare&);
enum class DriveAction { Add, Rename, Stop };
struct DriveMutation {
    DriveAction action;
    string old,name,path,expected;
};
struct DriveSnapshot {
    string scope,session;
    bool known=false,share=false,access=false,listed=false;
    vector<DriveShare> shares;
    NativeString note;
};
// Shared platform-neutral LocalAPI policy and mutations. Only the native
// frontend owns folder selection, confirmation, and rendering.
class DriveClient {
public:
    using Request=std::function<string(string_view,string_view,string_view,unsigned,string_view,string_view,string_view)>;
    DriveClient();
    explicit DriveClient(Request fn):request(std::move(fn)){}
    DriveSnapshot snapshot(string_view observed={},string_view session={}) const;
    DriveSnapshot mutate(string_view scope,string_view session,const DriveMutation&,const std::function<void()>& beforeWrite={})const;
private:
    Request request;
    Network state()const;
    static void requireScope(const Network&,string_view,string_view);
};
// All share mutations use the same version-pinned LocalAPI, not the CLI table.
inline constexpr string_view driveSharesPath="/localapi/v0/tailnova-drive-shares";
}
