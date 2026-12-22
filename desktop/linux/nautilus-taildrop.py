#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Nautilus context-menu bridge: queue files with the native TailNova client."""
import os
import subprocess
import sys

import gi
gi.require_version("Gio", "2.0")
gi.require_version("GLib", "2.0")

for _namespace in ("4.1", "4.0"):
    try:
        gi.require_version("Nautilus", _namespace)
        break
    except ValueError:
        continue
else:
    sys.exit("tailnova-nautilus: no supported Nautilus GI namespace")

from gi.repository import GObject, Nautilus  # noqa: E402

_LABEL = "通过 TailNova 发送" if os.environ.get("LANG", "").startswith("zh") else "Send with TailNova"


class TailNovaMenuProvider(GObject.GObject, Nautilus.MenuProvider):
    def _paths(self, files):
        paths = []
        for file_info in files:
            location = file_info.get_location()
            path = location.get_path() if location is not None else None
            if path:
                paths.append(path)
        return paths

    def _send(self, _item, paths):
        if not paths:
            return
        try:
            subprocess.Popen(
                ["tailnova", "--send-files", *paths],
                stdin=subprocess.DEVNULL,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                start_new_session=True,
            )
        except OSError:
            pass

    def get_file_items(self, files):
        paths = self._paths(files)
        if not paths:
            return []
        item = Nautilus.MenuItem(
            name="TailNovaExtensions::Send",
            label=_LABEL,
            tip="Send these files or folders to the default TailNova device",
        )
        item.connect("activate", self._send, paths)
        menu = Nautilus.Menu()
        menu.append_item(item)
        top = Nautilus.MenuItem(
            name="TailNovaExtensions::Top",
            label=_LABEL,
            tip="Send via Taildrop",
        )
        top.set_submenu(menu)
        return [top]

    def get_background_items(self, _folder):
        return []
