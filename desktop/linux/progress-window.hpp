// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "../common/progress.hpp"
#include <gtk/gtk.h>

namespace tn {
class ProgressWindow {
public:
    explicit ProgressWindow(GtkApplication*);
    ~ProgressWindow();
    ProgressWindow(const ProgressWindow&)=delete;
    std::shared_ptr<SendProgress> add(const Payload& p){return book.add(p);}
    void show();
private:
    struct View;
    ProgressBook book;
    std::unique_ptr<View> view;
};
} // namespace tn
