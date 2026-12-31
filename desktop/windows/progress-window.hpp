// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "../common/progress.hpp"

namespace tn {
class ProgressWindow {
public:
    explicit ProgressWindow(bool standalone=false);
    ~ProgressWindow();
    ProgressWindow(const ProgressWindow&)=delete;
    std::shared_ptr<SendProgress> add(const Payload& p,std::shared_ptr<SendBatch> batch={}){return book.add(p,std::move(batch));}
    void toggle();
    bool visible() const;
private:
    friend void verifyProgressWindow();
    struct View;
    ProgressBook book;
    std::unique_ptr<View> view;
};
} // namespace tn
