// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "zip.hpp"
#include "progress.hpp"

namespace tn {
constexpr unsigned transferTimeoutMs = 3600000;
constexpr unsigned collectorRetryMs = 10000;

inline PathList collectCommand(const NativeString& directory) {
    return {TN_TEXT("file"), TN_TEXT("get"), TN_TEXT("--conflict=rename"), TN_TEXT("--loop"), directory};
}

struct TransferInput {
    const Folder* folder = nullptr;
    const string* png = nullptr;
    bool official = false; // Pin each batch to the same backend that authenticated the destination.
    SendProgress* progress = nullptr;

    explicit operator bool() const { return folder || png; }
    void writeTo(OutputPipe pipe) const {
        if(progress)progress->checkCancelled();
        if (folder) folder->writeTo(pipe,progress);
        else writeAll(pipe, png->data(), png->size());
    }
};

// CLI failures can span pipe reads even when the process exits successfully.
struct TransferOutput {
    size_t matched = 0;
    bool failed = false;
    void consume(string_view chunk) {
        if (failed) return;
        constexpr string_view word = "failed";
        for (char ch : chunk) {
            if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
            if (ch == word[matched]) ++matched;
            else matched = ch == word.front() ? 1 : 0;
            if (matched == word.size()) {
                failed = true;
                return;
            }
        }
    }
};

void randomBytes(unsigned char (&bytes)[16]);
void runFileCp(const PathList& args, TransferInput input);
} // namespace tn
