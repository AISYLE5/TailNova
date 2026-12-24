"""Render icons without executing the binaries; Windows-only, no external dependencies."""
import argparse
import ctypes as c
from ctypes import wintypes as w
from pathlib import Path
import struct

P = c.c_void_p
U = c.windll.user32
G = c.windll.gdi32
S = c.windll.shell32


def bind(dll, name, ret, *args):
    f = getattr(dll, name)
    f.argtypes, f.restype = list(args), ret
    return f


extract = bind(U, "PrivateExtractIconsW", w.UINT, w.LPCWSTR, c.c_int, c.c_int, c.c_int,
               c.POINTER(P), c.POINTER(w.UINT), w.UINT, w.UINT)
create_dc = bind(G, "CreateCompatibleDC", P, P)
create_dib = bind(G, "CreateDIBSection", P, P, P, w.UINT, c.POINTER(P), P, w.DWORD)
select = bind(G, "SelectObject", P, P, P)
draw = bind(U, "DrawIconEx", w.BOOL, P, c.c_int, c.c_int, P, c.c_int, c.c_int, w.UINT, P, w.UINT)
destroy_icon = bind(U, "DestroyIcon", w.BOOL, P)
delete_dc = bind(G, "DeleteDC", w.BOOL, P)
delete_obj = bind(G, "DeleteObject", w.BOOL, P)


class ShellInfo(c.Structure):
    _fields_ = [("icon", P), ("index", c.c_int), ("attributes", w.DWORD),
                ("name", c.c_wchar * 260), ("typename", c.c_wchar * 80)]


def render(icon, n):
    dc = create_dc(None)
    data = P()
    info = c.create_string_buffer(struct.pack("<IiiHHIIiiII", 40, n, -n, 1, 32, 0, n*n*4, 0, 0, 0, 0))
    dib = create_dib(dc, info, 0, c.byref(data), None, 0)
    assert dc and dib and data
    old = select(dc, dib)
    try:
        c.memset(data, 255, n*n*4)
        assert draw(dc, 0, 0, icon, n, n, 0, None, 3)
        G.GdiFlush()
        return c.string_at(data, n*n*4)
    finally:
        select(dc, old); delete_obj(dib); delete_dc(dc); destroy_icon(icon)


def pixels(path, n):
    h = P(); index = w.UINT()
    assert extract(str(path.resolve()), 0, n, n, c.byref(h), c.byref(index), 1, 0) == 1 and h
    return render(h, n)


def chroma(raw):
    return sum(max(raw[i:i+3])-min(raw[i:i+3]) > 15 for i in range(0, len(raw), 4))


def shell_pixels(path):
    info = ShellInfo()
    get = bind(S, "SHGetFileInfoW", c.c_size_t, w.LPCWSTR, w.DWORD, c.POINTER(ShellInfo), w.UINT, w.UINT)
    assert get(str(path.resolve()), 0, c.byref(info), c.sizeof(info), 0x100 | 1) and info.icon
    return render(info.icon, 16)


def verify(paths, notify):
    source = Path(__file__).resolve().parents[3] / "desktop/windows/tailnova.ico"
    for p in paths:
        for size in (16, 32, 48):
            original, actual = pixels(source, size), pixels(p, size)
            assert chroma(original) > size and chroma(actual) >= chroma(original)*0.8, (p, size, chroma(actual))
        if notify:
            # Only invalidate the two changed files, never flush the global icon cache.
            change = bind(S, "SHChangeNotify", None, c.c_long, w.UINT, w.LPCWSTR, P)
            change(0x2000, 0x1005, str(p.resolve()), None)
        count = chroma(shell_pixels(p))
        assert count > 12, (p, "Shell small icon is monochrome", count)
        print("PASS", p.name, "color at 16/32/48 px and in Windows Shell:", count, "colored pixels at 16px")


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--notify", action="store_true", help="Invalidate only the inspected files in the Shell icon cache")
    ap.add_argument("--dedicated-test-machine", action="store_true")
    ap.add_argument("path", type=Path, nargs="+")
    args = ap.parse_args()
    if args.notify and not args.dedicated_test_machine:
        ap.error("--notify is dedicated-test-machine only")
    verify(args.path, args.notify)
