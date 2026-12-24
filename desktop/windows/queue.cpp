// SPDX-License-Identifier: BSD-3-Clause
#include "queue.hpp"

namespace tn {
void SendQueue::push(Job job) {
    AcquireSRWLockExclusive(&lock);
    Finally unlock{[&]{ReleaseSRWLockExclusive(&lock);}};
    require(ready);
    bool wake=jobs.empty();
    jobs.push(std::move(job));
    if (wake) SetEvent(ready);
}
void SendQueue::finish() {
    AcquireSRWLockExclusive(&lock);
    jobs.finish();
    ReleaseSRWLockExclusive(&lock);
}
bool SendQueue::pop(Job& job) {
    AcquireSRWLockExclusive(&lock);
    Finally unlock{[&]{ReleaseSRWLockExclusive(&lock);}};
    bool found=jobs.pop(job);
    if (jobs.empty()) ResetEvent(ready);
    return found;
}
} // namespace tn
