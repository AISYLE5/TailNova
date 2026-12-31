// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include <zlib.h>

namespace tn {
constexpr size_t pixelLimit = 32 * 1024 * 1024;
constexpr size_t pathCountLimit = maxFileItems;
constexpr size_t pathBytesLimit = maxPathBytes;
inline bool validPng(string_view data) {
    return data.size() >= 45 && data.size() <= imageLimit && data.starts_with("\x89PNG\r\n\x1a\n");
}
// Header and CRC validation before giving a PNG to the platform decoder.
// Decoding itself is delegated to WIC / GdkPixbuf (including every scanline).
inline uint32_t pngU32(const char* p) {
    auto b=reinterpret_cast<const unsigned char*>(p);
    return uint32_t(b[0])<<24|uint32_t(b[1])<<16|uint32_t(b[2])<<8|b[3];
}
inline bool pngDimensions(string_view data) {
    if(data.size()<33||!data.starts_with("\x89PNG\r\n\x1a\n")||
        pngU32(data.data()+8)!=13||data.substr(12,4)!="IHDR")return false;
    uint32_t width=pngU32(data.data()+16),height=pngU32(data.data()+20);
    return width&&height&&uint64_t(width)*height<=pixelLimit;
}
inline bool checkedPngEnvelope(string_view data) {
    if(!validPng(data)||!pngDimensions(data))return false;
    size_t pos=8;
    bool idat=false;
    while(data.size()-pos>=12){
        auto p=data.data()+pos;
        const size_t length=pngU32(p);
        if(length>data.size()-pos-12)return false;
        auto type=data.substr(pos+4,4);
        const auto crc=crc32(0,reinterpret_cast<const Bytef*>(p+4),uInt(length+4));
        if(uint32_t(crc)!=pngU32(p+8+length))return false;
        if(type=="IDAT")idat=true;
        pos+=length+12;
        if(type=="IEND")return idat&&length==0&&pos==data.size();
    }
    return false;
}
inline bool validText(string_view text) {
    return !text.empty() && text.size() <= textLimit && text.find('\0') == string_view::npos && validUtf8(text);
}
inline auto invalidText() {
    return tr(TN_TEXT("文本不能为空，最多 256 KiB。"), TN_TEXT("Text must be nonempty UTF-8 up to 256 KiB."));
}
inline auto emptyClipboard() {
    return tr(TN_TEXT("剪贴板里没有可发送的文件、图片或文字。"),
              TN_TEXT("The clipboard has no sendable files, images or text."));
}
inline auto unreadableImage() {
    return tr(TN_TEXT("无法读取已复制的图片，请重新复制。"),
              TN_TEXT("Cannot read the copied image. Copy it again."));
}

// Multiple representations may describe the same selection. Never send an
// image's alternative text when decoding the advertised image failed.
enum class Format { Files, Image, Text };
constexpr Format clipboardOrder[] = {Format::Files, Format::Image, Format::Text};
} // namespace tn
