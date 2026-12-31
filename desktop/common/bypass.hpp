// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "network.hpp"
namespace tn {
struct BypassRule {
 string destination,name,device,scope,protocol="all",ports="*",when="core";
 bool enabled=true;
 NativeString title() const;
 NativeString traffic() const;
 NativeString state(string_view code) const;
 string encode() const;
 bool operator==(const BypassRule&)const=default;
};
vector<BypassRule> bypassRules(string_view encoded);
string encodeBypass(const vector<BypassRule>& rules);
string bypassNetwork(string_view value);
}
