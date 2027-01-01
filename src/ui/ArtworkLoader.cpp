// SPDX-License-Identifier: GPL-3.0-only
#include "ArtworkLoader.h"
#include "EmbeddedCover.h"
#include "Logger.h"
#include "ResourceMonitor.h"
#include <shobjidl.h>
#include <wrl/client.h>
#include <chrono>
#include <map>

namespace {
using Clock = std::chrono::steady_clock;
double Ms(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

// Worker-owned, bounded negative cache. No file I/O or Shell calls under the queue lock.
struct Miss {
    WIN32_FILE_ATTRIBUTE_DATA file;
    Clock::time_point expires;
    bool Matches(const WIN32_FILE_ATTRIBUTE_DATA& current) const {
        return expires > Clock::now() && current.nFileSizeHigh == file.nFileSizeHigh &&
               current.nFileSizeLow == file.nFileSizeLow &&
               CompareFileTime(&current.ftLastWriteTime, &file.ftLastWriteTime) == 0;
    }
};
}

ArtworkLoader::~ArtworkLoader() { Stop(); }

void ArtworkLoader::Stop() {
    {
        std::lock_guard lock(mutex);
        stopping = true;
        pending.clear();
        ready.reset();
    }
    wake.notify_one();
    if (worker.joinable()) worker.join();
}

void ArtworkLoader::Request(HWND window, std::wstring path) {
    std::lock_guard lock(mutex);
    if (stopping) return;
    ++generation;
    ready.reset();
    pending = std::move(path);
    owner = window;
    if (pending.empty()) return;
    if (!worker.joinable()) {
        try { worker = std::thread(&ArtworkLoader::Run, this); }
        catch (const std::system_error&) {
            pending.clear();
            WriteLog(L"封面读取线程启动失败");
            return;
        }
    }
    wake.notify_one();
}

std::unique_ptr<ArtworkLoader::Result> ArtworkLoader::Take() {
    std::lock_guard lock(mutex);
    return std::move(ready);
}

void ArtworkLoader::Run() {
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::map<std::wstring, Miss> misses;
    const bool trace = ResourceMonitor{}.Enabled();
    for (;;) {
        std::unique_lock lock(mutex);
        wake.wait(lock, [&] { return stopping || !pending.empty(); });
        if (stopping) break;
        const auto id = generation;
        std::wstring path;
        path.swap(pending);
        lock.unlock();

        const auto start = Clock::now();
        auto result = std::make_unique<Result>();
        WIN32_FILE_ATTRIBUTE_DATA file{};
        const bool exists = GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &file) != FALSE;
        auto prior = misses.find(path);
        if (prior != misses.end()) {
            result->cached = exists && prior->second.Matches(file);
            if (!result->cached) misses.erase(prior);
        }
        double embedded = 0, shell = 0;
        if (SUCCEEDED(init) && exists && !result->cached) {
            const auto begin = Clock::now();
            result->bitmap.reset(LoadEmbeddedCover(path, 1024));
            embedded = Ms(begin);
            if (!result->bitmap) {
                const auto query = Clock::now();
                Microsoft::WRL::ComPtr<IShellItemImageFactory> factory;
                if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&factory)))) {
                    for (LONG side : {1024, 256, 64}) {
                        {
                            std::lock_guard guard(mutex);
                            if (stopping || id != generation) break;
                        }
                        HBITMAP bitmap = nullptr;
                        HRESULT hr = factory->GetImage({side, side},
                            SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK, &bitmap);
                        if (SUCCEEDED(hr) && bitmap) {
                            result->bitmap.reset(bitmap);
                            break;
                        }
                        if (bitmap) DeleteObject(bitmap);
                    }
                }
                shell = Ms(query);
            }
        }
        result->elapsedMs = Ms(start);
        if (trace) LogArtworkTiming(id, result->cached, bool(result->bitmap), embedded, shell, result->elapsedMs);
        lock.lock();
        if (stopping || id != generation) continue;
        if (SUCCEEDED(init) && exists && !result->cached && !result->bitmap) {
            if (misses.size() >= 128) misses.erase(misses.begin());
            misses.emplace(path, Miss{file, Clock::now() + std::chrono::minutes(5)});
        }
        ready = std::move(result);
        // The message carries no pointer. A replacement request destroys any stale bitmap.
        if (owner) PostMessageW(owner, Ready, 0, 0);
    }
    if (SUCCEEDED(init)) CoUninitialize();
}
