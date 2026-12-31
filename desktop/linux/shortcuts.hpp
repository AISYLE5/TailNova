// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include <gio/gio.h>

namespace tn {
class Shortcuts {
public:
    using Callback = std::function<void(const string&)>;
    using Status = std::function<void(bool, const string&)>;
    Shortcuts(Callback activated, Status status);
    ~Shortcuts();
    void start(const string& accelerator);
    void stop();
    void response(const string& path, GVariant* parameters);
    void activated(const string& path, GVariant* parameters);

private:
    enum class Stage { Idle, Creating, Binding, Ready, Failed };
    void requestCreate();
    void requestBind();
    void fail(const string& reason);
    void setStatus(bool ready, const string& text);

    Callback callback;
    Status onStatus;
    GDBusConnection* bus = nullptr;
    guint requestSub = 0, sessionSub = 0;
    string sessionPath, pendingToken, trigger, label;
    Stage stage = Stage::Idle;
    guint counter = 0;
};
} // namespace tn
