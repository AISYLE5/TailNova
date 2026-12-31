// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "network.hpp"
#include <utility>

namespace tn {
using SendScope=std::pair<string,string>;
inline bool validScope(const SendScope& s){return validPeerKey(s.first)&&validSession(s.second);}
inline bool emptyScope(const SendScope& s){return s.first.empty()&&s.second.empty();}
// A Running account/session remains valid while the control connection is
// transiently offline. The user's actual send requires a fresh online state.
inline SendScope accountScope(const Network& n){
    if(n.protocol!=tailnovaProtocol||n.backend!="Running"||!n.hasAccount||!validPeerKey(n.identity)||!validSession(n.session))return {};
    return {n.identity,n.session};
}
inline std::optional<SendScope> sendScope(const Network& n,const SendScope& cached,const SendScope& expected){
    auto now=accountScope(n);
    if(!n.online||!validScope(now)||(!emptyScope(cached)&&cached!=now)||(!emptyScope(expected)&&expected!=now))return {};
    return now;
}
}
