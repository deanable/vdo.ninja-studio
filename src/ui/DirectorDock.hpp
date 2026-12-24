/* VDO.Ninja Studio
Copyright (C) 2025 Wednesday Solutions <hello@wednesday.is>

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License along
with this program. If not, see <https://www.gnu.org/licenses/>.
*/

#pragma once

#include <QtWidgets/QWidget>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QTableWidget>
#include <QtWidgets/QTableWidgetItem>
#include <QtWidgets/QGroupBox>
#include <QtWidgets/QFrame>
#include <QtWidgets/QSlider>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QSpinBox>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QCheckBox>
#include <QtCore/QSettings>
#include <QtCore/QTimer>
#include <QtCore/QStringList>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>
#include <string>
#include <set>
#include <unordered_map>

class QPlainTextEdit;
class QAction;
class QMenu;
class GuestRecorder;
class FeedbackDetector;

#include "sources/VdoGuestSource.hpp"

/// Health from bitrate and packet loss. The API gives no signal value.
inline QString formatHealth(int kbps, float lossPct) {
    if (kbps <= 0 && lossPct <= 0.0f) return QStringLiteral("—");
    if (lossPct >= 1.0f || kbps < 800) return QStringLiteral("Fair");
    if (lossPct >= 5.0f || kbps < 300) return QStringLiteral("Poor");
    return QStringLiteral("Good");
}

class DirectorDock : public QWidget {
    Q_OBJECT
public:
    explicit DirectorDock(QWidget* parent = nullptr);
    ~DirectorDock();

    // Room control
    void setRoomName(const std::string& name);
    void setRoomPassword(const std::string& password);
    void setRoomStarted(bool started);

    // RoomStateManager integration
    void setRoomStateManager(class RoomStateManager* manager);

    // VdoBridge integration
    void setVdoBridge(class VdoBridge* bridge);

    // Guest list accessor
    std::vector<VdoGuestSourceData> getGuestData() const;

    /// @brief Recompute guest tally lights (program/preview/output) and send changes.
    void refreshTallies();

signals:
    void guestJoined(const std::string& streamId, const std::string& label);
    void guestLeft(const std::string& streamId);
    void tallyChanged(const std::string& streamId, int tally);
    void micToggled(const std::string& streamId, bool mute);
    void blindToggled(const std::string& streamId, bool blind);
    void guestKicked(const std::string& streamId);
    void guestOnAirToggled(const std::string& streamId, bool onAir);

private:
    // Login panel widgets
    QWidget* loginPanel;
    QWidget* fullUIContainer;
    QComboBox* serverComboBox;
    QLineEdit* customUrlEdit;
    QPushButton* connectButton;

    // Bottom view switcher (Guests vs Room Management)
    QStackedWidget* bottomStack;
    QWidget* roomManagementPanel;
    QTableWidget* roomTable;

    // Room bar widgets: Room / Output / Share / Feed zones plus one overflow menu
    QWidget* roomBar_ = nullptr;
    QLineEdit* roomNameEdit;
    QLineEdit* roomPasswordEdit;
    QPushButton* startButton;
    QToolButton* copyInviteButton;
    QToolButton* overflowButton_ = nullptr;
    QMenu* overflowMenu_ = nullptr;

    // Room-wide bitrate bar (the API applies "bitrate" to the whole room)
    QWidget* bitrateBar;
    QSpinBox* roomBitrateSpin;
    QPushButton* bitrateApplyButton;

    // Scene selector for output scene membership (VDO scenes 1-8)
    QSpinBox* sceneSelectorSpin;
    // Auto-add to output checkbox (shown in room bar)
    QCheckBox* autoAddToOutputCheck_ = nullptr;
    // Return Feed checkbox (shown in room bar)
    QCheckBox* returnFeedCheck_ = nullptr;
    // Show bar: rundown, presets, auto layout, talkback, selected actions, undo
    QComboBox* rundownCombo_ = nullptr;
    QComboBox* presetCombo_ = nullptr;
    QPushButton* talkbackButton_ = nullptr;
    QLabel* bannerLabel_ = nullptr;
    QTimer* bannerTimer_ = nullptr;
    QString bannerText_;
    QString poorText_;

    // One QAction per control. Menus, shortcuts and the tile wall use these
    // actions, so every control has a single definition and a single state.
    QAction* actAddSelected_ = nullptr;
    QAction* actRemoveSelected_ = nullptr;
    QAction* actMuteSelected_ = nullptr;
    QAction* actAddAll_ = nullptr;
    QAction* actRemoveAll_ = nullptr;
    QAction* actMuteAll_ = nullptr;
    QAction* actActiveSpeaker_ = nullptr;
    QAction* actAutoLayout_ = nullptr;
    QAction* actUndoRemove_ = nullptr;
    QAction* actDetailsTable_ = nullptr;
    QAction* actHidePage_ = nullptr;
    QAction* actGuestAudio_ = nullptr;
    QAction* actPreflight_ = nullptr;
    QAction* actSaveShow_ = nullptr;
    QAction* actSavePreset_ = nullptr;
    QAction* actSettings_ = nullptr;
    QAction* actRoomManagement_ = nullptr;
    // Shared selection (stream IDs). The tiles and the details table show the
    // same selection, and the selected-guest actions read it.
    std::set<std::string> selectedGuestIds_;
    void applySelection(const std::vector<std::string>& ids);
    void setTableSelection(const std::vector<std::string>& ids);
    void updateSelectionActions();
    QTimer* undoTimer_ = nullptr;
    bool talkbackWasOn_ = false;
    bool talkbackActive_ = false;
    std::set<std::string> onAirIds_;
    std::unordered_map<std::string, qint64> leftAtMs_;
    std::string lastRemovedId_;
    std::string lastRemovedLabel_;
    std::string lastKickedId_;
    std::string lastKickedLabel_;
    QTimer* kickUndoTimer_ = nullptr;
    // Chat send
    QLineEdit* chatEdit_ = nullptr;
    QCheckBox* chatToGuestCheck_ = nullptr;
    QPlainTextEdit* chatLog_ = nullptr;

    // Active speaker highlight (from OBS guest source audio)
    struct SpeakerMeter {
        obs_volmeter_t* meter = nullptr;
        std::atomic<float> peakDb{-100.0f};
    };
    QTimer* speakerTimer_ = nullptr;
    std::unordered_map<std::string, SpeakerMeter*> speakerMeters_;
    std::unordered_map<std::string, qint64> speakerToggledAt_;
    std::string highlightedSpeaker_;

    // Preflight and live alerts
    std::unordered_map<std::string, QString> lastHealth_;

    // Last tally sent per guest (0 off, 1 preview, 2 live)
    std::unordered_map<std::string, int> guestTally_;

    // Per-guest local ISO recording (OBS guest source -> own .mkv file)
    std::unique_ptr<GuestRecorder> recorder_;
    QTimer* isoTimer_ = nullptr;

    // Return Feed feedback guard: watches the OBS program mix for howling
    std::unique_ptr<FeedbackDetector> feedbackDetector_;
    QTimer* feedbackTimer_ = nullptr;

    // Layout picker: 3 x 3 grid of previews inside a Layout button popover
    QWidget* layoutBar_ = nullptr;
    QToolButton* layoutButton_ = nullptr;
    class QButtonGroup* layoutGroup_ = nullptr;

    // Guest list table
    QTableWidget* guestTable;

    // Director video preview (one page shows every guest)
    class DirectorPreview* preview_ = nullptr;
    QCheckBox* showVideoCheck_ = nullptr;
    QComboBox* viewCombo_ = nullptr;
    QStackedWidget* viewStack_ = nullptr;
    QLabel* guestCountLabel_ = nullptr;
    class GuestWall* wall_ = nullptr;
    QWidget* guestPageWidget_ = nullptr;
    void updatePreview();

    // RoomStateManager
    class RoomStateManager* roomStateManager_;

    // VdoBridge
    class VdoBridge* vdoBridge_;
    std::vector<VdoGuestSourceData> guests;

    // Room state
    bool roomStarted;
    bool roomRunning_ = false;

    // Helper methods
    void setupRoomBar();
    void setupBitrateBar();
    void setupGuestTable();
    void refreshGuestTable();
    void addGuestRow(const VdoGuestSourceData& data);
    void removeGuestRow(const std::string& streamId);
    void setupToolbar();
    void onOpenSettings();
    void loadSettings();
    void saveSettings();

    void setupLoginPanel(QVBoxLayout* mainLayout);
    void setupGuestPage(QStackedWidget* bottomStack);
    void setupRoomManagement();
    void refreshRoomTable();
    void copyInviteLink(const QString& name, const QString& pushId);
    void showBanner(const QString& text);
    void refreshBanner();
    void updateRoomControls();
    void setGuestOnAir(const std::string& streamId, bool onAir);
    std::vector<std::string> selectedGuestIds() const;
    void applyLayoutForCount();
    void refreshShowCombos();
    void saveShow(const QString& group, QComboBox* combo);
    void loadShow(const QString& group, QComboBox* combo, bool full);
    void onUndoRemove();
    void onUndoKick();
    void sendChatText(const QString& text, bool fromQuickButton);
    void appendChatLine(const QString& line);
    void onOpenGuestAudio();
    void onSpeakerTick();
    void clearSpeakerMeters();
    void updateLiveAlerts();
    QStringList collectPreflightIssues() const;
    void toggleIsoForGuest(const std::string& streamId);
    void stopAllIso();
    void clearGuestSession();
    void updateFeedbackDetector();
    void onFeedbackTick();
    void onFeedbackDetected(uint32_t hz, float peakDb, float riseDb);

private slots:
    void onConnect();
    void onStartRoom();
    void onDisconnect();
    void onApplyRoomBitrate();
    void onCopyInvite();
    void onCopyInviteWithName();
    void onCopyInviteWithId();
    void onCopyCoDirectorLink();
    void onToggleRoomManagement();
    void onTerminateRoom();
    void onSceneSelectorChanged(int scene);
    void onSaveRundown();
    void onLoadRundown();
    void onSavePreset();
    void onLoadPreset();
    void onAddSelected();
    void onRemoveSelected();
    void onMuteSelected();
    void onMuteAll(bool mute);
    void onSendChat();
    void onGuestOnAirToggled(const std::string& streamId, bool onAir);

    // Signal handlers for when RoomStateManager/VdoBridge events occur
    void onGuestJoined(const std::string& streamId, const std::string& label);
    void onGuestLeft(const std::string& streamId);
    void onTallyChanged(const std::string& streamId, int tally);
    void onMicToggled(const std::string& streamId, bool mute);
    void onBlindToggled(const std::string& streamId, bool blind);
    void onGuestKicked(const std::string& streamId);
};