// ============================================================================
// audio-player.cpp — WASAPI audio playback implementation
// ============================================================================

#include "audio-player.h"
#include "log.h"
#include "bridge_config.h"

#include <functiondiscoverykeys_devpkey.h>
#include <cstring>
#include <algorithm>

// WASAPI requires COM; we init with COINIT_MULTITHREADED in app.cpp

namespace helper {

AudioPlayer::AudioPlayer()
{
}

AudioPlayer::~AudioPlayer()
{
    shutdown();
}

// ---------------------------------------------------------------------------
// Find an audio render endpoint by its friendly name (case-insensitive substr)
// ---------------------------------------------------------------------------
IMMDevice* AudioPlayer::findDeviceByName(const std::wstring& name)
{
    if (!enumerator_) return nullptr;

    IMMDeviceCollection* collection = nullptr;
    HRESULT hr = enumerator_->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &collection);
    if (FAILED(hr) || !collection) return nullptr;

    UINT count = 0;
    collection->GetCount(&count);

    // Convert search name to lowercase for case-insensitive matching
    std::wstring search = name;
    for (auto& c : search) c = towlower(c);

    IMMDevice* found = nullptr;

    for (UINT i = 0; i < count; i++) {
        IMMDevice* dev = nullptr;
        hr = collection->Item(i, &dev);
        if (FAILED(hr) || !dev) continue;

        IPropertyStore* props = nullptr;
        hr = dev->OpenPropertyStore(STGM_READ, &props);
        if (SUCCEEDED(hr) && props) {
            PROPVARIANT varName;
            PropVariantInit(&varName);
            hr = props->GetValue(PKEY_Device_FriendlyName, &varName);
            if (SUCCEEDED(hr) && varName.vt == VT_LPWSTR && varName.pwszVal) {
                std::wstring friendly = varName.pwszVal;
                for (auto& c : friendly) c = towlower(c);

                if (friendly.find(search) != std::wstring::npos) {
                    HLOG_INFO("Found audio device: '%ls'", varName.pwszVal);
                    found = dev;
                    PropVariantClear(&varName);
                    props->Release();
                    break;
                }
            }
            PropVariantClear(&varName);
            props->Release();
        }
        dev->Release();
    }

    collection->Release();
    return found;
}

// ---------------------------------------------------------------------------
// Enumerate all active render endpoint friendly names
// ---------------------------------------------------------------------------
std::vector<std::wstring> AudioPlayer::enumerateDevices()
{
    std::vector<std::wstring> result;

    IMMDeviceEnumerator* enumerator = nullptr;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
                                  CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                  (void**)&enumerator);
    if (FAILED(hr) || !enumerator) return result;

    IMMDeviceCollection* collection = nullptr;
    hr = enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &collection);
    if (SUCCEEDED(hr) && collection) {
        UINT count = 0;
        collection->GetCount(&count);

        for (UINT i = 0; i < count; i++) {
            IMMDevice* dev = nullptr;
            hr = collection->Item(i, &dev);
            if (FAILED(hr) || !dev) continue;

            IPropertyStore* props = nullptr;
            hr = dev->OpenPropertyStore(STGM_READ, &props);
            if (SUCCEEDED(hr) && props) {
                PROPVARIANT varName;
                PropVariantInit(&varName);
                hr = props->GetValue(PKEY_Device_FriendlyName, &varName);
                if (SUCCEEDED(hr) && varName.vt == VT_LPWSTR && varName.pwszVal) {
                    result.push_back(varName.pwszVal);
                }
                PropVariantClear(&varName);
                props->Release();
            }
            dev->Release();
        }
        collection->Release();
    }

    enumerator->Release();
    return result;
}

// ---------------------------------------------------------------------------
// Initialize WASAPI
// ---------------------------------------------------------------------------
bool AudioPlayer::init(uint32_t sample_rate, uint32_t channels, const std::wstring& device_name)
{
    sample_rate_ = sample_rate;
    channels_    = channels;

    HRESULT hr;

    // Get audio endpoint enumerator
    hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
                         CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                         (void**)&enumerator_);
    if (FAILED(hr)) {
        HLOG_ERROR("CoCreateInstance(MMDeviceEnumerator) failed: 0x%08X", hr);
        return false;
    }

    // If a device name is specified, find it; otherwise use default
    if (!device_name.empty()) {
        device_ = findDeviceByName(device_name);
        if (!device_) {
            HLOG_ERROR("Could not find audio device '%ls', falling back to default", device_name.c_str());
        }
    }

    if (!device_) {
        hr = enumerator_->GetDefaultAudioEndpoint(eRender, eConsole, &device_);
        if (FAILED(hr)) {
            HLOG_ERROR("GetDefaultAudioEndpoint failed: 0x%08X", hr);
            return false;
        }
    }

    hr = device_->Activate(__uuidof(IAudioClient), CLSCTX_ALL,
                           nullptr, (void**)&audio_client_);
    if (FAILED(hr)) {
        HLOG_ERROR("Activate(IAudioClient) failed: 0x%08X", hr);
        return false;
    }

    // Set up format: float32, stereo, 48kHz
    WAVEFORMATEX wfx = {};
    wfx.wFormatTag      = WAVE_FORMAT_IEEE_FLOAT;
    wfx.nChannels        = (WORD)channels;
    wfx.nSamplesPerSec   = sample_rate;
    wfx.wBitsPerSample   = 32;
    wfx.nBlockAlign      = (WORD)(channels * (wfx.wBitsPerSample / 8));
    wfx.nAvgBytesPerSec  = sample_rate * wfx.nBlockAlign;
    wfx.cbSize           = 0;

    // Initialize in shared mode with event-driven buffering
    // AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM handles format conversion if needed
    REFERENCE_TIME buffer_duration = 200000;  // 20ms buffer in 100ns units
    hr = audio_client_->Initialize(
        AUDCLNT_SHAREMODE_SHARED,
        AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY
            | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
        buffer_duration,
        0,
        &wfx,
        nullptr);

    if (FAILED(hr)) {
        HLOG_ERROR("IAudioClient::Initialize failed: 0x%08X", hr);
        return false;
    }

    // Get actual buffer size
    hr = audio_client_->GetBufferSize(&buffer_frames_);
    if (FAILED(hr)) {
        HLOG_ERROR("GetBufferSize failed: 0x%08X", hr);
        return false;
    }

    // Create event for buffer refill notification
    buffer_event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!buffer_event_) {
        HLOG_ERROR("CreateEvent for audio buffer failed");
        return false;
    }

    hr = audio_client_->SetEventHandle(buffer_event_);
    if (FAILED(hr)) {
        HLOG_ERROR("SetEventHandle failed: 0x%08X", hr);
        return false;
    }

    hr = audio_client_->GetService(__uuidof(IAudioRenderClient),
                                   (void**)&render_client_);
    if (FAILED(hr)) {
        HLOG_ERROR("GetService(IAudioRenderClient) failed: 0x%08X", hr);
        return false;
    }

    // Internal ring buffer: hold ~500ms of audio
    ring_capacity_ = sample_rate_ * channels_ / 2;  // 500ms in floats
    ring_buffer_.resize(ring_capacity_, 0.0f);
    ring_write_pos_ = 0;
    ring_read_pos_  = 0;

    HLOG_INFO("WASAPI initialized: %u Hz, %u ch, buffer=%u frames (~%.1f ms)",
              sample_rate, channels, buffer_frames_,
              (float)buffer_frames_ * 1000.0f / sample_rate);
    return true;
}

// ---------------------------------------------------------------------------
// Start playback
// ---------------------------------------------------------------------------
bool AudioPlayer::start()
{
    if (playing_.load()) return true;
    if (!audio_client_) return false;

    HRESULT hr = audio_client_->Start();
    if (FAILED(hr)) {
        HLOG_ERROR("IAudioClient::Start failed: 0x%08X", hr);
        return false;
    }

    stop_requested_.store(false);
    playing_.store(true);
    playback_thread_ = std::thread(&AudioPlayer::playbackLoop, this);

    HLOG_INFO("Audio playback started");
    return true;
}

// ---------------------------------------------------------------------------
// Stop playback
// ---------------------------------------------------------------------------
void AudioPlayer::stop()
{
    if (!playing_.load()) return;

    stop_requested_.store(true);
    if (buffer_event_) SetEvent(buffer_event_);  // Wake up the thread

    if (playback_thread_.joinable())
        playback_thread_.join();

    if (audio_client_)
        audio_client_->Stop();

    playing_.store(false);
    HLOG_INFO("Audio playback stopped");
}

// ---------------------------------------------------------------------------
// Submit samples (from IPC thread)
// ---------------------------------------------------------------------------
void AudioPlayer::submitSamples(const float* data, uint32_t frame_count)
{
    if (!data || frame_count == 0) return;

    std::lock_guard<std::mutex> lock(ring_mutex_);

    uint32_t float_count = frame_count * channels_;
    for (uint32_t i = 0; i < float_count; i++) {
        ring_buffer_[ring_write_pos_] = data[i];
        ring_write_pos_ = (ring_write_pos_ + 1) % ring_capacity_;

        // If we overrun the read position, advance read to avoid stale data
        if (ring_write_pos_ == ring_read_pos_) {
            ring_read_pos_ = (ring_read_pos_ + 1) % ring_capacity_;
        }
    }
}

// ---------------------------------------------------------------------------
// Read samples from ring buffer (called by playback thread)
// ---------------------------------------------------------------------------
uint32_t AudioPlayer::readSamples(float* dest, uint32_t frame_count)
{
    std::lock_guard<std::mutex> lock(ring_mutex_);

    uint32_t float_count = frame_count * channels_;
    uint32_t available = 0;

    if (ring_write_pos_ >= ring_read_pos_)
        available = ring_write_pos_ - ring_read_pos_;
    else
        available = ring_capacity_ - ring_read_pos_ + ring_write_pos_;

    uint32_t to_read = (std::min)(float_count, available);
    for (uint32_t i = 0; i < to_read; i++) {
        dest[i] = ring_buffer_[ring_read_pos_];
        ring_read_pos_ = (ring_read_pos_ + 1) % ring_capacity_;
    }

    // Fill remainder with silence
    if (to_read < float_count) {
        memset(dest + to_read, 0, (float_count - to_read) * sizeof(float));
    }

    return to_read / channels_;
}

// ---------------------------------------------------------------------------
// Playback thread
// ---------------------------------------------------------------------------
void AudioPlayer::playbackLoop()
{
    HLOG_DEBUG("Audio playback thread started");

    while (!stop_requested_.load()) {
        // Wait for WASAPI to signal it needs more data
        DWORD wait = WaitForSingleObject(buffer_event_, 100);

        if (stop_requested_.load()) break;

        if (wait == WAIT_OBJECT_0 || wait == WAIT_TIMEOUT) {
            // Get padding (how many frames are still in WASAPI buffer)
            UINT32 padding = 0;
            HRESULT hr = audio_client_->GetCurrentPadding(&padding);
            if (FAILED(hr)) continue;

            UINT32 available = buffer_frames_ - padding;
            if (available == 0) continue;

            // Get WASAPI buffer
            BYTE* buffer = nullptr;
            hr = render_client_->GetBuffer(available, &buffer);
            if (FAILED(hr)) continue;

            // Read from our ring buffer
            uint32_t frames_read = readSamples(
                reinterpret_cast<float*>(buffer), available);

            // Release WASAPI buffer
            // If we had no data, flag as silence
            DWORD flags = (frames_read == 0) ? AUDCLNT_BUFFERFLAGS_SILENT : 0;
            render_client_->ReleaseBuffer(available, flags);
        }
    }

    HLOG_DEBUG("Audio playback thread exiting");
}

// ---------------------------------------------------------------------------
// Shutdown
// ---------------------------------------------------------------------------
void AudioPlayer::shutdown()
{
    stop();

    if (render_client_) { render_client_->Release(); render_client_ = nullptr; }
    if (audio_client_)  { audio_client_->Release();  audio_client_  = nullptr; }
    if (device_)        { device_->Release();         device_        = nullptr; }
    if (enumerator_)    { enumerator_->Release();     enumerator_    = nullptr; }
    if (buffer_event_)  { CloseHandle(buffer_event_); buffer_event_  = nullptr; }

    ring_buffer_.clear();
    HLOG_INFO("WASAPI shut down");
}

} // namespace helper
