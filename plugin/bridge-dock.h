#pragma once
// ============================================================================
// bridge-dock.h — Qt6 dock widget for the Discord Bridge panel
// ============================================================================
// Provides the user-facing UI inside OBS: source selection, resolution/FPS
// presets, audio source checklist, start/stop controls, and status display.
// Registered as an OBS dock via obs_frontend_add_dock_by_id().
// ============================================================================

#include "bridge-controller.h"
#include "settings.h"
#include <QWidget>
#include <QComboBox>
#include <QListWidget>
#include <QPushButton>
#include <QLabel>
#include <QTimer>
#include <QVBoxLayout>
#include <string>

namespace bridge {

class BridgeDock : public QWidget {
    Q_OBJECT

public:
    explicit BridgeDock(QWidget* parent = nullptr);
    ~BridgeDock() override;

    // Load settings and populate UI. Call after construction.
    void initialize();

    // Clean shutdown — stops bridge if running. Call from obs_module_unload.
    void shutdown();

private slots:
    void onStartClicked();
    void onStopClicked();
    void onVideoModeChanged(int index);
    void onResolutionChanged(int index);
    void onRefreshAudioSources();
    void onStatusTimerTick();

private:
    void buildUI();
    void loadSettingsToUI(const BridgeSettings& settings);
    BridgeSettings gatherSettingsFromUI();
    void updateStatusDisplay(const BridgeStatus& status);
    void setButtonStates(bool running);
    void onStartFinished(bool ok, const std::string& error);
    void populateSceneList();
    void populateSourceList();
    void populateAudioDeviceList();

    // ---- UI widgets ----
    QComboBox*    combo_video_mode_   = nullptr;
    QComboBox*    combo_scene_        = nullptr;  // For "Specific Scene" mode
    QComboBox*    combo_source_       = nullptr;  // For "Specific Source" mode
    QComboBox*    combo_resolution_   = nullptr;
    QComboBox*    combo_audio_device_ = nullptr;   // Audio output device selection
    QListWidget*  list_audio_sources_ = nullptr;
    QPushButton*  btn_start_          = nullptr;
    QPushButton*  btn_stop_           = nullptr;
    QPushButton*  btn_refresh_audio_  = nullptr;

    // Status labels
    QLabel*       lbl_status_         = nullptr;
    QLabel*       lbl_resolution_     = nullptr;
    QLabel*       lbl_audio_          = nullptr;
    QLabel*       lbl_frames_         = nullptr;
    QLabel*       lbl_error_          = nullptr;

    // ---- Logic ----
    BridgeController controller_;
    QTimer*          status_timer_ = nullptr;
};

} // namespace bridge
