// ============================================================================
// bridge-dock.cpp — Qt6 dock widget implementation
// ============================================================================

#include "bridge-dock.h"
#include "obs-audio-mixer.h"
#include "log.h"

#include <obs-frontend-api.h>
#include <obs.h>

#include <QGroupBox>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QMetaObject>

#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <combaseapi.h>

namespace bridge {

// ---------------------------------------------------------------------------
// Construction / Destruction
// ---------------------------------------------------------------------------
BridgeDock::BridgeDock(QWidget* parent)
    : QWidget(parent)
{
    buildUI();
}

BridgeDock::~BridgeDock()
{
    shutdown();
}

// ---------------------------------------------------------------------------
// Build the dock UI
// ---------------------------------------------------------------------------
void BridgeDock::buildUI()
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);

    // ---- Video Source ----
    {
        auto* group = new QGroupBox("Video Source", this);
        auto* gl    = new QVBoxLayout(group);

        combo_video_mode_ = new QComboBox(group);
        combo_video_mode_->addItem("Program Output",  static_cast<int>(VideoMode::PROGRAM_OUTPUT));
        combo_video_mode_->addItem("Preview Output",  static_cast<int>(VideoMode::PREVIEW_OUTPUT));
        combo_video_mode_->addItem("Specific Scene",  static_cast<int>(VideoMode::SPECIFIC_SCENE));
        combo_video_mode_->addItem("Specific Source",  static_cast<int>(VideoMode::SPECIFIC_SOURCE));
        gl->addWidget(combo_video_mode_);

        combo_scene_ = new QComboBox(group);
        combo_scene_->setVisible(false);
        gl->addWidget(combo_scene_);

        combo_source_ = new QComboBox(group);
        combo_source_->setVisible(false);
        gl->addWidget(combo_source_);

        connect(combo_video_mode_, QOverload<int>::of(&QComboBox::currentIndexChanged),
                this, &BridgeDock::onVideoModeChanged);

        layout->addWidget(group);
    }

    // ---- Resolution / FPS ----
    {
        auto* group = new QGroupBox("Output", this);
        auto* gl    = new QVBoxLayout(group);

        combo_resolution_ = new QComboBox(group);
        combo_resolution_->addItem("Auto (1080p @ 30)",     static_cast<int>(ResolutionPreset::AUTO));
        combo_resolution_->addItem("720p @ 30 FPS",         static_cast<int>(ResolutionPreset::RES_720_30));
        combo_resolution_->addItem("1080p @ 30 FPS",        static_cast<int>(ResolutionPreset::RES_1080_30));
        combo_resolution_->addItem("1080p @ 60 FPS",        static_cast<int>(ResolutionPreset::RES_1080_60));
        combo_resolution_->addItem("1440p @ 30 FPS (Nitro)", static_cast<int>(ResolutionPreset::RES_1440_30));
        combo_resolution_->addItem("1440p @ 60 FPS (Nitro)", static_cast<int>(ResolutionPreset::RES_1440_60));
        gl->addWidget(combo_resolution_);

        layout->addWidget(group);
    }

    // ---- Audio Output Device ----
    {
        auto* group = new QGroupBox("Audio Output Device", this);
        auto* gl    = new QVBoxLayout(group);

        combo_audio_device_ = new QComboBox(group);
        combo_audio_device_->addItem("Default", QString());
        populateAudioDeviceList();
        gl->addWidget(combo_audio_device_);

        layout->addWidget(group);
    }

    // ---- Audio Sources (per-source selection — disabled for now, uses main mix) ----
    // TODO: Re-enable when per-source audio capture is implemented
    /*
    {
        auto* group = new QGroupBox("Audio Sources", this);
        auto* gl    = new QVBoxLayout(group);

        list_audio_sources_ = new QListWidget(group);
        list_audio_sources_->setMaximumHeight(120);
        gl->addWidget(list_audio_sources_);

        btn_refresh_audio_ = new QPushButton("Refresh", group);
        gl->addWidget(btn_refresh_audio_);

        connect(btn_refresh_audio_, &QPushButton::clicked,
                this, &BridgeDock::onRefreshAudioSources);

        layout->addWidget(group);
    }
    */

    // ---- Controls ----
    {
        auto* hl = new QHBoxLayout();
        btn_start_ = new QPushButton("Start Bridge", this);
        btn_stop_  = new QPushButton("Stop Bridge", this);
        btn_stop_->setEnabled(false);

        connect(btn_start_, &QPushButton::clicked, this, &BridgeDock::onStartClicked);
        connect(btn_stop_,  &QPushButton::clicked, this, &BridgeDock::onStopClicked);

        hl->addWidget(btn_start_);
        hl->addWidget(btn_stop_);
        layout->addLayout(hl);
    }

    // ---- Status ----
    {
        auto* group = new QGroupBox("Status", this);
        auto* gl    = new QVBoxLayout(group);

        lbl_status_     = new QLabel("Bridge: Stopped", group);
        lbl_resolution_ = new QLabel("Resolution: --", group);
        lbl_audio_      = new QLabel("Audio: --", group);
        lbl_frames_     = new QLabel("Frames: 0 sent, 0 dropped", group);
        lbl_error_      = new QLabel("", group);
        lbl_error_->setStyleSheet("color: red;");
        lbl_error_->setVisible(false);

        gl->addWidget(lbl_status_);
        gl->addWidget(lbl_resolution_);
        gl->addWidget(lbl_audio_);
        gl->addWidget(lbl_frames_);
        gl->addWidget(lbl_error_);

        layout->addWidget(group);
    }

    layout->addStretch();

    // Status update timer — polls controller every 500ms
    status_timer_ = new QTimer(this);
    connect(status_timer_, &QTimer::timeout, this, &BridgeDock::onStatusTimerTick);
    status_timer_->start(500);
}

// ---------------------------------------------------------------------------
// Initialize (called after OBS is fully loaded)
// ---------------------------------------------------------------------------
void BridgeDock::initialize()
{
    BridgeSettings settings = loadSettings();
    loadSettingsToUI(settings);
    // onRefreshAudioSources();  // Disabled — using main mix for now
    bridge_log(LOG_INFO, "Dock initialized");
}

// ---------------------------------------------------------------------------
// Shutdown
// ---------------------------------------------------------------------------
void BridgeDock::shutdown()
{
    if (status_timer_) {
        status_timer_->stop();
    }
    if (controller_.isRunning()) {
        bridge_log(LOG_INFO, "Dock shutting down — stopping bridge");
        controller_.stop();
    }
}

// ---------------------------------------------------------------------------
// Slot: Start Bridge
// ---------------------------------------------------------------------------
void BridgeDock::onStartClicked()
{
    BridgeSettings settings = gatherSettingsFromUI();
    saveSettings(settings);

    // Start runs on a worker thread so OBS stays responsive while the helper
    // launches. Stop stays enabled so a slow start can be cancelled.
    bool accepted = controller_.startAsync(settings,
        [this](bool ok, const std::string& error) {
            // Worker thread -> UI thread. Dropped automatically if the dock
            // has been destroyed by the time it would run.
            QMetaObject::invokeMethod(this, [this, ok, error]() {
                onStartFinished(ok, error);
            }, Qt::QueuedConnection);
        });
    if (!accepted)
        return;

    setButtonStates(true);
    lbl_status_->setText("Bridge: <b>Starting...</b>");
    lbl_error_->setVisible(false);
}

void BridgeDock::onStartFinished(bool ok, const std::string& error)
{
    // Trust the controller's state over `ok`: Stop may have been clicked
    // after the start completed but before this queued call ran.
    if (controller_.isRunning()) {
        setButtonStates(true);
        updateStatusDisplay(controller_.getStatus());
        return;
    }

    setButtonStates(false);
    updateStatusDisplay(BridgeStatus{});
    if (!ok && !error.empty()) {
        lbl_error_->setText(QString::fromStdString("Error: " + error));
        lbl_error_->setVisible(true);
    }
}

// ---------------------------------------------------------------------------
// Slot: Stop Bridge
// ---------------------------------------------------------------------------
void BridgeDock::onStopClicked()
{
    controller_.stop();
    setButtonStates(false);
    updateStatusDisplay(BridgeStatus{});
}

// ---------------------------------------------------------------------------
// Slot: Video mode dropdown changed
// ---------------------------------------------------------------------------
void BridgeDock::onVideoModeChanged(int index)
{
    auto mode = static_cast<VideoMode>(combo_video_mode_->currentData().toInt());

    combo_scene_->setVisible(mode == VideoMode::SPECIFIC_SCENE);
    combo_source_->setVisible(mode == VideoMode::SPECIFIC_SOURCE);

    if (mode == VideoMode::SPECIFIC_SCENE)
        populateSceneList();
    else if (mode == VideoMode::SPECIFIC_SOURCE)
        populateSourceList();
}

// ---------------------------------------------------------------------------
// Slot: Resolution dropdown changed
// ---------------------------------------------------------------------------
void BridgeDock::onResolutionChanged(int /*index*/)
{
    // Settings are gathered on Start — no immediate action needed
}

// ---------------------------------------------------------------------------
// Slot: Refresh audio source list
// ---------------------------------------------------------------------------
void BridgeDock::onRefreshAudioSources()
{
    list_audio_sources_->clear();

    auto sources = OBSAudioMixer::enumerateAudioSources();
    for (const auto& name : sources) {
        auto* item = new QListWidgetItem(QString::fromStdString(name));
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Checked);  // Default: include all audio sources
        list_audio_sources_->addItem(item);
    }

    bridge_log(LOG_INFO, "Refreshed audio sources: %zu found", sources.size());
}

// ---------------------------------------------------------------------------
// Slot: Status timer tick
// ---------------------------------------------------------------------------
void BridgeDock::onStatusTimerTick()
{
    if (!controller_.isRunning())
        return;

    BridgeStatus status = controller_.getStatus();
    updateStatusDisplay(status);

    // If helper died, update button states
    if (!status.helper_alive && status.running) {
        controller_.stop();
        setButtonStates(false);
    }
}

// ---------------------------------------------------------------------------
// UI helpers
// ---------------------------------------------------------------------------
void BridgeDock::loadSettingsToUI(const BridgeSettings& settings)
{
    // Video mode
    int mode_idx = combo_video_mode_->findData(static_cast<int>(settings.video_mode));
    if (mode_idx >= 0) combo_video_mode_->setCurrentIndex(mode_idx);

    // Resolution
    int res_idx = combo_resolution_->findData(static_cast<int>(settings.resolution));
    if (res_idx >= 0) combo_resolution_->setCurrentIndex(res_idx);

    // Audio device
    if (!settings.audio_device_name.empty()) {
        int dev_idx = combo_audio_device_->findData(
            QString::fromStdString(settings.audio_device_name));
        if (dev_idx >= 0) combo_audio_device_->setCurrentIndex(dev_idx);
    } else {
        combo_audio_device_->setCurrentIndex(0);
    }

    // Scene/source names will be set after lists are populated
    // TODO: Restore scene/source selection from settings
}

BridgeSettings BridgeDock::gatherSettingsFromUI()
{
    BridgeSettings s;

    s.video_mode = static_cast<VideoMode>(combo_video_mode_->currentData().toInt());
    s.resolution = static_cast<ResolutionPreset>(combo_resolution_->currentData().toInt());

    if (combo_scene_->currentIndex() >= 0)
        s.scene_name = combo_scene_->currentText().toStdString();
    if (combo_source_->currentIndex() >= 0)
        s.source_name = combo_source_->currentText().toStdString();

    // Per-source audio selection disabled — using main mix for now
    // When re-enabled, gather checked items from list_audio_sources_
    s.audio_sources.clear();

    // Audio output device
    if (combo_audio_device_->currentIndex() > 0)
        s.audio_device_name = combo_audio_device_->currentData().toString().toStdString();
    else
        s.audio_device_name.clear();

    s.resolveResolution();
    return s;
}

void BridgeDock::updateStatusDisplay(const BridgeStatus& status)
{
    if (status.running) {
        lbl_status_->setText(status.helper_alive
            ? "Bridge: <b style='color:green'>Running</b>"
            : "Bridge: <b style='color:orange'>Helper Lost</b>");
    } else {
        lbl_status_->setText("Bridge: Stopped");
    }

    if (status.width > 0 && status.height > 0) {
        lbl_resolution_->setText(QString("Resolution: %1x%2 @ %3 FPS")
            .arg(status.width).arg(status.height).arg(status.fps));
    } else {
        lbl_resolution_->setText("Resolution: --");
    }

    lbl_audio_->setText(status.audio_active ? "Audio: Active" : "Audio: Inactive");
    lbl_frames_->setText(QString("Frames: %1 sent, %2 dropped")
        .arg(status.frames_sent).arg(status.frames_dropped));

    if (!status.error_message.empty()) {
        lbl_error_->setText(QString::fromStdString("Error: " + status.error_message));
        lbl_error_->setVisible(true);
    } else {
        lbl_error_->setVisible(false);
    }
}

void BridgeDock::setButtonStates(bool running)
{
    btn_start_->setEnabled(!running);
    btn_stop_->setEnabled(running);
    combo_video_mode_->setEnabled(!running);
    combo_resolution_->setEnabled(!running);
    combo_audio_device_->setEnabled(!running);
    combo_scene_->setEnabled(!running);
    combo_source_->setEnabled(!running);
    // list_audio_sources_->setEnabled(!running);  // Disabled — using main mix
}

// ---------------------------------------------------------------------------
// Populate scene/source dropdowns
// ---------------------------------------------------------------------------
void BridgeDock::populateSceneList()
{
    combo_scene_->clear();

    char** scene_names = obs_frontend_get_scene_names();
    if (scene_names) {
        for (char** name = scene_names; *name; name++) {
            combo_scene_->addItem(QString::fromUtf8(*name));
        }
        bfree(scene_names);
    }
}

void BridgeDock::populateSourceList()
{
    combo_source_->clear();

    // Enumerate all sources (not just audio) — user might want to share a specific source
    auto callback = [](void* param, obs_source_t* source) -> bool {
        auto* combo = static_cast<QComboBox*>(param);
        const char* name = obs_source_get_name(source);
        if (name && name[0])
            combo->addItem(QString::fromUtf8(name));
        return true;
    };

    obs_enum_sources(callback, combo_source_);
}

void BridgeDock::populateAudioDeviceList()
{
    // Keep "Default" item at index 0, clear the rest
    while (combo_audio_device_->count() > 1)
        combo_audio_device_->removeItem(1);

    IMMDeviceEnumerator* enumerator = nullptr;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
                                  CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                  (void**)&enumerator);
    if (FAILED(hr) || !enumerator) return;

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
                    combo_audio_device_->addItem(
                        QString::fromWCharArray(varName.pwszVal),
                        QString::fromWCharArray(varName.pwszVal));
                }
                PropVariantClear(&varName);
                props->Release();
            }
            dev->Release();
        }
        collection->Release();
    }

    enumerator->Release();
}

} // namespace bridge
