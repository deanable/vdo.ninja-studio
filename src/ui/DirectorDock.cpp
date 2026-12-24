/*
VDO.Ninja Studio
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

#include "core/FeedbackDetector.hpp"
#include "core/GuestRecorder.hpp"
#include "core/RoomStateManager.hpp"
#include "core/VdoBridge.hpp"
#include "core/VdoUrlBuilder.hpp"
#include "sources/VdoOutputSource.hpp"
#include "ui/DirectorDock.hpp"
#include "ui/DirectorPreview.hpp"
#include "ui/GuestWall.hpp"

#include <QtCore/QDateTime>
#include <QtCore/QEasingCurve>
#include <QtCore/QItemSelectionModel>
#include <QtCore/QPropertyAnimation>
#include <QtCore/QVariant>

#include <algorithm>

#include "DockIcons.hpp"

#include <QtGui/QAction>
#include <QtGui/QClipboard>
#include <QtGui/QCursor>
#include <QtGui/QIcon>
#include <QtGui/QPainter>
#include <QtGui/QPixmap>

#include <QtWidgets/QApplication>
#include <QtWidgets/QButtonGroup>
#include <QtWidgets/QDialog>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QInputDialog>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QSlider>
#include <QtWidgets/QToolTip>
#include <QtWidgets/QWidgetAction>

#include <obs-audio-controls.h>
#include <algorithm>
#include <cmath>

namespace {

/// Format a bitrate for the guest row. Zero means "no data yet".
QString formatBitrate(int kbps) {
    if (kbps <= 0) {
        return QStringLiteral("—");
    }
    return QString::number(kbps) + QStringLiteral(" kbps");
}

/// Format a resolution string for the guest row.
QString formatResolution(const std::string& resolution) {
    if (resolution.empty()) {
        return QStringLiteral("—");
    }
    return QString::fromStdString(resolution);
}

/// Volume meter callback for the active-speaker highlight.
void speakerMeterCallback(void* param, const float magnitude[MAX_AUDIO_CHANNELS],
                          const float peak[MAX_AUDIO_CHANNELS],
                          const float inputPeak[MAX_AUDIO_CHANNELS]) {
    UNUSED_PARAMETER(peak);
    UNUSED_PARAMETER(inputPeak);
    auto* value = static_cast<std::atomic<float>*>(param);
    if (!value) return;
    float loudest = -100.0f;
    for (int i = 0; i < MAX_AUDIO_CHANNELS; ++i) {
        if (magnitude[i] > loudest) loudest = magnitude[i];
    }
    value->store(loudest);
}

/// Slot color, the same as the VDO.Ninja mixer uses.
QColor layoutSlotColor(int slot) {
    static const QColor colors[] = {
        QColor("#00AAAA"), QColor("#FF0000"), QColor("#0000FF"), QColor("#AA00AA"),
        QColor("#00FF00"), QColor("#AAAA00"), QColor("#AACC44"), QColor("#CCAA44"),
        QColor("#CC44AA"), QColor("#44AACC")};
    return colors[slot % 10];
}

} // namespace

namespace {

/// Primary button: blue, used for the start action.
const char* const kPrimaryButtonStyle =
    "QPushButton { background-color: #2563eb; color: white; font-weight: bold;"
    " padding: 4px 12px; border: none; border-radius: 3px; }"
    "QPushButton:hover { background-color: #1d4ed8; }"
    "QPushButton:disabled { background-color: #444; color: #999; }";

/// Danger button: red, used for Stop room and Terminate.
const char* const kDangerButtonStyle =
    "QPushButton { background-color: #b91c1c; color: white; font-weight: bold;"
    " padding: 4px 12px; border: none; border-radius: 3px; }"
    "QPushButton:hover { background-color: #991b1b; }"
    "QPushButton:disabled { background-color: #444; color: #999; }";

/// Icon colour on red or blue buttons.
const QColor kOnColorIcon(QStringLiteral("#ffffff"));

} // namespace

DirectorDock::DirectorDock(QWidget* parent) : QWidget(parent),
    roomStarted(false),
    bottomStack(nullptr),
    roomManagementPanel(nullptr),
    roomTable(nullptr),
    roomNameEdit(nullptr),
    roomPasswordEdit(nullptr),
    startButton(nullptr),
    copyInviteButton(nullptr),
    bitrateBar(nullptr),
    roomBitrateSpin(nullptr),
    bitrateApplyButton(nullptr),
    sceneSelectorSpin(nullptr),
    guestTable(nullptr),
    autoAddToOutputCheck_(nullptr),
    returnFeedCheck_(nullptr),
    roomStateManager_(nullptr),
    vdoBridge_(nullptr)
{
    setWindowTitle(QObject::tr("VDO.Ninja Director"));
    auto* mainLayout = new QVBoxLayout(this);

    // --- Login Panel (shown when not connected) ---
    setupLoginPanel(mainLayout);

    // --- Full UI (shown when connected) ---
    fullUIContainer = new QWidget(this);
    auto* fullUILayout = new QVBoxLayout(fullUIContainer);

    // Room Bar: Room / Output / Share / Feed zones and the overflow button.
    // The bitrate controls live in the Output zone.
    setupRoomBar();
    if (roomBar_) {
        fullUILayout->addWidget(roomBar_);
    }

    // Bottom view switcher: Guests vs Room Management
    bottomStack = new QStackedWidget(fullUIContainer);

    setupGuestPage(bottomStack);


    // Room Management page
    setupRoomManagement();
    bottomStack->addWidget(roomManagementPanel);

    fullUILayout->addWidget(bottomStack);

    fullUIContainer->setVisible(false);
    mainLayout->addWidget(fullUIContainer);

    setLayout(mainLayout);

    // Guest state is polled by VdoBridge (getDetails every 2.5 s) and pushed
    // into RoomStateManager, so the dock needs no timer of its own.

    // Load persisted settings from registry
    loadSettings();

    // Start with login panel visible
    setRoomStarted(false);
}

void DirectorDock::setupGuestPage(QStackedWidget* bottomStack) {
    setupGuestTable();
    auto* guestPage = new QWidget(bottomStack);
    auto* guestPageLayout = new QVBoxLayout(guestPage);
    guestPageLayout->setContentsMargins(0, 0, 0, 0);

    auto* viewRow = new QHBoxLayout();
    viewCombo_ = new QComboBox(guestPage);
    viewCombo_->addItem(QObject::tr("Guest tiles"));
    viewCombo_->addItem(QObject::tr("Director page"));
    viewCombo_->setToolTip(QObject::tr(
        "Guest tiles: one live tile per guest with controls on top. "
        "Director page: the full VDO.Ninja Director page."));
    viewRow->addWidget(viewCombo_);

    showVideoCheck_ = new QCheckBox(QObject::tr("Live video"), guestPage);
    showVideoCheck_->setToolTip(QObject::tr(
        "Guest tiles open one extra low-bitrate viewer connection per guest. "
        "Turn this off to save the guests' upload."));
    showVideoCheck_->setChecked(QSettings("VDO.Ninja", "Studio").value("showVideo", true).toBool());
    viewRow->addWidget(showVideoCheck_);

    actDetailsTable_ = new QAction(QObject::tr("Details table"), this);
    actDetailsTable_->setIcon(DockIcons::icon(QStringLiteral("layers")));
    actDetailsTable_->setCheckable(true);
    actDetailsTable_->setChecked(false);
    connect(actDetailsTable_, &QAction::toggled, this, [this](bool checked) {
        if (guestTable) guestTable->setVisible(checked);
    });

    actHidePage_ = new QAction(QObject::tr("Hide Director page"), this);
    actHidePage_->setIcon(DockIcons::icon(QStringLiteral("eye-off")));
    actHidePage_->setCheckable(true);
    actHidePage_->setChecked(QSettings("VDO.Ninja", "Studio").value("hideDirectorPage", true).toBool());
    actHidePage_->setToolTip(QObject::tr("Hide the Director page picture. The page still runs and all controls still work. On by default."));
    connect(actHidePage_, &QAction::toggled, this, [this](bool c) {
        QSettings("VDO.Ninja", "Studio").setValue("hideDirectorPage", c);
        updatePreview();
    });

    actAddAll_ = new QAction(QObject::tr("Put all on air"), this);
    actAddAll_->setIcon(DockIcons::icon(QStringLiteral("on-air")));
    actAddAll_->setToolTip(QObject::tr("Put every guest on air."));
    actRemoveAll_ = new QAction(QObject::tr("Take all off air"), this);
    actRemoveAll_->setIcon(DockIcons::icon(QStringLiteral("off-air")));
    actRemoveAll_->setToolTip(QObject::tr("Take every guest off air."));
    auto setAll = [this](bool inOutput) {
        if (!wall_ || !vdoBridge_ || !sceneSelectorSpin) return;
        for (const auto& id : wall_->guestIds()) {
            vdoBridge_->sendSceneMembershipCommand(id, sceneSelectorSpin->value(), inOutput);
            wall_->setOnAir(id, inOutput);
            setGuestOnAir(id, inOutput);
        }
    };
    connect(actAddAll_, &QAction::triggered, this, [setAll]() { setAll(true); });
    connect(actRemoveAll_, &QAction::triggered, this, [this, setAll]() {
        if (QMessageBox::question(this, QObject::tr("Take all off air"),
              QObject::tr("Take every guest off air?")) == QMessageBox::Yes) setAll(false);
    });

    // Show bar: rundown, presets, auto layout, talkback, selected actions, undo.
    auto* showRow = new QHBoxLayout();
    rundownCombo_ = new QComboBox(guestPage);
    rundownCombo_->setEditable(true);
    rundownCombo_->setToolTip(QObject::tr("Save or load a show: guest order, slots, output, mute and layout. Guests match by name."));
    rundownCombo_->setVisible(false); // in the Show menu
    presetCombo_ = new QComboBox(guestPage);
    presetCombo_->setEditable(true);
    presetCombo_->setToolTip(QObject::tr("Save or load a safe preset: scene, layout and slots only."));
    presetCombo_->setVisible(false); // in the Show menu
    actSaveShow_ = new QAction(QObject::tr("Save show..."), this);
    connect(actSaveShow_, &QAction::triggered, this, [this]() {
        if (!rundownCombo_) return;
        bool ok = false;
        const QString name = QInputDialog::getText(this, QObject::tr("Save"), QObject::tr("Show name:"),
            QLineEdit::Normal, rundownCombo_->currentText(), &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        rundownCombo_->setCurrentText(name);
        onSaveRundown();
    });
    actSavePreset_ = new QAction(QObject::tr("Save preset..."), this);
    connect(actSavePreset_, &QAction::triggered, this, [this]() {
        if (!presetCombo_) return;
        bool ok = false;
        const QString name = QInputDialog::getText(this, QObject::tr("Save"), QObject::tr("Preset name:"),
            QLineEdit::Normal, presetCombo_->currentText(), &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        presetCombo_->setCurrentText(name);
        onSavePreset();
    });
    actAutoLayout_ = new QAction(QObject::tr("Auto layout"), this);
    actAutoLayout_->setCheckable(true);
    actAutoLayout_->setChecked(QSettings("VDO.Ninja", "Studio").value("autoLayout", false).toBool());
    actAutoLayout_->setToolTip(QObject::tr("Pick layout for the guest count: 1 guest = layout 1, 2 = 5, 3-4 = 7, 5+ = 8."));
    connect(actAutoLayout_, &QAction::toggled, this, [](bool c){ QSettings("VDO.Ninja", "Studio").setValue("autoLayout", c); });
    actAddSelected_ = new QAction(QObject::tr("Put selected on air"), this);
    actAddSelected_->setIcon(DockIcons::icon(QStringLiteral("on-air")));
    actAddSelected_->setToolTip(QObject::tr("Put the selected guests on air."));
    actAddSelected_->setShortcut(QKeySequence(QObject::tr("Ctrl+Shift+A")));
    connect(actAddSelected_, &QAction::triggered, this, &DirectorDock::onAddSelected);
    actRemoveSelected_ = new QAction(QObject::tr("Take selected off air"), this);
    actRemoveSelected_->setIcon(DockIcons::icon(QStringLiteral("off-air")));
    actRemoveSelected_->setToolTip(QObject::tr("Take the selected guests off air."));
    actRemoveSelected_->setShortcut(QKeySequence(QObject::tr("Ctrl+Shift+R")));
    connect(actRemoveSelected_, &QAction::triggered, this, &DirectorDock::onRemoveSelected);
    actMuteSelected_ = new QAction(QObject::tr("Mute selected on VDO"), this);
    actMuteSelected_->setIcon(DockIcons::icon(QStringLiteral("mic-off")));
    actMuteSelected_->setToolTip(QObject::tr("Mute the selected guests on VDO.Ninja. This does not mute them in OBS."));
    actMuteSelected_->setShortcut(QKeySequence(QObject::tr("Ctrl+Shift+M")));
    connect(actMuteSelected_, &QAction::triggered, this, &DirectorDock::onMuteSelected);
    actMuteAll_ = new QAction(QObject::tr("Mute all on VDO"), this);
    actMuteAll_->setIcon(DockIcons::icon(QStringLiteral("mic-off")));
    actMuteAll_->setCheckable(true);
    actMuteAll_->setToolTip(QObject::tr("Mute every guest on VDO.Ninja. This does not mute them in OBS. The API has no per-guest volume, only mute."));
    connect(actMuteAll_, &QAction::toggled, this, &DirectorDock::onMuteAll);
    actUndoRemove_ = new QAction(QObject::tr("Undo"), this);
    actUndoRemove_->setIcon(DockIcons::icon(QStringLiteral("undo")));
    actUndoRemove_->setEnabled(false);
    actUndoRemove_->setShortcut(QKeySequence(QObject::tr("Ctrl+Z")));
    actUndoRemove_->setToolTip(QObject::tr("Put the last guest taken off air back on air, or undo a kick (10 seconds)."));
    connect(actUndoRemove_, &QAction::triggered, this, [this]() {
        if (!lastKickedId_.empty()) {
            onUndoKick();
        } else {
            onUndoRemove();
        }
    });
    // Add the hotkey actions to the page so the shortcuts work even before a
    // menu that holds them is built or opened.
    guestPage->addAction(actAddSelected_);
    guestPage->addAction(actRemoveSelected_);
    guestPage->addAction(actMuteSelected_);
    guestPage->addAction(actUndoRemove_);

    // Active speaker: uses the audio of the OBS guest sources.
    actActiveSpeaker_ = new QAction(QObject::tr("Active speaker"), this);
    actActiveSpeaker_->setIcon(DockIcons::icon(QStringLiteral("star")));
    actActiveSpeaker_->setCheckable(true);
    actActiveSpeaker_->setChecked(QSettings("VDO.Ninja", "Studio").value("activeSpeaker", false).toBool());
    actActiveSpeaker_->setToolTip(QObject::tr(
        "Highlight the guest who speaks loudest. Uses the OBS guest sources and the "
        "VDO.Ninja highlight (solo video). Best effort."));

    actGuestAudio_ = new QAction(QObject::tr("Guest audio..."), this);
    actGuestAudio_->setIcon(DockIcons::icon(QStringLiteral("mic")));
    actGuestAudio_->setToolTip(QObject::tr("Set OBS volume, Mute in OBS and Listen per guest."));
    connect(actGuestAudio_, &QAction::triggered, this, &DirectorDock::onOpenGuestAudio);

    // Settings and Room management live in the room bar overflow menu.
    actSettings_ = new QAction(QObject::tr("Settings..."), this);
    actSettings_->setIcon(DockIcons::icon(QStringLiteral("gear")));
    actSettings_->setToolTip(QObject::tr("Change the vdo.ninja server URL. You can also pick it on the login panel."));
    connect(actSettings_, &QAction::triggered, this, &DirectorDock::onOpenSettings);
    actRoomManagement_ = new QAction(QObject::tr("Room management"), this);
    actRoomManagement_->setIcon(DockIcons::icon(QStringLiteral("grid")));
    actRoomManagement_->setCheckable(true);
    actRoomManagement_->setToolTip(QObject::tr("Show or hide the room management page."));
    connect(actRoomManagement_, &QAction::triggered, this, &DirectorDock::onToggleRoomManagement);

    // Per-guest local ISO recording: one .mkv file per guest.
    recorder_ = std::make_unique<GuestRecorder>();
    // ISO stops return at once; this timer finalizes files that OBS has stopped.
    isoTimer_ = new QTimer(this);
    isoTimer_->setInterval(100);
    connect(isoTimer_, &QTimer::timeout, this, [this]() {
        if (recorder_) recorder_->poll();
    });
    isoTimer_->start();

    // Feedback guard for Return Feed: watches the OBS program mix for howling.
    feedbackDetector_ = std::make_unique<FeedbackDetector>();
    feedbackTimer_ = new QTimer(this);
    feedbackTimer_->setInterval(100);
    connect(feedbackTimer_, &QTimer::timeout, this, &DirectorDock::onFeedbackTick);
    auto* isoButton = new QToolButton(guestPage);
    isoButton->setText(QObject::tr("ISO"));
    isoButton->setPopupMode(QToolButton::InstantPopup);
    isoButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    isoButton->setToolTip(QObject::tr(
        "Record each guest to its own local .mkv file, using that guest's OBS source "
        "video and audio. Files go to the OBS recording folder."));
    auto* isoMenu = new QMenu(isoButton);
    connect(isoMenu, &QMenu::aboutToShow, this, [this, isoMenu]() {
        isoMenu->clear();
        if (!recorder_) return;
        const int active = recorder_->activeCount();
        QAction* stopAll = isoMenu->addAction(active > 0
            ? QObject::tr("Stop all ISO recordings (%1)").arg(active)
            : QObject::tr("Stop all ISO recordings"));
        stopAll->setEnabled(active > 0);
        connect(stopAll, &QAction::triggered, this, &DirectorDock::stopAllIso);
        isoMenu->addSeparator();
        if (!roomStateManager_) return;
        std::vector<std::pair<std::string, std::string>> list;
        for (const auto& pair : roomStateManager_->getAllGuests()) {
            list.emplace_back(pair.first, pair.second.label.empty() ? pair.first : pair.second.label);
        }
        std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) {
            return a.second < b.second;
        });
        if (list.empty()) {
            QAction* none = isoMenu->addAction(QObject::tr("No guests in the room"));
            none->setEnabled(false);
            return;
        }
        for (const auto& entry : list) {
            const bool recording = recorder_->isRecording(entry.first);
            QAction* action = isoMenu->addAction(
                recording ? QObject::tr("Stop ISO: %1").arg(QString::fromStdString(entry.second))
                          : QObject::tr("Record ISO: %1").arg(QString::fromStdString(entry.second)));
            action->setCheckable(true);
            action->setChecked(recording);
            connect(action, &QAction::triggered, this, [this, id = entry.first]() {
                toggleIsoForGuest(id);
            });
        }
    });
    isoMenu->setTitle(QObject::tr("ISO recording"));
    isoMenu->setIcon(DockIcons::icon(QStringLiteral("record")));
    isoButton->setMenu(isoMenu);
    isoButton->setVisible(false); // its menu is a submenu of the overflow menu

    actPreflight_ = new QAction(QObject::tr("Preflight check"), this);
    actPreflight_->setIcon(DockIcons::icon(QStringLiteral("check-circle")));
    actPreflight_->setToolTip(QObject::tr("Check guests, room, Return Feed and OBS before you go live."));
    connect(actPreflight_, &QAction::triggered, this, [this]() {
        const QStringList issues = collectPreflightIssues();
        if (issues.isEmpty()) {
            QMessageBox::information(this, tr("Preflight check"), tr("All checks passed."));
        } else {
            QMessageBox::warning(this, tr("Preflight check"), issues.join(QStringLiteral("\n")));
        }
    });

    // Chat: send, quick messages, and incoming chat from the Director iframe.
    chatEdit_ = new QLineEdit(guestPage);
    chatEdit_->setPlaceholderText(QObject::tr("Message to send..."));
    chatEdit_->setToolTip(QObject::tr("Send a chat message. Incoming chat shows below when the iframe bridge is active."));
    showRow->addWidget(chatEdit_);
    chatToGuestCheck_ = new QCheckBox(QObject::tr("To selected guest"), guestPage);
    chatToGuestCheck_->setToolTip(QObject::tr("Send as a director chat overlay to the first selected guest. Off sends to everyone."));
    chatToGuestCheck_->setVisible(false); // in the Quick menu
    auto* chatSendButton = new QPushButton(QObject::tr("Send"), guestPage);
    chatSendButton->setIcon(DockIcons::icon(QStringLiteral("send")));
    chatSendButton->setToolTip(QObject::tr("Send the chat message."));
    showRow->addWidget(chatSendButton);
    connect(chatSendButton, &QPushButton::clicked, this, &DirectorDock::onSendChat);
    connect(chatEdit_, &QLineEdit::returnPressed, this, &DirectorDock::onSendChat);

    auto* quickButton = new QToolButton(guestPage);
    quickButton->setText(QObject::tr("Quick"));
    quickButton->setPopupMode(QToolButton::InstantPopup);
    quickButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    quickButton->setToolTip(QObject::tr("Send a ready-made chat message in one click. Uses To selected guest when it is on."));
    auto* quickMenu = new QMenu(quickButton);
    {
        QAction* toGuest = quickMenu->addAction(QObject::tr("To selected guest"));
        toGuest->setCheckable(true);
        toGuest->setChecked(chatToGuestCheck_->isChecked());
        connect(toGuest, &QAction::toggled, chatToGuestCheck_, &QCheckBox::setChecked);
        quickMenu->addSeparator();
    }
    const QStringList quickMessages = {
        QObject::tr("You are live"),
        QObject::tr("Please mute"),
        QObject::tr("30 seconds"),
        QObject::tr("Wrap up"),
    };
    for (const QString& message : quickMessages) {
        QAction* action = quickMenu->addAction(message);
        connect(action, &QAction::triggered, this, [this, message]() {
            sendChatText(message, true);
        });
    }
    quickButton->setMenu(quickMenu);
    showRow->addWidget(quickButton);

    // Compact menus keep the two rows short. The secondary widgets stay
    // alive (hidden), so their settings and state readers still work.
    auto makeMenuButton = [guestPage](const QString& text, const QString& tip) {
        auto* btn = new QToolButton(guestPage);
        btn->setText(text);
        btn->setPopupMode(QToolButton::InstantPopup);
        btn->setToolButtonStyle(Qt::ToolButtonTextOnly);
        btn->setToolTip(tip);
        return btn;
    };

    // Guests: actions on the selected guests, add/remove all, mute all, active speaker.
    auto* guestsButton = makeMenuButton(QObject::tr("Guests"), QObject::tr("Put guests on air, take them off air, or mute them."));
    auto* guestsMenu = new QMenu(guestsButton);
    guestsMenu->addAction(actAddSelected_);
    guestsMenu->addAction(actRemoveSelected_);
    guestsMenu->addAction(actMuteSelected_);
    guestsMenu->addSeparator();
    guestsMenu->addAction(actAddAll_);
    guestsMenu->addAction(actRemoveAll_);
    guestsMenu->addSeparator();
    guestsMenu->addAction(actMuteAll_);
    guestsMenu->addAction(actActiveSpeaker_);
    guestsButton->setMenu(guestsMenu);
    viewRow->addWidget(guestsButton);

    // Show: shows and presets, auto layout, undo.
    auto* showButton = makeMenuButton(QObject::tr("Show"), QObject::tr("Save or load a show or preset, auto layout, undo."));
    auto* showMenu = new QMenu(showButton);
    connect(showMenu, &QMenu::aboutToShow, this,
            [this, showMenu]() {
        showMenu->clear();
        auto load = [this, showMenu](const QString& title, QComboBox* combo, const QString& group) {
            QMenu* sub = showMenu->addMenu(title);
            if (!combo) return;
            refreshShowCombos();
            if (combo->count() == 0) {
                QAction* none = sub->addAction(QObject::tr("No saved items"));
                none->setEnabled(false);
                return;
            }
            for (int i = 0; i < combo->count(); ++i) {
                const QString name = combo->itemText(i);
                QAction* action = sub->addAction(name);
                connect(action, &QAction::triggered, this, [this, combo, group, name]() {
                    combo->setCurrentText(name);
                    if (group == QStringLiteral("rundowns")) onLoadRundown();
                    else onLoadPreset();
                });
            }
        };
        showMenu->addAction(actSaveShow_);
        load(QObject::tr("Load show"), rundownCombo_, QStringLiteral("rundowns"));
        showMenu->addSeparator();
        showMenu->addAction(actSavePreset_);
        load(QObject::tr("Load preset"), presetCombo_, QStringLiteral("presets"));
        showMenu->addSeparator();
        showMenu->addAction(actAutoLayout_);
        showMenu->addAction(actUndoRemove_);
    });
    showButton->setMenu(showMenu);
    viewRow->addWidget(showButton);

    // Room bar overflow menu: low-frequency controls in one place.
    overflowMenu_ = new QMenu(overflowButton_ ? static_cast<QWidget*>(overflowButton_) : static_cast<QWidget*>(guestPage));
    connect(overflowMenu_, &QMenu::aboutToShow, this,
            [this, isoButton]() {
        overflowMenu_->clear();
        overflowMenu_->addAction(actSettings_);
        overflowMenu_->addAction(actRoomManagement_);
        if (isoButton && isoButton->menu()) overflowMenu_->addMenu(isoButton->menu());
        overflowMenu_->addAction(actPreflight_);
        overflowMenu_->addSeparator();
        overflowMenu_->addAction(actDetailsTable_);
        overflowMenu_->addAction(actHidePage_);
        overflowMenu_->addSeparator();
        overflowMenu_->addAction(actGuestAudio_);
    });
    if (overflowButton_) overflowButton_->setMenu(overflowMenu_);

    bannerLabel_ = new QLabel(guestPage);
    bannerLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    showRow->addWidget(bannerLabel_, 1);
    guestPageLayout->addLayout(showRow);

    // One banner/toast area for undo, reconnect and Poor connection notices.
    bannerTimer_ = new QTimer(this);
    bannerTimer_->setSingleShot(true);
    connect(bannerTimer_, &QTimer::timeout, this, [this]() {
        bannerText_.clear();
        refreshBanner();
    });

    chatLog_ = new QPlainTextEdit(guestPage);
    chatLog_->setReadOnly(true);
    chatLog_->setMaximumHeight(64);
    chatLog_->setPlaceholderText(QObject::tr("Incoming chat and hand raises show here"));
    guestPageLayout->addWidget(chatLog_);

    connect(actActiveSpeaker_, &QAction::toggled, this, [this](bool checked) {
        QSettings("VDO.Ninja", "Studio").setValue("activeSpeaker", checked);
        if (checked) {
            if (speakerTimer_) speakerTimer_->start();
        } else {
            if (!highlightedSpeaker_.empty() && vdoBridge_ && roomStateManager_) {
                auto g = roomStateManager_->getGuest(highlightedSpeaker_);
                if (g && g->isFeatured) vdoBridge_->sendSoloVideoCommand(highlightedSpeaker_);
            }
            highlightedSpeaker_.clear();
            clearSpeakerMeters();
            if (speakerTimer_) speakerTimer_->stop();
        }
    });
    connect(talkbackButton_, &QPushButton::pressed, this, [this]() {
        if (!vdoBridge_ || !vdoBridge_->isDirectorActive()) return;
        talkbackActive_ = true;
        talkbackWasOn_ = returnFeedCheck_ && returnFeedCheck_->isChecked();
        vdoBridge_->setReturnFeedEnabled(true);
        updateFeedbackDetector();
        showBanner(QObject::tr("Talkback on: program audio to all guests"));
    });
    connect(talkbackButton_, &QPushButton::released, this, [this]() {
        if (!talkbackActive_) return;
        talkbackActive_ = false;
        if (vdoBridge_ && vdoBridge_->isDirectorActive()) vdoBridge_->setReturnFeedEnabled(talkbackWasOn_);
        updateFeedbackDetector();
        showBanner(QObject::tr("Talkback off"));
    });
    // Hotkeys live on the QActions themselves (Ctrl+Shift+A/R/M, Ctrl+Z), so
    // the menus show them next to the action text.
    undoTimer_ = new QTimer(this);
    undoTimer_->setSingleShot(true);
    connect(undoTimer_, &QTimer::timeout, this, [this]() {
        lastRemovedId_.clear();
        if (actUndoRemove_) actUndoRemove_->setEnabled(false);
    });
    kickUndoTimer_ = new QTimer(this);
    kickUndoTimer_->setSingleShot(true);
    connect(kickUndoTimer_, &QTimer::timeout, this, [this]() {
        lastKickedId_.clear();
        if (actUndoRemove_) actUndoRemove_->setEnabled(false);
    });
    refreshShowCombos();

    // Active speaker meter tick (300 ms). Runs only while the room is active.
    speakerTimer_ = new QTimer(this);
    speakerTimer_->setInterval(300);
    connect(speakerTimer_, &QTimer::timeout, this, &DirectorDock::onSpeakerTick);
    if (actActiveSpeaker_ && actActiveSpeaker_->isChecked()) {
        speakerTimer_->start();
    }
    updateSelectionActions();

    guestCountLabel_ = new QLabel(QObject::tr("No guests yet"), guestPage);
    viewRow->addWidget(guestCountLabel_);
    viewRow->addStretch();
    guestPageLayout->addLayout(viewRow);

    wall_ = new GuestWall(guestPage);
    wall_->setUrlFactory([this](const std::string& streamId, const std::string& label) {
        if (!roomStateManager_ || !vdoBridge_ || !vdoBridge_->isDirectorActive()) {
            return std::string();
        }
        const std::string room = roomStateManager_->getRoomName();
        if (room.empty()) {
            return std::string();
        }
        QSettings settings("VDO.Ninja", "Studio");
        const QString serverUrl = settings.value("serverUrl", "https://vdo.ninja").toString();
        // Low bitrate, no audio: this is a preview, and every tile is one more
        // viewer for the guest to send to.
        return vdoUrl::buildSoloViewUrl(serverUrl.toStdString(), streamId, label, room,
                                        roomStateManager_->getPassword(), 600, "h264", false);
    });
    connect(wall_, &GuestWall::countChanged, this, [this](int count) {
        guestCountLabel_->setText(count == 0 ? QObject::tr("No guests yet")
                                             : QObject::tr("%1 guest(s)").arg(count));
    });
    connect(wall_, &GuestWall::selectionChanged, this, [this](const std::vector<std::string>& ids) {
        applySelection(ids);
    });
    connect(wall_, &GuestWall::muteRequested, this, [this](const std::string& id, bool mute) {
        if (vdoBridge_) vdoBridge_->sendMicCommand(id, mute ? "true" : "false");
    });
    connect(wall_, &GuestWall::blindRequested, this, [this](const std::string& id, bool blind) {
        if (vdoBridge_) vdoBridge_->sendCameraCommand(id, blind);
    });
    connect(wall_, &GuestWall::onAirRequested, this, [this](const std::string& id, bool inOutput) {
        if (vdoBridge_ && sceneSelectorSpin) {
            vdoBridge_->sendSceneMembershipCommand(id, sceneSelectorSpin->value(), inOutput);
        }
        setGuestOnAir(id, inOutput);
        if (!inOutput) {  // Offer undo for 10 seconds.
            lastRemovedId_ = id;
            lastKickedId_.clear();
            if (roomStateManager_) { auto g = roomStateManager_->getGuest(id); lastRemovedLabel_ = g ? g->label : id; }
            if (actUndoRemove_) actUndoRemove_->setEnabled(true);
            if (undoTimer_) undoTimer_->start(10000);
            showBanner(QObject::tr("%1 is off air").arg(QString::fromStdString(lastRemovedLabel_)));
        }
    });
    connect(wall_, &GuestWall::kickRequested, this, [this](const std::string& id) {
        // Take the guest out of the output first, then kick.
        // Set up undo-for-kick: re-add the guest to output for 10 seconds.
        if (vdoBridge_ && sceneSelectorSpin && onAirIds_.count(id)) {
            vdoBridge_->sendSceneMembershipCommand(id, sceneSelectorSpin->value(), false);
        }
        setGuestOnAir(id, false);
        if (vdoBridge_) vdoBridge_->sendHangupCommand(id);
        // Capture undo state for 10 seconds.
        lastKickedId_ = id;
        lastRemovedId_.clear();
        if (roomStateManager_) { auto g = roomStateManager_->getGuest(id); lastKickedLabel_ = g ? g->label : id; }
        if (kickUndoTimer_) {
            kickUndoTimer_->start(10000);
            if (actUndoRemove_) actUndoRemove_->setEnabled(true);
        }
        showBanner(QObject::tr("Kicked %1 from the room").arg(QString::fromStdString(lastKickedLabel_)));
    });
    connect(wall_, &GuestWall::slotChangeRequested, this, [this](const std::string& id, int slot) {
        if (vdoBridge_) vdoBridge_->sendSetSlotCommand(id, slot);
    });
    connect(wall_, &GuestWall::swapSlotsRequested, this,
            [this](const std::string& idA, int slotA, const std::string& idB, int slotB) {
                if (!vdoBridge_ || (slotA == 0 && slotB == 0)) {
                    return;
                }
                // VDO.Ninja swaps a slot when the target slot is taken, so one
                // command is enough. With an unset target, move that guest to
                // the other guest's slot instead.
                if (slotB == 0) {
                    vdoBridge_->sendSetSlotCommand(idB, slotA);
                } else {
                    vdoBridge_->sendSetSlotCommand(idA, slotB);
                }
            });
    connect(wall_, &GuestWall::highlightRequested, this, [this](const std::string& id) {
        if (vdoBridge_) vdoBridge_->sendSoloVideoCommand(id);
    });
    connect(wall_, &GuestWall::soloLinkRequested, this,
            [this](const std::string& id, const std::string& label) {
                if (!roomStateManager_ || !vdoBridge_ || !vdoBridge_->isDirectorActive()) {
                    return;
                }
                const std::string room = roomStateManager_->getRoomName();
                if (room.empty()) {
                    return;
                }
                QSettings settings("VDO.Ninja", "Studio");
                const QString serverUrl = settings.value("serverUrl", "https://vdo.ninja").toString();
                const std::string url = vdoUrl::buildSoloViewUrl(
                    serverUrl.toStdString(), id, label, room,
                    roomStateManager_->getPassword(), 4000, "h264", true);
                QApplication::clipboard()->setText(QString::fromStdString(url));
                QToolTip::showText(QCursor::pos(), QObject::tr("Solo link copied"));
            });
    connect(wall_, &GuestWall::hideRequested, this, [this](const std::string& id, bool hide) {
        if (vdoBridge_) vdoBridge_->sendHideCommand(id, hide);
    });
    connect(wall_, &GuestWall::renameRequested, this,
            [this](const std::string& id, const std::string& label) {
                if (vdoBridge_) vdoBridge_->sendRenameCommand(id, label);
                // Show the new name at once; the poll confirms it.
                if (roomStateManager_) roomStateManager_->onGuestLabelChanged(id, label);
            });

    // Layout picker: a Layout button in the view row opens a popover with a
    // 3 x 3 grid of layout previews (Auto plus layouts 1-8).
    layoutButton_ = new QToolButton(guestPage);
    layoutButton_->setText(QObject::tr("Layout: Auto"));
    layoutButton_->setIcon(DockIcons::icon(QStringLiteral("grid")));
    layoutButton_->setIconSize(QSize(16, 16));
    layoutButton_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    layoutButton_->setPopupMode(QToolButton::InstantPopup);
    layoutButton_->setToolTip(QObject::tr("Pick the output layout (Auto, or layout 1-8). The vdo.layout source shows it."));

    auto* layoutMenu = new QMenu(layoutButton_);
    layoutBar_ = new QWidget(layoutMenu);
    auto* layoutGrid = new QGridLayout(layoutBar_);
    layoutGrid->setContentsMargins(6, 6, 6, 6);
    layoutGrid->setHorizontalSpacing(6);
    layoutGrid->setVerticalSpacing(6);
    layoutGroup_ = new QButtonGroup(this);
    layoutGroup_->setExclusive(true);
    auto addLayoutButton = [this, layoutGrid](int index, const QString& tip) {
        auto* button = new QToolButton(layoutBar_);
        button->setCheckable(true);
        button->setToolTip(tip);
        button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        button->setText(index == 0 ? QObject::tr("Auto") : QString::number(index));
        button->setIconSize(QSize(64, 36));
        button->setFixedSize(76, 58);
        QPixmap pixmap(64, 36);
        pixmap.fill(Qt::black);
        {
            QPainter painter(&pixmap);
            if (index == 0) {
                painter.setPen(Qt::white);
                painter.drawText(pixmap.rect(), Qt::AlignCenter, QObject::tr("Auto"));
            } else {
                const auto& layouts = vdoUrl::defaultLayouts();
                if (index - 1 < static_cast<int>(layouts.size())) {
                    for (const auto& e : layouts[static_cast<size_t>(index - 1)]) {
                        painter.fillRect(QRectF(e.x * 0.64, e.y * 0.36, e.w * 0.64, e.h * 0.36),
                                         layoutSlotColor(e.slot));
                    }
                }
            }
        }
        button->setIcon(QIcon(pixmap));
        layoutGroup_->addButton(button, index);
        layoutGrid->addWidget(button, index / 3, index % 3);
        return button;
    };
    addLayoutButton(0, QObject::tr("Automatic layout (clear layout)"))->setChecked(true);
    for (int i = 1; i <= 4; ++i) {
        addLayoutButton(i, QObject::tr("Layout %1: single guest in slot %1").arg(i));
    }
    addLayoutButton(5, QObject::tr("Layout 5: two guests side by side"));
    addLayoutButton(6, QObject::tr("Layout 6: picture in picture"));
    addLayoutButton(7, QObject::tr("Layout 7: 2 x 2 grid"));
    addLayoutButton(8, QObject::tr("Layout 8: one big guest, three small"));
    auto* layoutAction = new QWidgetAction(layoutMenu);
    layoutAction->setDefaultWidget(layoutBar_);
    layoutMenu->addAction(layoutAction);
    layoutButton_->setMenu(layoutMenu);
    layoutBar_->setEnabled(false);
    layoutButton_->setEnabled(false);
    // Put the Layout button in the view row, before the stretch.
    viewRow->insertWidget(viewRow->count() - 1, layoutButton_);
    connect(layoutGroup_, &QButtonGroup::idClicked, this, [this, layoutMenu](int index) {
        if (vdoBridge_ && vdoBridge_->isDirectorActive()) {
            vdoBridge_->sendLayoutCommand(index);
        }
        layoutMenu->close();
    });
    // Keep the button text in step with the checked preview.
    connect(layoutGroup_, &QButtonGroup::buttonToggled, this, [this](QAbstractButton* button, bool checked) {
        if (!checked || !button || !layoutButton_) return;
        layoutButton_->setText(QObject::tr("Layout: %1").arg(button->text()));
    });

    preview_ = new DirectorPreview(guestPage);

    viewStack_ = new QStackedWidget(guestPage);
    viewStack_->addWidget(wall_);
    viewStack_->addWidget(preview_);
    viewStack_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    guestPageLayout->addWidget(viewStack_, 4);

    guestTable->setVisible(false);
    guestPageLayout->addWidget(guestTable, 1);

    connect(viewCombo_, &QComboBox::currentIndexChanged, this, [this](int index) {
        viewStack_->setCurrentIndex(index);
        updatePreview();
    });
    connect(showVideoCheck_, &QCheckBox::toggled, this, [this](bool checked) {
        QSettings("VDO.Ninja", "Studio").setValue("showVideo", checked);
        updatePreview();
    });

    bottomStack->addWidget(guestPage);
    guestPageWidget_ = guestPage;
}

void DirectorDock::setupLoginPanel(QVBoxLayout* mainLayout) {
    // --- Login Panel (shown when not connected) ---
    loginPanel = new QWidget(this);
    auto* loginLayout = new QVBoxLayout(loginPanel);
    loginLayout->addStretch();

    auto* titleLabel = new QLabel(QObject::tr("VDO.Ninja Director"), loginPanel);
    titleLabel->setAlignment(Qt::AlignCenter);
    QFont titleFont = titleLabel->font();
    titleFont.setPointSize(16);
    titleFont.setBold(true);
    titleLabel->setFont(titleFont);
    loginLayout->addWidget(titleLabel);

    auto* subtitleLabel = new QLabel(QObject::tr("Connect to a vdo.ninja instance to start directing"), loginPanel);
    subtitleLabel->setAlignment(Qt::AlignCenter);
    loginLayout->addWidget(subtitleLabel);

    loginLayout->addSpacing(20);

    // Server selector
    auto* serverLayout = new QHBoxLayout();
    auto* serverLabel = new QLabel(QObject::tr("Server:"), loginPanel);
    serverLayout->addWidget(serverLabel);

    serverComboBox = new QComboBox(loginPanel);
    serverComboBox->addItem(QObject::tr("vdo.ninja (default)"), "https://vdo.ninja");
    serverComboBox->addItem(QObject::tr("Self-hosted..."), "custom");
    serverLayout->addWidget(serverComboBox);
    loginLayout->addLayout(serverLayout);

    // Custom URL input (hidden by default)
    customUrlEdit = new QLineEdit(loginPanel);
    customUrlEdit->setPlaceholderText(QObject::tr("https://your-server.com"));
    customUrlEdit->setVisible(false);
    loginLayout->addWidget(customUrlEdit);

    connect(serverComboBox, &QComboBox::currentIndexChanged, [this](int index) {
        QString data = serverComboBox->itemData(index).toString();
        customUrlEdit->setVisible(data == "custom");
    });

    loginLayout->addSpacing(20);

    // Connect button
    connectButton = new QPushButton(QObject::tr("Connect to vdo.ninja"), loginPanel);
    connectButton->setMinimumHeight(40);
    QFont btnFont = connectButton->font();
    btnFont.setPointSize(12);
    btnFont.setBold(true);
    connectButton->setFont(btnFont);
    connect(connectButton, &QPushButton::clicked, this, &DirectorDock::onConnect);
    loginLayout->addWidget(connectButton);

    loginLayout->addStretch();
    mainLayout->addWidget(loginPanel);
}

DirectorDock::~DirectorDock() {
    // The room state can live longer than the dock during unload. Drop the
    // callbacks that capture this before any of them can fire.
    if (roomStateManager_) {
        roomStateManager_->onGuestJoinedCallback = nullptr;
        roomStateManager_->onGuestLeftCallback = nullptr;
        roomStateManager_->onGuestStateChangedCallback = nullptr;
    }
    if (isoTimer_) isoTimer_->stop();
    if (feedbackTimer_) feedbackTimer_->stop();
    if (feedbackDetector_) feedbackDetector_->stop();
    if (recorder_) recorder_->shutdown();
    clearSpeakerMeters();
}

void DirectorDock::setupRoomBar() {
    // The room bar has four named zones (Room, Output, Share, Feed) and one
    // trailing overflow button. Widgets are parented to roomBar_; the zone
    // frames hold only the layouts.
    roomBar_ = new QWidget(this);
    auto* barLayout = new QHBoxLayout(roomBar_);
    barLayout->setContentsMargins(0, 0, 0, 0);
    barLayout->setSpacing(10);

    auto makeZone = [this, barLayout](const QString& title) {
        auto* zone = new QFrame(roomBar_);
        zone->setObjectName(QStringLiteral("roomBarZone"));
        zone->setStyleSheet(QStringLiteral(
            "QFrame#roomBarZone { border: 1px solid #3a3a3a; border-radius: 4px; }"));
        auto* zoneLayout = new QVBoxLayout(zone);
        zoneLayout->setContentsMargins(6, 2, 6, 4);
        zoneLayout->setSpacing(2);
        auto* cap = new QLabel(title, zone);
        cap->setStyleSheet(QStringLiteral("color: #9a9a9a; font-size: 10px; font-weight: bold;"));
        zoneLayout->addWidget(cap);
        auto* row = new QHBoxLayout();
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(4);
        zoneLayout->addLayout(row);
        barLayout->addWidget(zone);
        return row;
    };

    QSettings settings("VDO.Ninja", "Studio");

    // --- Room zone: name, password, primary Start/Stop button ---
    auto* roomRow = makeZone(QObject::tr("Room"));

    roomNameEdit = new QLineEdit(roomBar_);
    roomNameEdit->setPlaceholderText(QObject::tr("Room name"));
    roomNameEdit->setMinimumWidth(120);
    roomRow->addWidget(roomNameEdit);

    auto* passwordToggle = new QCheckBox(QObject::tr("Password"), roomBar_);
    passwordToggle->setToolTip(QObject::tr("Protect the room with a password."));
    connect(passwordToggle, &QCheckBox::toggled, this, [this](bool checked) {
        roomPasswordEdit->setVisible(checked);
    });
    roomRow->addWidget(passwordToggle);

    roomPasswordEdit = new QLineEdit(roomBar_);
    roomPasswordEdit->setPlaceholderText(QObject::tr("Password (if protected)"));
    roomPasswordEdit->setEchoMode(QLineEdit::Password);
    roomPasswordEdit->setVisible(false);
    roomRow->addWidget(roomPasswordEdit);

    // One primary button: Start Room when stopped, Stop Room when running.
    startButton = new QPushButton(QObject::tr("Start Room"), roomBar_);
    startButton->setStyleSheet(QString::fromLatin1(kPrimaryButtonStyle));
    startButton->setToolTip(QObject::tr("Start the room."));
    connect(startButton, &QPushButton::clicked, this, [this]() {
        if (roomRunning_) {
            if (QMessageBox::question(this, QObject::tr("Stop room"),
                    QObject::tr("Stop the room and disconnect all guests?"),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes) {
                onDisconnect();
            }
        } else {
            onStartRoom();
        }
    });
    roomRow->addWidget(startButton);

    // --- Output zone: scene, bitrate, auto-add ---
    auto* outputRow = makeZone(QObject::tr("Output"));

    auto* sceneIcon = new QLabel(roomBar_);
    sceneIcon->setPixmap(DockIcons::pixmap(QStringLiteral("layers"), 16));
    sceneIcon->setToolTip(QObject::tr("Output scene"));
    outputRow->addWidget(sceneIcon);

    auto* sceneLabel = new QLabel(QObject::tr("Scene"), roomBar_);
    sceneLabel->setToolTip(QObject::tr("Output scene"));
    outputRow->addWidget(sceneLabel);

    sceneSelectorSpin = new QSpinBox(roomBar_);
    sceneSelectorSpin->setObjectName("sceneSelectorSpin");
    sceneSelectorSpin->setRange(1, 8);
    sceneSelectorSpin->setValue(1);
    sceneSelectorSpin->setToolTip(QObject::tr("VDO.Ninja scene (1-8) that is the output. Guests you put on air go into this scene. The vdo.output source shows the same scene."));
    connect(sceneSelectorSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, &DirectorDock::onSceneSelectorChanged);
    outputRow->addWidget(sceneSelectorSpin);

    setupBitrateBar();
    if (bitrateBar) {
        outputRow->addWidget(bitrateBar);
    }

    autoAddToOutputCheck_ = new QCheckBox(QObject::tr("Auto-add new guests"), roomBar_);
    autoAddToOutputCheck_->setToolTip(QObject::tr("When a guest joins the room, put them on air automatically."));
    autoAddToOutputCheck_->setObjectName("autoAddToOutputCheck");
    autoAddToOutputCheck_->setChecked(settings.value("autoAddToOutput", false).toBool());
    connect(autoAddToOutputCheck_, &QCheckBox::toggled, this, [](bool checked) {
        QSettings("VDO.Ninja", "Studio").setValue("autoAddToOutput", checked);
    });
    outputRow->addWidget(autoAddToOutputCheck_);

    // --- Share zone: Invite menu button ---
    auto* shareRow = makeZone(QObject::tr("Share"));

    // The main button copies a guest invite. The arrow opens the other link types.
    copyInviteButton = new QToolButton(roomBar_);
    copyInviteButton->setText(QObject::tr("Invite"));
    copyInviteButton->setIcon(DockIcons::icon(QStringLiteral("user-plus")));
    copyInviteButton->setIconSize(QSize(16, 16));
    copyInviteButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    copyInviteButton->setPopupMode(QToolButton::MenuButtonPopup);
    copyInviteButton->setToolTip(QObject::tr("Copy a guest invite link for this room."));
    connect(copyInviteButton, &QToolButton::clicked, this, &DirectorDock::onCopyInvite);

    auto* inviteMenu = new QMenu(copyInviteButton);
    QAction* guestAction = inviteMenu->addAction(QObject::tr("Guest invite"));
    guestAction->setIcon(DockIcons::icon(QStringLiteral("user-plus")));
    connect(guestAction, &QAction::triggered, this, &DirectorDock::onCopyInvite);
    QAction* namedGuestAction = inviteMenu->addAction(QObject::tr("Guest invite with a name..."));
    namedGuestAction->setIcon(DockIcons::icon(QStringLiteral("pencil")));
    connect(namedGuestAction, &QAction::triggered, this, &DirectorDock::onCopyInviteWithName);
    QAction* idGuestAction = inviteMenu->addAction(QObject::tr("Guest invite with a stream ID..."));
    idGuestAction->setIcon(DockIcons::icon(QStringLiteral("hash")));
    connect(idGuestAction, &QAction::triggered, this, &DirectorDock::onCopyInviteWithId);
    inviteMenu->addSeparator();
    QAction* coDirectorAction = inviteMenu->addAction(QObject::tr("Co-director link"));
    coDirectorAction->setIcon(DockIcons::icon(QStringLiteral("link")));
    connect(coDirectorAction, &QAction::triggered, this, &DirectorDock::onCopyCoDirectorLink);
    copyInviteButton->setMenu(inviteMenu);

    shareRow->addWidget(copyInviteButton);

    // --- Feed zone: Return feed toggle and Talkback ---
    auto* feedRow = makeZone(QObject::tr("Feed"));

    returnFeedCheck_ = new QCheckBox(QObject::tr("Return feed"), roomBar_);
    returnFeedCheck_->setToolTip(QObject::tr("When enabled, sends OBS program audio to all guests. Use headphones to prevent feedback."));
    returnFeedCheck_->setObjectName("returnFeedCheck");
    returnFeedCheck_->setChecked(settings.value("returnFeedEnabled", false).toBool());
    returnFeedCheck_->setStyleSheet(QStringLiteral(
        "QCheckBox { font-weight: bold; padding: 3px 8px; border: 1px solid #555; border-radius: 3px; }"
        "QCheckBox:checked { background-color: #1f6f3f; border-color: #2ea043; }"));
    connect(returnFeedCheck_, &QCheckBox::toggled, this, [this](bool checked) {
        if (vdoBridge_) vdoBridge_->setReturnFeedEnabled(checked);
        QSettings("VDO.Ninja", "Studio").setValue("returnFeedEnabled", checked);
        updateFeedbackDetector();
    });
    auto* returnFeedIcon = new QLabel(roomBar_);
    returnFeedIcon->setPixmap(DockIcons::pixmap(QStringLiteral("headphones"), 16));
    returnFeedIcon->setToolTip(QObject::tr("Send OBS program audio to all guests"));
    feedRow->addWidget(returnFeedIcon);
    feedRow->addWidget(returnFeedCheck_);

    talkbackButton_ = new QPushButton(QObject::tr("Talkback"), roomBar_);
    talkbackButton_->setIcon(DockIcons::icon(QStringLiteral("talkback")));
    talkbackButton_->setToolTip(QObject::tr("Hold to send program audio to all guests. Release restores the prior Return feed state. The API has no per-guest talkback."));
    feedRow->addWidget(talkbackButton_);

    // --- Trailing overflow button; the menu is filled in setupGuestPage ---
    barLayout->addStretch();

    overflowButton_ = new QToolButton(roomBar_);
    overflowButton_->setIcon(DockIcons::icon(QStringLiteral("ellipsis")));
    overflowButton_->setIconSize(QSize(16, 16));
    overflowButton_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    overflowButton_->setPopupMode(QToolButton::InstantPopup);
    overflowButton_->setToolTip(QObject::tr("More options"));
    overflowButton_->setAccessibleName(QObject::tr("More options"));
    barLayout->addWidget(overflowButton_);
}

void DirectorDock::setupBitrateBar() {
    bitrateBar = new QWidget(this);
    auto* layout = new QHBoxLayout(bitrateBar);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);

    auto* gaugeIcon = new QLabel(bitrateBar);
    gaugeIcon->setPixmap(DockIcons::pixmap(QStringLiteral("gauge"), 16));
    gaugeIcon->setToolTip(QObject::tr("Room video bitrate"));
    layout->addWidget(gaugeIcon);

    auto* label = new QLabel(QObject::tr("Bitrate"), bitrateBar);
    label->setToolTip(QObject::tr("Limit for the video bitrate of every incoming guest stream. VDO.Ninja applies this to the whole room, not to one guest."));
    layout->addWidget(label);

    roomBitrateSpin = new QSpinBox(bitrateBar);
    roomBitrateSpin->setRange(0, 20000);
    roomBitrateSpin->setSingleStep(250);
    roomBitrateSpin->setSuffix(QObject::tr(" kbps"));
    roomBitrateSpin->setSpecialValueText(QObject::tr("No limit"));
    roomBitrateSpin->setValue(0);
    roomBitrateSpin->setToolTip(QObject::tr(
        "Limit for the video bitrate of every incoming guest stream. "
        "VDO.Ninja applies this to the whole room, not to one guest."));
    layout->addWidget(roomBitrateSpin);

    bitrateApplyButton = new QPushButton(QObject::tr("Apply"), bitrateBar);
    bitrateApplyButton->setToolTip(QObject::tr("Send the bitrate limit to the room."));
    connect(bitrateApplyButton, &QPushButton::clicked, this, &DirectorDock::onApplyRoomBitrate);
    layout->addWidget(bitrateApplyButton);

    // The command needs a running room.
    bitrateBar->setEnabled(false);
}

void DirectorDock::onApplyRoomBitrate() {
    if (!vdoBridge_ || !roomBitrateSpin) {
        return;
    }
    // A value of 0 removes the limit (the API reads true as a reset).
    vdoBridge_->sendBitrateCommand("*", roomBitrateSpin->value());
}

void DirectorDock::setupGuestTable() {
    // Read-only details table. It has no action widgets: actions live on the
    // tile overlay and in the Guests menu, and this table shares their selection.
    guestTable = new QTableWidget(0, 6, this);
    guestTable->setHorizontalHeaderLabels({
        QObject::tr("Name"),
        QObject::tr("Tally"),
        QObject::tr("Slot"),
        QObject::tr("Bitrate"),
        QObject::tr("Resolution"),
        QObject::tr("Health")
    });
    guestTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    guestTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    guestTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    connect(guestTable, &QTableWidget::itemSelectionChanged, this, [this]() {
        std::vector<std::string> ids;
        for (const auto& range : guestTable->selectedRanges()) {
            for (int r = range.topRow(); r <= range.bottomRow(); ++r) {
                auto* item = guestTable->item(r, 0);
                if (item) ids.push_back(item->data(Qt::UserRole).toString().toStdString());
            }
        }
        selectedGuestIds_.clear();
        selectedGuestIds_.insert(ids.begin(), ids.end());
        if (wall_) wall_->setSelectedIds(ids);
        updateSelectionActions();
    });
}

void DirectorDock::setupRoomManagement() {
    roomManagementPanel = new QWidget(this);
    auto* layout = new QVBoxLayout(roomManagementPanel);

    auto* titleLabel = new QLabel(QObject::tr("Room Management"), roomManagementPanel);
    QFont f = titleLabel->font();
    f.setPointSize(14);
    f.setBold(true);
    titleLabel->setFont(f);
    layout->addWidget(titleLabel);

    roomTable = new QTableWidget(0, 3, roomManagementPanel);
    roomTable->setHorizontalHeaderLabels({
        QObject::tr("Room"),
        QObject::tr("Status"),
        QObject::tr("Action")
    });
    roomTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    roomTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    roomTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    layout->addWidget(roomTable);

    auto* buttonRow = new QHBoxLayout();
    auto* backBtn = new QPushButton(QObject::tr("Back to Guests"), roomManagementPanel);
    connect(backBtn, &QPushButton::clicked, [this]() {
        if (bottomStack) bottomStack->setCurrentIndex(0);
    });
    buttonRow->addWidget(backBtn);
    buttonRow->addStretch();
    layout->addLayout(buttonRow);

    layout->addStretch();
}

void DirectorDock::refreshRoomTable() {
    if (!roomTable) return;
    roomTable->setRowCount(0);
    if (roomStarted && roomNameEdit) {
        QString name = roomNameEdit->text().trimmed();
        if (name.isEmpty()) name = QObject::tr("(unnamed)");
        int row = roomTable->rowCount();
        roomTable->insertRow(row);
        roomTable->setItem(row, 0, new QTableWidgetItem(name));
        roomTable->setItem(row, 1, new QTableWidgetItem(QObject::tr("Active")));
        auto* termBtn = new QPushButton(QObject::tr("Terminate"), roomTable);
        termBtn->setStyleSheet(QString::fromLatin1(kDangerButtonStyle));
        termBtn->setToolTip(QObject::tr("Stop the room and remove all guests. Asks for confirmation."));
        connect(termBtn, &QPushButton::clicked, this, &DirectorDock::onTerminateRoom);
        roomTable->setCellWidget(row, 2, termBtn);
    }
}

std::vector<VdoGuestSourceData> DirectorDock::getGuestData() const {
    return guests;
}

void DirectorDock::setRoomStarted(bool started) {
    roomStarted = started;
    if (loginPanel) {
        loginPanel->setVisible(!started);
    }
    if (fullUIContainer) {
        fullUIContainer->setVisible(started);
    }
    updateRoomControls();
}

void DirectorDock::updateRoomControls() {
    // Room controls: stop when not running, enable when the room runs
    // (disabled controls are shown grey, not hidden).
    if (startButton) {
        if (roomRunning_) {
            startButton->setText(QObject::tr("Stop Room"));
            startButton->setIcon(DockIcons::icon(QStringLiteral("stop"), 16, kOnColorIcon));
            startButton->setStyleSheet(QString::fromLatin1(kDangerButtonStyle));
            startButton->setToolTip(QObject::tr("Stop the room and disconnect all guests. Asks for confirmation."));
        } else {
            startButton->setText(QObject::tr("Start Room"));
            startButton->setIcon(DockIcons::icon(QStringLiteral("play"), 16, kOnColorIcon));
            startButton->setStyleSheet(QString::fromLatin1(kPrimaryButtonStyle));
            startButton->setToolTip(QObject::tr("Start the room."));
        }
        startButton->setEnabled(true);
    }
    if (roomNameEdit) roomNameEdit->setEnabled(!roomRunning_);
    if (roomPasswordEdit) roomPasswordEdit->setEnabled(!roomRunning_);
    if (bitrateBar) bitrateBar->setEnabled(roomRunning_);
    if (layoutBar_) layoutBar_->setEnabled(roomRunning_);
    if (layoutButton_) layoutButton_->setEnabled(roomRunning_);
}

void DirectorDock::onConnect() {
    // Get selected server URL
    QString serverUrl;
    QString data = serverComboBox->itemData(serverComboBox->currentIndex()).toString();
    if (data == "custom") {
        serverUrl = customUrlEdit->text().trimmed();
        if (serverUrl.isEmpty()) {
            serverUrl = "https://vdo.ninja";
        }
    } else {
        serverUrl = data;
    }

    // Save server URL to registry
    QSettings settings("VDO.Ninja", "Studio");
    settings.setValue("serverUrl", serverUrl);

    // Switch to full UI (room creation enabled)
    setRoomStarted(true);
}

void DirectorDock::onStartRoom() {
    // VDO.Ninja keeps only letters and digits in a room name and replaces the
    // rest with an underscore. Use the same name here so every link and the
    // guest view URLs point at one room.
    const std::string name = vdoUrl::sanitizeRoomName(roomNameEdit->text().trimmed().toStdString());
    const bool usePassword = roomPasswordEdit && roomPasswordEdit->isVisible();
    const std::string password = usePassword ? roomPasswordEdit->text().toStdString()
                                             : std::string();

    if (name.empty()) {
        // Room name is required to create a room
        return;
    }

    // Show the guest and the plugin the same room name.
    roomNameEdit->setText(QString::fromStdString(name));

    // Save settings to registry
    saveSettings();

    // The guest sources read the room and password from the room state.
    if (roomStateManager_) {
        roomStateManager_->setRoomName(name);
        roomStateManager_->setPassword(password);
    }

    // Start the director bridge with the given room config
    if (vdoBridge_) {
        DirectorConfig config;
        config.roomName = name;
        config.password = password;

        // Get server URL from settings or combo box
        QSettings settings("VDO.Ninja", "Studio");
        QString serverUrl = settings.value("serverUrl", "https://vdo.ninja").toString();
        config.customHostUrl = serverUrl.toStdString();
        // startDirector builds the URL from this value; no extra update is needed.
        config.returnFeedEnabled = returnFeedCheck_ && returnFeedCheck_->isChecked();

        if (vdoBridge_->startDirector(config)) {
            roomStarted = true;
            roomRunning_ = true;
            updateRoomControls();
            updatePreview();
            refreshRoomTable();
            refreshTallies();
            updateFeedbackDetector();
            // vdo.output sources made before the room started have no URL yet.
            vdoninja_output_sources_refresh();
        }
    }
}

void DirectorDock::onDisconnect() {
    roomStarted = false;
    roomRunning_ = false;
    updateRoomControls();
    // Return to the guest page.
    if (bottomStack) bottomStack->setCurrentIndex(0);
    if (actRoomManagement_) actRoomManagement_->setChecked(false);

    // Stop the director bridge
    if (preview_) {
        preview_->setSource(nullptr);
    }
    if (wall_) {
        wall_->clear();
        wall_->setVideoEnabled(false);
    }
    if (vdoBridge_) {
        vdoBridge_->stopDirector();
    }

    // The bitrate and layout commands need a running room.
    if (layoutGroup_ && layoutGroup_->button(0)) layoutGroup_->button(0)->setChecked(true);

    clearGuestSession();

    refreshRoomTable();

    // TODO: Send stop room command
    setRoomStarted(false);
}

void DirectorDock::loadSettings() {
    QSettings settings("VDO.Ninja", "Studio");

    // Load server URL
    QString serverUrl = settings.value("serverUrl", "https://vdo.ninja").toString();

    // Set combo box selection
    int index = serverComboBox->findData(serverUrl);
    if (index >= 0) {
        serverComboBox->setCurrentIndex(index);
    } else {
        // Custom URL
        serverComboBox->setCurrentIndex(serverComboBox->findData("custom"));
        customUrlEdit->setText(serverUrl);
        customUrlEdit->setVisible(true);
    }

    // Load room name and password
    if (roomNameEdit) {
        roomNameEdit->setText(settings.value("roomName", "").toString());
    }
    if (roomPasswordEdit) {
        roomPasswordEdit->setText(settings.value("roomPassword", "").toString());
    }

    // Load program scene selector
    if (sceneSelectorSpin) {
        sceneSelectorSpin->setValue(settings.value("programScene", 1).toInt());
    }

    // Load auto-add to output setting
    if (autoAddToOutputCheck_) {
        autoAddToOutputCheck_->setChecked(settings.value("autoAddToOutput", false).toBool());
    }
    if (actHidePage_) {
        actHidePage_->setChecked(settings.value("hideDirectorPage", true).toBool());
    }
}

void DirectorDock::saveSettings() {
    QSettings settings("VDO.Ninja", "Studio");

    // Save room name and password
    if (roomNameEdit) {
        settings.setValue("roomName", roomNameEdit->text());
    }
    if (roomPasswordEdit) {
        settings.setValue("roomPassword", roomPasswordEdit->text());
    }

    // Save server URL
    QString data = serverComboBox->itemData(serverComboBox->currentIndex()).toString();
    if (data == "custom") {
        settings.setValue("serverUrl", customUrlEdit->text().trimmed());
    } else {
        settings.setValue("serverUrl", data);
    }
}

void DirectorDock::onOpenSettings() {
    // Ask for a vdo.ninja URL and store it. The current URL is filled in.
    QSettings current("VDO.Ninja", "Studio");
    const QString currentUrl = current.value("serverUrl", "https://vdo.ninja").toString();
    bool ok = false;
    QString text = QInputDialog::getText(this, tr("Settings"), tr("vdo.ninja URL:"), QLineEdit::Normal, currentUrl, &ok);
    if (ok && !text.isEmpty()) {
        QSettings settings("VDO.Ninja", "Studio");
        settings.setValue("serverUrl", text);
        int index = serverComboBox->findData(text);
        if (index >= 0) {
            serverComboBox->setCurrentIndex(index);
        } else {
            serverComboBox->setCurrentIndex(serverComboBox->findData("custom"));
            customUrlEdit->setText(text);
            customUrlEdit->setVisible(true);
        }
    }
}

void DirectorDock::onToggleRoomManagement() {
    if (!bottomStack) return;
    int idx = bottomStack->currentIndex();
    const int next = idx == 0 ? 1 : 0;
    bottomStack->setCurrentIndex(next);
    if (actRoomManagement_) {
        const bool on = next == 1;
        if (actRoomManagement_->isChecked() != on) {
            QSignalBlocker block(actRoomManagement_);
            actRoomManagement_->setChecked(on);
        }
    }
}

void DirectorDock::onTerminateRoom() {
    // Destructive: ask first.
    if (QMessageBox::question(this, QObject::tr("Terminate room"),
            QObject::tr("Terminate the room and remove all guests?"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
        return;
    }
    // Terminate the active room: stop the bridge and clear the room.
    if (vdoBridge_ && vdoBridge_->isDirectorActive()) {
        vdoBridge_->stopDirector();
    }
    clearGuestSession();
    if (layoutGroup_ && layoutGroup_->button(0)) layoutGroup_->button(0)->setChecked(true);
    if (bottomStack) bottomStack->setCurrentIndex(0);
    if (actRoomManagement_) {
        QSignalBlocker block(actRoomManagement_);
        actRoomManagement_->setChecked(false);
    }
    showBanner(QString());
    updateLiveAlerts();
    refreshRoomTable();
    roomRunning_ = false;
    setRoomStarted(false);
    roomStarted = false;
}

void DirectorDock::onSceneSelectorChanged(int scene) {
    QSettings settings("VDO.Ninja", "Studio");
    settings.setValue("programScene", scene);
    // vdo.output follows the dock's output scene unless its own is set.
    vdoninja_output_sources_refresh();
}

void DirectorDock::onGuestOnAirToggled(const std::string& streamId, bool onAir) {
    emit guestOnAirToggled(streamId, onAir);
}

void DirectorDock::copyInviteLink(const QString& name, const QString& pushId) {
    // Build a guest (participant) link for the current room and copy it.
    if (!roomNameEdit || roomNameEdit->text().trimmed().isEmpty()) {
        QMessageBox::warning(this, tr("Invite"),
                             tr("Enter a room name first."));
        return;
    }

    QSettings settings("VDO.Ninja", "Studio");
    QString serverUrl = settings.value("serverUrl", "https://vdo.ninja").toString();

    // A hidden password field means the room has no password.
    const bool usePassword = roomPasswordEdit && roomPasswordEdit->isVisible();

    std::string url = vdoUrl::buildGuestInviteUrl(
        serverUrl.toStdString(),
        roomNameEdit->text().trimmed().toStdString(),
        usePassword ? roomPasswordEdit->text().toStdString() : std::string(),
        name.trimmed().toStdString(),
        pushId.trimmed().toStdString());

    QApplication::clipboard()->setText(QString::fromStdString(url));
    QToolTip::showText(QCursor::pos(), tr("Guest link copied"), copyInviteButton);
}

void DirectorDock::onCopyInvite() {
    copyInviteLink(QString(), QString());
}

void DirectorDock::onCopyInviteWithName() {
    bool ok = false;
    QString name = QInputDialog::getText(this, tr("Guest invite"),
                                         tr("Guest name (shown in the room):"),
                                         QLineEdit::Normal, QString(), &ok);
    if (ok) {
        copyInviteLink(name, QString());
    }
}

void DirectorDock::onCopyInviteWithId() {
    bool ok = false;
    QString id = QInputDialog::getText(this, tr("Guest invite"),
                                       tr("Stream ID the guest must use:"),
                                       QLineEdit::Normal, QString(), &ok);
    // VDO.Ninja allows only letters and digits in a stream ID.
    id = QString::fromStdString(vdoUrl::sanitizeRoomName(id.trimmed().toStdString()));
    if (ok && !id.isEmpty()) {
        // The ID is also the label, so the guest row matches the pushed stream.
        copyInviteLink(id, id);
    }
}

void DirectorDock::onCopyCoDirectorLink() {
    // A director page without an API key: another director can watch and
    // control the room, but this session keeps its own key.
    if (!roomNameEdit || roomNameEdit->text().trimmed().isEmpty()) {
        QMessageBox::warning(this, tr("Co-director link"),
                             tr("Enter a room name first."));
        return;
    }

    QSettings settings("VDO.Ninja", "Studio");
    QString serverUrl = settings.value("serverUrl", "https://vdo.ninja").toString();
    const bool usePassword = roomPasswordEdit && roomPasswordEdit->isVisible();

    std::string url = vdoUrl::buildDirectorUrl(
        serverUrl.toStdString(),
        roomNameEdit->text().trimmed().toStdString(),
        usePassword ? roomPasswordEdit->text().toStdString() : std::string(),
        std::string());

    QApplication::clipboard()->setText(QString::fromStdString(url));
    QToolTip::showText(QCursor::pos(), tr("Co-director link copied"), copyInviteButton);
}

void DirectorDock::addGuestRow(const VdoGuestSourceData& data) {
    // Do not add a second row for the same guest (guestList polls
    // rebroadcast every known guest every few seconds).
    for (int r = 0; r < guestTable->rowCount(); r++) {
        auto* existing = guestTable->item(r, 0);
        if (existing && existing->data(Qt::UserRole).toString() == QString::fromStdString(data.streamId)) {
            return;
        }
    }
    int row = guestTable->rowCount();
    guestTable->insertRow(row);

    // Name column (store streamId in UserRole for row matching)
    auto* nameItem = new QTableWidgetItem(QString::fromStdString(data.label));
    nameItem->setData(Qt::UserRole, QString::fromStdString(data.streamId));
    guestTable->setItem(row, 0, nameItem);

    // Tally column
    auto* tallyItem = new QTableWidgetItem(data.tally == 2 ? QObject::tr("On air") :
                                          data.tally == 1 ? QObject::tr("Preview") : QObject::tr("Off air"));
    tallyItem->setTextAlignment(Qt::AlignCenter);
    guestTable->setItem(row, 1, tallyItem);

    // Slot column (read-only). Guests change slot from the tile slot chip.
    int slot = 0;
    if (roomStateManager_) {
        auto info = roomStateManager_->getGuest(data.streamId);
        if (info) slot = info->slot;
    }
    auto* slotItem = new QTableWidgetItem(slot > 0 ? QObject::tr("Slot %1").arg(slot)
                                                   : QObject::tr("No slot"));
    slotItem->setTextAlignment(Qt::AlignCenter);
    guestTable->setItem(row, 2, slotItem);

    // Bitrate column (read-only: the VDO.Ninja API has no per-guest bitrate command)
    auto* bitrateItem = new QTableWidgetItem(formatBitrate(static_cast<int>(data.bitrate)));
    bitrateItem->setTextAlignment(Qt::AlignCenter);
    guestTable->setItem(row, 3, bitrateItem);

    // Resolution column
    auto* resolutionItem = new QTableWidgetItem(formatResolution(data.resolution));
    resolutionItem->setTextAlignment(Qt::AlignCenter);
    guestTable->setItem(row, 4, resolutionItem);

    // Health column: derived from bitrate and packet loss (no signal in API).
    auto* healthItem = new QTableWidgetItem(formatHealth(static_cast<int>(data.bitrate), data.packetLoss));
    healthItem->setTextAlignment(Qt::AlignCenter);
    guestTable->setItem(row, 5, healthItem);

    guests.push_back(data);
}

void DirectorDock::removeGuestRow(const std::string& streamId) {
    // Find the row for this streamId.
    for (int r = 0; r < guestTable->rowCount(); r++) {
        auto* nameItem = guestTable->item(r, 0);
        if (nameItem && nameItem->data(Qt::UserRole).toString() == QString::fromStdString(streamId)) {
            guestTable->removeRow(r);
            break;
        }
    }
    // Remove the matching guest.
    for (int i = 0; i < guests.size(); i++) {
        if (guests[i].streamId == streamId) {
            guests.erase(guests.begin() + i);
            break;
        }
    }
    // Drop the guest from the shared selection.
    if (selectedGuestIds_.erase(streamId) > 0) {
        updateSelectionActions();
    }
}

void DirectorDock::refreshGuestTable() {
    // Rebuild table from current guests.
    std::vector<VdoGuestSourceData> current = guests;
    guests.clear();
    guestTable->setRowCount(0);
    for (const auto& g : current) {
        addGuestRow(g);
    }
}

// Signal handlers for when RoomStateManager/VdoBridge events occur
void DirectorDock::onGuestJoined(const std::string& streamId, const std::string& label) {
    VdoGuestSourceData data;
    data.streamId = streamId;
    data.label = label.empty() ? streamId : label;
    data.mute = false;
    data.blind = false;
    data.tally = 0;
    data.bitrate = 0.0f;
    data.packetLoss = 0.0f;
    data.resolution.clear();
    addGuestRow(data);
    if (wall_) {
        GuestTileState tile;
        tile.streamId = data.streamId;
        tile.label = data.label;
        // Start from the page's real state, not from the defaults.
        if (roomStateManager_) {
            if (auto g = roomStateManager_->getGuest(data.streamId)) {
                tile.blinded = g->isBlinded;
                tile.hidden = g->isHidden;
            }
        }
        wall_->addGuest(tile);
    }
    // Reconnect check: same name left less than 60 seconds ago.
    {
        auto it = leftAtMs_.find(data.label);
        if (it != leftAtMs_.end()) {
            if (QDateTime::currentMSecsSinceEpoch() - it->second < 60000) {
                showBanner(QObject::tr("%1 reconnected").arg(QString::fromStdString(data.label)));
            }
            leftAtMs_.erase(it);
        }
    }
    applyLayoutForCount();
    // Auto-add to output scene when the checkbox is checked.
    if (vdoBridge_ && sceneSelectorSpin && autoAddToOutputCheck_ &&
        autoAddToOutputCheck_->isChecked()) {
        vdoBridge_->sendSceneMembershipCommand(streamId, sceneSelectorSpin->value(), true);
        setGuestOnAir(streamId, true);
        if (wall_) {
            wall_->setOnAir(streamId, true);
        }
        // One banner area for all notices.
        showBanner(QObject::tr("%1 is on air (auto-add)")
            .arg(QString::fromStdString(data.label)));
    }
    refreshTallies();
    updateLiveAlerts();
    emit guestJoined(streamId, label);
}

void DirectorDock::onGuestLeft(const std::string& streamId) {
    // Finalize this guest's ISO file: the guest is no longer in the room.
    if (recorder_) recorder_->stop(streamId);
    std::string label = streamId;
    for (const auto& g : guests) if (g.streamId == streamId) label = g.label;
    // Take the guest out of the output so no frozen picture stays on air.
    if (onAirIds_.count(streamId)) {
        if (vdoBridge_ && sceneSelectorSpin) {
            vdoBridge_->sendSceneMembershipCommand(streamId, sceneSelectorSpin->value(), false);
        }
        showBanner(QObject::tr("%1 left: off air").arg(QString::fromStdString(label)));
    } else {
        showBanner(QObject::tr("%1 left").arg(QString::fromStdString(label)));
    }
    setGuestOnAir(streamId, false);
    if (vdoBridge_ && guestTally_.count(streamId)) {
        vdoBridge_->sendGuestTallyCommand(streamId, 0);
    }
    guestTally_.erase(streamId);
    lastHealth_.erase(streamId);
    if (highlightedSpeaker_ == streamId) {
        highlightedSpeaker_.clear();
    }
    // Remember the leave time for the reconnect banner; drop old entries.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (auto it = leftAtMs_.begin(); it != leftAtMs_.end();) {
        if (now - it->second > 60000) it = leftAtMs_.erase(it); else ++it;
    }
    leftAtMs_[label] = now;
    removeGuestRow(streamId);
    if (wall_) {
        wall_->removeGuest(streamId);
    }
    applyLayoutForCount();
    updateLiveAlerts();
    emit guestLeft(streamId);
}

void DirectorDock::onTallyChanged(const std::string& streamId, int tally) {
    // Find the row for this streamId.
    for (int r = 0; r < guestTable->rowCount(); r++) {
        auto* nameItem = guestTable->item(r, 0);
        if (nameItem && nameItem->data(Qt::UserRole).toString() == QString::fromStdString(streamId)) {
            auto* tallyItem = guestTable->item(r, 1);
            if (tallyItem) {
                tallyItem->setText(tally == 2 ? QObject::tr("On air") :
                                  tally == 1 ? QObject::tr("Preview") : QObject::tr("Off air"));
                tallyItem->setTextAlignment(Qt::AlignCenter);
            }
            emit tallyChanged(streamId, tally);
            return;
        }
    }
}

void DirectorDock::onMicToggled(const std::string& streamId, bool mute) {
    // The details table has no Mute column; tiles show the mute state.
    emit micToggled(streamId, mute);
}

void DirectorDock::onBlindToggled(const std::string& streamId, bool blind) {
    // The details table has no Blind column; tiles show the blind state.
    emit blindToggled(streamId, blind);
}

void DirectorDock::onGuestKicked(const std::string& streamId) {
    removeGuestRow(streamId);
    emit guestKicked(streamId);
}

void DirectorDock::setRoomStateManager(class RoomStateManager* manager) {
    roomStateManager_ = manager;
    if (!manager) return;

    // Wire RoomStateManager callbacks to this dock (queued to keep GUI thread safe)
    manager->onGuestJoinedCallback = [this](const std::string& streamId, const std::string& label) {
        QMetaObject::invokeMethod(this, [this, streamId, label]() {
            onGuestJoined(streamId, label);
        }, Qt::QueuedConnection);
    };
    manager->onGuestLeftCallback = [this](const std::string& streamId) {
        QMetaObject::invokeMethod(this, [this, streamId]() {
            onGuestLeft(streamId);
        }, Qt::QueuedConnection);
    };
    manager->onGuestStateChangedCallback = [this](const std::string& streamId, const GuestInfo& info) {
        QMetaObject::invokeMethod(this, [this, streamId, info]() {
            if (wall_) {
                GuestTileState tile;
                tile.streamId = streamId;
                tile.label = info.label;
                tile.muted = info.isMuted;
                tile.blinded = info.isBlinded;
                tile.bitrateKbps = info.bitrateKbps;
                tile.packetLossPct = info.packetLossPct;
                tile.resolution = info.resolution;
                tile.slot = info.slot;
                tile.featured = info.isFeatured;
                tile.hidden = info.isHidden;
                wall_->updateGuest(tile);
            }
            // Update the guest row by streamId.
            for (int r = 0; r < guestTable->rowCount(); r++) {
                if (guestTable->item(r, 0) &&
                    guestTable->item(r, 0)->data(Qt::UserRole).toString() == QString::fromStdString(streamId)) {
                    auto* nameItem = guestTable->item(r, 0);
                    if (nameItem && !info.label.empty() &&
                        nameItem->text() != QString::fromStdString(info.label)) {
                        nameItem->setText(QString::fromStdString(info.label));
                    }
                    auto* slotItem = guestTable->item(r, 2);
                    if (slotItem) {
                        slotItem->setText(info.slot > 0 ? QObject::tr("Slot %1").arg(info.slot)
                                                        : QObject::tr("No slot"));
                    }
                    auto* bitrateItem = guestTable->item(r, 3);
                    if (bitrateItem) {
                        bitrateItem->setText(formatBitrate(info.bitrateKbps));
                    }
                    auto* resolutionItem = guestTable->item(r, 4);
                    if (resolutionItem) {
                        resolutionItem->setText(formatResolution(info.resolution));
                    }
                    auto* healthItem = guestTable->item(r, 5);
                    if (healthItem) {
                        healthItem->setText(formatHealth(info.bitrateKbps, info.packetLossPct));
                    }
                }
            }
            // Warn once when a guest's connection turns Poor.
            const QString health = formatHealth(info.bitrateKbps, info.packetLossPct);
            const auto prevIt = lastHealth_.find(streamId);
            const QString prev = prevIt == lastHealth_.end() ? QString() : prevIt->second;
            if (health == QStringLiteral("Poor") && prev != QStringLiteral("Poor")) {
                const QString name = info.label.empty() ? QString::fromStdString(streamId)
                                                        : QString::fromStdString(info.label);
                showBanner(QObject::tr("%1 connection is Poor").arg(name));
            }
            lastHealth_[streamId] = health;
            updateLiveAlerts();
        }, Qt::QueuedConnection);
    };
}

void DirectorDock::setVdoBridge(class VdoBridge* bridge) {
    vdoBridge_ = bridge;
    if (vdoBridge_) {
        // Drop the preview's reference before the bridge frees the source.
        connect(vdoBridge_, &VdoBridge::directorStopping, this, [this]() {
            if (preview_) {
                preview_->setSource(nullptr);
            }
        }, Qt::DirectConnection);
        connect(vdoBridge_, &VdoBridge::chatReceived, this,
                [this](const QString& sender, const QString& message) {
                    appendChatLine(tr("%1: %2").arg(sender, message));
                });
        connect(vdoBridge_, &VdoBridge::handRaised, this,
                [this](const QString& sender, bool raised) {
                    appendChatLine(raised ? tr("%1 raised a hand").arg(sender)
                                          : tr("%1 lowered a hand").arg(sender));
                });
        // A new wrapper page has no tally lights yet: send every guest again.
        connect(vdoBridge_, &VdoBridge::directorPageReloaded, this, [this]() {
            guestTally_.clear();
            refreshTallies();
        }, Qt::DirectConnection);
    }
}

// ===== Show bar helpers (rundown, presets, selected actions, undo) =====

void DirectorDock::showBanner(const QString& text) {
    // Banner/toast area: one transient message (6 s), then the live alerts return.
    bannerText_ = text;
    if (bannerTimer_) {
        if (text.isEmpty()) bannerTimer_->stop();
        else bannerTimer_->start(6000);
    }
    refreshBanner();
}

void DirectorDock::refreshBanner() {
    if (!bannerLabel_) return;
    if (!bannerText_.isEmpty()) {
        bannerLabel_->setStyleSheet(QString());
        bannerLabel_->setText(bannerText_);
    } else if (!poorText_.isEmpty()) {
        bannerLabel_->setStyleSheet(QStringLiteral("color: #d08000; font-weight: bold;"));
        bannerLabel_->setText(poorText_);
    } else {
        bannerLabel_->setStyleSheet(QString());
        bannerLabel_->setText(QString());
    }
}

void DirectorDock::setGuestOnAir(const std::string& streamId, bool onAir) {
    if (onAir) onAirIds_.insert(streamId); else onAirIds_.erase(streamId);
    refreshTallies();
}

std::vector<std::string> DirectorDock::selectedGuestIds() const {
    return std::vector<std::string>(selectedGuestIds_.begin(), selectedGuestIds_.end());
}

void DirectorDock::updateSelectionActions() {
    const bool has = !selectedGuestIds_.empty();
    if (actAddSelected_) actAddSelected_->setEnabled(has);
    if (actRemoveSelected_) actRemoveSelected_->setEnabled(has);
    if (actMuteSelected_) actMuteSelected_->setEnabled(has);
}

void DirectorDock::applySelection(const std::vector<std::string>& ids) {
    selectedGuestIds_.clear();
    selectedGuestIds_.insert(ids.begin(), ids.end());
    setTableSelection(ids);
    if (wall_) wall_->setSelectedIds(ids);
    updateSelectionActions();
}

void DirectorDock::setTableSelection(const std::vector<std::string>& ids) {
    if (!guestTable || !guestTable->selectionModel()) return;
    const bool oldBlocked = guestTable->blockSignals(true);
    guestTable->clearSelection();
    for (int r = 0; r < guestTable->rowCount(); ++r) {
        auto* item = guestTable->item(r, 0);
        if (!item) continue;
        const std::string id = item->data(Qt::UserRole).toString().toStdString();
        if (std::find(ids.begin(), ids.end(), id) != ids.end()) {
            guestTable->selectionModel()->select(guestTable->model()->index(r, 0),
                QItemSelectionModel::Select | QItemSelectionModel::Rows);
        }
    }
    guestTable->blockSignals(oldBlocked);
}

void DirectorDock::applyLayoutForCount() {
    if (!actAutoLayout_ || !actAutoLayout_->isChecked()) return;
    if (!vdoBridge_ || !vdoBridge_->isDirectorActive() || !layoutGroup_) return;
    const int count = wall_ ? wall_->guestCount() : static_cast<int>(guests.size());
    int layout = 0;
    if (count == 1) layout = 1;
    else if (count == 2) layout = 5;
    else if (count >= 3 && count <= 4) layout = 7;
    else if (count >= 5) layout = 8;
    vdoBridge_->sendLayoutCommand(layout);
    if (auto* btn = layoutGroup_->button(layout)) btn->setChecked(true);
}


void DirectorDock::onAddSelected() {
    if (!vdoBridge_ || !sceneSelectorSpin) return;
    for (const auto& id : selectedGuestIds()) {
        vdoBridge_->sendSceneMembershipCommand(id, sceneSelectorSpin->value(), true);
        if (wall_) wall_->setOnAir(id, true);
        setGuestOnAir(id, true);
    }
}

void DirectorDock::onRemoveSelected() {
    if (!vdoBridge_ || !sceneSelectorSpin) return;
    for (const auto& id : selectedGuestIds()) {
        vdoBridge_->sendSceneMembershipCommand(id, sceneSelectorSpin->value(), false);
        if (wall_) wall_->setOnAir(id, false);
        setGuestOnAir(id, false);
    }
}

void DirectorDock::onMuteSelected() {
    if (!vdoBridge_) return;
    for (const auto& id : selectedGuestIds()) vdoBridge_->sendMicCommand(id, "toggle");
}

void DirectorDock::onMuteAll(bool mute) {
    if (!vdoBridge_) return;
    for (const auto& id : wall_ ? wall_->guestIds() : std::vector<std::string>{}) {
        vdoBridge_->sendMicCommand(id, mute ? "true" : "false");
    }
}

void DirectorDock::onUndoRemove() {
    if (lastRemovedId_.empty() || !vdoBridge_ || !sceneSelectorSpin) return;
    // Only works while the guest is still in the room.
    if (roomStateManager_ && !roomStateManager_->hasGuest(lastRemovedId_)) {
        showBanner(QObject::tr("Cannot undo: %1 is gone").arg(QString::fromStdString(lastRemovedLabel_)));
        lastRemovedId_.clear();
        if (actUndoRemove_) actUndoRemove_->setEnabled(false);
        return;
    }
    vdoBridge_->sendSceneMembershipCommand(lastRemovedId_, sceneSelectorSpin->value(), true);
    if (wall_) wall_->setOnAir(lastRemovedId_, true);
    setGuestOnAir(lastRemovedId_, true);
    showBanner(QObject::tr("%1 is back on air").arg(QString::fromStdString(lastRemovedLabel_)));
    lastRemovedId_.clear();
    if (undoTimer_) undoTimer_->stop();
    if (actUndoRemove_) actUndoRemove_->setEnabled(false);
}

void DirectorDock::onUndoKick() {
    if (lastKickedId_.empty() || !vdoBridge_ || !sceneSelectorSpin) return;
    // Only works while the guest is still in the room.
    if (roomStateManager_ && !roomStateManager_->hasGuest(lastKickedId_)) {
        showBanner(QObject::tr("Cannot undo kick: %1 is gone").arg(QString::fromStdString(lastKickedLabel_)));
        lastKickedId_.clear();
        if (actUndoRemove_) actUndoRemove_->setEnabled(false);
        return;
    }
    vdoBridge_->sendSceneMembershipCommand(lastKickedId_, sceneSelectorSpin->value(), true);
    if (wall_) wall_->setOnAir(lastKickedId_, true);
    setGuestOnAir(lastKickedId_, true);
    showBanner(QObject::tr("%1 is back on air").arg(QString::fromStdString(lastKickedLabel_)));
    lastKickedId_.clear();
    if (kickUndoTimer_) kickUndoTimer_->stop();
    if (actUndoRemove_) actUndoRemove_->setEnabled(false);
}

void DirectorDock::onSendChat() {
    const QString text = chatEdit_ ? chatEdit_->text().trimmed() : QString();
    if (text.isEmpty()) return;
    sendChatText(text, false);
}

void DirectorDock::sendChatText(const QString& text, bool fromQuickButton) {
    const QString clean = text.trimmed();
    if (clean.isEmpty() || !vdoBridge_) return;
    if (!vdoBridge_->isDirectorActive()) {
        showBanner(QObject::tr("Chat needs a running room"));
        return;
    }
    if (chatToGuestCheck_ && chatToGuestCheck_->isChecked()) {
        const auto ids = selectedGuestIds();
        if (ids.empty()) {
            showBanner(QObject::tr("Select a guest row first"));
            return;
        }
        vdoBridge_->sendDirectorChatCommand(ids.front(), clean.toStdString());
        QString guestName = QString::fromStdString(ids.front());
        if (roomStateManager_) {
            auto g = roomStateManager_->getGuest(ids.front());
            if (g && !g->label.empty()) guestName = QString::fromStdString(g->label);
        }
        appendChatLine(tr("You (to %1): %2").arg(guestName, clean));
        showBanner(QObject::tr("Chat sent to selected guest"));
    } else {
        vdoBridge_->sendChatCommand(clean.toStdString());
        appendChatLine(tr("You: %1").arg(clean));
        showBanner(QObject::tr("Chat sent to all guests"));
    }
    if (!fromQuickButton && chatEdit_) {
        chatEdit_->clear();
    }
}

void DirectorDock::appendChatLine(const QString& line) {
    if (!chatLog_ || line.isEmpty()) return;
    chatLog_->appendPlainText(QStringLiteral("[%1] %2")
        .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm")), line));
}

void DirectorDock::onOpenGuestAudio() {
    if (!roomStateManager_) return;
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Guest audio (OBS sources)"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* hint = new QLabel(tr("Volume, Mute in OBS and Listen change the OBS guest sources. "
                               "They do not change the guest's microphone in VDO.Ninja. Listen turns on OBS "
                               "audio monitoring for one guest; pick a monitoring device in OBS "
                               "settings first."), &dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto* table = new QTableWidget(0, 4, &dialog);
    table->setHorizontalHeaderLabels({tr("Guest"), tr("Volume"), tr("Mute in OBS"), tr("Listen")});
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    layout->addWidget(table);

    int row = 0;
    for (const auto& pair : roomStateManager_->getAllGuests()) {
        const GuestInfo& guest = pair.second;
        const std::string id = pair.first;
        const auto state = vdo_guest_source_manager.getGuestSourceAudioState(id);
        table->insertRow(row);
        auto* nameItem = new QTableWidgetItem(
            QString::fromStdString(guest.label.empty() ? id : guest.label));
        if (!state.found) {
            nameItem->setToolTip(tr("No OBS guest source for this guest. "
                                    "Add the guest feed to a scene first."));
        }
        table->setItem(row, 0, nameItem);

        auto* slider = new QSlider(Qt::Horizontal, table);
        slider->setRange(0, 100);
        slider->setValue(state.found ? qBound(0, qRound(state.volumePercent), 100) : 100);
        slider->setEnabled(state.found);
        slider->setToolTip(QString::number(slider->value()) + QStringLiteral("%"));
        connect(slider, &QSlider::valueChanged, this, [id, slider](int value) {
            vdo_guest_source_manager.setGuestSourceVolumePercent(id, value);
            slider->setToolTip(QString::number(value) + QStringLiteral("%"));
        });
        table->setCellWidget(row, 1, slider);

        auto* muteCheck = new QCheckBox(table);
        muteCheck->setChecked(state.muted);
        muteCheck->setEnabled(state.found);
        muteCheck->setToolTip(tr("Mute this guest in OBS only. The guest stays unmuted in VDO.Ninja."));
        connect(muteCheck, &QCheckBox::toggled, this, [id](bool muted) {
            vdo_guest_source_manager.setGuestSourceMuted(id, muted);
        });
        table->setCellWidget(row, 2, muteCheck);

        auto* listenButton = new QPushButton(tr("Listen"), table);
        listenButton->setCheckable(true);
        listenButton->setChecked(state.monitorOnly);
        listenButton->setEnabled(state.found);
        listenButton->setToolTip(tr("Listen to this guest only through OBS monitoring. "
                                    "Does not change the show mix."));
        connect(listenButton, &QPushButton::toggled, this, [id](bool on) {
            if (on) {
                vdo_guest_source_manager.clearOtherGuestMonitors(id);
                vdo_guest_source_manager.setGuestSourceMonitorOnly(id, true);
            } else {
                vdo_guest_source_manager.setGuestSourceMonitorOnly(id, false);
            }
        });
        table->setCellWidget(row, 3, listenButton);
        ++row;
    }
    if (row == 0) {
        layout->addWidget(new QLabel(tr("No guests in the room."), &dialog));
    }

    auto* closeRow = new QHBoxLayout();
    closeRow->addStretch();
    auto* closeButton = new QPushButton(tr("Close"), &dialog);
    connect(closeButton, &QPushButton::clicked, &dialog, &QDialog::accept);
    closeRow->addWidget(closeButton);
    layout->addLayout(closeRow);

    dialog.resize(560, 320);
    dialog.exec();
}

void DirectorDock::refreshTallies() {
    if (!roomStateManager_ || !vdoBridge_) return;
    obs_source_t* programScene = obs_frontend_get_current_scene();
    obs_source_t* previewScene = obs_frontend_get_current_preview_scene();
    for (const auto& pair : roomStateManager_->getAllGuests()) {
        const std::string& id = pair.first;
        const bool inOutput = onAirIds_.count(id) > 0;
        const bool inProgram = programScene &&
            vdo_guest_source_manager.isGuestSourceInScene(id, programScene);
        const bool inPreview = previewScene && previewScene != programScene &&
            vdo_guest_source_manager.isGuestSourceInScene(id, previewScene);
        const int tally = (inOutput || inProgram) ? 2 : (inPreview ? 1 : 0);
        const auto known = guestTally_.find(id);
        if (known != guestTally_.end() && known->second == tally) {
            continue;
        }
        guestTally_[id] = tally;
        vdoBridge_->sendGuestTallyCommand(id, tally);
        const QString text = tally == 2 ? tr("On air") : tally == 1 ? tr("Preview") : tr("Off air");
        if (guestTable) {
            for (int r = 0; r < guestTable->rowCount(); ++r) {
                auto* nameItem = guestTable->item(r, 0);
                if (nameItem && nameItem->data(Qt::UserRole).toString() == QString::fromStdString(id)) {
                    if (auto* tallyItem = guestTable->item(r, 1)) tallyItem->setText(text);
                    break;
                }
            }
        }
    }
    if (previewScene) obs_source_release(previewScene);
    if (programScene) obs_source_release(programScene);
}

void DirectorDock::onSpeakerTick() {
    if (!actActiveSpeaker_ || !actActiveSpeaker_->isChecked()) return;
    if (!vdoBridge_ || !vdoBridge_->isDirectorActive() || !roomStateManager_) return;

    const auto allGuests = roomStateManager_->getAllGuests();
    // Drop meters for guests or OBS sources that are gone.
    for (auto it = speakerMeters_.begin(); it != speakerMeters_.end();) {
        const bool hasGuest = allGuests.find(it->first) != allGuests.end();
        obs_source_t* source = hasGuest ? vdo_guest_source_manager.getGuestSource(it->first) : nullptr;
        if (!hasGuest || !source) {
            if (it->second) {
                if (it->second->meter) {
                    obs_volmeter_remove_callback(it->second->meter, speakerMeterCallback,
                                                 &it->second->peakDb);
                    obs_volmeter_detach_source(it->second->meter);
                    obs_volmeter_destroy(it->second->meter);
                }
                delete it->second;
            }
            it = speakerMeters_.erase(it);
        } else {
            ++it;
        }
    }
    // Attach a meter to each guest source that does not have one yet.
    for (const auto& pair : allGuests) {
        const std::string& id = pair.first;
        if (speakerMeters_.count(id)) continue;
        obs_source_t* source = vdo_guest_source_manager.getGuestSource(id);
        if (!source) continue;
        auto* meter = new SpeakerMeter();
        meter->meter = obs_volmeter_create(OBS_FADER_LOG);
        if (!meter->meter) {
            delete meter;
            continue;
        }
        obs_volmeter_attach_source(meter->meter, source);
        obs_volmeter_add_callback(meter->meter, speakerMeterCallback, &meter->peakDb);
        speakerMeters_[id] = meter;
    }

    std::unordered_map<std::string, float> levels;
    std::string loudestId;
    float loudestDb = -100.0f;
    for (auto& entry : speakerMeters_) {
        const float db = entry.second->peakDb.exchange(-100.0f);
        levels[entry.first] = db;
        if (db > loudestDb) {
            loudestDb = db;
            loudestId = entry.first;
        }
    }
    const float threshold = -40.0f;
    if (!loudestId.empty() && loudestDb >= threshold && loudestId != highlightedSpeaker_) {
        const float currentDb = levels.count(highlightedSpeaker_)
                                    ? levels[highlightedSpeaker_]
                                    : -100.0f;
        const bool switchNow = highlightedSpeaker_.empty() || currentDb < threshold ||
                               loudestDb > currentDb + 4.0f;
        if (switchNow) {
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            // Returns false while the 3 s guard blocks the toggle, so the next
            // tick can retry instead of losing the highlight.
            auto toggleHighlight = [this, now](const std::string& id, bool on) -> bool {
                if (id.empty()) return true;
                if (!roomStateManager_ || !vdoBridge_) return false;
                auto guest = roomStateManager_->getGuest(id);
                if (!guest || guest->isFeatured == on) return true;
                // The API action toggles, and polling lags. Do not send the same
                // toggle twice within 3 seconds.
                const qint64 last = speakerToggledAt_.count(id) ? speakerToggledAt_[id] : 0;
                if (now - last < 3000) return false;
                vdoBridge_->sendSoloVideoCommand(id);
                speakerToggledAt_[id] = now;
                return true;
            };
            if (toggleHighlight(highlightedSpeaker_, false)) {
                highlightedSpeaker_ = toggleHighlight(loudestId, true) ? loudestId : std::string();
            }
        }
    }
}

void DirectorDock::clearSpeakerMeters() {
    for (auto& entry : speakerMeters_) {
        if (entry.second) {
            if (entry.second->meter) {
                obs_volmeter_remove_callback(entry.second->meter, speakerMeterCallback,
                                             &entry.second->peakDb);
                obs_volmeter_detach_source(entry.second->meter);
                obs_volmeter_destroy(entry.second->meter);
            }
            delete entry.second;
        }
    }
    speakerMeters_.clear();
    speakerToggledAt_.clear();
}

void DirectorDock::updateLiveAlerts() {
    // Poor connection notices go through the same banner area as undo and
    // reconnect notices. A transient message wins; the alert shows after it.
    QStringList poor;
    if (roomStateManager_) {
        for (const auto& pair : roomStateManager_->getAllGuests()) {
            const GuestInfo& guest = pair.second;
            if (formatHealth(guest.bitrateKbps, guest.packetLossPct) == QStringLiteral("Poor")) {
                poor << QString::fromStdString(guest.label.empty() ? pair.first : guest.label);
            }
        }
    }
    poorText_ = poor.isEmpty() ? QString()
                               : tr("Poor connection: %1").arg(poor.join(QStringLiteral(", ")));
    refreshBanner();
}

void DirectorDock::toggleIsoForGuest(const std::string& streamId) {
    if (!recorder_ || streamId.empty()) return;
    if (recorder_->isRecording(streamId)) {
        if (recorder_->stop(streamId)) {
            showBanner(tr("ISO recording stopped"));
        }
        return;
    }
    std::string label = streamId;
    if (roomStateManager_) {
        auto guest = roomStateManager_->getGuest(streamId);
        if (guest && !guest->label.empty()) label = guest->label;
    }
    const QString name = QString::fromStdString(label);
    obs_source_t* source = vdo_guest_source_manager.getGuestSource(streamId);
    if (!source) {
        showBanner(tr("ISO needs an OBS guest source for %1").arg(name));
        return;
    }
    std::string path;
    std::string error;
    if (recorder_->start(streamId, label, source, path, error)) {
        showBanner(tr("ISO recording: %1").arg(name));
        appendChatLine(tr("ISO recording started for %1 (%2)")
                           .arg(name, QString::fromStdString(path)));
    } else {
        showBanner(tr("ISO failed: %1").arg(QString::fromStdString(error)));
    }
}

void DirectorDock::stopAllIso() {
    if (recorder_) recorder_->stopAll();
}

void DirectorDock::clearGuestSession() {
    // Stop every ISO recording so the files are finalized before the room goes.
    stopAllIso();
    updateFeedbackDetector();
    // Drop stale guest rows and selection so the next room starts clean.
    guests.clear();
    onAirIds_.clear();
    lastRemovedId_.clear();
    guestTally_.clear();
    lastHealth_.clear();
    clearSpeakerMeters();
    highlightedSpeaker_.clear();
    if (chatLog_) chatLog_->clear();
    if (undoTimer_) undoTimer_->stop();
    if (actUndoRemove_) actUndoRemove_->setEnabled(false);
    if (guestTable) guestTable->setRowCount(0);
    selectedGuestIds_.clear();
    if (wall_) wall_->setSelectedIds({});
    updateSelectionActions();
    showBanner(QString());
    updateLiveAlerts();
}


void DirectorDock::updatePreview() {
    if (!preview_ || !showVideoCheck_ || !wall_ || !viewCombo_) {
        return;
    }
    const bool running = vdoBridge_ && vdoBridge_->isDirectorActive();
    const bool wallView = viewCombo_->currentIndex() == 0;
    const bool wanted = showVideoCheck_->isChecked();

    // Guest tiles: one small viewer per guest, only while that view is shown.
    wall_->setVideoEnabled(running && wallView && wanted);

    // Director page: shows every guest on the one page the Director already has.
    // Hidden by default (Hide Director page). Controls still work while hidden.
    const bool pageHidden = actHidePage_ && actHidePage_->isChecked();
    const bool pageView = running && !wallView && !pageHidden;
    if (pageView) {
        vdoBridge_->setPreviewVisible(true);
        preview_->setSource(vdoBridge_->directorSource());
    } else {
        preview_->setSource(nullptr);
        if (running) {
            vdoBridge_->setPreviewVisible(false);
        }
    }
}
