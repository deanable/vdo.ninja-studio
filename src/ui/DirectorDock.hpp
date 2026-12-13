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
#include <QtWidgets/QTableWidget>
#include <QtWidgets/QTableWidgetItem>
#include <QtWidgets/QGroupBox>
#include <QtWidgets/QFrame>
#include <QtWidgets/QSlider>
#include <QtWidgets/QHeaderView>
#include <vector>
#include <string>

#include "sources/VdoGuestSource.hpp"

class DirectorDock : public QWidget {
    Q_OBJECT
public:
    explicit DirectorDock(QWidget* parent = nullptr);
    ~DirectorDock();

    // Room control
    void setRoomName(const std::string& name);
    void setRoomPassword(const std::string& password);
    void setRoomStarted(bool started);

    // Guest list accessor
    std::vector<VdoGuestSourceData> getGuestData() const;

signals:
    void guestJoined(const std::string& streamId, const std::string& label);
    void guestLeft(const std::string& streamId);
    void tallyChanged(const std::string& streamId, int tally);
    void micToggled(const std::string& streamId, bool mute);
    void blindToggled(const std::string& streamId, bool blind);
    void guestKicked(const std::string& streamId);
    void bitrateChanged(const std::string& streamId, int bitrate);

private:
    // Room bar widgets
    QLineEdit* roomNameEdit;
    QLineEdit* roomPasswordEdit;
    QPushButton* startButton;
    QPushButton* disconnectButton;
    QPushButton* copyInviteButton;

    // Guest list table
    QTableWidget* guestTable;
    std::vector<VdoGuestSourceData> guests;

    // Room state
    bool roomStarted;

    // Helper methods
    void setupRoomBar();
    void setupGuestTable();
    void refreshGuestTable();
    void addGuestRow(const VdoGuestSourceData& data);
    void removeGuestRow(const std::string& streamId);

private slots:
    void onStartRoom();
    void onDisconnect();
    void onCopyInvite();

    // Signal handlers for when RoomStateManager/VdoBridge events occur
    void onGuestJoined(const std::string& streamId, const std::string& label);
    void onGuestLeft(const std::string& streamId);
    void onTallyChanged(const std::string& streamId, int tally);
    void onMicToggled(const std::string& streamId, bool mute);
    void onBlindToggled(const std::string& streamId, bool blind);
    void onGuestKicked(const std::string& streamId);
    void onBitrateChanged(const std::string& streamId, int bitrate);
};