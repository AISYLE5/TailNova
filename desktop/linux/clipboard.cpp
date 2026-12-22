// SPDX-License-Identifier: BSD-3-Clause
#include "../common/clipboard.hpp"
#include <gdk/gdk.h>

namespace tn {
namespace {
struct Capture {
    ClipboardCallback callback;
    GdkClipboard* clipboard = nullptr;
    size_t next = 0;
    ~Capture() {
        if (clipboard) g_object_unref(clipboard);
    }
};

void finishCapture(Capture* state, Payload payload, string error) {
    auto callback = std::move(state->callback);
    delete state;
    if (callback) callback(std::move(payload), std::move(error));
}

bool hasMime(GdkContentFormats* formats, const char* mime) {
    return gdk_content_formats_contain_mime_type(formats, mime);
}

bool hasImageMime(GdkContentFormats* formats) {
    if (gdk_content_formats_contain_gtype(formats, GDK_TYPE_TEXTURE)) return true;
    gsize count = 0;
    const char* const* mimes = gdk_content_formats_get_mime_types(formats, &count);
    for (gsize i = 0; i < count; ++i)
        if (mimes[i] && g_ascii_strncasecmp(mimes[i], "image/", 6) == 0) return true;
    return false;
}

void readNext(Capture* state);

void readImage(Capture* state) {
    gdk_clipboard_read_texture_async(
        state->clipboard, nullptr,
        [](GObject* source, GAsyncResult* result, gpointer data) {
            auto* self = static_cast<Capture*>(data);
            GError* error = nullptr;
            GdkTexture* texture =
                gdk_clipboard_read_texture_finish(GDK_CLIPBOARD(source), result, &error);
            if (!texture) {
                g_clear_error(&error);
                finishCapture(self, {}, unreadableImage());
                return;
            }
            int width = gdk_texture_get_width(texture);
            int height = gdk_texture_get_height(texture);
            GBytes* bytes = nullptr;
            if (width > 0 && height > 0 && uint64_t(width) * height <= pixelLimit)
                bytes = gdk_texture_save_to_png_bytes(texture);
            g_object_unref(texture);
            if (!bytes) {
                finishCapture(self, {}, unreadableImage());
                return;
            }
            gsize size = 0;
            const void* raw = g_bytes_get_data(bytes, &size);
            bool valid = raw && validPng({static_cast<const char*>(raw), size});
            Payload payload;
            if (valid) payload.png.assign(static_cast<const char*>(raw), size);
            g_bytes_unref(bytes);
            if (valid) finishCapture(self, std::move(payload), {});
            else finishCapture(self, {}, tr("无法编码剪贴板图片。", "Cannot encode the clipboard image."));
        },
        state);
}

void readText(Capture* state) {
    gdk_clipboard_read_text_async(
        state->clipboard, nullptr,
        [](GObject* source, GAsyncResult* result, gpointer data) {
            auto* self = static_cast<Capture*>(data);
            GError* error = nullptr;
            char* text = gdk_clipboard_read_text_finish(GDK_CLIPBOARD(source), result, &error);
            if (!text || error) {
                g_clear_error(&error);
                g_free(text);
                finishCapture(self, {}, emptyClipboard());
                return;
            }
            string value = text;
            g_free(text);
            if (!validText(value)) {
                finishCapture(self, {}, invalidText());
                return;
            }
            Payload payload;
            payload.text = std::move(value);
            finishCapture(self, std::move(payload), {});
        },
        state);
}

void readFiles(Capture* state) {
    gdk_clipboard_read_value_async(
        state->clipboard, GDK_TYPE_FILE_LIST, G_PRIORITY_DEFAULT, nullptr,
        [](GObject* source, GAsyncResult* result, gpointer data) {
            auto* self = static_cast<Capture*>(data);
            GError* error = nullptr;
            const GValue* value = gdk_clipboard_read_value_finish(GDK_CLIPBOARD(source), result, &error);
            if (!value || error || !G_VALUE_HOLDS(value, GDK_TYPE_FILE_LIST)) {
                g_clear_error(&error);
                readNext(self);
                return;
            }
            PathList paths;
            size_t bytes = 0;
            auto* list = static_cast<GdkFileList*>(g_value_get_boxed(value));
            for (GSList* item = list ? gdk_file_list_get_files(list) : nullptr; item; item = item->next) {
                GFile* file = G_FILE(item->data);
                char* path = file ? g_file_get_path(file) : nullptr;
                if (path && g_path_is_absolute(path)) {
                    bytes += strlen(path);
                    if (bytes > pathBytesLimit || paths.size() >= pathCountLimit) {
                        g_free(path);
                        finishCapture(self, {}, tr("复制的文件列表过长。", "The copied file list is too large."));
                        return;
                    }
                    paths.emplace_back(path);
                } else {
                    g_free(path);
                    paths.clear();
                    break;
                }
                g_free(path);
            }
            if (!paths.empty()) {
                Payload payload;
                payload.paths = std::move(paths);
                finishCapture(self, std::move(payload), {});
                return;
            }
            readNext(self);
        },
        state);
}

void readNext(Capture* state) {
    auto* formats = gdk_clipboard_get_formats(state->clipboard);
    while (state->next < std::size(clipboardOrder)) {
        switch (clipboardOrder[state->next++]) {
        case Format::Files:
            if (hasMime(formats, "text/uri-list") || hasMime(formats, "x-special/gnome-copied-files") ||
                gdk_content_formats_contain_gtype(formats, GDK_TYPE_FILE_LIST)) return readFiles(state);
            break;
        case Format::Image:
            if (hasImageMime(formats)) return readImage(state);
            break;
        case Format::Text: return readText(state);
        }
    }
    finishCapture(state, {}, emptyClipboard());
}
} // namespace

void putClipboard(const string& text) {
    GdkDisplay* display = gdk_display_get_default();
    require(display != nullptr, tr("没有可用的图形显示会话。", "No graphical display session is available."));
    GdkClipboard* clipboard = gdk_display_get_clipboard(display);
    require(clipboard != nullptr, tr("无法访问桌面剪贴板。", "Cannot access the desktop clipboard."));
    gdk_clipboard_set_text(clipboard, text.c_str());
}

void captureClipboard(ClipboardCallback callback) {
    GdkDisplay* display = gdk_display_get_default();
    if (!display) {
        callback({}, tr("没有可用的图形显示会话。", "No graphical display session is available."));
        return;
    }
    GdkClipboard* clipboard = gdk_display_get_clipboard(display);
    auto* state = new Capture{std::move(callback), g_object_ref(clipboard), false};
    readNext(state);
}
} // namespace tn
