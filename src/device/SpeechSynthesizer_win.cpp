#include "device/SpeechSynthesizer.h"

#include <QDir>

#include <windows.h>
#include <mmreg.h>
#include <sapi.h>

namespace mampod {
namespace {

// SPDFID_WaveFormatEx: MinGW declares it but its libsapi doesn't define it.
constexpr GUID kWaveFormatEx = {0xc31adbae, 0x527f, 0x4ff5, {0xa2, 0x30, 0xf6, 0x2b, 0xb6, 0x1f, 0xf7, 0x0c}};

template <typename T>
void release(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

QString hresultText(HRESULT hr) {
    return QStringLiteral("speech error 0x%1").arg(static_cast<quint32>(hr), 8, 16, QLatin1Char('0'));
}

}  // namespace

struct SpeechSynthesizer::Impl {
    bool comInitialized = false;
    ISpVoice* voice = nullptr;
};

SpeechSynthesizer::SpeechSynthesizer() : d(std::make_unique<Impl>()) {
    // S_FALSE: COM was already initialized on this thread; still balanced
    // by CoUninitialize. RPC_E_CHANGED_MODE: initialized differently, which
    // works too but must not be uninitialized here.
    const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    d->comInitialized = SUCCEEDED(init);
    if (FAILED(init) && init != RPC_E_CHANGED_MODE) return;
    if (FAILED(CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_ISpVoice,
                                reinterpret_cast<void**>(&d->voice)))) {
        d->voice = nullptr;
    }
}

SpeechSynthesizer::~SpeechSynthesizer() {
    release(d->voice);
    if (d->comInitialized) CoUninitialize();
}

bool SpeechSynthesizer::isAvailable() const {
    return d->voice != nullptr;
}

bool SpeechSynthesizer::speakToFile(const QString& text, const QString& wavPath, QString* error) {
    if (!d->voice) {
        if (error) *error = QStringLiteral("This computer has no text-to-speech voice.");
        return false;
    }
    WAVEFORMATEX format{};
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = 1;
    format.nSamplesPerSec = 22050;
    format.wBitsPerSample = 16;
    format.nBlockAlign = format.nChannels * format.wBitsPerSample / 8;
    format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;

    ISpStream* stream = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_SpStream, nullptr, CLSCTX_ALL, IID_ISpStream,
                                  reinterpret_cast<void**>(&stream));
    const std::wstring path = QDir::toNativeSeparators(wavPath).toStdWString();
    if (SUCCEEDED(hr)) hr = stream->BindToFile(path.c_str(), SPFM_CREATE_ALWAYS, &kWaveFormatEx, &format, 0);
    if (SUCCEEDED(hr)) hr = d->voice->SetOutput(stream, TRUE);
    if (SUCCEEDED(hr)) {
        const std::wstring words = text.toStdWString();
        hr = d->voice->Speak(words.c_str(), SPF_DEFAULT | SPF_IS_NOT_XML | SPF_PURGEBEFORESPEAK, nullptr);
        d->voice->SetOutput(nullptr, TRUE);
    }
    if (stream) {
        const HRESULT closed = stream->Close();
        if (SUCCEEDED(hr)) hr = closed;
    }
    release(stream);
    if (FAILED(hr)) {
        DeleteFileW(path.c_str());
        if (error) *error = hresultText(hr);
        return false;
    }
    return true;
}

}  // namespace mampod
