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

#include "ui/DirectorDock.hpp"
#include "core/RoomStateManager.hpp"
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QApplication>
#include <QtWidgets/QInputDialog>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QFrame>
#include "core/VdoBridge.hpp"
#include "core/VdoUrlBuilder.hpp"
#include <QtGui/QClipboard>
#include <QtGui/QAction>
#include <QtGui/QCursor>
#include <QtWidgets/QMenu>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QToolTip>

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

} // namespace

DirectorDock::DirectorDock(QWidget* parent) : QWidget(parent),
    roomStarted(false),
    bottomStack(nullptr),
    roomManagementPanel(nullptr),
    roomTable(nullptr),
    roomMgmtToggleButton(nullptr),
    roomNameEdit(nullptr),
    roomPasswordEdit(nullptr),
    startButton(nullptr),
    disconnectButton(nullptr),
    copyInviteButton(nullptr),
    settingsButton(nullptr),
    bitrateBar(nullptr),
    roomBitrateSpin(nullptr),
    bitrateApplyButton(nullptr),
    sceneSelectorSpin(nullptr),
    guestTable(nullptr),
    roomStateManager_(nullptr),
    vdoBridge_(nullptr)
{
    setWindowTitle(QObject::tr("VDO.Ninja Director"));
    auto* mainLayout = new QVBoxLayout(this);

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

    // --- Full UI (shown when connected) ---
    fullUIContainer = new QWidget(this);
    auto* fullUILayout = new QVBoxLayout(fullUIContainer);

    // Room Bar
    setupRoomBar();
    auto* roomContainer = roomNameEdit ? roomNameEdit->parentWidget() : nullptr;
    if (roomContainer) {
        fullUILayout->addWidget(roomContainer);
    }

    // Room-wide bitrate bar
    setupBitrateBar();
    if (bitrateBar) {
        fullUILayout->addWidget(bitrateBar);
    }

    // Bottom view switcher: Guests vs Room Management
    bottomStack = new QStackedWidget(fullUIContainer);

    // Guest List page
    setupGuestTable();
    bottomStack->addWidget(guestTable);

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

DirectorDock::~DirectorDock() {
    // Clean up widgets
}

void DirectorDock::setupRoomBar() {
    // Create the container first and parent every widget to it.
    // The constructor adds roomNameEdit->parentWidget() to the page,
    // so the container must be the real parent or the bar never shows.
    auto* roomContainer = new QWidget(this);
    auto* roomLayout = new QHBoxLayout();

    roomNameEdit = new QLineEdit(roomContainer);
    roomNameEdit->setPlaceholderText(QObject::tr("Room name"));
    roomLayout->addWidget(roomNameEdit);

    roomPasswordEdit = new QLineEdit(roomContainer);
    roomPasswordEdit->setPlaceholderText(QObject::tr("Password (if protected)"));
    roomPasswordEdit->setEchoMode(QLineEdit::Password);
    roomPasswordEdit->setVisible(false);
    roomLayout->addWidget(roomPasswordEdit);

    // Password toggle checkbox
    auto* passwordToggle = new QCheckBox(QObject::tr("Password protected"), roomContainer);
    connect(passwordToggle, &QCheckBox::toggled, [this](bool checked) {
        roomPasswordEdit->setVisible(checked);
    });
    roomLayout->addWidget(passwordToggle);

    startButton = new QPushButton(QObject::tr("Start Room"), roomContainer);
    connect(startButton, &QPushButton::clicked, this, &DirectorDock::onStartRoom);
    roomLayout->addWidget(startButton);

    disconnectButton = new QPushButton(QObject::tr("Disconnect"), roomContainer);
    disconnectButton->setEnabled(false);
    connect(disconnectButton, &QPushButton::clicked, this, &DirectorDock::onDisconnect);
    roomLayout->addWidget(disconnectButton);

    // The main button copies a guest invite. The arrow opens the other link types.
    copyInviteButton = new QToolButton(roomContainer);
    copyInviteButton->setText(QObject::tr("Copy Invite"));
    copyInviteButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    copyInviteButton->setPopupMode(QToolButton::MenuButtonPopup);
    copyInviteButton->setToolTip(QObject::tr("Copy a guest invite link for this room."));
    connect(copyInviteButton, &QToolButton::clicked, this, &DirectorDock::onCopyInvite);

    auto* inviteMenu = new QMenu(copyInviteButton);
    QAction* guestAction = inviteMenu->addAction(QObject::tr("Guest invite"));
    connect(guestAction, &QAction::triggered, this, &DirectorDock::onCopyInvite);
    QAction* namedGuestAction = inviteMenu->addAction(QObject::tr("Guest invite with a name..."));
    connect(namedGuestAction, &QAction::triggered, this, &DirectorDock::onCopyInviteWithName);
    QAction* idGuestAction = inviteMenu->addAction(QObject::tr("Guest invite with a stream ID..."));
    connect(idGuestAction, &QAction::triggered, this, &DirectorDock::onCopyInviteWithId);
    inviteMenu->addSeparator();
    QAction* coDirectorAction = inviteMenu->addAction(QObject::tr("Co-director link"));
    connect(coDirectorAction, &QAction::triggered, this, &DirectorDock::onCopyCoDirectorLink);
    copyInviteButton->setMenu(inviteMenu);

    roomLayout->addWidget(copyInviteButton);

    settingsButton = new QPushButton(QObject::tr("Settings"), roomContainer);
    connect(settingsButton, &QPushButton::clicked, this, &DirectorDock::onOpenSettings);
    roomLayout->addWidget(settingsButton);

    roomMgmtToggleButton = new QPushButton(QObject::tr("Room Management"), roomContainer);
    connect(roomMgmtToggleButton, &QPushButton::clicked, this, &DirectorDock::onToggleRoomManagement);
    roomLayout->addWidget(roomMgmtToggleButton);

    // Scene selector for On/Air (VDO scenes 1-8)
    auto* sceneLabel = new QLabel(QObject::tr("Program Scene:"), roomContainer);
    roomLayout->addWidget(sceneLabel);

    sceneSelectorSpin = new QSpinBox(roomContainer);
    sceneSelectorSpin->setObjectName("sceneSelectorSpin");
    sceneSelectorSpin->setRange(1, 8);
    sceneSelectorSpin->setValue(1);
    sceneSelectorSpin->setToolTip(QObject::tr("VDO.Ninja program scene number (1-8) for On/Air toggle."));
    connect(sceneSelectorSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, &DirectorDock::onSceneSelectorChanged);
    roomLayout->addWidget(sceneSelectorSpin);

    // Add stretch to push things left
    roomLayout->addStretch();

    // Set the room bar layout on its container widget.
    roomContainer->setLayout(roomLayout);
}

void DirectorDock::setupBitrateBar() {
    bitrateBar = new QWidget(this);
    auto* layout = new QHBoxLayout(bitrateBar);
    layout->setContentsMargins(0, 0, 0, 0);

    auto* label = new QLabel(QObject::tr("Room video bitrate:"), bitrateBar);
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

    layout->addStretch();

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
    guestTable = new QTableWidget(0, 8, this);
    guestTable->setHorizontalHeaderLabels({
        QObject::tr("Name"),
        QObject::tr("Tally"),
        QObject::tr("Mute"),
        QObject::tr("Blind"),
        QObject::tr("On/Air"),
        QObject::tr("Bitrate"),
        QObject::tr("Resolution"),
        QObject::tr("Kick")
    });
    guestTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    guestTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    guestTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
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
    auto* createBtn = new QPushButton(QObject::tr("Create Room"), roomManagementPanel);
    connect(createBtn, &QPushButton::clicked, this, &DirectorDock::onCreateRoom);
    buttonRow->addWidget(createBtn);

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

        if (vdoBridge_->startDirector(config)) {
            roomStarted = true;
            disconnectButton->setEnabled(true);
            startButton->setEnabled(false);
            roomNameEdit->setEnabled(false);
            roomPasswordEdit->setEnabled(false);
            if (bitrateBar) bitrateBar->setEnabled(true);
            refreshRoomTable();
        }
    }
}

void DirectorDock::onDisconnect() {
    roomStarted = false;
    disconnectButton->setEnabled(false);
    startButton->setEnabled(true);
    roomNameEdit->setEnabled(true);
    roomPasswordEdit->setEnabled(true);

    // Stop the director bridge
    if (vdoBridge_) {
        vdoBridge_->stopDirector();
    }

    // The bitrate command needs a running room.
    if (bitrateBar) bitrateBar->setEnabled(false);

    // Drop stale guest rows so the next room starts clean.
    guests.clear();
    if (guestTable) guestTable->setRowCount(0);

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
    // Ask for a vdo.ninja URL and store it.
    bool ok = false;
    QString text = QInputDialog::getText(this, tr("Settings"), tr("vdo.ninja URL:"), QLineEdit::Normal, QString(), &ok);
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
    bottomStack->setCurrentIndex(idx == 0 ? 1 : 0);
    if (roomMgmtToggleButton) {
        roomMgmtToggleButton->setText(bottomStack->currentIndex() == 1
            ? QObject::tr("Back to Guests") : QObject::tr("Room Management"));
    }
}

void DirectorDock::onTerminateRoom() {
    // Terminate the active room: stop the bridge and clear the room.
    if (vdoBridge_ && vdoBridge_->isDirectorActive()) {
        vdoBridge_->stopDirector();
    }
    guests.clear();
    if (guestTable) guestTable->setRowCount(0);
    if (bitrateBar) bitrateBar->setEnabled(false);
    refreshRoomTable();
    setRoomStarted(false);
    roomStarted = false;
    disconnectButton->setEnabled(false);
    startButton->setEnabled(true);
    roomNameEdit->setEnabled(true);
    roomPasswordEdit->setEnabled(true);
}

void DirectorDock::onCreateRoom() {
    // Switch back to guests view and focus room name
    if (bottomStack) bottomStack->setCurrentIndex(0);
    if (roomNameEdit) roomNameEdit->setFocus();
}

void DirectorDock::onSceneSelectorChanged(int scene) {
    QSettings settings("VDO.Ninja", "Studio");
    settings.setValue("programScene", scene);
}

void DirectorDock::onGuestOnAirToggled(const std::string& streamId, bool onAir) {
    emit guestOnAirToggled(streamId, onAir);
}

void DirectorDock::copyInviteLink(const QString& name, const QString& pushId) {
    // Build a guest (participant) link for the current room and copy it.
    if (!roomNameEdit || roomNameEdit->text().trimmed().isEmpty()) {
        QMessageBox::warning(this, tr("Copy Invite"),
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
    auto* tallyItem = new QTableWidgetItem(data.tally == 1 ? QObject::tr("Green") :
                                          data.tally == 2 ? QObject::tr("Red") : QObject::tr("Off"));
    tallyItem->setTextAlignment(Qt::AlignCenter);
    guestTable->setItem(row, 1, tallyItem);

    // Mute column
    auto* muteBtn = new QPushButton(data.mute ? QObject::tr("Unmute") : QObject::tr("Mute"), this);
    connect(muteBtn, &QPushButton::clicked, [this, data, muteBtn]() {
        // Text "Mute" means the guest is audible, so the click mutes it.
        bool willMute = (muteBtn->text() == QObject::tr("Mute"));
        if (vdoBridge_) {
            vdoBridge_->sendMicCommand(data.streamId, willMute ? "true" : "false");
        }
        muteBtn->setText(willMute ? QObject::tr("Unmute") : QObject::tr("Mute"));
    });
    guestTable->setCellWidget(row, 2, muteBtn);

    // Blind column
    auto* blindBtn = new QPushButton(data.blind ? QObject::tr("Unblind") : QObject::tr("Blind"), this);
    connect(blindBtn, &QPushButton::clicked, [this, data, blindBtn]() {
        // Text "Blind" means the guest camera is on, so the click turns it off.
        bool willBlind = (blindBtn->text() == QObject::tr("Blind"));
        if (vdoBridge_) {
            vdoBridge_->sendCameraCommand(data.streamId, willBlind);
        }
        blindBtn->setText(willBlind ? QObject::tr("Unblind") : QObject::tr("Blind"));
    });
    guestTable->setCellWidget(row, 3, blindBtn);

    // Bitrate column (read-only: the VDO.Ninja API has no per-guest bitrate command)
    auto* bitrateItem = new QTableWidgetItem(formatBitrate(static_cast<int>(data.bitrate)));
    bitrateItem->setTextAlignment(Qt::AlignCenter);
    guestTable->setItem(row, 4, bitrateItem);

    // Resolution column
    auto* resolutionItem = new QTableWidgetItem(formatResolution(data.resolution));
    resolutionItem->setTextAlignment(Qt::AlignCenter);
    guestTable->setItem(row, 5, resolutionItem);

    // On/Air column (toggle guest in/out of selected program scene)
    auto* onAirBtn = new QPushButton(data.tally > 0 ? QObject::tr("On Air") : QObject::tr("Off Air"), this);
    connect(onAirBtn, &QPushButton::clicked, [this, data, onAirBtn]() {
        bool willBeOnAir = (onAirBtn->text() == QObject::tr("Off Air"));
        if (vdoBridge_ && sceneSelectorSpin) {
            int scene = sceneSelectorSpin->value();
            vdoBridge_->sendAddSceneCommand(data.streamId, scene);
        }
        onAirBtn->setText(willBeOnAir ? QObject::tr("On Air") : QObject::tr("Off Air"));
    });
    guestTable->setCellWidget(row, 4, onAirBtn);

    // Kick column
    auto* kickBtn = new QPushButton(QObject::tr("Kick"), this);
    connect(kickBtn, &QPushButton::clicked, [this, data]() {
        if (vdoBridge_) {
            vdoBridge_->sendHangupCommand(data.streamId);
        }
        // Defer removal: removeRow deletes kickBtn itself, and deleting
        // the sender mid-emission can crash Qt. Queue it instead.
        QMetaObject::invokeMethod(this, [this, streamId = data.streamId]() {
            removeGuestRow(streamId);
        }, Qt::QueuedConnection);
    });
    guestTable->setCellWidget(row, 7, kickBtn);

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
    emit guestJoined(streamId, label);
}

void DirectorDock::onGuestLeft(const std::string& streamId) {
    removeGuestRow(streamId);
    emit guestLeft(streamId);
}

void DirectorDock::onTallyChanged(const std::string& streamId, int tally) {
    // Find the row for this streamId.
    for (int r = 0; r < guestTable->rowCount(); r++) {
        auto* nameItem = guestTable->item(r, 0);
        if (nameItem && nameItem->data(Qt::UserRole).toString() == QString::fromStdString(streamId)) {
            auto* tallyItem = guestTable->item(r, 1);
            if (tallyItem) {
                tallyItem->setText(tally == 1 ? QObject::tr("Green") :
                                  tally == 2 ? QObject::tr("Red") : QObject::tr("Off"));
                tallyItem->setTextAlignment(Qt::AlignCenter);
            }
            emit tallyChanged(streamId, tally);
            return;
        }
    }
}

void DirectorDock::onMicToggled(const std::string& streamId, bool mute) {
    // Find the row for this streamId.
    for (int r = 0; r < guestTable->rowCount(); r++) {
        auto* nameItem = guestTable->item(r, 0);
        if (nameItem && nameItem->data(Qt::UserRole).toString() == QString::fromStdString(streamId)) {
            auto* muteBtn = qobject_cast<QPushButton*>(guestTable->cellWidget(r, 2));
            if (muteBtn) {
                muteBtn->setText(mute ? QObject::tr("Unmute") : QObject::tr("Mute"));
            }
            emit micToggled(streamId, mute);
            return;
        }
    }
}

void DirectorDock::onBlindToggled(const std::string& streamId, bool blind) {
    // Find the row for this streamId.
    for (int r = 0; r < guestTable->rowCount(); r++) {
        auto* nameItem = guestTable->item(r, 0);
        if (nameItem && nameItem->data(Qt::UserRole).toString() == QString::fromStdString(streamId)) {
            auto* blindBtn = qobject_cast<QPushButton*>(guestTable->cellWidget(r, 3));
            if (blindBtn) {
                blindBtn->setText(blind ? QObject::tr("Unblind") : QObject::tr("Blind"));
            }
            emit blindToggled(streamId, blind);
            return;
        }
    }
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
            // Update the guest row by streamId.
            for (int r = 0; r < guestTable->rowCount(); r++) {
                if (guestTable->item(r, 0) &&
                    guestTable->item(r, 0)->data(Qt::UserRole).toString() == QString::fromStdString(streamId)) {
                    auto* tallyItem = guestTable->item(r, 1);
                    if (tallyItem) {
                        tallyItem->setText(info.isInProgram ? QObject::tr("Red") : QObject::tr("Green"));
                    }
                    auto* muteBtn = qobject_cast<QPushButton*>(guestTable->cellWidget(r, 2));
                    if (muteBtn) {
                        muteBtn->setText(info.isMuted ? QObject::tr("Unmute") : QObject::tr("Mute"));
                    }
                    auto* blindBtn = qobject_cast<QPushButton*>(guestTable->cellWidget(r, 3));
                    if (blindBtn) {
                        blindBtn->setText(info.isBlinded ? QObject::tr("Unblind") : QObject::tr("Blind"));
                    }
                    auto* bitrateItem = guestTable->item(r, 4);
                    if (bitrateItem) {
                        bitrateItem->setText(formatBitrate(info.bitrateKbps));
                    }
                    auto* resolutionItem = guestTable->item(r, 5);
                    if (resolutionItem) {
                        resolutionItem->setText(formatResolution(info.resolution));
                    }
                }
            }
        }, Qt::QueuedConnection);
    };
}

void DirectorDock::setVdoBridge(class VdoBridge* bridge) {
    vdoBridge_ = bridge;
}
