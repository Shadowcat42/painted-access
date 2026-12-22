#include "audio/decode.h"

#include <windows.h>

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <cstring>

#include "log.h"

#pragma comment(lib, "mfuuid.lib")  // identifiers only; no DLL is linked

namespace e33::audio {

namespace {
using Microsoft::WRL::ComPtr;

struct MediaFoundation {
    decltype(&::MFStartup) startup = nullptr;
    decltype(&::MFShutdown) shutdown = nullptr;
    decltype(&::MFCreateMediaType) create_type = nullptr;
    decltype(&::MFCreateSourceReaderFromURL) create_reader = nullptr;
};

template <class F>
void find(HMODULE m, const char* name, F& f) {
    f = m ? reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(m, name))) : nullptr;
}

const MediaFoundation* media_foundation() {
    static const MediaFoundation mf = [] {
        MediaFoundation m;
        const HMODULE plat = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        const HMODULE rw = LoadLibraryExW(L"mfreadwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        find(plat, "MFStartup", m.startup);
        find(plat, "MFShutdown", m.shutdown);
        find(plat, "MFCreateMediaType", m.create_type);
        find(rw, "MFCreateSourceReaderFromURL", m.create_reader);
        return m;
    }();
    return mf.startup && mf.shutdown && mf.create_type && mf.create_reader ? &mf : nullptr;
}

HRESULT read(const MediaFoundation& mf, const std::filesystem::path& path, core::Pcm& out) {
    constexpr DWORD kStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
    HRESULT hr;
    ComPtr<IMFSourceReader> reader;
    if (FAILED(hr = mf.create_reader(path.c_str(), nullptr, &reader))) return hr;
    ComPtr<IMFMediaType> want;
    if (FAILED(hr = mf.create_type(&want))) return hr;
    want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    want->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    want->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    if (FAILED(hr = reader->SetCurrentMediaType(kStream, nullptr, want.Get()))) return hr;
    ComPtr<IMFMediaType> got;
    if (FAILED(hr = reader->GetCurrentMediaType(kStream, &got))) return hr;
    UINT32 channels = 0, rate = 0, bits = 0;
    got->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels);
    got->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
    got->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &bits);
    if (bits != 16 || (channels != 1 && channels != 2)) return MF_E_INVALIDMEDIATYPE;
    out.channels = static_cast<int>(channels);
    out.rate = static_cast<int>(rate);
    const size_t most = static_cast<size_t>(rate) * channels * core::kMaxCueSeconds;
    while (out.samples.size() < most) {
        DWORD flags = 0;
        ComPtr<IMFSample> sample;
        if (FAILED(hr = reader->ReadSample(kStream, 0, nullptr, &flags, nullptr, &sample))) return hr;
        if (sample) {
            ComPtr<IMFMediaBuffer> buffer;
            BYTE* data = nullptr;
            DWORD bytes = 0;
            if (FAILED(hr = sample->ConvertToContiguousBuffer(&buffer))) return hr;
            if (FAILED(hr = buffer->Lock(&data, nullptr, &bytes))) return hr;
            const size_t had = out.samples.size();
            out.samples.resize(had + bytes / 2);
            std::memcpy(out.samples.data() + had, data, bytes / 2 * 2);
            buffer->Unlock();
        }
        if (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)) break;
    }
    if (out.samples.size() > most) out.samples.resize(most);
    return S_OK;
}
}  // namespace

std::optional<core::Pcm> decode_file(const std::filesystem::path& path) {
    const MediaFoundation* mf = media_foundation();
    if (!mf) {
        log::warn("audio: this Windows has no Media Foundation, so only WAV files can be read");
        return std::nullopt;
    }
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    core::Pcm out;
    HRESULT hr = mf->startup(MF_VERSION, MFSTARTUP_LITE);
    if (SUCCEEDED(hr)) {
        hr = read(*mf, path, out);
        mf->shutdown();
    }
    if (SUCCEEDED(com)) CoUninitialize();
    if (FAILED(hr)) {
        log::warn("audio: Windows couldn't decode {} (0x{:08X})", path.filename().string(), static_cast<unsigned>(hr));
        return std::nullopt;
    }
    if (!core::playable(out)) return std::nullopt;
    return out;
}

}  // namespace e33::audio
