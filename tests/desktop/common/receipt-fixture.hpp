// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "desktop-localapi.hpp"
namespace tn {
static std::map<string,std::map<string,string>> receipts;
vector<std::pair<string,string>> pendingReceipts(const string& account){vector<std::pair<string,string>> out;for(const auto& [id,data]:receipts[account])out.emplace_back(id,data);return out;}
void saveReceipt(const string& account,const string& id,const string& data){
    if(id==localFixture::rejectCommit&&data.starts_with(id+"\n1\n"))throw Error{};
    if(data.empty())receipts[account].erase(id);else receipts[account][id]=data;
}
}
