// SPDX-License-Identifier: BSD-3-Clause
#include "native.hpp"
#include <wincodec.h>
#include <shlwapi.h>
#include <optional>

namespace tb {
namespace {
struct Clipboard {
    Clipboard(HWND hwnd) {
        for (int i=0;i<6;++i) {
            if (OpenClipboard(hwnd)) return;
            Sleep(20);
        }
        throw Error{tr(L"剪贴板正被占用，请重试。",L"The clipboard is busy. Try again.")};
    }
    ~Clipboard() { CloseClipboard(); }
};
struct Memory {
    HGLOBAL h;
    const char* ptr;
    size_t n;
    Memory(HGLOBAL h):h(h),ptr((char*)GlobalLock(h)),n(GlobalSize(h)) { require(ptr); }
    ~Memory() { GlobalUnlock(h); }
};
Payload fromHandle(UINT format,HANDLE data) {
    require(data);
    Payload result;
    if (format==CF_HDROP) {
        auto drop=(HDROP)data;
        UINT count=DragQueryFileW(drop,0xffffffff,nullptr,0);
        require(count && count<=100000);
        size_t bytes=0;
        for (UINT i=0;i<count;++i) {
            auto n=DragQueryFileW(drop,i,nullptr,0);
            bytes+=2*n;
            require(n && n<32768 && bytes<=8*1024*1024);
            wstring path(n+1,0);
            require(DragQueryFileW(drop,i,path.data(),n+1)==n);
            path.resize(n);
            result.paths.push_back(std::move(path));
        }
    } else if (format==CF_BITMAP) {
        BITMAP b{};
        require(GetObjectW(data,sizeof b,&b) && b.bmWidth>0 && b.bmHeight>0);
        result.pixels=size_t(b.bmWidth)*b.bmHeight;
        require(result.pixels<=32*1024*1024);
        HANDLE copy=CopyImage(data,IMAGE_BITMAP,0,0,LR_CREATEDIBSECTION);
        require(copy && copy!=data);
        result.bitmap={copy,[](void* h){DeleteObject(h);}};
    } else {
        Memory mem(data);
        if (format==CF_UNICODETEXT) {
            auto buf=(const wchar_t*)mem.ptr;
            auto limit=std::min(mem.n/2,textLimit+1);
            auto n=wcsnlen(buf,limit);
            require(n<limit);
            result.text=utf8(wstring(buf,n));
        } else if (format==CF_TEXT) {
            size_t limit=std::min(mem.n,textLimit+1);
            auto n=strnlen(mem.ptr,limit);
            require(n<limit);
            wstring w(n,0);
            int m=MultiByteToWideChar(CP_ACP,0,mem.ptr,int(n),w.data(),int(n));
            require(m>0);
            w.resize(m); result.text=utf8(w);
        } else {
            require(mem.n>=45 && mem.n<=imageLimit && !memcmp(mem.ptr,"\x89PNG\r\n\x1a\n",8));
            result.png.assign(mem.ptr,mem.n);
            return result;
        }
        require(!result.text.empty() && result.text.size()<=textLimit,
            tr(L"文本不能为空，最多 256 KiB。",L"Copy nonempty text up to 256 KiB."));
    }
    return result;
}
std::optional<Payload> fromObject(IDataObject* object,UINT f) {
    const auto medium=f==CF_BITMAP?TYMED_GDI:TYMED_HGLOBAL;
    FORMATETC format{CLIPFORMAT(f),nullptr,DVASPECT_CONTENT,-1,DWORD(medium)};
    auto available=object->QueryGetData(&format);
    if (available!=S_OK && available!=E_NOTIMPL) return {};
    STGMEDIUM data{};
    auto result=object->GetData(&format,&data);
    if (available==E_NOTIMPL && (result==DV_E_FORMATETC || result==DV_E_TYMED || result==E_NOTIMPL)) return {};
    check(result);
    Finally done{[&]{ReleaseStgMedium(&data);}};
    require(data.tymed==DWORD(medium));
    return fromHandle(f,f==CF_BITMAP?static_cast<HANDLE>(data.hBitmap):static_cast<HANDLE>(data.hGlobal));
}
template<class Read> std::optional<Payload> chooseClipboardPayload(Read read) {
    bool hasUnreadableImage=false;
    for (UINT f:{UINT(CF_HDROP),RegisterClipboardFormatW(L"PNG"),RegisterClipboardFormatW(L"image/png"),
                 UINT(CF_BITMAP),UINT(CF_UNICODETEXT),UINT(CF_TEXT)}) {
        if (!f) continue;
        const bool image=f!=CF_HDROP && f!=CF_UNICODETEXT && f!=CF_TEXT;
        if (!image && hasUnreadableImage) throw Error{tr(L"无法读取已复制的图片，请重新复制。",L"Cannot read the copied image. Copy it again.")};
        try {
            if (auto payload=read(f)) return payload;
        } catch (Error&) {
            if (!image) throw;
            hasUnreadableImage=true;
        }
    }
    return {};
}
void put(UINT format,const void* p,size_t n) {
    auto h=GlobalAlloc(GMEM_MOVEABLE,n);
    require(h);
    Finally free{[&]{if (h) GlobalFree(h);}};
    auto data=GlobalLock(h);
    require(data);
    memcpy(data,p,n); GlobalUnlock(h);
    require(SetClipboardData(format,h)!=nullptr);
    h=nullptr;
}
}
void putClipboard(HWND hwnd,const wstring& text) {
    Clipboard clip(hwnd);
    require(unlocked() && EmptyClipboard());
    DWORD zero=0;
    put(RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"),&zero,sizeof zero);
    put(CF_UNICODETEXT,text.c_str(),(text.size()+1)*2);
}
bool newClipboardCopy(DWORD before,DWORD after,DWORD owner,DWORD expectedOwner) {
    return before && after && before!=after && owner && owner==expectedOwner;
}
std::optional<Payload> copiedText(DWORD before,DWORD expectedOwner) {
    const auto sequence=GetClipboardSequenceNumber();
    DWORD owner=0;
    GetWindowThreadProcessId(GetClipboardOwner(),&owner);
    if (!newClipboardCopy(before,sequence,owner,expectedOwner)) return {};
    // Recheck under the clipboard lock before touching any content, and only
    // accept a newly copied, text-only item from the same process.
    Clipboard clip(nullptr);
    owner=0;
    const auto ownerWindow=GetClipboardOwner();
    GetWindowThreadProcessId(ownerWindow,&owner);
    if (GetClipboardSequenceNumber()!=sequence || !newClipboardCopy(before,sequence,owner,expectedOwner) ||
        !IsClipboardFormatAvailable(CF_UNICODETEXT) || IsClipboardFormatAvailable(CF_HDROP) ||
        IsClipboardFormatAvailable(CF_BITMAP) || IsClipboardFormatAvailable(CF_DIB) ||
        IsClipboardFormatAvailable(CF_DIBV5)) return {};
    for (auto name:{L"PNG",L"image/png"}) {
        auto f=RegisterClipboardFormatW(name);
        if (f && IsClipboardFormatAvailable(f)) return {};
    }
    auto item=fromHandle(CF_UNICODETEXT,GetClipboardData(CF_UNICODETEXT));
    if (GetClipboardOwner()!=ownerWindow) return {};
    item.previewClipboard=true;
    return item;
}
Payload extract(IDataObject* object) {
    for (UINT f:{CF_HDROP,CF_UNICODETEXT,CF_TEXT})
        if (auto payload=fromObject(object,f)) return std::move(*payload);
    throw Error{};
}
Payload capture(ClipboardObject getClipboard) {
    // Explorer and editors can publish delayed OLE formats. Use the same
    // IDataObject reader as drag-and-drop rather than requesting raw handles first.
    ComPtr<IDataObject> object;
    for (int i=0;i<6;++i) {
        auto result=getClipboard(object.ReleaseAndGetAddressOf());
        if (SUCCEEDED(result)) {
            if (object) {
                auto payload=chooseClipboardPayload([&](UINT f){return fromObject(object.Get(),f);});
                if (payload) return std::move(*payload);
            }
            break;
        }
        if (result!=CLIPBRD_E_CANT_OPEN) break;
        if (i+1<6) Sleep(20);
    }
    object.Reset();
    Clipboard clip(nullptr);
    auto payload=chooseClipboardPayload([](UINT f)->std::optional<Payload> {
        if (!IsClipboardFormatAvailable(f)) return {};
        return fromHandle(f,GetClipboardData(f));
    });
    if (payload) return std::move(*payload);
    throw Error{tr(L"没有可发送的剪贴板内容。请先复制文字、图片或文件。",L"Nothing to send. Copy text, an image or files first.")};
}
// WIC runs on the sending worker after the system clipboard has been closed.
void encodeImage(Payload& item) {
    ComPtr<IWICImagingFactory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)));
    ComPtr<IWICBitmapSource> source;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    if (item.bitmap) {
        ComPtr<IWICBitmap> bitmap;
        check(factory->CreateBitmapFromHBITMAP((HBITMAP)item.bitmap.get(),nullptr,WICBitmapIgnoreAlpha,&bitmap));
        check(bitmap.As(&source));
    } else {
        require(!item.png.empty() && item.png.size()<=imageLimit);
        check(factory->CreateStream(&stream));
        check(stream->InitializeFromMemory((BYTE*)item.png.data(),item.png.size()));
        check(factory->CreateDecoder(GUID_ContainerFormatPng,nullptr,&decoder));
        check(decoder->Initialize(stream.Get(),WICDecodeMetadataCacheOnDemand));
        ComPtr<IWICBitmapFrameDecode> frame;
        check(decoder->GetFrame(0,&frame));
        check(frame.As(&source));
    }
    UINT w,h;
    check(source->GetSize(&w,&h));
    require(w && h && size_t(w)*h<=32*1024*1024);
    ComPtr<IStream> out;
    check(CreateStreamOnHGlobal(nullptr,TRUE,&out));
    ComPtr<IWICBitmapEncoder> encoder;
    check(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder));
    check(encoder->Initialize(out.Get(),WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> dst;
    check(encoder->CreateNewFrame(&dst,nullptr));
    check(dst->Initialize(nullptr));
    check(dst->SetSize(w,h));
    auto fmt=GUID_WICPixelFormat32bppBGRA;
    check(dst->SetPixelFormat(&fmt));
    ComPtr<IWICBitmapSource> converted;
    check(WICConvertBitmapSource(fmt,source.Get(),&converted));
    check(dst->WriteSource(converted.Get(),nullptr));
    check(dst->Commit()); check(encoder->Commit());
    STATSTG stat{};
    check(out->Stat(&stat,STATFLAG_NONAME));
    require(stat.cbSize.QuadPart<=imageLimit && stat.cbSize.QuadPart>=45);
    HGLOBAL memory;
    check(GetHGlobalFromStream(out.Get(),&memory));
    Memory data(memory);
    require(data.n>=stat.cbSize.QuadPart);
    item.png.assign(data.ptr,stat.cbSize.LowPart);
    item.bitmap.reset(); item.pixels=0;
}
}
