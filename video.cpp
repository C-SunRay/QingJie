#include "video.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <dwmapi.h>
#include <algorithm>
#include <cmath>
#include <set>
using Microsoft::WRL::ComPtr;

namespace {
constexpr int Fps = 20;
void check(HRESULT status) {
    if (FAILED(status))
        throw status;
}

struct Mark {
    Tone color;
    float thickness;
    std::vector<PointF> line;
    std::vector<RECT> cells;
    std::vector<DWORD> shades;

    Mark(const Stroke& stroke, int w, int h, int outW, int outH)
        : color(stroke.color), thickness(std::max(1.f, float(stroke.size) * outW / w)) {
        if (!stroke.mosaic) {
            for (auto p : stroke.path)
                line.emplace_back(float(p.x) * outW / w, float(p.y) * outH / h);
            return;
        }
        std::set<std::pair<int, int>> visited;
        POINT last = stroke.path.front();
        for (auto p : stroke.path) {
            mosaicCells(w, h, stroke, last, p, [&](RECT r) {
                if (!visited.emplace(r.left, r.top).second)
                    return;
                RECT cell{MulDiv(r.left, outW, w), MulDiv(r.top, outH, h), MulDiv(r.right, outW, w),
                          MulDiv(r.bottom, outH, h)};
                if (!IsRectEmpty(&cell))
                    cells.push_back(cell);
            });
            last = p;
        }
        shades.resize(cells.size());
    }
    void draw(Graphics& g) const {
        if (!line.empty()) {
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            Pen pen(color, thickness);
            pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
            pen.SetLineJoin(LineJoinRound);
            if (line.size() == 1)
                dot(g, color, line[0].X, line[0].Y, thickness / 2);
            else
                g.DrawLines(&pen, line.data(), int(line.size()));
            return;
        }
        g.SetSmoothingMode(SmoothingModeNone);
        SolidBrush brush(0xff000000);
        for (size_t i = 0; i < cells.size(); ++i) {
            RECT r = cells[i];
            brush.SetColor(Color(0xff000000 | shades[i]));
            g.FillRectangle(&brush, int(r.left), int(r.top), width(r), height(r));
        }
    }
};

struct Frames {
    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    HBITMAP image = nullptr;
    HGDIOBJ previous = nullptr;
    BYTE* pixels = nullptr;
    int width, height;
    RECT source;
    std::vector<Mark> marks;

    ~Frames() {
        if (previous)
            SelectObject(memory, previous);
        DeleteObject(image);
        DeleteDC(memory);
        ReleaseDC(nullptr, screen);
    }

    void init(RECT area, const std::vector<Stroke>& strokes) {
        source = area;
        int w = area.right - area.left, h = area.bottom - area.top;
        double scale = std::min({1., 1920. / std::max(w, h), 1080. / std::min(w, h)});
        width = std::max(64, int(std::round(w * scale / 2)) * 2);
        height = std::max(64, int(std::round(h * scale / 2)) * 2);
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, height, 1, 32, BI_RGB};
        image = CreateDIBSection(screen, &info, DIB_RGB_COLORS, (void**)&pixels, nullptr, 0);
        if (!image || !memory || !screen)
            throw E_FAIL;
        previous = SelectObject(memory, image);
        SetStretchBltMode(memory, COLORONCOLOR);
        for (const auto& stroke : strokes)
            marks.emplace_back(stroke, w, h, width, height);
    }

    ComPtr<IMFSample> grab() {
        const int w = source.right - source.left, h = source.bottom - source.top;
        if (!StretchBlt(memory, 0, 0, width, height, screen, source.left, source.top, w, h,
                        SRCCOPY | CAPTUREBLT))
            throw E_FAIL;
        CURSORINFO cursor{sizeof(CURSORINFO)};
        if (GetCursorInfo(&cursor) && cursor.flags == CURSOR_SHOWING &&
            PtInRect(&source, cursor.ptScreenPos)) {
            ICONINFO icon{};
            if (GetIconInfo(cursor.hCursor, &icon)) {
                int x = cursor.ptScreenPos.x - source.left - icon.xHotspot;
                int y = cursor.ptScreenPos.y - source.top - icon.yHotspot;
                DrawIconEx(memory, MulDiv(x, width, w), MulDiv(y, height, h), cursor.hCursor,
                           MulDiv(GetSystemMetrics(SM_CXCURSOR), width, w),
                           MulDiv(GetSystemMetrics(SM_CYCURSOR), height, h), 0, nullptr, DI_NORMAL);
                DeleteObject(icon.hbmMask);
                DeleteObject(icon.hbmColor);
            }
        }
        GdiFlush();
        if (!marks.empty()) {
            // RGB32 input is bottom-up. Sample every cell before drawing any markup.
            auto origin = reinterpret_cast<DWORD*>(pixels) + (height - 1) * width;
            for (auto& mark : marks)
                for (size_t i = 0; i < mark.cells.size(); ++i)
                    mark.shades[i] = average(origin, -width, mark.cells[i]);
            Graphics graphics(memory);
            for (auto& mark : marks)
                mark.draw(graphics);
            graphics.Flush(FlushIntentionSync);
        }
        DWORD size = width * height * 4;
        ComPtr<IMFMediaBuffer> buffer;
        check(MFCreateMemoryBuffer(size, &buffer));
        BYTE* data;
        check(buffer->Lock(&data, nullptr, nullptr));
        memcpy(data, pixels, size);
        check(buffer->Unlock());
        check(buffer->SetCurrentLength(size));
        ComPtr<IMFSample> sample;
        check(MFCreateSample(&sample));
        check(sample->AddBuffer(buffer.Get()));
        return sample;
    }
};

ComPtr<IMFMediaType> mediaType(const Frames& frames, GUID subtype) {
    ComPtr<IMFMediaType> type;
    check(MFCreateMediaType(&type));
    check(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    check(type->SetGUID(MF_MT_SUBTYPE, subtype));
    check(type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
    check(MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, frames.width, frames.height));
    check(MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, Fps, 1));
    check(MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
    return type;
}

void encode(Recording& job) {
    Frames frames;
    frames.init(job.area, job.marks);
    ComPtr<IMFSinkWriter> writer;
    check(MFCreateSinkWriterFromURL(job.path.c_str(), nullptr, nullptr, &writer));
    auto output = mediaType(frames, MFVideoFormat_H264);
    check(
        output->SetUINT32(MF_MT_AVG_BITRATE, std::clamp(frames.width * frames.height * 3, 500000, 6000000)));
    DWORD stream;
    check(writer->AddStream(output.Get(), &stream));
    auto input = mediaType(frames, MFVideoFormat_RGB32);
    check(input->SetUINT32(MF_MT_DEFAULT_STRIDE, UINT32(-4 * frames.width)));
    check(writer->SetInputMediaType(stream, input.Get(), nullptr));
    check(writer->BeginWriting());
    DwmFlush();
    ULONGLONG start = GetTickCount64();
    job.started = start;
    // Timestamp by elapsed time so a slow capture doesn't speed up the clip.
    int elapsed = 0;
    do {
        auto sample = frames.grab();
        int due = std::min(elapsed + 1000 / Fps, LimitMs);
        int wait = due - int(GetTickCount64() - start);
        if (wait > 0)
            Sleep(wait);
        int next = std::clamp(int(GetTickCount64() - start), due, LimitMs);
        check(sample->SetSampleTime(elapsed * 10000LL));
        check(sample->SetSampleDuration((next - elapsed) * 10000LL));
        check(writer->WriteSample(stream, sample.Get()));
        elapsed = next;
    } while (!job.stop && elapsed < LimitMs);
    check(writer->Finalize());
}
} // namespace

void Recording::run(HWND target) {
    result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED(result)) {
        result = MFStartup(MF_VERSION);
        if (SUCCEEDED(result)) {
            try {
                encode(*this);
            } catch (HRESULT error) {
                result = error;
            } catch (...) {
                result = E_FAIL;
            }
            MFShutdown();
        }
        CoUninitialize();
    }
    PostMessageW(target, VideoDone, 0, 0);
}
