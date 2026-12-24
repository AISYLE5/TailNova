// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "../../../desktop/common/network.hpp"
#include "../../../desktop/common/progress.hpp"
// Fake protocol executables must never read or mutate the real daemon.
namespace tn {
string localRequest(bool,string_view,Deadline){throw Error{};}
string localRequest(bool,string_view,Deadline,unsigned){throw Error{};}
void watchOutgoing(bool,WatchCancel,const OutgoingConsumer&){throw Error{};}
void runNetworkSet(bool,const string&,const string&){throw Error{};}
} // namespace tn
