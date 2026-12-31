// SPDX-License-Identifier: BSD-3-Clause
#include "native.hpp"
#include "../../../desktop/common/clipboard.hpp"
#include "gtk-fixture.hpp"
#include <cstdio>
#include <memory>
#include <gtk/gtk.h>

using namespace tn;

namespace {
GdkClipboard* clipboard() {
    GdkDisplay* display = gdk_display_get_default();
    require(display != nullptr, "no display (run under xvfb-run)");
    return gdk_display_get_clipboard(display);
}

using gtkFixture::pump;

struct Captured {
    Payload payload;
    string error;
    bool done = false;
};

Captured capture(uint64_t offer=0) {
    auto result=std::make_shared<Captured>();
    captureClipboard([result](Payload payload, string error) {
        result->payload = std::move(payload);
        result->error = std::move(error);
        result->done = true;
    },offer);
    require(gtkFixture::wait([&]{return result->done;},6000), "clipboard capture timed out");
    return std::move(*result);
}

void testText() {
    const string text = "Windows/Android → Linux\r\n第二行 🌐";
    putClipboard(text);
    pump(80);
    auto result = capture();
    require(result.error.empty(), result.error.c_str());
    require(result.payload.text == text && result.payload.paths.empty() && result.payload.png.empty());
    auto stale=clipboardOffer();
    putClipboard("replacement");pump(30);
    result=capture(stale);require(!result.error.empty()&&result.payload.text.empty());
    int cancelledOwner=0,replacementOwner=0;
    bool cancelled=false,replacement=false,cancelledOK=false,replacementOK=false;
    putClipboard("cancelled offer");pump(30);
    captureClipboard([&](Payload payload,string error){
        cancelledOK=payload.text.empty()&&!error.empty();cancelled=true;
    },clipboardOffer(),&cancelledOwner);
    cancelClipboardCapture(&cancelledOwner);
    putClipboard("replacement offer");
    captureClipboard([&](Payload payload,string error){
        replacementOK=error.empty()&&payload.text=="replacement offer";replacement=true;
    },clipboardOffer(),&replacementOwner);
    // Cancelling the retired owner must not cancel the replacement reader.
    cancelClipboardCapture(&cancelledOwner);
    require(gtkFixture::wait([&]{return cancelled&&replacement;})&&cancelledOK&&replacementOK);
    const string limit(textLimit,'a');putClipboard(limit);pump(30);
    result=capture();require(result.error.empty()&&result.payload.text==limit);
    putClipboard(limit+"x");pump(30);
    result=capture();require(!result.error.empty()&&result.payload.text.empty());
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
void offerWithText(const char* mime, const string& raw, const string& plain) {
    auto* bytes = g_bytes_new(raw.data(), raw.size());
    auto* fileOffer = gdk_content_provider_new_for_bytes(mime, bytes);
    g_bytes_unref(bytes);
    auto* textOffer = gdk_content_provider_new_typed(G_TYPE_STRING, plain.c_str());
    GdkContentProvider* offers[]{fileOffer, textOffer};
    auto* combined = gdk_content_provider_new_union(offers, 2);
    require(gdk_clipboard_set_content(clipboard(), combined));
    g_object_unref(combined);
    pump(30);
}

void testRawPng(const string& path) {
    gchar* bytes=nullptr;gsize count=0;require(g_file_get_contents(path.c_str(),&bytes,&count,nullptr));
    string exact(bytes,count);g_free(bytes);
    require(checkedPngEnvelope(exact));
    offerWithText("image/png",exact,"not the image");
    auto result=capture();
    require(result.error.empty()&&result.payload.png==exact&&result.payload.text.empty());
    string corrupt=exact;corrupt.back()^=1;
    offerWithText("image/png",corrupt,"not an image");
    result=capture();
    require(!result.error.empty()&&result.payload.png.empty()&&result.payload.text.empty());
    string oversized=exact;oversized[16]=char(0x7f); // reject dimensions before decoding
    offerWithText("image/png",oversized,"not an image");
    result=capture();require(!result.error.empty()&&result.payload.text.empty());
}

void testDesktopFileFormats(const string& first, const string& second) {
    char* a = g_filename_to_uri(first.c_str(), nullptr, nullptr);
    char* b = g_filename_to_uri(second.c_str(), nullptr, nullptr);
    require(a && b);
    string uri1(a), uri2(b);
    g_free(a); g_free(b);
    for (const auto* op : {"copy", "cut"}) {
        // Real file managers offer path text as an alternative representation.
        offerWithText("x-special/gnome-copied-files", string(op) + "\n" + uri1 + "\n" + uri2, first);
        auto r = capture();
        require(r.error.empty() && r.payload.paths == PathList{first, second} && r.payload.text.empty());
    }
    for (auto invalid : {string("copy\nfile://foreign.example/tmp/file"), string("copy\nhttps://example.org/"),
                         string("copy\n") + first, string("copy\n") + uri1 + string("\0suffix", 7)}) {
        offerWithText("x-special/gnome-copied-files", invalid, first);
        auto r = capture(); require(!r.error.empty() && r.payload.paths.empty() && r.payload.text.empty());
    }
    offerWithText("text/uri-list", "# comment\r\n" + uri1 + "\r\n" + uri2 + "\r\n", first);
    auto r = capture(); require(r.error.empty() && r.payload.paths == PathList{first, second});
    offerWithText("text/uri-list", "https://example.org/\r\n", "https://example.org/");
    r = capture(); require(r.error.empty() && r.payload.paths.empty() && r.payload.text == "https://example.org/");
    // A copied path or URI typed as plain text must never read that file.
    for (auto& plain : {first, uri1}) {
        putClipboard(plain); pump(30); r = capture();
        require(r.error.empty() && r.payload.paths.empty() && r.payload.text == plain);
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 4) {
        std::fputs("usage: clipboard-test IMAGE_PNG FIRST_FILE SECOND_FILE\n", stderr);
        return 2;
    }
    if(!gtkFixture::isolated())return 2;
    gtk_init();
    try {
        testText();
        puts("ok: clipboard text");
        testImage(argv[1]);
        testRawPng(argv[1]);
        puts("ok: clipboard image");
        testFiles(argv[2], argv[3]);
        testDesktopFileFormats(argv[2], argv[3]);
        puts("ok: clipboard files");
        puts("PASS linux-clipboard");
        return 0;
    } catch (const std::exception& exc) {
        std::fprintf(stderr, "Failed: %s\n", exc.what());
        return 1;
    }
}
