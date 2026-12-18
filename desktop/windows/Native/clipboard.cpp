// SPDX-License-Identifier: BSD-3-Clause
#include "native.hpp"
#include <wincodec.h>
#include <shlwapi.h>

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
Payload extract(IDataObject* object) {
    for (CLIPFORMAT f:{CF_HDROP,CF_UNICODETEXT,CF_TEXT}) {
        FORMATETC format{f,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
        if (object->QueryGetData(&format)!=S_OK) continue;
        STGMEDIUM data{};
        check(object->GetData(&format,&data));
        Finally done{[&]{ReleaseStgMedium(&data);}};
        require(data.tymed==TYMED_HGLOBAL);
        return fromHandle(f,data.hGlobal);
    }
    throw Error{};
}
Payload capture() {
    Clipboard clip(nullptr);
    bool hasImage=false;
    for (UINT f:vector<UINT>{CF_HDROP,RegisterClipboardFormatW(L"PNG"),RegisterClipboardFormatW(L"image/png"),
                             CF_BITMAP,CF_UNICODETEXT,CF_TEXT}) {
        if (!IsClipboardFormatAvailable(f)) continue;
        if (f==CF_TEXT || f==CF_UNICODETEXT) require(!hasImage);
        try { return fromHandle(f,GetClipboardData(f)); }
        catch (Error&) {
            if (f==CF_HDROP || f==CF_UNICODETEXT || f==CF_TEXT) throw;
            hasImage=true;
        }
    }
    throw Error{};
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
