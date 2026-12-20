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
    ring_capacity_frames_ = sample_rate_ / 2;
    ring_buffer_.assign((size_t)ring_capacity_frames_ * channels_, 0.0f);
    ring_write_frame_ = 0;
    ring_read_frame_  = 0;
    ring_fill_frames_ = 0;

    // OBS delivers audio in ~21 ms bursts (1024 frames) and WASAPI pulls
    // every ~10 ms, so the buffer level naturally swings by a burst. Keep
    // ~60 ms buffered: enough to absorb bursts and scheduling jitter under
    // heavy load, small enough to stay in sync with the video.
    target_frames_     = sample_rate_ * 60 / 1000;
    band_frames_       = sample_rate_ * 10 / 1000;
    max_excess_frames_ = sample_rate_ * 150 / 1000;
    fill_avg_          = (double)target_frames_;
    prefilling_        = true;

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
    HLOG_INFO("Audio playback stopped (drift corrections: %llu faster, %llu slower; "
              "underruns: %llu; skips: %llu)",
              (unsigned long long)frames_squeezed_, (unsigned long long)frames_stretched_,
              (unsigned long long)underruns_, (unsigned long long)skips_);
}

// ---------------------------------------------------------------------------
// Submit samples (from IPC thread)
// ---------------------------------------------------------------------------
void AudioPlayer::submitSamples(const float* data, uint32_t frame_count)
{
    if (!data || frame_count == 0 || ring_capacity_frames_ == 0) return;

    std::lock_guard<std::mutex> lock(ring_mutex_);

    // Keep only the newest audio if the batch is larger than the ring
    if (frame_count > ring_capacity_frames_) {
        data += (size_t)(frame_count - ring_capacity_frames_) * channels_;
        frame_count = ring_capacity_frames_;
    }

    // On overflow, drop the oldest whole frames (never split a frame, which
    // would swap the channels)
    uint32_t free_frames = ring_capacity_frames_ - ring_fill_frames_;
    if (frame_count > free_frames) {
        uint32_t drop = frame_count - free_frames;
        ring_read_frame_  = (ring_read_frame_ + drop) % ring_capacity_frames_;
        ring_fill_frames_ -= drop;
    }

    // Copy in at most two contiguous pieces
    uint32_t first = (std::min)(frame_count, ring_capacity_frames_ - ring_write_frame_);
    memcpy(&ring_buffer_[(size_t)ring_write_frame_ * channels_], data,
           (size_t)first * channels_ * sizeof(float));
    if (first < frame_count) {
        memcpy(&ring_buffer_[0], data + (size_t)first * channels_,
               (size_t)(frame_count - first) * channels_ * sizeof(float));
    }
    ring_write_frame_ = (ring_write_frame_ + frame_count) % ring_capacity_frames_;
    ring_fill_frames_ += frame_count;
}

// ---------------------------------------------------------------------------
// Read samples from ring buffer (called by playback thread)
// ---------------------------------------------------------------------------
// Fills exactly frame_count frames of dest. Returns the number of frames of
// real audio written (0 means the whole block is silence).
uint32_t AudioPlayer::readSamples(float* dest, uint32_t frame_count)
{
    std::lock_guard<std::mutex> lock(ring_mutex_);

    const size_t total_floats = (size_t)frame_count * channels_;

    // Startup / after an underrun: build up the target level first so
    // playback doesn't stutter on every burst boundary.
    if (prefilling_) {
        if (ring_fill_frames_ < target_frames_) {
            memset(dest, 0, total_floats * sizeof(float));
            return 0;
        }
        prefilling_ = false;
        fill_avg_ = (double)ring_fill_frames_;
    }

    // Way behind (e.g. the helper was starved for a while): jump back to the
    // target level instead of keeping the extra delay.
    if (ring_fill_frames_ > target_frames_ + max_excess_frames_) {
        uint32_t skip = ring_fill_frames_ - target_frames_;
        ring_read_frame_  = (ring_read_frame_ + skip) % ring_capacity_frames_;
        ring_fill_frames_ -= skip;
        fill_avg_ = (double)ring_fill_frames_;
        skips_++;
        HLOG_INFO("Audio: buffer backlog, skipped %u frames (~%u ms)",
                  skip, skip * 1000 / sample_rate_);
    }

    // Smoothed buffer level (~200 ms time constant at a 10 ms period)
    fill_avg_ += ((double)ring_fill_frames_ - fill_avg_) * 0.05;

    // Choose how many input frames to consume for this output block
    uint32_t consume = frame_count;
    if (frame_count > 1) {
        if (fill_avg_ > (double)(target_frames_ + band_frames_)) {
            consume = frame_count + 1;   // play slightly faster
        } else if (fill_avg_ < (double)(target_frames_ - band_frames_)) {
            consume = frame_count - 1;   // play slightly slower
        }
    }

    // Underrun: play what we have, pad with silence, then re-prefill
    if (ring_fill_frames_ < consume) {
        uint32_t have = ring_fill_frames_;
        for (uint32_t i = 0; i < have; i++) {
            memcpy(dest + (size_t)i * channels_, ringFrame(ring_read_frame_ + i),
                   channels_ * sizeof(float));
        }
        memset(dest + (size_t)have * channels_, 0,
               (total_floats - (size_t)have * channels_) * sizeof(float));
        ring_read_frame_  = (ring_read_frame_ + have) % ring_capacity_frames_;
        ring_fill_frames_ = 0;
        prefilling_ = true;
        underruns_++;
        if (underruns_ <= 5 || underruns_ % 100 == 0)
            HLOG_INFO("Audio: buffer underrun #%llu", (unsigned long long)underruns_);
        return have;
    }

    if (consume == frame_count) {
        for (uint32_t i = 0; i < frame_count; i++) {
            memcpy(dest + (size_t)i * channels_, ringFrame(ring_read_frame_ + i),
                   channels_ * sizeof(float));
        }
    } else {
        // Map `consume` input frames onto `frame_count` output frames with
        // linear interpolation; first and last frames line up exactly.
        const double step = (double)(consume - 1) / (double)(frame_count - 1);
        for (uint32_t i = 0; i < frame_count; i++) {
            double   pos = i * step;
            uint32_t i0  = (uint32_t)pos;
            double   f   = pos - (double)i0;
            const float* a = ringFrame(ring_read_frame_ + i0);
            const float* b = (i0 + 1 < consume) ? ringFrame(ring_read_frame_ + i0 + 1) : a;
            float* out = dest + (size_t)i * channels_;
            for (uint32_t ch = 0; ch < channels_; ch++)
                out[ch] = (float)(a[ch] + (b[ch] - a[ch]) * f);
        }
        if (consume > frame_count) frames_squeezed_++;
        else frames_stretched_++;
    }

    ring_read_frame_  = (ring_read_frame_ + consume) % ring_capacity_frames_;
    ring_fill_frames_ -= consume;
    return frame_count;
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
