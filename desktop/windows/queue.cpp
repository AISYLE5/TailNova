// SPDX-License-Identifier: BSD-3-Clause
#include "queue.hpp"

namespace tn {
void SendQueue::push(Job job) {
    AcquireSRWLockExclusive(&lock);
    Finally unlock{[&]{ReleaseSRWLockExclusive(&lock);}};
    require(signals[0]&&signals[1]);
    auto lane=Jobs::laneFor(job);
    jobs.push(std::move(job),lane);sync();
}
void SendQueue::finish(bool text) {
    AcquireSRWLockExclusive(&lock);
    Finally unlock{[&]{ReleaseSRWLockExclusive(&lock);}};
    jobs.finish(text);
}
bool SendQueue::pop(Job& job,bool text) {
    AcquireSRWLockExclusive(&lock);
    Finally unlock{[&]{ReleaseSRWLockExclusive(&lock);}};
    bool found=jobs.pop(job,text);sync();return found;
}
} // namespace tn
