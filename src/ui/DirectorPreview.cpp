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

#include "ui/DirectorPreview.hpp"

#include <obs-module.h>

#include <QMouseEvent>
#include <QWheelEvent>
#include <QWindow>

#include <algorithm>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

uint32_t modifiersFor(Qt::KeyboardModifiers mods, Qt::MouseButtons buttons) {
    uint32_t result = 0;
    if (mods & Qt::ShiftModifier) result |= INTERACT_SHIFT_KEY;
    if (mods & Qt::ControlModifier) result |= INTERACT_CONTROL_KEY;
    if (mods & Qt::AltModifier) result |= INTERACT_ALT_KEY;
    if (buttons & Qt::LeftButton) result |= INTERACT_MOUSE_LEFT;
    if (buttons & Qt::MiddleButton) result |= INTERACT_MOUSE_MIDDLE;
    if (buttons & Qt::RightButton) result |= INTERACT_MOUSE_RIGHT;
    return result;
}

} // namespace

DirectorPreview::DirectorPreview(QWidget* parent) : QWidget(parent) {
    // The OBS display draws straight into the native window.
    setAttribute(Qt::WA_PaintOnScreen);
    setAttribute(Qt::WA_StaticContents);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_DontCreateNativeAncestors);
    setAttribute(Qt::WA_NativeWindow);
    setMouseTracking(true);
    setMinimumSize(320, 180);
}

DirectorPreview::~DirectorPreview() {
    destroyDisplay();
    setSource(nullptr);
}

void DirectorPreview::setSource(obs_source_t* source) {
    obs_source_t* fresh = source ? obs_source_get_ref(source) : nullptr;
    obs_source_t* old = nullptr;
    {
        std::lock_guard<std::mutex> guard(lock_);
        old = source_;
        source_ = fresh;
    }
    // The draw callback holds lock_ while it renders, so the old source is no
    // longer in use here.
    if (old) {
        obs_source_dec_showing(old);
        obs_source_release(old);
    }
    if (fresh) {
        obs_source_inc_showing(fresh);
    }
}

void DirectorPreview::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    createDisplay();
}

void DirectorPreview::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    destroyDisplay();
}

void DirectorPreview::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    updateDisplaySize();
}

void DirectorPreview::createDisplay() {
    if (display_ || !isVisible()) {
        return;
    }

    // Make sure the native window exists.
    winId();
    QWindow* handle = windowHandle();
    if (!handle) {
        return;
    }

    const qreal ratio = devicePixelRatioF();
    gs_init_data info = {};
    info.cx = static_cast<uint32_t>(std::max(1.0, width() * ratio));
    info.cy = static_cast<uint32_t>(std::max(1.0, height() * ratio));
    info.format = GS_BGRA;
    info.zsformat = GS_ZS_NONE;
#ifdef _WIN32
    info.window.hwnd = reinterpret_cast<HWND>(winId());
#endif

    display_ = obs_display_create(&info, 0x000000);
    if (!display_) {
        blog(LOG_WARNING, "[DirectorPreview] obs_display_create failed");
        return;
    }
    obs_display_add_draw_callback(display_, &DirectorPreview::drawCallback, this);
}

void DirectorPreview::destroyDisplay() {
    if (!display_) {
        return;
    }
    // Waits for a running draw callback to finish.
    obs_display_remove_draw_callback(display_, &DirectorPreview::drawCallback, this);
    obs_display_destroy(display_);
    display_ = nullptr;
}

void DirectorPreview::updateDisplaySize() {
    if (!display_) {
        return;
    }
    const qreal ratio = devicePixelRatioF();
    obs_display_resize(display_,
                       static_cast<uint32_t>(std::max(1.0, width() * ratio)),
                       static_cast<uint32_t>(std::max(1.0, height() * ratio)));
}

void DirectorPreview::drawCallback(void* data, uint32_t cx, uint32_t cy) {
    auto* self = static_cast<DirectorPreview*>(data);
    std::lock_guard<std::mutex> guard(self->lock_);
    obs_source_t* source = self->source_;
    if (!source || cx == 0 || cy == 0) {
        return;
    }

    const uint32_t sw = obs_source_get_width(source);
    const uint32_t sh = obs_source_get_height(source);
    if (sw == 0 || sh == 0) {
        return;
    }

    // Fit the page in the widget and keep its shape.
    const float scale = std::min(static_cast<float>(cx) / sw, static_cast<float>(cy) / sh);
    const int w = static_cast<int>(sw * scale);
    const int h = static_cast<int>(sh * scale);
    const int x = (static_cast<int>(cx) - w) / 2;
    const int y = (static_cast<int>(cy) - h) / 2;

    gs_viewport_push();
    gs_projection_push();
    gs_ortho(0.0f, static_cast<float>(sw), 0.0f, static_cast<float>(sh), -100.0f, 100.0f);
    gs_set_viewport(x, y, w, h);
    obs_source_video_render(source);
    gs_projection_pop();
    gs_viewport_pop();
}

bool DirectorPreview::mapToSource(const QPointF& position, int& x, int& y) const {
    std::lock_guard<std::mutex> guard(lock_);
    if (!source_) {
        return false;
    }
    const uint32_t sw = obs_source_get_width(source_);
    const uint32_t sh = obs_source_get_height(source_);
    if (sw == 0 || sh == 0) {
        return false;
    }

    // Same fit as drawCallback, in widget pixels.
    const float cx = static_cast<float>(width());
    const float cy = static_cast<float>(height());
    const float scale = std::min(cx / sw, cy / sh);
    const float offsetX = (cx - sw * scale) / 2.0f;
    const float offsetY = (cy - sh * scale) / 2.0f;

    const float px = (static_cast<float>(position.x()) - offsetX) / scale;
    const float py = (static_cast<float>(position.y()) - offsetY) / scale;
    if (px < 0.0f || py < 0.0f || px >= sw || py >= sh) {
        return false;
    }
    x = static_cast<int>(px);
    y = static_cast<int>(py);
    return true;
}

void DirectorPreview::mouseMoveEvent(QMouseEvent* event) {
    int x = 0;
    int y = 0;
    if (!mapToSource(event->position(), x, y)) {
        return;
    }
    obs_mouse_event e = {};
    e.modifiers = modifiersFor(event->modifiers(), event->buttons());
    e.x = x;
    e.y = y;
    std::lock_guard<std::mutex> guard(lock_);
    if (source_) {
        obs_source_send_mouse_move(source_, &e, false);
    }
}

void DirectorPreview::mousePressEvent(QMouseEvent* event) {
    int x = 0;
    int y = 0;
    if (!mapToSource(event->position(), x, y)) {
        return;
    }
    obs_mouse_event e = {};
    e.modifiers = modifiersFor(event->modifiers(), event->buttons());
    e.x = x;
    e.y = y;

    obs_mouse_button_type button = MOUSE_LEFT;
    if (event->button() == Qt::MiddleButton) button = MOUSE_MIDDLE;
    if (event->button() == Qt::RightButton) button = MOUSE_RIGHT;

    std::lock_guard<std::mutex> guard(lock_);
    if (source_) {
        obs_source_send_mouse_click(source_, &e, button, false, 1);
    }
}

void DirectorPreview::mouseReleaseEvent(QMouseEvent* event) {
    int x = 0;
    int y = 0;
    // A release outside the picture still has to reach the page.
    if (!mapToSource(event->position(), x, y)) {
        x = 0;
        y = 0;
    }
    obs_mouse_event e = {};
    e.modifiers = modifiersFor(event->modifiers(), event->buttons());
    e.x = x;
    e.y = y;

    obs_mouse_button_type button = MOUSE_LEFT;
    if (event->button() == Qt::MiddleButton) button = MOUSE_MIDDLE;
    if (event->button() == Qt::RightButton) button = MOUSE_RIGHT;

    std::lock_guard<std::mutex> guard(lock_);
    if (source_) {
        obs_source_send_mouse_click(source_, &e, button, true, 1);
    }
}

void DirectorPreview::wheelEvent(QWheelEvent* event) {
    int x = 0;
    int y = 0;
    if (!mapToSource(event->position(), x, y)) {
        return;
    }
    obs_mouse_event e = {};
    e.modifiers = modifiersFor(event->modifiers(), event->buttons());
    e.x = x;
    e.y = y;
    std::lock_guard<std::mutex> guard(lock_);
    if (source_) {
        obs_source_send_mouse_wheel(source_, &e, event->angleDelta().x(), event->angleDelta().y());
    }
}

void DirectorPreview::leaveEvent(QEvent* event) {
    QWidget::leaveEvent(event);
    obs_mouse_event e = {};
    std::lock_guard<std::mutex> guard(lock_);
    if (source_) {
        obs_source_send_mouse_move(source_, &e, true);
    }
}
