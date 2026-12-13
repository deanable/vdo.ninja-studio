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
#include "core/VdoBridge.hpp"

DirectorDock::DirectorDock(QWidget* parent) : QWidget(parent),
    roomStarted(false),
    roomNameEdit(nullptr),
    roomPasswordEdit(nullptr),
    startButton(nullptr),
    disconnectButton(nullptr),
    copyInviteButton(nullptr),
    guestTable(nullptr)
{
    setWindowTitle(QObject::tr("VDO.Ninja Director"));
    auto* mainLayout = new QVBoxLayout(this);

    // --- Room Bar ---
    setupRoomBar();

    // --- Guest List ---
    setupGuestTable();

    mainLayout->addLayout(roomNameEdit ? roomNameEdit->parentWidget()->layout() : nullptr);
    mainLayout->addWidget(guestTable);
    setLayout(mainLayout);
}

DirectorDock::~DirectorDock() {
    // Clean up widgets
}

void DirectorDock::setupRoomBar() {
    auto* roomLayout = new QHBoxLayout();

    roomNameEdit = new QLineEdit(this);
    roomNameEdit->setPlaceholderText(QObject::tr("Room name"));
    roomLayout->addWidget(roomNameEdit);

    roomPasswordEdit = new QLineEdit(this);
    roomPasswordEdit->setPlaceholderText(QObject::tr("Password"));
    roomPasswordEdit->setEchoMode(QLineEdit::Password);
    roomLayout->addWidget(roomPasswordEdit);

    startButton = new QPushButton(QObject::tr("Start Room"), this);
    connect(startButton, &QPushButton::clicked, this, &DirectorDock::onStartRoom);
    roomLayout->addWidget(startButton);

    disconnectButton = new QPushButton(QObject::tr("Disconnect"), this);
    disconnectButton->setEnabled(false);
    connect(disconnectButton, &QPushButton::clicked, this, &DirectorDock::onDisconnect);
    roomLayout->addWidget(disconnectButton);

    copyInviteButton = new QPushButton(QObject::tr("Copy Invite"), this);
    connect(copyInviteButton, &QPushButton::clicked, this, &DirectorDock::onCopyInvite);
    roomLayout->addWidget(copyInviteButton);

    // Add stretch to push things left
    roomLayout->addStretch();

    // Set the room bar layout
    // We need to create a container widget for the room bar
    auto* roomContainer = new QWidget(this);
    roomContainer->setLayout(roomLayout);
}

void DirectorDock::setupGuestTable() {
    guestTable = new QTableWidget(0, 6, this);
    guestTable->setHorizontalHeaderLabels({
        QObject::tr("Name"),
        QObject::tr("Tally"),
        QObject::tr("Mute"),
        QObject::tr("Blind"),
        QObject::tr("Bitrate"),
        QObject::tr("Action")
    });
    guestTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    guestTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    guestTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
}

std::vector<VdoGuestSourceData> DirectorDock::getGuestData() const {
    return guests;
}

void DirectorDock::onStartRoom() {
    std::string name = roomNameEdit->text().toStdString();
    std::string password = roomPasswordEdit->text().toStdString();

    // TODO: Send start room command to VdoBridge
    // g_vdo_bridge->sendCommand(...);
    // g_vdo_bridge->guestJoined(...);

    roomStarted = true;
    disconnectButton->setEnabled(true);
    startButton->setEnabled(false);
}

void DirectorDock::onDisconnect() {
    roomStarted = false;
    disconnectButton->setEnabled(false);
    startButton->setEnabled(true);

    // TODO: Send stop room command
}

void DirectorDock::onCopyInvite() {
    // TODO: Copy room invite URL to clipboard
    // e.g. vdo.ninja/room?room=<name>&password=<pass>
}

void DirectorDock::addGuestRow(const VdoGuestSourceData& data) {
    int row = guestTable->rowCount();
    guestTable->insertRow(row);

    // Name column
    auto* nameItem = new QTableWidgetItem(QString::fromStdString(data.label));
    guestTable->setItem(row, 0, nameItem);

    // Tally column
    auto* tallyItem = new QTableWidgetItem();
    tallyItem->setTextAlignment(Qt::AlignCenter);
    guestTable->setItem(row, 1, tallyItem);

    // Mute column
    auto* muteBtn = new QPushButton(QObject::tr("Mute"), this);
    connect(muteBtn, &QPushButton::clicked, [this, row, &data]() {
        // TODO: Toggle mute for this guest
        // g_vdo_bridge->sendMicToggle(data.streamId, !data.mute);
    });
    guestTable->setCellWidget(row, 2, muteBtn);

    // Blind column
    auto* blindBtn = new QPushButton(QObject::tr("Blind"), this);
    connect(blindBtn, &QPushButton::clicked, [this, row, &data]() {
        // TODO: Toggle blind for this guest
        // g_vdo_bridge->sendBlindToggle(data.streamId, !data.blind);
    });
    guestTable->setCellWidget(row, 3, blindBtn);

    // Bitrate column
    auto* bitrateSlider = new QSlider(Qt::Horizontal, this);
    bitrateSlider->setRange(32, 1920);
    bitrateSlider->setValue(static_cast<int>(data.bitrate));
    connect(bitrateSlider, &QSlider::valueChanged, [this, row, bitrateSlider]() {
        int val = bitrateSlider->value();
        // TODO: Send bitrate change
        // g_vdo_bridge->sendBitrate(guests[row].streamId, val);
    });
    guestTable->setCellWidget(row, 4, bitrateSlider);

    // Kick column
    auto* kickBtn = new QPushButton(QObject::tr("Kick"), this);
    connect(kickBtn, &QPushButton::clicked, [this, row]() {
        // TODO: Kick this guest
        // g_vdo_bridge->sendKick(guests[row].streamId);
        removeGuestRow(guests[row].streamId);
    });
    guestTable->setCellWidget(row, 5, kickBtn);

    guests.push_back(data);
}

void DirectorDock::removeGuestRow(const std::string& streamId) {
    for (int i = 0; i < guests.size(); i++) {
        if (guests[i].streamId == streamId) {
            // Find the row in the table
            for (int r = 0; r < guestTable->rowCount(); r++) {
                auto* nameItem = guestTable->item(r, 0);
                if (nameItem && nameItem->text().toStdString() == guests[i].label) {
                    guestTable->removeRow(r);
                    guests.erase(guests.begin() + i);
                    return;
                }
            }
            guests.erase(guests.begin() + i);
            return;
        }
    }
}

void DirectorDock::refreshGuestTable() {
    // Rebuild table from current guests
    guestTable->setRowCount(0);
    guests.clear();
    // Will be populated as guests are added via RoomStateManager events
}

// Signal handlers for when RoomStateManager/VdoBridge events occur
void DirectorDock::onGuestJoined(const std::string& streamId, const std::string& label) {
    VdoGuestSourceData data;
    data.streamId = streamId;
    data.label = label;
    data.mute = false;
    data.blind = false;
    data.tally = 0;
    data.bitrate = 128.0f;
    data.packetLoss = 0.0f;
    data.resolution = "1280x720";
    addGuestRow(data);
    emit guestJoined(streamId, label);
}

void DirectorDock::onGuestLeft(const std::string& streamId) {
    removeGuestRow(streamId);
    emit guestLeft(streamId);
}

void DirectorDock::onTallyChanged(const std::string& streamId, int tally) {
    // Find and update the tally cell
    for (int r = 0; r < guestTable->rowCount(); r++) {
        auto* nameItem = guestTable->item(r, 0);
        if (nameItem && nameItem->text().toStdString().find(streamId) != std::string::npos) {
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
    // Find guest and update mute state
    for (int r = 0; r < guestTable->rowCount(); r++) {
        auto* nameItem = guestTable->item(r, 0);
        if (nameItem && nameItem->text().toStdString() == streamId) {
            // Update mute button state or UI
            emit micToggled(streamId, mute);
            return;
        }
    }
}

void DirectorDock::onBlindToggled(const std::string& streamId, bool blind) {
    // Find guest and update blind state
    for (int r = 0; r < guestTable->rowCount(); r++) {
        auto* nameItem = guestTable->item(r, 0);
        if (nameItem && nameItem->text().toStdString() == streamId) {
            emit blindToggled(streamId, blind);
            return;
        }
    }
}

void DirectorDock::onGuestKicked(const std::string& streamId) {
    removeGuestRow(streamId);
    emit guestKicked(streamId);
}

void DirectorDock::onBitrateChanged(const std::string& streamId, int bitrate) {
    // Find guest and update bitrate slider
    for (int r = 0; r < guestTable->rowCount(); r++) {
        auto* nameItem = guestTable->item(r, 0);
        if (nameItem && nameItem->text().toStdString() == streamId) {
            // Update slider value
            emit bitrateChanged(streamId, bitrate);
            return;
        }
    }
}