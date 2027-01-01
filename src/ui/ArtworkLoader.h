// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <windows.h>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

class ArtworkLoader {
public:
    static constexpr UINT Ready = WM_APP + 246;
    struct DeleteBitmap {
        void operator()(HBITMAP bitmap) const { DeleteObject(bitmap); }
    };
    struct Result {
        std::unique_ptr<std::remove_pointer_t<HBITMAP>, DeleteBitmap> bitmap;
        bool cached = false;
        double elapsedMs = 0;
    };
    ~ArtworkLoader();
    void Request(HWND window, std::wstring path);
    std::unique_ptr<Result> Take();
    void Stop();

private:
    void Run();
    std::mutex mutex;
    std::condition_variable wake;
    std::thread worker;
    bool stopping = false;
    unsigned long long generation = 0;
    HWND owner = nullptr;
    std::wstring pending;
    std::unique_ptr<Result> ready;
};
