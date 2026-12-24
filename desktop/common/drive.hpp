// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "network.hpp"

namespace tn {
struct DriveShare {
    string name,path,who;
    bool operator==(const DriveShare&)const=default;
};
bool validShareName(string_view);
vector<DriveShare> parseDriveShares(string_view);
string driveJsonString(string_view);
// All share mutations use the same version-pinned LocalAPI, not the CLI table.
inline constexpr string_view driveSharesPath="/localapi/v0/drive/shares";
}
