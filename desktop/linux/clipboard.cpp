// SPDX-License-Identifier: BSD-3-Clause
#include "../common/clipboard.hpp"
#include <gdk/gdk.h>

namespace tn {
namespace {
struct Capture {
    ClipboardCallback callback;
    GdkClipboard* clipboard = nullptr;
    size_t next = 0;
    GInputStream* stream = nullptr;
    string mime, data;
    ~Capture() {
        if (stream) g_object_unref(stream);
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

// Read the representation the file manager actually supplied. In particular,
// Nautilus' copied-files format is not a GdkFileList on every GTK backend.
constexpr char gnomeFiles[] = "x-special/gnome-copied-files";
constexpr char uriList[] = "text/uri-list";

void invalidFiles(Capture* state) {
    finishCapture(state, {}, tr("无法读取已复制的本地文件，请重新复制。",
                                "Cannot read the copied local files. Copy them again."));
}

void finishFileStream(Capture* state) {
    const bool gnome = state->mime == gnomeFiles;
    bool header = !gnome, urlsOnly = true, sawUrl = false;
    size_t bytes = 0;
    PathList paths;
    string_view data(state->data);
    if (data.find('\0') != data.npos) return invalidFiles(state);
    while (!data.empty()) {
        auto end = data.find('\n');
        auto line = data.substr(0, end);
        data.remove_prefix(end == data.npos ? data.size() : end + 1);
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (!header) {
            if (line != "copy" && line != "cut") return invalidFiles(state);
            header = true;
            continue;
        }
        if (line.empty() || (!gnome && line.front() == '#')) continue;
        // A browser may offer an ordinary link as both URI list and text.
        if (!gnome && (line.starts_with("https://") || line.starts_with("http://"))) {
            sawUrl = true;
            continue;
        }
        urlsOnly = false;
        auto uri = string(line);
        gchar* host = nullptr;
        gchar* path = g_filename_from_uri(uri.c_str(), &host, nullptr);
        bool local = (!host || !*host || !g_ascii_strcasecmp(host, "localhost")) &&
                     path && g_path_is_absolute(path);
        if (local) {
            bytes += strlen(path);
            local = bytes <= pathBytesLimit && paths.size() < pathCountLimit;
            if (local) paths.emplace_back(path);
        }
        g_free(path);
        g_free(host);
        if (!local) return invalidFiles(state);
    }
    if (!gnome && sawUrl && urlsOnly) return readText(state);
    if (paths.empty() || sawUrl) return invalidFiles(state);
    Payload payload;
    payload.paths = std::move(paths);
    finishCapture(state, std::move(payload), {});
}

void readFileChunk(Capture* state) {
    g_input_stream_read_bytes_async(state->stream, 65536, G_PRIORITY_DEFAULT, nullptr,
        [](GObject* source, GAsyncResult* res, gpointer data) {
            auto* self = static_cast<Capture*>(data);
            auto* chunk = g_input_stream_read_bytes_finish(G_INPUT_STREAM(source), res, nullptr);
            if (!chunk) return invalidFiles(self);
            gsize n = 0;
            auto* p = static_cast<const char*>(g_bytes_get_data(chunk, &n));
            bool fits = n <= pathBytesLimit - self->data.size();
            if (n && fits) self->data.append(p, n);
            g_bytes_unref(chunk);
            if (!fits) return invalidFiles(self);
            if (n) readFileChunk(self);
            else finishFileStream(self);
        }, state);
}

void readFileStream(Capture* state) {
    static const char* types[]{gnomeFiles, uriList, nullptr};
    gdk_clipboard_read_async(state->clipboard, types, G_PRIORITY_DEFAULT, nullptr,
        [](GObject* source, GAsyncResult* res, gpointer data) {
            auto* self = static_cast<Capture*>(data);
            const char* mime = nullptr;
            self->stream = gdk_clipboard_read_finish(GDK_CLIPBOARD(source), res, &mime, nullptr);
            if (!self->stream || !mime) return invalidFiles(self);
            self->mime = mime;
            readFileChunk(self);
        }, state);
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
                invalidFiles(self);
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
            invalidFiles(self);
        },
        state);
}

void readNext(Capture* state) {
    auto* formats = gdk_clipboard_get_formats(state->clipboard);
    while (state->next < std::size(clipboardOrder)) {
        switch (clipboardOrder[state->next++]) {
        case Format::Files:
            if (hasMime(formats, gnomeFiles) || hasMime(formats, uriList)) return readFileStream(state);
            if (gdk_content_formats_contain_gtype(formats, GDK_TYPE_FILE_LIST)) return readFiles(state);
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
    auto* state = new Capture{std::move(callback), g_object_ref(clipboard), 0, nullptr, {}, {}};
    readNext(state);
}
} // namespace tn
