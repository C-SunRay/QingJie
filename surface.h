#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <shlobj.h>
#include <string>
#include <algorithm>
#include <cstring>

inline int width(RECT r) {
    return r.right - r.left;
}
inline int height(RECT r) {
    return r.bottom - r.top;
}

struct Surface {
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    DWORD* pixels = nullptr;
    int w = 0, h = 0;

    Surface() = default;
    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;
    ~Surface() { reset(); }
    void reset() {
        if (dc)
            DeleteDC(dc);
        if (bitmap)
            DeleteObject(bitmap);
        dc = nullptr;
        bitmap = nullptr;
        pixels = nullptr;
        w = h = 0;
    }
    BITMAPINFOHEADER header() const { return {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB}; }
    bool create(int x, int y) {
        reset();
        w = x;
        h = y;
        dc = CreateCompatibleDC(nullptr);
        BITMAPINFO info{header()};
        bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, (void**)&pixels, nullptr, 0);
        return dc && bitmap && SelectObject(dc, bitmap);
    }
    bool capture(RECT desktop) {
        HDC screen = GetDC(nullptr);
        bool success = screen && create(width(desktop), height(desktop)) &&
                       BitBlt(dc, 0, 0, w, h, screen, desktop.left, desktop.top, SRCCOPY | CAPTUREBLT);
        ReleaseDC(nullptr, screen);
        return success;
    }
    bool png(const wchar_t* path) const {
        const CLSID codec = {0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
        GdiFlush();
        Gdiplus::Bitmap image(w, h, w * 4, PixelFormat32bppRGB, (BYTE*)pixels);
        return image.Save(path, &codec) == Gdiplus::Ok;
    }
    HGLOBAL dib() const {
        GdiFlush();
        auto info = header();
        info.biHeight = h;
        HGLOBAL block = GlobalAlloc(GMEM_MOVEABLE, sizeof(info) + size_t(w) * h * 4);
        auto* data = static_cast<BITMAPINFOHEADER*>(GlobalLock(block));
        if (!data) {
            GlobalFree(block);
            return nullptr;
        }
        *data = info;
        DWORD* row = (DWORD*)(data + 1);
        for (int y = h - 1; y >= 0; --y) {
            for (int x = 0; x < w; ++x)
                *row++ = pixels[y * w + x] | 0xff000000;
        }
        GlobalUnlock(block);
        return block;
    }
};

inline HGLOBAL fileDrop(const std::wstring& path) {
    auto block = GlobalAlloc(GHND, sizeof(DROPFILES) + (path.size() + 2) * sizeof(wchar_t));
    auto* drop = static_cast<DROPFILES*>(GlobalLock(block));
    if (!drop) {
        GlobalFree(block);
        return nullptr;
    }
    drop->pFiles = sizeof(DROPFILES);
    drop->fWide = TRUE;
    memcpy(drop + 1, path.c_str(), path.size() * sizeof(wchar_t));
    GlobalUnlock(block);
    return block;
}

inline bool toClipboard(HWND owner, UINT format, HGLOBAL block) {
    if (!block)
        return false;
    for (int i = 0; i < 12; ++i) {
        if (OpenClipboard(owner)) {
            bool ok = EmptyClipboard() && SetClipboardData(format, block);
            CloseClipboard();
            if (ok)
                return true;
            break;
        }
        Sleep(15);
    }
    GlobalFree(block);
    return false;
}

inline std::wstring pickFile(HWND owner, bool video) {
    SYSTEMTIME now;
    GetLocalTime(&now);
    wchar_t path[MAX_PATH]{};
    swprintf_s(path, L"%s_%04d%02d%02d_%02d%02d%02d.%s", video ? L"录屏" : L"截图", now.wYear, now.wMonth,
               now.wDay, now.wHour, now.wMinute, now.wSecond, video ? L"mp4" : L"png");
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = owner;
    dialog.lpstrFile = path;
    dialog.nMaxFile = MAX_PATH;
    dialog.lpstrTitle = video ? L"保存录屏" : L"保存截图";
    dialog.lpstrDefExt = video ? L"mp4" : L"png";
    dialog.lpstrFilter = video ? L"MP4 视频\0*.mp4\0" : L"PNG 图片\0*.png\0";
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;
    return GetSaveFileNameW(&dialog) ? path : L"";
}

inline std::wstring clipDirectory() {
    wchar_t base[MAX_PATH]{};
    DWORD size = GetTempPathW(MAX_PATH, base);
    if (!size || size >= MAX_PATH)
        return {};
    std::wstring dir = std::wstring(base) + L"QingJie\\";
    if (!CreateDirectoryW(dir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
        return {};
    return dir;
}

inline std::wstring newClip() {
    auto dir = clipDirectory();
    GUID id{};
    wchar_t name[40]{};
    if (dir.empty() || FAILED(CoCreateGuid(&id)))
        return {};
    StringFromGUID2(id, name, 40);
    return dir + L"轻截_" + name + L".mp4";
}

inline void cleanupClips() {
    auto dir = clipDirectory();
    if (dir.empty())
        return;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    auto stamp = [](FILETIME t) { return (ULONGLONG(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    WIN32_FIND_DATAW item{};
    HANDLE list = FindFirstFileW((dir + L"轻截_{*}.mp4").c_str(), &item);
    if (list == INVALID_HANDLE_VALUE)
        return;
    do {
        auto path = dir + item.cFileName;
        if (stamp(item.ftLastWriteTime) + 864000000000ULL < stamp(now))
            DeleteFileW(path.c_str());
    } while (FindNextFileW(list, &item));
    FindClose(list);
}
