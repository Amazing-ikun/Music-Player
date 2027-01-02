// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <wrl/client.h>
#include "Settings.h"

// MinGW only forward-declares this Core Audio interface.
#ifndef __IAudioMeterInformation_INTERFACE_DEFINED__
struct IAudioMeterInformation : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetPeakValue(float*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMeteringChannelCount(UINT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetChannelsPeakValues(UINT, float*) = 0;
    virtual HRESULT STDMETHODCALLTYPE QueryHardwareSupport(DWORD*) = 0;
};
__CRT_UUID_DECL(IAudioMeterInformation, 0xc02216f6, 0x8c67, 0x4b5b,
                0x9d, 0x00, 0xd0, 0x08, 0xe7, 0x3e, 0x00, 0x64)
#endif

inline std::wstring AppPath(DWORD pid) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return {};
    std::wstring path(32768, L'\0');
    DWORD size = static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(process, 0, path.data(), &size)) size = 0;
    CloseHandle(process);
    path.resize(size);
    return path;
}

inline Settings::SharedPlayback OtherAppPolicy(const Settings& settings) {
    using Mode = Settings::SharedPlayback;
    auto result = Mode::Allow;
    if (settings.sharedPlayback == Mode::Allow && settings.appRules.empty()) return result;
    using Microsoft::WRL::ComPtr;
    ComPtr<IMMDeviceEnumerator> devices;
    ComPtr<IMMDevice> output;
    ComPtr<IAudioSessionManager2> manager;
    ComPtr<IAudioSessionEnumerator> sessions;
    int count = 0;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                IID_PPV_ARGS(&devices))) ||
        FAILED(devices->GetDefaultAudioEndpoint(eRender, eMultimedia, &output)) ||
        FAILED(output->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                reinterpret_cast<void**>(manager.GetAddressOf()))) ||
        FAILED(manager->GetSessionEnumerator(&sessions)) ||
        FAILED(sessions->GetCount(&count))) return result;

    for (int i = 0; i < count; ++i) {
        ComPtr<IAudioSessionControl> session;
        ComPtr<IAudioSessionControl2> info;
        ComPtr<ISimpleAudioVolume> volume;
        ComPtr<IAudioMeterInformation> meter;
        AudioSessionState state;
        DWORD pid;
        BOOL muted;
        float level, peak;
        if (FAILED(sessions->GetSession(i, &session)) ||
            FAILED(session->GetState(&state)) || state != AudioSessionStateActive ||
            FAILED(session.As(&info)) || FAILED(info->GetProcessId(&pid)) ||
            pid == GetCurrentProcessId() || info->IsSystemSoundsSession() == S_OK ||
            FAILED(session.As(&volume)) || FAILED(volume->GetMute(&muted)) || muted ||
            FAILED(volume->GetMasterVolume(&level)) || level <= 0) continue;
        if (SUCCEEDED(session.As(&meter)) && SUCCEEDED(meter->GetPeakValue(&peak)) &&
            peak > 0.0001f) {
            auto mode = settings.appRules.empty() ? settings.sharedPlayback :
                        settings.ResolvePlayback(AppPath(pid));
            result = Settings::Combine(result, mode);
            if (result == Mode::Pause) break;
        }
    }
    return result;
}
