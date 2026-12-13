#pragma once
#include "drawing.h"
#include <atomic>
#include <string>

constexpr UINT VideoDone = WM_APP + 2;
constexpr int LimitMs = 59000;
struct Recording {
    RECT area{};
    std::vector<Stroke> marks;
    std::wstring path;
    std::atomic<bool> stop{false};
    std::atomic<ULONGLONG> started{0};
    HRESULT result = S_OK;
    void run(HWND target);
};
