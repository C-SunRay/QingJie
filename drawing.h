#pragma once
#include "surface.h"
#include <vector>
#include <cmath>

using namespace Gdiplus;
using Tone = Gdiplus::ARGB;
constexpr Tone Ink = 0xff27363e, Teal = 0xff008b78, Snow = 0xffffffff, Red = 0xffed4855;
constexpr Tone Swatches[]{Red, 0xffff9138, 0xffffcf30, 0xff16b980, 0xff258bff, 0xff9257ee, Ink, Snow};
constexpr int Sizes[]{3, 6, 10};

inline void box(Graphics& g, Tone c, float x, float y, float w, float h, float r) {
    GraphicsPath path;
    float d = r * 2;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
    SolidBrush brush(c);
    g.FillPath(&brush, &path);
}
inline void dot(Graphics& g, Tone c, float x, float y, float r) {
    SolidBrush brush(c);
    g.FillEllipse(&brush, x - r, y - r, r * 2, r * 2);
}
inline void label(Graphics& g, const wchar_t* text, Tone c, float x, float y, float w, float h,
                  float size = 12) {
    Font font(L"Microsoft YaHei UI", size, FontStyleRegular, UnitPixel);
    StringFormat fmt;
    fmt.SetAlignment(StringAlignmentCenter);
    fmt.SetLineAlignment(StringAlignmentCenter);
    fmt.SetFormatFlags(StringFormatFlagsNoWrap);
    SolidBrush brush(c);
    g.DrawString(text, -1, &font, RectF(x, y, w, h), &fmt, &brush);
}
inline void card(Graphics& g, float w, float h) {
    for (int i = 5; i > 0; --i)
        box(g, 0x090b2333, -float(i), 2.f - i, w + 2 * i, h + 2 * i, 13.f + i);
    box(g, Snow, 0, 0, w, h, 13);
}

enum Action {
    None = -1,
    PenTool,
    Palette,
    Mosaic,
    Undo,
    Film,
    Save,
    Cancel,
    Copy
};
constexpr int Centers[]{24, 60, 96, 138, 180, 216, 258, 296};
constexpr int BarW = 320, BarH = 46;
constexpr const wchar_t* Tips[]{L"画笔  B",         L"颜色和粗细",     L"马赛克  M", L"撤销  Ctrl+Z",
                                L"录制选区  59 秒", L"另存为  Ctrl+S", L"取消  Esc", L"复制  Enter"};

inline void symbol(Graphics& g, int id, Tone color, Tone paint) {
    Pen p(color, 1.85f);
    p.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    p.SetLineJoin(LineJoinRound);
    auto line = [&](int x, int y, int xx, int yy) { g.DrawLine(&p, x, y, xx, yy); };
    switch (id) {
    case PenTool: {
        Point points[]{{-8, 8}, {-7, 3}, {4, -8}, {8, -4}, {-3, 7}, {-8, 8}};
        g.DrawLines(&p, points, 6);
        line(1, -5, 5, -1);
        break;
    }
    case Palette:
        dot(g, 0xffc5cfd4, 0, 0, 9);
        dot(g, Snow, 0, 0, 8);
        dot(g, paint, 0, 0, 6.8f);
        break;
    case Mosaic:
        for (int i = 0; i < 9; ++i)
            box(g, i % 2 ? 0xffbdccce : color, float(i % 3 * 6 - 8), float(i / 3 * 6 - 8), 5, 5, 1);
        break;
    case Undo:
        line(-8, -3, -3, -8);
        line(-8, -3, -3, 2);
        line(-8, -3, 2, -3);
        g.DrawArc(&p, -4, -3, 12, 12, -90, 150);
        break;
    case Film:
        g.DrawRectangle(&p, -9, -6, 12, 12);
        line(3, -2, 9, -6);
        line(9, -6, 9, 6);
        line(9, 6, 3, 2);
        break;
    case Save:
        line(0, -8, 0, 3);
        line(-5, -2, 0, 3);
        line(0, 3, 5, -2);
        line(-8, 3, -8, 8);
        line(-8, 8, 8, 8);
        line(8, 8, 8, 3);
        break;
    case Cancel:
        line(-6, -6, 6, 6);
        line(-6, 6, 6, -6);
        break;
    case Copy:
        line(-7, 0, -2, 5);
        line(-2, 5, 8, -5);
        break;
    }
}

struct Stroke {
    bool mosaic;
    Tone color;
    int size;
    std::vector<POINT> path;
};

template <class Visit> void mosaicCells(int w, int h, const Stroke& stroke, POINT a, POINT b, Visit visit) {
    // Sample on a fixed grid so overlapping strokes have no seams.
    int cell = std::max(8, stroke.size * 2);
    int steps = 1 + std::max(abs(b.x - a.x), abs(b.y - a.y)) * 2 / cell;
    for (int i = 0; i <= steps; ++i) {
        int cx = (a.x + (b.x - a.x) * i / steps) / cell;
        int cy = (a.y + (b.y - a.y) * i / steps) / cell;
        for (int y = std::max(0, cy - 1) * cell; y < h && y < (cy + 2) * cell; y += cell)
            for (int x = std::max(0, cx - 1) * cell; x < w && x < (cx + 2) * cell; x += cell)
                visit(RECT{x, y, std::min(x + cell, w), std::min(y + cell, h)});
    }
}

inline DWORD average(const DWORD* origin, int stride, RECT area) {
    int red = 0, green = 0, blue = 0;
    for (int row = area.top; row < area.bottom; ++row) {
        auto src = origin + row * stride;
        for (int col = area.left; col < area.right; ++col) {
            red += (src[col] >> 16) & 255;
            green += (src[col] >> 8) & 255;
            blue += src[col] & 255;
        }
    }
    int count = width(area) * height(area);
    return (red / count << 16) | (green / count << 8) | (blue / count);
}

inline void segment(Surface& target, const Surface& original, RECT selection, const Stroke& stroke, POINT a,
                    POINT b) {
    if (!stroke.mosaic) {
        Graphics g(target.dc);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        Pen p(stroke.color, float(stroke.size));
        p.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        if (a.x == b.x && a.y == b.y)
            dot(g, stroke.color, float(a.x), float(a.y), stroke.size * .5f);
        else
            g.DrawLine(&p, int(a.x), int(a.y), int(b.x), int(b.y));
        return;
    }
    GdiFlush();
    mosaicCells(target.w, target.h, stroke, a, b, [&](RECT cell) {
        auto src = original.pixels + selection.top * original.w + selection.left;
        DWORD avg = average(src, original.w, cell);
        for (int row = cell.top; row < cell.bottom; ++row)
            std::fill(target.pixels + row * target.w + cell.left, target.pixels + row * target.w + cell.right,
                      avg);
    });
}
