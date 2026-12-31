// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include "../common/send-scope.hpp"

namespace tn {
struct ReceiverScopeState {
    bool compatible=false,account=false;
    bool refresh(bool first,const ReceiverNotification& notice)const{
        return first||notice.session||(!account&&notice.status)||(!compatible&&(notice.running||notice.publishing));
    }
};

// Both GUI actions and Explorer files use the same scoped, nonce-bound
// WM_COPYDATA prefix; the tag determines the remaining, bounded fields.
struct ScopedRequest {SendScope scope;string id;};
inline wstring nextRequestField(std::wstring_view& wire){
    auto end=wire.find(L'\0');require(end!=wire.npos&&end>0);
    wstring field(wire.substr(0,end));wire.remove_prefix(end+1);return field;
}
inline ScopedRequest readScopedRequest(std::wstring_view& wire){
    ScopedRequest result{{utf8(nextRequestField(wire)),utf8(nextRequestField(wire))},utf8(nextRequestField(wire))};
    require(validScope(result.scope)&&validSession(result.id));return result;
}
inline wstring scopedRequestPrefix(const SendScope& scope,const string& id){
    require(validScope(scope)&&validSession(id));
    wstring wire=wide(scope.first);wire+=L'\0';wire+=wide(scope.second);wire+=L'\0';wire+=wide(id);wire+=L'\0';
    return wire;
}
}
