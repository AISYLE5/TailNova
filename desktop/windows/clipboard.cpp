// SPDX-License-Identifier: BSD-3-Clause
#include "queue.hpp"
#include "../common/clipboard.hpp"
#include <wincodec.h>
#include <shlwapi.h>
#include <optional>

namespace tn {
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
        require(count && count<=pathCountLimit);
        size_t bytes=0;
        for (UINT i=0;i<count;++i) {
            auto n=DragQueryFileW(drop,i,nullptr,0);
            bytes+=2*n;
            require(n && n<32768 && bytes<=pathBytesLimit);
            wstring path(n+1,0);
            require(DragQueryFileW(drop,i,path.data(),n+1)==n);
            path.resize(n);
            result.paths.push_back(std::move(path));
        }
    } else if (format==CF_BITMAP) {
        BITMAP b{};
        require(GetObjectW(data,sizeof b,&b) && b.bmWidth>0 && b.bmHeight>0);
        result.pixels=size_t(b.bmWidth)*b.bmHeight;
        require(result.pixels<=pixelLimit);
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
            require(validPng({mem.ptr,mem.n})&&pngDimensions({mem.ptr,mem.n}));
            result.png.assign(mem.ptr,mem.n);
            return result;
        }
        require(validText(result.text),invalidText());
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
const wchar_t* fileError() {
    return tr(L"无法读取已复制的文件或文件夹。请先保存到本机后再复制。未发送图片预览。",
              L"The copied file or folder could not be read. Save it locally and copy it again. No preview was sent.");
}
bool advertised(IDataObject* obj,UINT type) {
    if (!obj || !type) return false;
    FORMATETC fmt{CLIPFORMAT(type),nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
    return obj->QueryGetData(&fmt)==S_OK;
}
// Explorer may publish PIDLs or a Win32 file list alongside a preview image.
// Resolve the complete file selection across both providers before trying media.
std::optional<Payload> filePayload(IDataObject* obj,bool system) {
    auto raw=[&](UINT f){return system && f && IsClipboardFormatAvailable(f);};
    if (raw(CF_HDROP)) {
        Clipboard lock(nullptr);
        if (auto h=GetClipboardData(CF_HDROP)) return fromHandle(CF_HDROP,h);
    }
    if (obj)
        if (auto selected=fromObject(obj,CF_HDROP)) return selected;
    const auto shell=RegisterClipboardFormatW(CFSTR_SHELLIDLIST);
    if (advertised(obj,shell) || raw(shell)) {
        ComPtr<IShellItemArray> items;
        require(obj && SUCCEEDED(SHCreateShellItemArrayFromDataObject(obj,IID_PPV_ARGS(&items))) && items,fileError());
        DWORD count=0;
        require(SUCCEEDED(items->GetCount(&count)) && count<=pathCountLimit,fileError());
        Payload selected;
        size_t bytes=0;
        for (DWORD i=0;i<count;++i) {
            ComPtr<IShellItem> item;
            require(SUCCEEDED(items->GetItemAt(i,&item)) && item,fileError());
            PWSTR path=nullptr;
            require(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path)) && path,fileError());
            Finally free{[&]{CoTaskMemFree(path);}};
            size_t size=wcsnlen(path,32768);
            bytes+=size*sizeof(wchar_t);
            require(size && size<32768 && bytes<=pathBytesLimit,fileError());
            selected.paths.emplace_back(path,size);
        }
        if (count) return selected;
    }
    // Virtual items may have a thumbnail but no usable filesystem path.
    for (auto name:{L"FileGroupDescriptorW",L"FileGroupDescriptor"}) {
        auto f=RegisterClipboardFormatW(name);
        if (advertised(obj,f) || raw(f)) throw Error{fileError()};
    }
    require(!raw(CF_HDROP),fileError());
    return {};
}
template<class Read> std::optional<Payload> chooseMediaPayload(Read read) {
    for (auto kind:clipboardOrder) {
        if (kind==Format::Files) continue; // already resolved by filePayload
        if (kind==Format::Image) {
            bool failed=false;
            for (UINT f:{RegisterClipboardFormatW(L"PNG"),RegisterClipboardFormatW(L"image/png"),UINT(CF_BITMAP)}) {
                if (!f) continue;
                try {
                    if (auto payload=read(f)) return payload;
                } catch (Error&) { failed=true; }
            }
            if (failed) throw Error{unreadableImage()};
        } else {
            if (auto payload=read(CF_UNICODETEXT)) return payload;
            if (auto payload=read(CF_TEXT)) return payload;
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
Payload captureClipboardPayload(ClipboardObject getClipboard) {
    // Explorer and editors can publish delayed OLE formats. Read the
    // IDataObject before falling back to raw clipboard handles.
    ComPtr<IDataObject> object;
    for (int i=0;i<6;++i) {
        auto result=getClipboard(object.ReleaseAndGetAddressOf());
        if (SUCCEEDED(result)) break;
        if (result!=CLIPBRD_E_CANT_OPEN) break;
        if (i+1<6) Sleep(20);
    }
    const bool system=getClipboard==OleGetClipboard;
    if (auto selected=filePayload(object.Get(),system)) return std::move(*selected);
    if (object) {
        auto payload=chooseMediaPayload([&](UINT f){return fromObject(object.Get(),f);});
        if (payload) return std::move(*payload);
    }
    object.Reset();
    // A supplied IDataObject provider is self-contained (offline fixtures must
    // never read the desktop clipboard). The real provider can use Win32
    // formats when the OLE object does not expose them, including DIB bitmaps.
    if (getClipboard==OleGetClipboard) {
        Clipboard clip(nullptr);
        auto payload=chooseMediaPayload([](UINT f)->std::optional<Payload> {
            if (!IsClipboardFormatAvailable(f)) return {};
            return fromHandle(f,GetClipboardData(f));
        });
        if (payload) return std::move(*payload);
    }
    throw Error{emptyClipboard()};
}
// WIC runs on the sending worker after the system clipboard has been closed.
void encodeImage(Payload& item) {
    ComPtr<IWICImagingFactory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)));
    if(!item.bitmap){
        require(checkedPngEnvelope(item.png),unreadableImage());
        ComPtr<IWICStream> stream;
        check(factory->CreateStream(&stream));
        check(stream->InitializeFromMemory(reinterpret_cast<BYTE*>(item.png.data()),DWORD(item.png.size())));
        ComPtr<IWICBitmapDecoder> decoder;
        check(factory->CreateDecoder(GUID_ContainerFormatPng,nullptr,&decoder));
        check(decoder->Initialize(stream.Get(),WICDecodeMetadataCacheOnDemand));
        ComPtr<IWICBitmapFrameDecode> frame;
        check(decoder->GetFrame(0,&frame));
        UINT width=0,height=0;
        check(frame->GetSize(&width,&height));
        require(width&&height&&uint64_t(width)*height<=pixelLimit);
        ComPtr<IWICBitmapSource> source;
        // Metadata alone is insufficient: force native decoding of every
        // pixel in bounded strips. Do not encode again or duplicate the PNG.
        check(WICConvertBitmapSource(GUID_WICPixelFormat32bppBGRA,frame.Get(),&source));
        const UINT stripWidth=std::min(width,262144u);
        const UINT rows=std::max(1u,1048576u/(stripWidth*4));
        vector<BYTE> pixels(size_t(stripWidth)*4*std::min(rows,height));
        for(UINT y=0;y<height;){
            UINT h=std::min(rows,height-y);
            for(UINT x=0;x<width;){
                UINT w=std::min(stripWidth,width-x);
                WICRect rect{INT(x),INT(y),INT(w),INT(h)};
                check(source->CopyPixels(&rect,w*4,w*4*h,pixels.data()));
                x+=w;
            }
            y+=h;
        }
        return;
    }
    ComPtr<IWICBitmap> bitmap;
    check(factory->CreateBitmapFromHBITMAP((HBITMAP)item.bitmap.get(),nullptr,WICBitmapIgnoreAlpha,&bitmap));
    ComPtr<IWICBitmapSource> source;
    check(bitmap.As(&source));
    UINT w,h;
    check(source->GetSize(&w,&h));
    require(w&&h&&uint64_t(w)*h<=pixelLimit);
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
    // WIC no longer needs the source. Release decoded pixels before the
    // final copy, especially for large bitmaps with a small encoded output.
    dst.Reset(); encoder.Reset(); converted.Reset(); source.Reset();
    bitmap.Reset();
    item.bitmap.reset(); item.pixels=0;
    STATSTG stat{};
    check(out->Stat(&stat,STATFLAG_NONAME));
    require(stat.cbSize.QuadPart<=imageLimit && stat.cbSize.QuadPart>=45);
    HGLOBAL memory;
    check(GetHGlobalFromStream(out.Get(),&memory));
    Memory data(memory);
    require(data.n>=stat.cbSize.QuadPart);
    item.png.assign(data.ptr,stat.cbSize.LowPart);
}
}
