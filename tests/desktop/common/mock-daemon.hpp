// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "../../../desktop/common/network.hpp"
#include "../../../desktop/common/progress.hpp"
// Fake protocol executables must never read or mutate the real daemon.
namespace tn {
string localRequest(string_view,Deadline){throw Error{};}
string localRequest(string_view,Deadline,unsigned){throw Error{};}
void watchOutgoing(WatchCancel,const OutgoingConsumer&){throw Error{};}
void runBoundLogout(const string&,const string&){throw Error{};}
void runBoundPreference(const string&,const string&,const string&,const string&){throw Error{};}
void runNetworkSet(const string&,const string&){throw Error{};}
} // namespace tn
