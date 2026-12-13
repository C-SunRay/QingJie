#include "drawing.h"
#include "video.h"
#include <windowsx.h>
#include <shellapi.h>
#include <thread>
#include <iterator>

namespace {
constexpr UINT TrayEvent = WM_APP + 1;
constexpr int TrayId = 1, HotId = 2, ClockId = 3, HoverId = 4, StartId = 5;
constexpr wchar_t ClassName[] = L"QingJie.Tray.1";
constexpr wchar_t StartupKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
enum class Mode {
    Idle,
    Select,
    Editing,
    Recording,
    Finishing,
    Ready
};
enum class Drag {
    None,
    Select,
    Move,
    Resize,
    Paint
};
enum class End {
    Clipboard,
    File,
    Discard
};
enum Edge {
    Left = 1,
    Top = 2,
    Right = 4,
    Bottom = 8
};

RECT rect(int x, int y, int w, int h) {
    return {x, y, x + w, y + h};
}
RECT relative(RECT r, int x, int y) {
    OffsetRect(&r, x, y);
    return r;
}
bool inside(RECT r, POINT p) {
    return PtInRect(&r, p);
}
RECT monitorAt(POINT p) {
    MONITORINFO m{sizeof(m)};
    GetMonitorInfo(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), &m);
    return m.rcMonitor;
}
bool autoStart(bool toggle = false) {
    HKEY key;
    if (RegOpenKeyEx(HKEY_CURRENT_USER, StartupKey, 0, KEY_QUERY_VALUE | (toggle ? KEY_SET_VALUE : 0), &key))
        return false;
    bool enabled = RegQueryValueEx(key, L"QingJie", nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    if (toggle) {
        if (enabled)
            enabled = RegDeleteValue(key, L"QingJie") != ERROR_SUCCESS;
        else {
            wchar_t path[MAX_PATH]{};
            GetModuleFileName(nullptr, path, MAX_PATH);
            std::wstring value = L"\"" + std::wstring(path) + L"\"";
            enabled = RegSetValueEx(key, L"QingJie", 0, REG_SZ, (BYTE*)value.c_str(),
                                    DWORD((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
        }
    }
    RegCloseKey(key);
    return enabled;
}

class App {
  public:
    HWND hwnd{};
    NOTIFYICONDATA tray{sizeof(tray)};
    bool primary = false, registered = false, modal = false;
    UINT taskbar = RegisterWindowMessage(L"TaskbarCreated");
    Mode mode = Mode::Idle;
    Surface desktop, crop, buffer;
    RECT bounds{}, selection{}, bar{}, palette{}, screen{}, before{};
    POINT anchor{}, mouse{};
    Drag drag = Drag::None;
    int edges = 0, hover = None, tool = None, thickness = 0;
    bool colors = false, tip = false;
    Tone color = Red;
    float scale = 1;
    std::vector<Stroke> history;
    Recording job;
    std::thread worker;
    End end = End::Clipboard;
    int px(int n) const { return int(std::round(n * scale)); }
    int units(int n) const { return int(std::round(n / scale)); }
    bool editing() const { return mode == Mode::Editing; }
    bool recording() const { return mode == Mode::Recording; }
    bool capturing() const { return mode == Mode::Select || editing(); }
    void repaint() { InvalidateRect(hwnd, nullptr, FALSE); }
    void refreshTools() {
        if (!editing()) {
            repaint();
            return;
        }
        RECT dirty = bar;
        InflateRect(&dirty, px(8), px(42));
        InvalidateRect(hwnd, &dirty, FALSE);
    }
    void initTray() {
        tray.hWnd = hwnd;
        tray.uID = TrayId;
        tray.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        tray.uCallbackMessage = TrayEvent;
        tray.hIcon =
            (HICON)LoadImage(GetModuleHandle(nullptr), MAKEINTRESOURCE(1), IMAGE_ICON,
                             GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED);
        wcscpy_s(tray.szTip, primary      ? L"轻截   ·   Alt + A"
                             : registered ? L"轻截   ·   Ctrl + Alt + A"
                                          : L"轻截   ·   单击截图");
        Shell_NotifyIcon(NIM_ADD, &tray);
    }
    void notify(const wchar_t* msg) {
        auto info = tray;
        info.uFlags = NIF_INFO;
        info.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND;
        wcscpy_s(info.szInfoTitle, L"轻截");
        wcscpy_s(info.szInfo, msg);
        Shell_NotifyIcon(NIM_MODIFY, &info);
    }
    void error(const wchar_t* message) {
        modal = true;
        MessageBox(hwnd, message, L"轻截", MB_ICONWARNING | MB_OK | MB_TOPMOST);
        modal = false;
    }
    void hotkey() {
        if (registered)
            UnregisterHotKey(hwnd, HotId);
        primary = RegisterHotKey(hwnd, HotId, MOD_ALT | MOD_NOREPEAT, 'A') != 0;
        registered = primary || RegisterHotKey(hwnd, HotId, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'A');
        initTray();
        if (!primary)
            notify(registered ? L"Alt+A 已被占用，暂用 Ctrl+Alt+A。可在托盘菜单重试。"
                              : L"快捷键被占用，单击托盘图标截图。");
    }
    void menu() {
        POINT p;
        GetCursorPos(&p);
        HMENU menu = CreatePopupMenu();
        AppendMenu(menu, MF_STRING, 1, primary ? L"截图\tAlt+A" : registered ? L"截图\tCtrl+Alt+A" : L"截图");
        if (!primary)
            AppendMenu(menu, MF_STRING, 2, L"重试 Alt+A");
        AppendMenu(menu, MF_STRING | (autoStart() ? MF_CHECKED : 0), 3, L"开机启动");
        AppendMenu(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenu(menu, MF_STRING, 4, L"退出轻截");
        SetForegroundWindow(hwnd);
        int id = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, hwnd, nullptr);
        DestroyMenu(menu);
        PostMessage(hwnd, WM_NULL, 0, 0);
        if (id == 1)
            SetTimer(hwnd, StartId, 120, nullptr);
        if (id == 2) {
            Shell_NotifyIcon(NIM_DELETE, &tray);
            hotkey();
        }
        if (id == 3) {
            bool active = autoStart();
            if (autoStart(true) == active)
                error(L"无法修改开机启动设置。");
        }
        if (id == 4)
            DestroyWindow(hwnd);
    }
    void freeImages() {
        desktop.reset();
        crop.reset();
        buffer.reset();
        history.clear();
    }
    void close() {
        mode = Mode::Idle;
        drag = Drag::None;
        if (GetCapture() == hwnd)
            ReleaseCapture();
        KillTimer(hwnd, HoverId);
        KillTimer(hwnd, ClockId);
        ShowWindow(hwnd, SW_HIDE);
        SetWindowRgn(hwnd, nullptr, FALSE);
        SetWindowDisplayAffinity(hwnd, WDA_NONE);
        freeImages();
        hover = tool = None;
        colors = tip = false;
    }
    void start() {
        if (mode != Mode::Idle || modal)
            return;
        POINT p;
        GetCursorPos(&p);
        bounds = rect(GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                      GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN));
        screen = relative(monitorAt(p), -bounds.left, -bounds.top);
        mouse = {p.x - bounds.left, p.y - bounds.top};
        if (!desktop.capture(bounds) || !buffer.create(desktop.w, desktop.h)) {
            close();
            notify(L"无法读取桌面画面，请稍后重试。");
            return;
        }
        selection = {};
        mode = Mode::Select;
        SetWindowPos(hwnd, HWND_TOPMOST, bounds.left, bounds.top, desktop.w, desktop.h, SWP_SHOWWINDOW);
        scale = GetDpiForWindow(hwnd) / 96.f;
        SetForegroundWindow(hwnd);
        SetFocus(hwnd);
        repaint();
        UpdateWindow(hwnd);
    }
    void layout() {
        int pad = px(10), w = px(BarW), h = px(BarH);
        int x = std::clamp(int(selection.right) - w, int(screen.left) + pad,
                           std::max(int(screen.left) + pad, int(screen.right) - pad - w));
        int y = selection.bottom + pad;
        if (y + h + pad > screen.bottom) {
            y = selection.top - pad - h;
            if (y < screen.top + pad)
                y = screen.bottom - h - pad;
        }
        bar = rect(x, y, w, h);
        int ph = px(78), pw = px(244);
        int py = y - ph - pad >= screen.top + pad ? y - ph - pad : y + h + pad;
        palette = rect(x, py, pw, ph);
    }
    bool refreshCrop() {
        if ((crop.w != width(selection) || crop.h != height(selection)) &&
            !crop.create(width(selection), height(selection))) {
            close();
            notify(L"选区过大，请重新框选。");
            return false;
        }
        BitBlt(crop.dc, 0, 0, crop.w, crop.h, desktop.dc, selection.left, selection.top, SRCCOPY);
        for (const auto& s : history) {
            POINT last = s.path.front();
            for (POINT point : s.path) {
                segment(crop, desktop, selection, s, last, point);
                last = point;
            }
        }
        return true;
    }
    int edgeAt(POINT p) const {
        if (!history.empty())
            return 0;
        RECT r = selection;
        int pad = px(5);
        InflateRect(&r, pad, pad);
        if (!inside(r, p))
            return 0;
        int horizontal = abs(p.x - selection.left) <= pad    ? Left
                         : abs(p.x - selection.right) <= pad ? Right
                                                             : 0;
        int vertical = abs(p.y - selection.top) <= pad      ? Top
                       : abs(p.y - selection.bottom) <= pad ? Bottom
                                                            : 0;
        return horizontal | vertical;
    }
    int button(POINT p) const {
        if (editing()) {
            if (!inside(bar, p))
                return None;
            int x = units(p.x - bar.left);
            for (int i = 0; i <= Copy; ++i)
                if (abs(x - Centers[i]) < 18)
                    return i;
        } else if (recording() || mode == Mode::Ready) {
            int x = units(p.x);
            if (x >= 198 && x < 234)
                return Save;
            if (x >= 234 && x < 270)
                return Copy;
            if (x >= 270 && x < 306)
                return Cancel;
        }
        return None;
    }
    void cursor(POINT p) {
        LPCWSTR id = IDC_ARROW;
        if (drag == Drag::Move)
            id = IDC_SIZEALL;
        else if (drag == Drag::Paint || drag == Drag::Select)
            id = IDC_CROSS;
        else if (button(p) != None || (editing() && colors && inside(palette, p)))
            id = IDC_HAND;
        else if (capturing()) {
            int edge = drag == Drag::Resize ? edges : editing() ? edgeAt(p) : 0;
            if (edge == (Left | Top) || edge == (Right | Bottom))
                id = IDC_SIZENWSE;
            else if (edge == (Right | Top) || edge == (Left | Bottom))
                id = IDC_SIZENESW;
            else if (edge & (Left | Right))
                id = IDC_SIZEWE;
            else if (edge)
                id = IDC_SIZENS;
            else if (editing() && inside(selection, p) && tool == None && history.empty())
                id = IDC_SIZEALL;
            else
                id = IDC_CROSS;
        }
        SetCursor(LoadCursor(nullptr, id));
    }
    void drawToolbar(Graphics& g) {
        GraphicsState state = g.Save();
        g.TranslateTransform(float(bar.left), float(bar.top));
        g.ScaleTransform(scale, scale);
        card(g, BarW, BarH);
        for (int i = 0; i <= Copy; ++i) {
            auto part = g.Save();
            g.TranslateTransform(float(Centers[i]), 23);
            bool active = (i == tool || (i == Palette && colors));
            bool disabled = i == Undo && history.empty();
            if (i == Copy)
                box(g, hover == i ? 0xff006e5e : Teal, -17, -17, 34, 34, 10);
            else if (active)
                box(g, 0xffdcf6ef, -17, -17, 34, 34, 9);
            else if (i == hover && !disabled)
                box(g, 0xffeef3f4, -17, -17, 34, 34, 9);
            symbol(g, i, disabled ? 0xffbfc9cb : i == Copy ? Snow : active ? Teal : Ink, color);
            g.Restore(part);
        }
        Pen divider(0xffe4e9eb);
        for (int x : {117, 159, 237})
            g.DrawLine(&divider, x, 13, x, 33);
        if (tip && hover >= 0 && !colors) {
            float x = std::clamp(float(Centers[hover]) - 56, 0.f, 208.f);
            float y = bar.bottom + px(40) < screen.bottom ? 54.f : -36.f;
            box(g, 0xf5233038, x, y, 112, 28, 7);
            label(g, Tips[hover], Snow, x, y, 112, 28);
        }
        g.Restore(state);
        if (!colors)
            return;
        state = g.Save();
        g.TranslateTransform(float(palette.left), float(palette.top));
        g.ScaleTransform(scale, scale);
        card(g, 244, 78);
        for (int i = 0; i < 8; ++i) {
            float x = 24.f + i * 28;
            if (color == Swatches[i])
                dot(g, Teal, x, 22, 12);
            dot(g, Snow, x, 22, 10.5f);
            dot(g, i == 7 ? 0xffd0d8d9 : Swatches[i], x, 22, 9);
            if (i == 7)
                dot(g, Snow, x, 22, 8);
        }
        for (int i = 0; i < 3; ++i) {
            float x = 12.f + 74 * i;
            box(g, i == thickness ? 0xffddf5ef : 0xfff2f5f6, x, 43, 70, 26, 7);
            dot(g, i == thickness ? Teal : Ink, x + 35, 56, float(Sizes[i]) * .6f);
        }
        g.Restore(state);
    }
    void drawMark(Graphics& g) {
        int x = selection.left, y = selection.top, w = width(selection), h = height(selection);
        Pen border(0xff16d2af, float(px(2)));
        g.DrawRectangle(&border, x - 1, y - 1, w + 2, h + 2);
        if (editing() && drag == Drag::None && history.empty()) {
            for (int i = 0; i < 9; ++i)
                if (i != 4) {
                    float cx = float(x + i % 3 * w / 2), cy = float(y + i / 3 * h / 2);
                    dot(g, Teal, cx, cy, 4.5f * scale);
                    dot(g, Snow, cx, cy, 3.f * scale);
                }
        }
        auto state = g.Save();
        int tx = std::clamp(x, int(screen.left) + px(4), int(screen.right) - px(118));
        int ty = y - px(34);
        if (ty < screen.top)
            ty = y + px(8);
        g.TranslateTransform(float(tx), float(ty));
        g.ScaleTransform(scale, scale);
        wchar_t size[48];
        swprintf_s(size, L"%d × %d", w, h);
        box(g, 0xe51e2b33, 0, 0, 112, 26, 7);
        label(g, size, Snow, 0, 0, 112, 26, 13);
        g.Restore(state);
    }
    void paintSelection(HDC dc, RECT dirty) {
        auto canvas = buffer.dc;
        int saved = SaveDC(canvas);
        IntersectClipRect(canvas, dirty.left, dirty.top, dirty.right, dirty.bottom);
        // Only dim pixels outside the crop, even on a large multi-monitor desktop.
        int outer = SaveDC(canvas);
        if (!IsRectEmpty(&selection))
            ExcludeClipRect(canvas, selection.left, selection.top, selection.right, selection.bottom);
        BitBlt(canvas, dirty.left, dirty.top, width(dirty), height(dirty), desktop.dc, dirty.left, dirty.top,
               SRCCOPY);
        {
            Graphics g(canvas);
            SolidBrush shade(0x770b141c);
            g.FillRectangle(&shade, int(dirty.left), int(dirty.top), width(dirty), height(dirty));
        }
        RestoreDC(canvas, outer);
        if (!IsRectEmpty(&selection)) {
            bool frozen = editing() && drag != Drag::Move && drag != Drag::Resize;
            BitBlt(canvas, selection.left, selection.top, width(selection), height(selection),
                   frozen ? crop.dc : desktop.dc, frozen ? 0 : selection.left, frozen ? 0 : selection.top,
                   SRCCOPY);
        }
        {
            Graphics g(canvas);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
            if (!IsRectEmpty(&selection))
                drawMark(g);
            else {
                g.TranslateTransform((screen.left + screen.right - px(230)) * .5f,
                                     float(screen.top + px(30)));
                g.ScaleTransform(scale, scale);
                box(g, 0xec1f2d35, 0, 0, 230, 38, 12);
                label(g, L"拖动框选   ·   按 Esc 取消", Snow, 0, 0, 230, 38, 14);
            }
            if (editing() && (drag == Drag::None || drag == Drag::Paint))
                drawToolbar(g);
        }
        RestoreDC(canvas, saved);
        BitBlt(dc, dirty.left, dirty.top, width(dirty), height(dirty), canvas, dirty.left, dirty.top,
               SRCCOPY);
    }

    void paintVideo(HDC dc) {
        Graphics g(dc);
        g.Clear(Color(Snow));
        g.ScaleTransform(scale, scale);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        if (mode == Mode::Finishing) {
            label(g, L"正在生成视频…", Ink, 0, 0, 312, 46, 14);
            return;
        }
        bool ready = mode == Mode::Ready;
        dot(g, ready ? Teal : Red, 20, 23, 5);
        auto start = job.started.load();
        wchar_t time[32];
        swprintf_s(time, L"00:%02d", start ? std::min(59, int((GetTickCount64() - start) / 1000)) : 0);
        label(g, ready ? L"已完成" : time, Ink, 31, 0, 54, 46, 15);
        label(g, ready ? L"保存或复制" : L"双击结束并复制", 0xff64747d, 86, 0, 108, 46);
        for (int id : {Save, Copy, Cancel}) {
            auto state = g.Save();
            g.TranslateTransform(id == Save ? 216.f : id == Copy ? 252.f : 288.f, 23);
            if (id == hover)
                box(g, 0xffeef3f4, -16, -16, 32, 32, 8);
            symbol(g, id, id == Copy ? Teal : Ink, color);
            g.Restore(state);
        }
    }
    void record() {
        if (crop.w < 64 || crop.h < 64) {
            error(L"录屏选区的宽和高都需要至少 64 像素。");
            return;
        }
        job.area = relative(selection, bounds.left, bounds.top);
        cleanupClips();
        job.path = newClip();
        if (job.path.empty()) {
            error(L"无法创建临时视频文件。");
            return;
        }
        job.stop = false;
        job.started = 0;
        end = End::Clipboard;
        KillTimer(hwnd, HoverId);
        hover = None;
        ShowWindow(hwnd, SW_HIDE);
        mode = Mode::Recording;
        job.marks = std::move(history);
        freeImages();
        int w = px(312), h = px(46), pad = px(12);
        RECT m = relative(screen, bounds.left, bounds.top);
        int x = std::clamp(int(job.area.right) - w, int(m.left) + pad, int(m.right) - w - pad);
        int y = job.area.bottom + pad;
        if (y + h + pad > m.bottom)
            y = job.area.top - pad - h;
        if (y < m.top + pad)
            y = m.bottom - h - pad;
        SetWindowPos(hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
        SetWindowRgn(hwnd, CreateRoundRectRgn(0, 0, w + 1, h + 1, px(24), px(24)), TRUE);
        SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE);
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        repaint();
        SetTimer(hwnd, ClockId, 200, nullptr);
        try {
            worker = std::thread(&Recording::run, &job, hwnd);
        } catch (...) {
            job.marks.clear();
            close();
            error(L"无法启动录屏。");
        }
    }
    void finishVideo(End action) {
        if (recording()) {
            end = action;
            mode = Mode::Finishing;
            job.stop = true;
            KillTimer(hwnd, ClockId);
            repaint();
            return;
        }
        if (mode != Mode::Ready)
            return;
        if (action == End::File) {
            modal = true;
            auto path = pickFile(hwnd, true);
            modal = false;
            if (path.empty())
                return;
            if (!CopyFile(job.path.c_str(), path.c_str(), FALSE)) {
                error(L"视频保存失败，请重新选择位置。");
                return;
            }
        }
        if (action == End::Clipboard && !toClipboard(hwnd, CF_HDROP, fileDrop(job.path))) {
            error(L"剪贴板暂时不可用，请重试或保存视频。");
            return;
        }
        if (action != End::Clipboard)
            DeleteFile(job.path.c_str());
        close();
    }
    void videoDone() {
        if (!worker.joinable())
            return;
        worker.join();
        job.marks.clear();
        KillTimer(hwnd, ClockId);
        if (FAILED(job.result)) {
            DeleteFile(job.path.c_str());
            close();
            wchar_t message[120];
            swprintf_s(message, L"录屏失败（%08X），请尝试缩小选区。", unsigned(job.result));
            error(message);
            return;
        }
        mode = Mode::Ready;
        repaint();
        finishVideo(end);
    }
    void execute(int id) {
        if (modal)
            return;
        if (!capturing()) {
            if (id == Save)
                finishVideo(End::File);
            if (id == Copy)
                finishVideo(End::Clipboard);
            if (id == Cancel)
                finishVideo(End::Discard);
            return;
        }
        if (id == Cancel) {
            close();
            return;
        }
        if (!editing() || drag != Drag::None)
            return;
        if (id != Palette)
            colors = false;
        tip = false;
        KillTimer(hwnd, HoverId);
        switch (id) {
        case Copy:
            if (toClipboard(hwnd, CF_DIB, crop.dib()))
                close();
            else
                error(L"剪贴板暂时不可用，请重试或保存图片。");
            break;
        case Save: {
            modal = true;
            auto path = pickFile(hwnd, false);
            modal = false;
            if (path.empty())
                break;
            if (crop.png(path.c_str()))
                close();
            else
                error(L"图片保存失败，请重新选择位置。");
            break;
        }
        case PenTool:
        case Mosaic:
            tool = tool == id ? None : id;
            break;
        case Palette:
            colors = !colors;
            break;
        case Undo:
            if (!history.empty()) {
                history.pop_back();
                refreshCrop();
            }
            break;
        case Film:
            record();
            break;
        }
        repaint();
    }

    void addPoint(POINT p) {
        auto& s = history.back();
        POINT point{std::clamp(p.x - selection.left, 0L, LONG(crop.w - 1)),
                    std::clamp(p.y - selection.top, 0L, LONG(crop.h - 1))};
        POINT last = s.path.empty() ? point : s.path.back();
        if (!s.path.empty() && last.x == point.x && last.y == point.y)
            return;
        s.path.push_back(point);
        segment(crop, desktop, selection, s, last, point);
        RECT dirty{std::min(last.x, point.x), std::min(last.y, point.y), std::max(last.x, point.x) + 1,
                   std::max(last.y, point.y) + 1};
        int margin = std::max(8, s.size * 2) * 3;
        InflateRect(&dirty, margin, margin);
        OffsetRect(&dirty, selection.left, selection.top);
        InvalidateRect(hwnd, &dirty, FALSE);
    }
    void press(POINT p, bool twice) {
        if (modal || drag != Drag::None)
            return;
        int id = button(p);
        if (!capturing()) {
            if (id != None)
                execute(id);
            else if (twice)
                execute(Copy);
            return;
        }
        if (editing()) {
            if (colors && inside(palette, p)) {
                int x = units(p.x - palette.left), y = units(p.y - palette.top);
                if (y < 38) {
                    color = Swatches[std::clamp((x - 10) / 28, 0, 7)];
                    tool = PenTool;
                } else {
                    thickness = std::clamp((x - 12) / 74, 0, 2);
                    if (tool == None)
                        tool = PenTool;
                }
                colors = false;
                repaint();
                return;
            }
            if (inside(bar, p)) {
                execute(id);
                return;
            }
            if (colors) {
                colors = false;
                repaint();
                return;
            }
            if (twice && inside(selection, p)) {
                // The first click of a double click may have drawn a single dot.
                if (!history.empty() && history.back().path.size() == 1 && tool != None) {
                    POINT last = history.back().path.front();
                    if (abs(last.x + selection.left - p.x) <= GetSystemMetrics(SM_CXDOUBLECLK) &&
                        abs(last.y + selection.top - p.y) <= GetSystemMetrics(SM_CYDOUBLECLK)) {
                        history.pop_back();
                        refreshCrop();
                    }
                }
                execute(Copy);
                return;
            }
            edges = edgeAt(p);
            if (edges)
                drag = Drag::Resize;
            else if (inside(selection, p)) {
                if (tool == None && !history.empty())
                    return;
                if (tool == None)
                    drag = Drag::Move;
                else {
                    drag = Drag::Paint;
                    history.push_back({tool == Mosaic, color, px(Sizes[thickness]), {}});
                    addPoint(p);
                }
            } else if (!history.empty())
                return;
        }
        if (drag == Drag::None) {
            mode = Mode::Select;
            drag = Drag::Select;
            selection = {};
            tool = None;
        }
        anchor = p;
        before = selection;
        SetCapture(hwnd);
        repaint();
    }
    void move(POINT p) {
        mouse = p;
        cursor(p);
        if (drag == Drag::None) {
            int id = button(p);
            if (id != hover) {
                hover = id;
                tip = false;
                KillTimer(hwnd, HoverId);
                if (id != None && editing())
                    SetTimer(hwnd, HoverId, 430, nullptr);
                refreshTools();
            }
            return;
        }
        if (drag == Drag::Paint) {
            addPoint(p);
            return;
        }
        RECT previous = selection;
        p.x = std::clamp(p.x, 0L, LONG(desktop.w));
        p.y = std::clamp(p.y, 0L, LONG(desktop.h));
        if (drag == Drag::Select)
            selection = {std::min(anchor.x, p.x), std::min(anchor.y, p.y), std::max(anchor.x, p.x),
                         std::max(anchor.y, p.y)};
        if (drag == Drag::Move)
            selection = relative(before, std::clamp(p.x - anchor.x, -before.left, desktop.w - before.right),
                                 std::clamp(p.y - anchor.y, -before.top, desktop.h - before.bottom));
        if (drag == Drag::Resize) {
            if (edges & Left)
                selection.left = std::min(p.x, before.right - 4);
            if (edges & Top)
                selection.top = std::min(p.y, before.bottom - 4);
            if (edges & Right)
                selection.right = std::max(p.x, before.left + 4);
            if (edges & Bottom)
                selection.bottom = std::max(p.y, before.top + 4);
        }
        screen = relative(monitorAt({p.x + bounds.left, p.y + bounds.top}), -bounds.left, -bounds.top);
        if (IsRectEmpty(&previous) || IsRectEmpty(&selection))
            repaint();
        else {
            RECT dirty;
            UnionRect(&dirty, &previous, &selection);
            InflateRect(&dirty, px(120), px(45));
            InvalidateRect(hwnd, &dirty, FALSE);
        }
    }
    void release(POINT p) {
        if (drag == Drag::None)
            return;
        move(p);
        bool painted = drag == Drag::Paint;
        drag = Drag::None;
        ReleaseCapture();
        if (!painted) {
            if (width(selection) < 4 || height(selection) < 4) {
                selection = {};
                mode = Mode::Select;
            } else {
                if (!refreshCrop())
                    return;
                mode = Mode::Editing;
                layout();
            }
        }
        repaint();
    }

    LRESULT message(UINT msg, WPARAM w, LPARAM l) {
        POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        if (msg == taskbar) {
            initTray();
            return 0;
        }
        switch (msg) {
        case TrayEvent:
            if (modal)
                break;
            if (l == WM_LBUTTONUP) {
                if (mode == Mode::Idle)
                    SetTimer(hwnd, StartId, 100, nullptr);
                else if (recording())
                    execute(Copy);
            }
            if (l == WM_RBUTTONUP && mode == Mode::Idle)
                menu();
            return 0;
        case WM_HOTKEY:
            if (modal)
                return 0;
            if (recording() || mode == Mode::Ready)
                execute(Copy);
            else
                start();
            return 0;
        case WM_TIMER:
            if (w == StartId) {
                KillTimer(hwnd, StartId);
                start();
            }
            if (w == ClockId && recording())
                repaint();
            if (w == HoverId) {
                KillTimer(hwnd, HoverId);
                tip = true;
                refreshTools();
            }
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(l) == HTCLIENT) {
                cursor(mouse);
                return TRUE;
            }
            break;
        case WM_MOUSEMOVE:
            move(p);
            return 0;
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
            press(p, msg == WM_LBUTTONDBLCLK);
            return 0;
        case WM_LBUTTONUP:
            release(p);
            return 0;
        case WM_CAPTURECHANGED:
            if (drag != Drag::None)
                release(mouse);
            return 0;
        case WM_RBUTTONUP:
            if (capturing())
                execute(Cancel);
            return 0;
        case WM_KEYDOWN: {
            bool ctrl = GetKeyState(VK_CONTROL) < 0;
            if (w == VK_ESCAPE)
                execute(Cancel);
            if (w == VK_RETURN || (ctrl && w == 'C'))
                execute(Copy);
            if (ctrl && w == 'S')
                execute(Save);
            if (ctrl && w == 'Z')
                execute(Undo);
            if (w == 'B')
                execute(PenTool);
            if (w == 'M')
                execute(Mosaic);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            if (capturing())
                paintSelection(dc, ps.rcPaint);
            else if (mode != Mode::Idle)
                paintVideo(dc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_DISPLAYCHANGE:
            if (capturing())
                close();
            return 0;
        case VideoDone:
            videoDone();
            return 0;
        case WM_CLOSE:
            if (mode != Mode::Idle)
                execute(Cancel);
            else
                DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            if (worker.joinable()) {
                job.stop = true;
                worker.join();
                DeleteFile(job.path.c_str());
            }
            Shell_NotifyIcon(NIM_DELETE, &tray);
            UnregisterHotKey(hwnd, HotId);
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProc(hwnd, msg, w, l);
    }
};
LRESULT CALLBACK dispatch(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    auto* app = reinterpret_cast<App*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        app = static_cast<App*>(reinterpret_cast<CREATESTRUCT*>(l)->lpCreateParams);
        app->hwnd = hwnd;
        SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    return app ? app->message(msg, w, l) : DefWindowProc(hwnd, msg, w, l);
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HANDLE single = CreateMutex(nullptr, FALSE, L"Local\\QingJie.Tray.1");
    if (!single || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND existing = FindWindow(ClassName, nullptr))
            PostMessage(existing, WM_HOTKEY, HotId, 0);
        return 0;
    }
    OleInitialize(nullptr);
    ULONG_PTR token;
    GdiplusStartupInput input;
    if (GdiplusStartup(&token, &input, nullptr) != Ok)
        return 1;
    WNDCLASS wc{};
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = dispatch;
    wc.hInstance = instance;
    wc.hIcon = LoadIcon(instance, MAKEINTRESOURCE(1));
    wc.lpszClassName = ClassName;
    if (!RegisterClass(&wc))
        return 1;
    App app;
    if (!CreateWindowEx(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, ClassName, L"轻截", WS_POPUP, 0, 0, 1, 1, nullptr,
                        nullptr, instance, &app))
        return 1;
    app.hotkey();
    cleanupClips();
    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    GdiplusShutdown(token);
    OleUninitialize();
    CloseHandle(single);
    return 0;
}
