// SPDX-License-Identifier: BSD-3-Clause
#include "native.hpp"
#include <cstdio>
#include <gtk/gtk.h>

using namespace tn;

namespace {
GdkClipboard* clipboard() {
    GdkDisplay* display = gdk_display_get_default();
    require(display != nullptr, "no display (run under xvfb-run)");
    return gdk_display_get_clipboard(display);
}

void pump(int milliseconds) {
    int64_t until = nowMs() + milliseconds;
    while (nowMs() < until) {
        while (g_main_context_iteration(nullptr, FALSE)) {}
        ::usleep(10000);
    }
}

struct Captured {
    Payload payload;
    string error;
    bool done = false;
};

Captured capture() {
    Captured result;
    captureClipboard([&](Payload payload, string error) {
        result.payload = std::move(payload);
        result.error = std::move(error);
        result.done = true;
    });
    int64_t until = nowMs() + 6000;
    while (!result.done && nowMs() < until) {
        while (g_main_context_iteration(nullptr, FALSE)) {}
        ::usleep(10000);
    }
    require(result.done, "clipboard capture timed out");
    return result;
}

void testText() {
    const string text = "Windows/Android → Linux\r\n第二行 🌐";
    putClipboard(text);
    pump(80);
    auto result = capture();
    require(result.error.empty(), result.error.c_str());
    require(result.payload.text == text && result.payload.paths.empty() && result.payload.png.empty());
}

void testImage(const string& pngPath) {
    GError* error = nullptr;
    GFile* file = g_file_new_for_path(pngPath.c_str());
    GdkTexture* texture = gdk_texture_new_from_file(file, &error);
    g_object_unref(file);
    require(texture != nullptr && error == nullptr, error ? error->message : "cannot load fixture image");
    gdk_clipboard_set_texture(clipboard(), texture);
    g_object_unref(texture);
    pump(80);
    auto result = capture();
    require(result.error.empty(), result.error.c_str());
    require(result.payload.text.empty() && result.payload.paths.empty());
    require(result.payload.png.size() > 45 && result.payload.png.starts_with("\x89PNG\r\n\x1a\n"));
}

void testFiles(const string& first, const string& second) {
    GError* error = nullptr;
    char* uri1 = g_filename_to_uri(first.c_str(), nullptr, &error);
    require(uri1 != nullptr && error == nullptr, "cannot encode first URI");
    char* uri2 = g_filename_to_uri(second.c_str(), nullptr, &error);
    require(uri2 != nullptr && error == nullptr, "cannot encode second URI");
    string list = string(uri1) + "\r\n" + uri2 + "\r\n";
    g_free(uri1);
    g_free(uri2);
    GBytes* bytes = g_bytes_new(list.data(), list.size());
    GdkContentProvider* provider = gdk_content_provider_new_for_bytes("text/uri-list", bytes);
    g_bytes_unref(bytes);
    require(gdk_clipboard_set_content(clipboard(), provider));
    g_object_unref(provider);
    pump(80);
    auto result = capture();
    require(result.error.empty(), result.error.c_str());
    require(result.payload.paths.size() == 2);
    require(result.payload.paths[0] == first && result.payload.paths[1] == second);
    require(result.payload.text.empty() && result.payload.png.empty());
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 4) {
        std::fputs("usage: clipboard-test IMAGE_PNG FIRST_FILE SECOND_FILE\n", stderr);
        return 2;
    }
    gtk_init();
    try {
        testText();
        puts("ok: clipboard text");
        testImage(argv[1]);
        puts("ok: clipboard image");
        testFiles(argv[2], argv[3]);
        puts("ok: clipboard files");
        puts("PASS linux-clipboard");
        return 0;
    } catch (const std::exception& exc) {
        std::fprintf(stderr, "Failed: %s\n", exc.what());
        return 1;
    }
}
