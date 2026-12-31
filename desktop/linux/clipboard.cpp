// SPDX-License-Identifier: BSD-3-Clause
#include "../common/clipboard.hpp"
#include <gdk/gdk.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <algorithm>

namespace tn {
namespace {
struct Capture;
Capture* activeCapture=nullptr;
bool decodingImage=false;
struct Capture {
    ClipboardCallback callback;
    GdkClipboard* clipboard = nullptr;
    size_t next = 0;
    GInputStream* stream = nullptr;
    string mime, data;
    vector<string> imageFormats;
    vector<const char*> imageTypes;
    GCancellable* cancel=g_cancellable_new();
    guint timer=0;gulong changed=0;
    const void* owner=nullptr;
    ~Capture() {
        if(activeCapture==this)activeCapture=nullptr;
        if(timer)g_source_remove(timer);
        if(changed&&clipboard)g_signal_handler_disconnect(clipboard,changed);
        g_clear_object(&cancel);
        if (stream) g_object_unref(stream);
        if (clipboard) g_object_unref(clipboard);
    }
};

void finishCapture(Capture* state, Payload payload, string error) {
    if(g_cancellable_is_cancelled(state->cancel)){payload={};error=tr("剪贴板已改变或读取超时。","Clipboard changed or reading timed out.");}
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

// Clipboard formats are negotiated on the GUI thread. Image decoding and
// PNG encoding run in a one-shot worker; the callback returns to the GUI loop.
struct ImageInput {
    string mime,data;
    GdkTexture* texture=nullptr;
    ~ImageInput(){if(texture)g_object_unref(texture);}
};

bool boundedSize(int w,int h){return w>0&&h>0&&uint64_t(w)*h<=pixelLimit;}

Payload processImage(ImageInput& input,GCancellable* cancel){
    require(!g_cancellable_is_cancelled(cancel));
    Payload payload;
    if(input.texture){
        require(boundedSize(gdk_texture_get_width(input.texture),gdk_texture_get_height(input.texture)),unreadableImage());
        // A local texture has already been decoded. GTK's immutable texture
        // is thread-safe; release the encoded buffer as soon as it is copied.
        auto* bytes=gdk_texture_save_to_png_bytes(input.texture);require(bytes!=nullptr,unreadableImage());
        Finally free{[&]{g_bytes_unref(bytes);}};
        gsize size=0;auto* data=static_cast<const char*>(g_bytes_get_data(bytes,&size));
        require(data&&validPng({data,size}),unreadableImage());
        payload.png.assign(data,size);
        return payload;
    }
    const bool png=input.mime=="image/png";
    if(png)require(checkedPngEnvelope(input.data),unreadableImage());
    GError* error=nullptr;
    auto* loader=gdk_pixbuf_loader_new_with_mime_type(input.mime.c_str(),&error);
    g_clear_error(&error);require(loader!=nullptr,unreadableImage());
    Finally release{[&]{g_object_unref(loader);}};
    struct Dimensions {bool accepted=false,rejected=false;} bounds;
    g_signal_connect(loader,"size-prepared",G_CALLBACK(+[](GdkPixbufLoader* l,int width,int height,gpointer ptr){
        auto& d=*static_cast<Dimensions*>(ptr);
        if(!boundedSize(width,height)){
            d.rejected=true;
            // Prevent a decoder from allocating a full oversized texture
            // if dimensions and pixel data arrive in the same input block.
            gdk_pixbuf_loader_set_size(l,1,1);
        }else d.accepted=true;
    }),&bounds);
    bool closed=false;
    Finally close{[&]{if(!closed){GError* e=nullptr;gdk_pixbuf_loader_close(loader,&e);g_clear_error(&e);}}};
    for(size_t pos=0;pos<input.data.size();){
        require(!g_cancellable_is_cancelled(cancel));
        size_t length=std::min<size_t>(65536,input.data.size()-pos);
        auto ok=gdk_pixbuf_loader_write(loader,reinterpret_cast<const guchar*>(input.data.data()+pos),length,&error);
        g_clear_error(&error);
        require(ok&&!bounds.rejected,unreadableImage());pos+=length;
    }
    closed=true;auto ok=gdk_pixbuf_loader_close(loader,&error);g_clear_error(&error);
    auto* pixels=gdk_pixbuf_loader_get_pixbuf(loader);
    require(ok&&bounds.accepted&&!bounds.rejected&&pixels&&boundedSize(gdk_pixbuf_get_width(pixels),gdk_pixbuf_get_height(pixels)),unreadableImage());
    if(png){
        // The platform decoder has consumed the entire PNG; retain its exact
        // original bytes, including metadata and compression, without encoding.
        payload.png=std::move(input.data);
        return payload;
    }
    string().swap(input.data); // do not retain the input while encoding
    auto save=+[](const gchar* buffer,gsize count,GError** error,gpointer ptr)->gboolean{
        auto& out=*static_cast<string*>(ptr);
        if(count>imageLimit-out.size()){
            g_set_error_literal(error,GDK_PIXBUF_ERROR,GDK_PIXBUF_ERROR_INSUFFICIENT_MEMORY,"PNG exceeds the clipboard limit");
            return FALSE;
        }
        try{out.append(buffer,count);return TRUE;}
        catch(...){g_set_error_literal(error,GDK_PIXBUF_ERROR,GDK_PIXBUF_ERROR_INSUFFICIENT_MEMORY,"Unable to allocate PNG");return FALSE;}
    };
    ok=gdk_pixbuf_save_to_callback(pixels,save,&payload.png,"png",&error,nullptr);
    g_clear_error(&error);
    require(ok&&validPng(payload.png),unreadableImage());
    return payload;
}
void imageWorker(Capture* state,ImageInput* input){
    if(g_cancellable_is_cancelled(state->cancel)){delete input;return finishCapture(state,{},unreadableImage());}
    decodingImage=true;
    auto* task=g_task_new(nullptr,state->cancel,+[](GObject*,GAsyncResult* result,gpointer data){
        decodingImage=false;
        auto* self=static_cast<Capture*>(data);GError* error=nullptr;
        std::unique_ptr<Payload> payload(static_cast<Payload*>(g_task_propagate_pointer(G_TASK(result),&error)));
        g_clear_error(&error);
        if(payload)finishCapture(self,std::move(*payload),{});
        else finishCapture(self,{},unreadableImage());
    },state);
    g_task_set_task_data(task,input,+[](gpointer ptr){delete static_cast<ImageInput*>(ptr);});
    g_task_run_in_thread(task,+[](GTask* task,gpointer,gpointer data,GCancellable* cancel){
        try{
            auto payload=new Payload(processImage(*static_cast<ImageInput*>(data),cancel));
            g_task_return_pointer(task,payload,+[](gpointer ptr){delete static_cast<Payload*>(ptr);});
        }catch(...){g_task_return_new_error(task,G_IO_ERROR,G_IO_ERROR_INVALID_DATA,"Invalid clipboard image");}
    });
    g_object_unref(task);
}

void readImageChunk(Capture* state){
    g_input_stream_read_bytes_async(state->stream,65536,G_PRIORITY_DEFAULT,state->cancel,
        +[](GObject* source,GAsyncResult* res,gpointer data){
            auto* self=static_cast<Capture*>(data);GError* error=nullptr;
            auto* chunk=g_input_stream_read_bytes_finish(G_INPUT_STREAM(source),res,&error);
            g_clear_error(&error);
            if(!chunk)return finishCapture(self,{},unreadableImage());
            gsize n=0;auto* p=static_cast<const char*>(g_bytes_get_data(chunk,&n));
            bool fits=n<=imageLimit-self->data.size();
            if(n&&fits)try{self->data.append(p,n);}catch(...){fits=false;}
            g_bytes_unref(chunk);
            if(!fits||(self->mime=="image/png"&&self->data.size()>=33&&!pngDimensions(self->data)))
                return finishCapture(self,{},unreadableImage());
            if(n)return readImageChunk(self);
            // Close the clipboard stream before starting CPU-heavy work.
            g_clear_object(&self->stream);
            auto* input=new ImageInput{std::move(self->mime),std::move(self->data)};
            imageWorker(self,input);
        },state);
}
void readImage(Capture* state){
    if(decodingImage)return finishCapture(state,{},tr("正在结束上一张图片的读取，请稍后重试。","The previous image is still being processed. Try again."));
    auto* formats=gdk_clipboard_get_formats(state->clipboard);
    // Prefer the exact PNG stream. Other encoded image MIME types are decoded
    // with bounded input and pixel dimensions, not through unbounded textures.
    auto& ordered=state->imageFormats;
    if(hasMime(formats,"image/png"))ordered.emplace_back("image/png");
    // Only negotiate formats for which a native decoder is actually installed.
    GSList* loaders=gdk_pixbuf_get_formats();
    Finally freeFormats{[&]{g_slist_free(loaders);}};
    for(auto* it=loaders;it;it=it->next){
        auto* format=static_cast<GdkPixbufFormat*>(it->data);
        if(gdk_pixbuf_format_is_disabled(format))continue;
        gchar** names=gdk_pixbuf_format_get_mime_types(format);
        if(names)for(auto p=names;*p;++p)
            if(hasMime(formats,*p)&&std::find(ordered.begin(),ordered.end(),*p)==ordered.end())ordered.emplace_back(*p);
        g_strfreev(names);
    }
    if(!ordered.empty()){
        auto& types=state->imageTypes;
        for(auto& type:ordered)types.push_back(type.c_str());
        types.push_back(nullptr);
        gdk_clipboard_read_async(state->clipboard,types.data(),G_PRIORITY_DEFAULT,state->cancel,
            +[](GObject* source,GAsyncResult* res,gpointer data){
                auto* self=static_cast<Capture*>(data);const char* mime=nullptr;
                self->stream=gdk_clipboard_read_finish(GDK_CLIPBOARD(source),res,&mime,nullptr);
                if(!self->stream||!mime)return finishCapture(self,{},unreadableImage());
                self->mime=mime;
                readImageChunk(self);
            },state);
        return;
    }
    // A GdkTexture GType with no encoded representations is local data.
    // Check dimensions before encoding and never create an unbounded foreign
    // texture just to inspect its dimensions.
    if(!gdk_clipboard_is_local(state->clipboard))
        return finishCapture(state,{},unreadableImage());
    gdk_clipboard_read_texture_async(state->clipboard,state->cancel,
        +[](GObject* source,GAsyncResult* result,gpointer data){
            auto* self=static_cast<Capture*>(data);GError* error=nullptr;
            auto* texture=gdk_clipboard_read_texture_finish(GDK_CLIPBOARD(source),result,&error);
            g_clear_error(&error);
            if(!texture)return finishCapture(self,{},unreadableImage());
            imageWorker(self,new ImageInput{{},{},texture});
        },state);
}
void readTextChunk(Capture* state) {
    g_input_stream_read_bytes_async(state->stream,8192,G_PRIORITY_DEFAULT,state->cancel,
        +[](GObject* source,GAsyncResult* result,gpointer data){
            auto* self=static_cast<Capture*>(data);
            auto* bytes=g_input_stream_read_bytes_finish(G_INPUT_STREAM(source),result,nullptr);
            if(!bytes)return finishCapture(self,{},emptyClipboard());
            gsize n=0;auto* raw=static_cast<const char*>(g_bytes_get_data(bytes,&n));
            if(n>textLimit-self->data.size()){g_bytes_unref(bytes);return finishCapture(self,{},invalidText());}
            if(n)self->data.append(raw,n);
            g_bytes_unref(bytes);
            if(n)return readTextChunk(self);
            if(!validText(self->data))return finishCapture(self,{},invalidText());
            Payload payload;payload.text=std::move(self->data);
            finishCapture(self,std::move(payload),{});
        },state);
}
void readText(Capture* state) {
    g_clear_object(&state->stream);state->data.clear();
    static const char* types[]={"text/plain;charset=utf-8","text/plain","UTF8_STRING",nullptr};
    gdk_clipboard_read_async(state->clipboard,types,G_PRIORITY_DEFAULT,state->cancel,
        +[](GObject* source,GAsyncResult* result,gpointer data){
            auto* self=static_cast<Capture*>(data);const char* mime=nullptr;
            self->stream=gdk_clipboard_read_finish(GDK_CLIPBOARD(source),result,&mime,nullptr);
            if(!self->stream)return finishCapture(self,{},emptyClipboard());
            readTextChunk(self);
        },state);
}

// Read the representation the file manager actually supplied. In particular,
// GNOME copied-files MIME data is not a GdkFileList on every GTK backend.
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
    g_input_stream_read_bytes_async(state->stream, 65536, G_PRIORITY_DEFAULT, state->cancel,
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
    gdk_clipboard_read_async(state->clipboard, types, G_PRIORITY_DEFAULT, state->cancel,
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
        state->clipboard, GDK_TYPE_FILE_LIST, G_PRIORITY_DEFAULT, state->cancel,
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

uint64_t clipboardOffer(){
    static uint64_t generation=1;
    static bool initialized=false;
    if(!initialized)if(auto* display=gdk_display_get_default()){
        g_signal_connect(gdk_display_get_clipboard(display),"changed",G_CALLBACK(+[](GdkClipboard*,gpointer data){
            ++*static_cast<uint64_t*>(data);
        }),&generation);
        initialized=true;
    }
    return generation;
}
void cancelClipboardCapture(const void* owner){
    if(!activeCapture||activeCapture->owner!=owner)return;
    // Retire this exact reader before cancelling it. GIO may finish its
    // callback later; that callback cannot clear a replacement reader.
    auto* capture=std::exchange(activeCapture,nullptr);
    g_cancellable_cancel(capture->cancel);
}
void captureClipboard(ClipboardCallback callback,uint64_t expectedOffer,const void* owner) {
    if(expectedOffer&&clipboardOffer()!=expectedOffer){
        callback({},tr("剪贴板已改变，请重新复制。","Clipboard changed. Copy the item again."));return;
    }
    GdkDisplay* display = gdk_display_get_default();
    if (!display) {
        callback({}, tr("没有可用的图形显示会话。", "No graphical display session is available."));
        return;
    }
    GdkClipboard* clipboard = gdk_display_get_clipboard(display);
    if(activeCapture){callback({},tr("正在读取上一份剪贴板，请稍后重试。","A clipboard capture is already in progress."));return;}
    auto* state = new Capture{std::move(callback), g_object_ref(clipboard), 0, nullptr, {}, {}, {}, {}};
    state->owner=owner;activeCapture=state;
    state->timer=g_timeout_add_seconds(12,+[](gpointer data)->gboolean{
        auto* capture=static_cast<Capture*>(data);capture->timer=0;g_cancellable_cancel(capture->cancel);return G_SOURCE_REMOVE;
    },state);
    state->changed=g_signal_connect(clipboard,"changed",G_CALLBACK(+[](GdkClipboard*,gpointer data){
        auto* capture=static_cast<Capture*>(data);g_cancellable_cancel(capture->cancel);
    }),state);
    readNext(state);
}
} // namespace tn
