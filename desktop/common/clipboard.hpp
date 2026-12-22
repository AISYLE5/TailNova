// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"

namespace tn {
constexpr size_t pixelLimit = 32 * 1024 * 1024;
constexpr size_t pathCountLimit = 100000;
constexpr size_t pathBytesLimit = 8 * 1024 * 1024;
inline bool validPng(string_view data) {
    return data.size() >= 45 && data.size() <= imageLimit && data.starts_with("\x89PNG\r\n\x1a\n");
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
