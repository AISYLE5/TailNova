// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "../common/ui.hpp"
#include <gtk/gtk.h>
#include <memory>

namespace tn {
class Core;

// A separate top-level surface: never present or transiently raise Settings
// just to select a recipient. Placement is left to the compositor.
class SendPicker {
public:
    explicit SendPicker(Core& core) : core(core) {}
    bool open(PathList paths, const string& activationToken, PeerKeys fixedTargets = {},const string& identity={},const string& session={},uint64_t offer=0);
    void devicesUpdated(const ui::Devices& model);
    void close();
    GtkWindow* window() const;

private:
    struct Session;
    struct RetiredPane;
    void closeCurrent(bool fromStackNotify);
    bool flushRetired();
    void cancelDeferredOpen();
    Core& core;
    std::shared_ptr<Session> current;
    std::shared_ptr<RetiredPane> retired;
    guint deferredOpen=0;
};
} // namespace tn
