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

#include "core/RoomStateManager.hpp"
#include "core/VdoBridge.hpp"
#include "ui/DirectorDock.hpp"
#include "ui/GuestWall.hpp"

#include <QtCore/QSettings>
#include <QtCore/QVariant>

#include <QtWidgets/QComboBox>
#include <QtWidgets/QSpinBox>
#include <QtWidgets/QButtonGroup>

void DirectorDock::refreshShowCombos() {
    QSettings settings("VDO.Ninja", "Studio");
    auto fill = [&settings](QComboBox* combo, const QString& group) {
        if (!combo) return;
        const QString current = combo->currentText();
        combo->clear();
        settings.beginGroup(group);
        combo->addItems(settings.childGroups());
        settings.endGroup();
        if (!current.isEmpty()) combo->setCurrentText(current);
    };
    fill(rundownCombo_, QStringLiteral("rundowns"));
    fill(presetCombo_, QStringLiteral("presets"));
}

void DirectorDock::saveShow(const QString& group, QComboBox* combo) {
    if (!combo || combo->currentText().trimmed().isEmpty() || !roomStateManager_) return;
    const QString name = combo->currentText().trimmed();
    QVariantList list;
    for (const auto& pair : roomStateManager_->getAllGuests()) {
        const GuestInfo& g = pair.second;
        QVariantMap m;
        m[QStringLiteral("label")] = QString::fromStdString(g.label);
        m[QStringLiteral("slot")] = g.slot;
        m[QStringLiteral("muted")] = g.isMuted;
        m[QStringLiteral("blinded")] = g.isBlinded;
        m[QStringLiteral("onAir")] = onAirIds_.count(g.streamId) > 0;
        list.append(m);
    }
    QSettings settings("VDO.Ninja", "Studio");
    settings.beginGroup(group);
    settings.setValue(name + QStringLiteral("/guests"), list);
    settings.setValue(name + QStringLiteral("/scene"), sceneSelectorSpin ? sceneSelectorSpin->value() : 1);
    settings.setValue(name + QStringLiteral("/layout"), layoutGroup_ ? layoutGroup_->checkedId() : 0);
    settings.endGroup();
    refreshShowCombos();
    showBanner(QObject::tr("Saved %1 %2").arg(group.left(group.size() - 1), name));
}

void DirectorDock::loadShow(const QString& group, QComboBox* combo, bool full) {
    if (!combo || combo->currentText().trimmed().isEmpty() || !roomStateManager_ || !vdoBridge_) return;
    const QString name = combo->currentText().trimmed();
    QSettings settings("VDO.Ninja", "Studio");
    settings.beginGroup(group);
    const bool found = settings.contains(name + QStringLiteral("/scene"));
    const QVariantList list = settings.value(name + QStringLiteral("/guests")).toList();
    const int scene = settings.value(name + QStringLiteral("/scene"), 1).toInt();
    const int layout = settings.value(name + QStringLiteral("/layout"), 0).toInt();
    settings.endGroup();
    if (!found) {
        showBanner(QObject::tr("No saved %1 %2").arg(group.left(group.size() - 1), name));
        return;
    }
    if (sceneSelectorSpin) sceneSelectorSpin->setValue(scene);
    if (vdoBridge_->isDirectorActive()) vdoBridge_->sendLayoutCommand(layout);
    if (layoutGroup_ && layoutGroup_->button(layout)) layoutGroup_->button(layout)->setChecked(true);
    // Match saved guests by label: stream IDs change on reconnect.
    const auto all = roomStateManager_->getAllGuests();
    for (const QVariant& v : list) {
        const QVariantMap m = v.toMap();
        const std::string label = m[QStringLiteral("label")].toString().toStdString();
        for (const auto& pair : all) {
            if (pair.second.label != label) continue;
            const std::string id = pair.first;
            vdoBridge_->sendSetSlotCommand(id, m[QStringLiteral("slot")].toInt());
            if (full) {
                vdoBridge_->sendMicCommand(id, m[QStringLiteral("muted")].toBool() ? "true" : "false");
                vdoBridge_->sendCameraCommand(id, m[QStringLiteral("blinded")].toBool());
                const bool onAir = m[QStringLiteral("onAir")].toBool();
                vdoBridge_->sendSceneMembershipCommand(id, scene, onAir);
                if (wall_) wall_->setOnAir(id, onAir);
                setGuestOnAir(id, onAir);
            }
            break;
        }
    }
    showBanner(QObject::tr("Loaded %1 %2").arg(group.left(group.size() - 1), name));
}

void DirectorDock::onSaveRundown() { saveShow(QStringLiteral("rundowns"), rundownCombo_); }
void DirectorDock::onLoadRundown() { loadShow(QStringLiteral("rundowns"), rundownCombo_, true); }
void DirectorDock::onSavePreset() { saveShow(QStringLiteral("presets"), presetCombo_); }
void DirectorDock::onLoadPreset() { loadShow(QStringLiteral("presets"), presetCombo_, false); }
