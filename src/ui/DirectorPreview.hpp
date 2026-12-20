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

#pragma once

#include <obs.h>

#include <QWidget>

#include <mutex>

/// @brief Shows one OBS source (the Director page) inside a Qt widget.
///
/// Uses an OBS display (obs_display_t) bound to the widget's native window.
/// The Director page already receives every guest's video, so this shows all
/// guests without opening any extra connection to them. Mouse input is sent to
/// the page, so the Director controls work inside the dock.
class DirectorPreview : public QWidget {
    Q_OBJECT

public:
    explicit DirectorPreview(QWidget* parent = nullptr);
    ~DirectorPreview() override;

    /// @brief Show a source. The widget keeps its own reference. Pass nullptr
    ///        to detach. Safe to call while the display is drawing.
    void setSource(obs_source_t* source);

    QPaintEngine* paintEngine() const override { return nullptr; }
    QSize sizeHint() const override { return QSize(640, 360); }

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    static void drawCallback(void* data, uint32_t cx, uint32_t cy);

    void createDisplay();
    void destroyDisplay();
    void updateDisplaySize();

    /// Map a widget position to page pixels. Returns false when the point is
    /// outside the drawn picture.
    bool mapToSource(const QPointF& position, int& x, int& y) const;

    obs_display_t* display_ = nullptr;
    obs_source_t* source_ = nullptr;   ///< Strong reference, guarded by lock_
    mutable std::mutex lock_;
};
