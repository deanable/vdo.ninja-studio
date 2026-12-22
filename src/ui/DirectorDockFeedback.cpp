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
#include "core/RoomStateManager.hpp"
#include "core/VdoBridge.hpp"
#include "ui/DirectorDock.hpp"

#include <QtCore/QSettings>
#include <QtCore/QStringList>
#include <QtWidgets/QCheckBox>

void DirectorDock::updateFeedbackDetector() {
    if (!feedbackDetector_) return;
    const bool feedOn = talkbackActive_ ||
                        (returnFeedCheck_ && returnFeedCheck_->isChecked());
    const bool guardOn = QSettings("VDO.Ninja", "Studio").value(kSettingFeedbackGuardEnabled, true).toBool();
    const bool shouldWatch = guardOn && feedOn && vdoBridge_ && vdoBridge_->isDirectorActive();
    if (!shouldWatch) {
        if (feedbackTimer_) feedbackTimer_->stop();
        feedbackDetector_->stop();
        return;
    }
    if (!feedbackDetector_->isRunning() && !feedbackDetector_->start()) {
        if (feedbackTimer_) feedbackTimer_->stop();
        return;
    }
    if (feedbackTimer_) feedbackTimer_->start();
}

void DirectorDock::onFeedbackTick() {
    if (!feedbackDetector_ || !feedbackDetector_->isRunning()) return;
    uint32_t hz = 0;
    float peakDb = 0.0f;
    float riseDb = 0.0f;
    if (feedbackDetector_->poll(hz, peakDb, riseDb)) {
        onFeedbackDetected(hz, peakDb, riseDb);
    }
}

void DirectorDock::onFeedbackDetected(uint32_t hz, float peakDb, float riseDb) {
    blog(LOG_WARNING,
         "[FeedbackDetector] feedback detected at %u Hz (peak %.1f dBFS, rise %.1f dB): "
         "Return Feed turned off",
         hz, peakDb, riseDb);
    // A trigger also cancels a held talkback so the release does not restore it.
    talkbackActive_ = false;
    if (returnFeedCheck_ && returnFeedCheck_->isChecked()) {
        returnFeedCheck_->setChecked(false);
    } else if (vdoBridge_ && vdoBridge_->isDirectorActive()) {
        vdoBridge_->setReturnFeedEnabled(false);
    }
    updateFeedbackDetector();
    showBanner(tr("Feedback detected (%1 Hz): Return Feed turned off").arg(hz));
}

QStringList DirectorDock::collectPreflightIssues() const {
    QStringList issues;
    const bool running = vdoBridge_ && vdoBridge_->isDirectorActive();
    if (!running) {
        issues << tr("Room is not running.");
    }
    if (roomStateManager_) {
        for (const auto& pair : roomStateManager_->getAllGuests()) {
            const GuestInfo& guest = pair.second;
            const QString name = QString::fromStdString(guest.label.empty() ? pair.first : guest.label);
            if (guest.isMuted) issues << tr("%1 is muted on VDO.Ninja.").arg(name);
            if (guest.isBlinded) issues << tr("%1 camera is off.").arg(name);
            if (onAirIds_.count(pair.first) == 0) {
                issues << tr("%1 is not in the output.").arg(name);
            }
            if (formatHealth(guest.bitrateKbps, guest.packetLossPct) == QStringLiteral("Poor")) {
                issues << tr("%1 has a Poor connection.").arg(name);
            }
        }
    }
    if (running && roomPasswordEdit) {
        const bool usesPassword = roomPasswordEdit->isVisible() &&
                                  !roomPasswordEdit->text().isEmpty();
        if (!usesPassword) {
            issues << tr("Room has no password.");
        }
    }
    if (returnFeedCheck_ && returnFeedCheck_->isChecked()) {
        issues << tr("Return Feed is on. Use headphones to prevent feedback.");
        if (vdo_guest_source_manager.anyGuestSourceMonitorOnly()) {
            issues << tr("Return Feed is on while a guest source is set to Listen (OBS Monitor Only). "
                      "Use headphones or turn Listen off to prevent feedback.");
        }
    }
    if (!obs_frontend_streaming_active() && !obs_frontend_recording_active()) {
        issues << tr("OBS is not streaming or recording.");
    }
    return issues;
}
