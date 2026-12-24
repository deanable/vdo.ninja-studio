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

#include "ui/GuestWall.hpp"

#include <obs-module.h>

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QFont>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QToolTip>
#include <QWidgetAction>
#include <QWindow>

#include "ui/DockIcons.hpp"

#include <algorithm>
#include <cmath>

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

constexpr int kGap = 6;           ///< Space between tiles, device pixels
constexpr int kMaxTiles = 20;
constexpr int kMaxSlot = 10;      ///< Slot choices in the slot menu

/// Slot colors, the same as the VDO.Ninja mixer uses.
QColor slotColor(int slot) {
    static const QColor colors[] = {
        QColor("#00AAAA"), QColor("#FF0000"), QColor("#0000FF"), QColor("#AA00AA"),
        QColor("#00FF00"), QColor("#AAAA00"), QColor("#AACC44"), QColor("#CCAA44"),
        QColor("#CC44AA"), QColor("#44AACC")};
    if (slot <= 0) {
        return QColor(0, 0, 0, 170);
    }
    return colors[(slot - 1) % 10];
}

/// Make a private, muted browser_source for one guest preview.
obs_source_t* createPreviewBrowser(const std::string& name, const std::string& url) {
    obs_data_t* props = obs_data_create();
    obs_data_set_string(props, "url", url.c_str());
    obs_data_set_bool(props, "reroute_audio", false);
    obs_data_set_bool(props, "is_local_file", false);
    obs_data_set_bool(props, "shutdown", false);
    obs_data_set_bool(props, "restart_when_active", false);
    obs_data_set_bool(props, "fps_custom", true);
    obs_data_set_int(props, "fps", 15);
    obs_data_set_int(props, "width", 640);
    obs_data_set_int(props, "height", 360);
    obs_source_t* browser = obs_source_create_private("browser_source", name.c_str(), props);
    obs_data_release(props);
    if (browser) {
        obs_source_set_muted(browser, true);
    }
    return browser;
}

QString formatStats(const GuestTileState& s) {
    QString text;
    if (!s.resolution.empty()) {
        text = QString::fromStdString(s.resolution);
    }
    if (s.bitrateKbps > 0) {
        if (!text.isEmpty()) {
            text += QStringLiteral("  ");
        }
        text += QString::number(s.bitrateKbps) + QStringLiteral(" kbps");
    }
    return text;
}

} // namespace

GuestWall::GuestWall(QWidget* parent) : QWidget(parent) {
    // The OBS display draws straight into the native window.
    setAttribute(Qt::WA_PaintOnScreen);
    setAttribute(Qt::WA_StaticContents);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_DontCreateNativeAncestors);
    setAttribute(Qt::WA_NativeWindow);
    setMouseTracking(true);
    setMinimumSize(320, 200);
}

GuestWall::~GuestWall() {
    destroyDisplay();
    clear();
    flushGraphics();
}

void GuestWall::setUrlFactory(UrlFactory factory) {
    urlFactory_ = std::move(factory);
}

int GuestWall::guestCount() const {
    std::lock_guard<std::mutex> guard(lock_);
    return static_cast<int>(tiles_.size());
}

// ===== Tile list =====

obs_source_t* GuestWall::makeBrowser(const std::string& streamId, const std::string& label) const {
    // Never call this with lock_ held: creating a source can enter the
    // graphics context, which the draw callback holds while it waits for lock_.
    if (!videoEnabled_ || !urlFactory_) {
        return nullptr;
    }
    const std::string url = urlFactory_(streamId, label);
    if (url.empty()) {
        return nullptr;
    }
    obs_source_t* browser = createPreviewBrowser("Guest Tile - " + label, url);
    if (!browser) {
        blog(LOG_WARNING, "[GuestWall] browser_source not available for %s", streamId.c_str());
        return nullptr;
    }
    obs_source_inc_showing(browser);
    return browser;
}

void GuestWall::releaseBrowser(obs_source_t* browser) {
    if (!browser) {
        return;
    }
    obs_source_dec_showing(browser);
    obs_data_t* settings = obs_data_create();
    obs_data_set_bool(settings, "shutdown", true);
    obs_source_update(browser, settings);
    obs_data_release(settings);
    obs_source_release(browser);
}

void GuestWall::setVideoEnabled(bool enabled) {
    std::vector<obs_source_t*> toRelease;
    std::vector<std::pair<std::string, std::string>> toCreate;
    {
        std::lock_guard<std::mutex> guard(lock_);
        if (videoEnabled_ == enabled) {
            return;
        }
        videoEnabled_ = enabled;
        for (auto& tile : tiles_) {
            if (enabled) {
                if (!tile->browser) {
                    toCreate.emplace_back(tile->state.streamId, tile->state.label);
                }
            } else if (tile->browser) {
                toRelease.push_back(tile->browser);
                tile->browser = nullptr;
            }
        }
    }
    for (obs_source_t* browser : toRelease) {
        releaseBrowser(browser);
    }
    for (const auto& entry : toCreate) {
        obs_source_t* browser = makeBrowser(entry.first, entry.second);
        if (!browser) {
            continue;
        }
        bool used = false;
        {
            std::lock_guard<std::mutex> guard(lock_);
            for (auto& tile : tiles_) {
                if (tile->state.streamId == entry.first && !tile->browser) {
                    tile->browser = browser;
                    used = true;
                    break;
                }
            }
        }
        if (!used) {
            releaseBrowser(browser);
        }
    }
}

void GuestWall::addGuest(const GuestTileState& state) {
    if (state.streamId.empty()) {
        return;
    }
    {
        std::lock_guard<std::mutex> guard(lock_);
        for (const auto& tile : tiles_) {
            if (tile->state.streamId == state.streamId) {
                return;
            }
        }
        if (tiles_.size() >= static_cast<size_t>(kMaxTiles)) {
            return;
        }
    }

    obs_source_t* browser = makeBrowser(state.streamId, state.label);

    int count = 0;
    bool added = false;
    {
        std::lock_guard<std::mutex> guard(lock_);
        bool duplicate = false;
        for (const auto& tile : tiles_) {
            if (tile->state.streamId == state.streamId) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate) {
            auto tile = std::make_unique<Tile>();
            tile->state = state;
            tile->browser = browser;
            tiles_.push_back(std::move(tile));
            added = true;
            count = static_cast<int>(tiles_.size());
            relayout();
            repaintOverlays();
        }
    }
    if (!added) {
        releaseBrowser(browser);
        return;
    }
    emit countChanged(count);
}
void GuestWall::updateGuest(const GuestTileState& state) {
    std::lock_guard<std::mutex> guard(lock_);
    for (auto& tile : tiles_) {
        if (tile->state.streamId == state.streamId) {
            const bool onAir = tile->state.onAir;
            tile->state = state;
            tile->state.onAir = onAir;
            tile->dirty = true;
            repaintOverlays();
            return;
        }
    }
}

void GuestWall::removeGuest(const std::string& streamId) {
    std::unique_ptr<Tile> removed;
    int count = 0;
    {
        std::lock_guard<std::mutex> guard(lock_);
        for (size_t i = 0; i < tiles_.size(); ++i) {
            if (tiles_[i]->state.streamId == streamId) {
                removed = std::move(tiles_[i]);
                tiles_.erase(tiles_.begin() + static_cast<long>(i));
                break;
            }
        }
        if (!removed) {
            return;
        }
        if (removed->texture) {
            staleTextures_.push_back(removed->texture);
            removed->texture = nullptr;
        }
        hoverTile_ = -1;
        hoverButton_ = -1;
        pressTile_ = -1;
        dragTile_ = -1;
        dragTarget_ = -1;
        dragging_ = false;
        selectedIds_.erase(streamId);
        count = static_cast<int>(tiles_.size());
        relayout();
        repaintOverlays();
    }
    releaseBrowser(removed->browser);
    removed->browser = nullptr;
    emit countChanged(count);
}

std::vector<std::string> GuestWall::guestIds() const {
    std::lock_guard<std::mutex> guard(lock_);
    std::vector<std::string> ids;
    for (const auto& tile : tiles_) {
        ids.push_back(tile->state.streamId);
    }
    return ids;
}

void GuestWall::setOnAir(const std::string& streamId, bool onAir) {
    std::lock_guard<std::mutex> guard(lock_);
    for (auto& tile : tiles_) {
        if (tile->state.streamId == streamId && tile->state.onAir != onAir) {
            tile->state.onAir = onAir;
            tile->dirty = true;
        }
    }
    repaintOverlays();
}

void GuestWall::setSelectedIds(const std::vector<std::string>& ids) {
    std::lock_guard<std::mutex> guard(lock_);
    selectedIds_.clear();
    selectedIds_.insert(ids.begin(), ids.end());
    for (auto& tile : tiles_) {
        tile->dirty = true;
    }
    repaintOverlays();
}

void GuestWall::clear() {
    std::vector<std::unique_ptr<Tile>> removed;
    {
        std::lock_guard<std::mutex> guard(lock_);
        removed.swap(tiles_);
        for (auto& tile : removed) {
            if (tile->texture) {
                staleTextures_.push_back(tile->texture);
                tile->texture = nullptr;
            }
        }
        hoverTile_ = -1;
        hoverButton_ = -1;
        pressTile_ = -1;
        dragTile_ = -1;
        dragTarget_ = -1;
        dragging_ = false;
    }
    for (auto& tile : removed) {
        releaseBrowser(tile->browser);
        tile->browser = nullptr;
    }
    emit countChanged(0);
}

void GuestWall::flushGraphics() {
    std::vector<gs_texture_t*> stale;
    {
        std::lock_guard<std::mutex> guard(lock_);
        stale.swap(staleTextures_);
    }
    if (stale.empty()) {
        return;
    }
    obs_enter_graphics();
    for (gs_texture_t* texture : stale) {
        gs_texture_destroy(texture);
    }
    obs_leave_graphics();
}

// ===== Display =====

void GuestWall::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    createDisplay();
}

void GuestWall::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    destroyDisplay();
}

void GuestWall::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    updateDisplaySize();
    std::lock_guard<std::mutex> guard(lock_);
    relayout();
    repaintOverlays();
}

void GuestWall::createDisplay() {
    if (display_ || !isVisible()) {
        return;
    }
    winId();
    if (!windowHandle()) {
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

    display_ = obs_display_create(&info, 0x1a1a1a);
    if (!display_) {
        blog(LOG_WARNING, "[GuestWall] obs_display_create failed");
        return;
    }
    obs_display_add_draw_callback(display_, &GuestWall::drawCallback, this);
    {
        std::lock_guard<std::mutex> guard(lock_);
        relayout();
        repaintOverlays();
    }
}

void GuestWall::destroyDisplay() {
    if (!display_) {
        return;
    }
    // Waits for a running draw callback to finish.
    obs_display_remove_draw_callback(display_, &GuestWall::drawCallback, this);
    obs_display_destroy(display_);
    display_ = nullptr;

    // The textures belong to the graphics context, so free them there.
    std::vector<gs_texture_t*> owned;
    {
        std::lock_guard<std::mutex> guard(lock_);
        for (auto& tile : tiles_) {
            if (tile->texture) {
                owned.push_back(tile->texture);
                tile->texture = nullptr;
                tile->uploadedGen = 0;
            }
        }
        owned.insert(owned.end(), staleTextures_.begin(), staleTextures_.end());
        staleTextures_.clear();
    }
    if (!owned.empty()) {
        obs_enter_graphics();
        for (gs_texture_t* texture : owned) {
            gs_texture_destroy(texture);
        }
        obs_leave_graphics();
    }
}

void GuestWall::updateDisplaySize() {
    if (!display_) {
        return;
    }
    const qreal ratio = devicePixelRatioF();
    obs_display_resize(display_,
                       static_cast<uint32_t>(std::max(1.0, width() * ratio)),
                       static_cast<uint32_t>(std::max(1.0, height() * ratio)));
}

// ===== Layout (call with lock_ held) =====

void GuestWall::relayout() {
    const int count = static_cast<int>(tiles_.size());
    if (count == 0) {
        return;
    }
    const qreal ratio = devicePixelRatioF();
    const int areaW = static_cast<int>(width() * ratio);
    const int areaH = static_cast<int>(height() * ratio);

    // Pick the column count that gives the largest 16:9 tiles.
    int bestCols = 1;
    int bestW = 0;
    for (int cols = 1; cols <= count; ++cols) {
        const int rows = (count + cols - 1) / cols;
        const int cellW = (areaW - kGap * (cols + 1)) / cols;
        const int cellH = (areaH - kGap * (rows + 1)) / rows;
        const int tileW = std::min(cellW, cellH * 16 / 9);
        if (tileW > bestW) {
            bestW = tileW;
            bestCols = cols;
        }
    }
    if (bestW < 32) {
        bestW = 32;
    }
    const int tileW = bestW;
    const int tileH = tileW * 9 / 16;
    const int rows = (count + bestCols - 1) / bestCols;

    // Center the block of tiles in the area.
    const int blockW = bestCols * tileW + (bestCols - 1) * kGap;
    const int blockH = rows * tileH + (rows - 1) * kGap;
    const int originX = std::max(0, (areaW - blockW) / 2);
    const int originY = std::max(0, (areaH - blockH) / 2);

    for (int i = 0; i < count; ++i) {
        const int col = i % bestCols;
        const int row = i / bestCols;
        QRect rect(originX + col * (tileW + kGap), originY + row * (tileH + kGap), tileW, tileH);
        if (tiles_[static_cast<size_t>(i)]->rect != rect) {
            tiles_[static_cast<size_t>(i)]->rect = rect;
            tiles_[static_cast<size_t>(i)]->dirty = true;
        }
    }
}

// ===== Overlay painting (call with lock_ held) =====

QRect GuestWall::buttonRect(const QSize& tile, int button) {
    const int barH = std::max(26, tile.height() / 7);
    const int pad = std::max(3, barH / 8);
    // Three buttons on one row: Mute, On air, More.
    const int totalW = tile.width() - pad * (BtnCount + 1);
    const int w = totalW / BtnCount;
    const int y = tile.height() - barH + pad / 2;
    return QRect(pad + button * (w + pad), y, w, barH - pad);
}

void GuestWall::repaintOverlays() {
    for (size_t i = 0; i < tiles_.size(); ++i) {
        Tile& tile = *tiles_[i];
        if (!tile.dirty && !tile.overlay.isNull()) {
            continue;
        }
        const int index = static_cast<int>(i);
        paintOverlay(tile, index == hoverTile_, index == hoverTile_ ? hoverButton_ : -1,
                     index == dragTile_, index == dragTarget_);
    }
}

void GuestWall::paintOverlay(Tile& tile, bool hovered, int hoverButton,
                             bool dragged, bool dropTarget) {
    const QSize size = tile.rect.size();
    if (size.width() < 8 || size.height() < 8) {
        return;
    }
    if (tile.overlay.size() != size) {
        tile.overlay = QImage(size, QImage::Format_ARGB32_Premultiplied);
    }
    tile.overlay.fill(Qt::transparent);

    QPainter p(&tile.overlay);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const GuestTileState& s = tile.state;
    const int unit = std::max(10, size.height() / 14);   // text height driver
    QFont font = p.font();
    font.setPixelSize(unit);
    font.setBold(true);
    p.setFont(font);
    const QFontMetrics fm(font);
    const int pad = std::max(4, unit / 3);

    auto chip = [&](const QRect& r, const QColor& fill, const QColor& text, const QString& label) {
        p.setPen(Qt::NoPen);
        p.setBrush(fill);
        p.drawRoundedRect(r, r.height() / 4.0, r.height() / 4.0);
        p.setPen(text);
        p.drawText(r, Qt::AlignCenter, label);
    };

    // Border: red when the guest is in the output, green when not.
    {
        const int border = std::max(3, unit / 3);
        QPen pen(s.onAir ? QColor(225, 45, 45) : QColor(45, 190, 90));
        pen.setWidth(border);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRect(border / 2, border / 2, size.width() - border, size.height() - border));
    }

    // Selection border: blue, just inside the output border so both stay visible.
    if (selectedIds_.count(tile.state.streamId)) {
        const int outer = std::max(3, unit / 3);
        const int sel = std::max(3, unit / 4);
        QPen pen(QColor(70, 150, 255));
        pen.setWidth(sel);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        const int inset = outer + sel / 2;
        p.drawRect(QRect(inset, inset, size.width() - inset * 2, size.height() - inset * 2));
    }

    // Drag feedback: dim the dragged tile, outline the drop target.
    if (dragged) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 110));
        p.drawRect(QRect(0, 0, size.width(), size.height()));
    }
    if (dropTarget) {
        const int border = std::max(4, unit / 2);
        p.setPen(QPen(Qt::white, border));
        p.setBrush(QColor(255, 255, 255, 45));
        p.drawRect(QRect(border / 2, border / 2, size.width() - border, size.height() - border));
    }

    QFont small = font;
    small.setBold(false);
    small.setPixelSize(std::max(9, unit * 4 / 5));
    p.setFont(small);
    const QFontMetrics sfm(small);

    // Slot chip, top left, in the slot color of the mixer.
    const QString slotText = s.slot > 0 ? QStringLiteral("SLOT %1").arg(s.slot)
                                        : QStringLiteral("NO SLOT");
    QRect slotRect(pad, pad, sfm.horizontalAdvance(slotText) + pad * 2,
                   sfm.height() + pad / 2);
    chip(slotRect, slotColor(s.slot), Qt::white, slotText);
    tile.slotRect = slotRect;

    // Name chip, to the right of the slot chip.
    p.setFont(font);
    const int nameX = slotRect.right() + pad;
    const QString name = fm.elidedText(QString::fromStdString(s.label.empty() ? s.streamId : s.label),
                                       Qt::ElideRight, std::max(24, size.width() / 2));
    QRect nameRect(nameX, pad, fm.horizontalAdvance(name) + pad * 2, fm.height() + pad / 2);
    chip(nameRect, QColor(0, 0, 0, 170), Qt::white, name);

    // State badges next to the name.
    int badgeX = nameRect.right() + pad;
    auto badge = [&](const QString& label, const QColor& fill) {
        QRect r(badgeX, pad, fm.horizontalAdvance(label) + pad * 2, fm.height() + pad / 2);
        chip(r, fill, Qt::white, label);
        badgeX = r.right() + pad;
    };
    if (s.onAir) {
        badge(QStringLiteral("ON AIR"), QColor(210, 40, 40, 230));
    }
    if (s.featured) {
        badge(QStringLiteral("HIGHLIGHT"), QColor(170, 130, 0, 230));
    }
    if (s.hidden) {
        badge(QStringLiteral("HIDDEN"), QColor(90, 90, 90, 230));
    }
    if (s.muted) {
        badge(QStringLiteral("MUTED"), QColor(200, 120, 0, 230));
    }
    if (s.blinded) {
        badge(QStringLiteral("CAM OFF"), QColor(200, 120, 0, 230));
    }

    // Stats chip, top right.
    p.setFont(small);
    const QString stats = formatStats(s);
    if (!stats.isEmpty()) {
        QRect r(size.width() - pad - (sfm.horizontalAdvance(stats) + pad * 2), pad,
                sfm.horizontalAdvance(stats) + pad * 2, sfm.height() + pad / 2);
        const bool lossy = s.packetLossPct >= 3.0f;
        chip(r, lossy ? QColor(190, 40, 40, 200) : QColor(0, 0, 0, 150),
             Qt::white, stats);
    }

    // Three-button toolbar along the bottom edge, only while the mouse is over the tile.
    if (hovered) {
        const int barH = std::max(26, size.height() / 7);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 150));
        p.drawRect(QRect(0, size.height() - barH, size.width(), barH));

        QFont barFont = small;
        barFont.setPixelSize(std::max(8, unit * 7 / 10));
        p.setFont(barFont);

        const QString labels[BtnCount] = {
            s.muted ? QStringLiteral("Unmute") : QStringLiteral("Mute"),
            s.onAir ? QStringLiteral("Off air") : QStringLiteral("On air"),
            QStringLiteral("More")};
        // The icon shows the current state: mic / mic-off, on-air / off-air.
        const QString icons[BtnCount] = {
            s.muted ? QStringLiteral("mic-off") : QStringLiteral("mic"),
            s.onAir ? QStringLiteral("on-air") : QStringLiteral("off-air"),
            QStringLiteral("ellipsis")};
        const bool active[BtnCount] = {s.muted, s.onAir, false};
        const QFontMetrics bfm(barFont);
        const int iconPx = std::max(10, barFont.pixelSize() + 2);
        const int iconGap = std::max(2, iconPx / 5);

        for (int b = 0; b < BtnCount; ++b) {
            QColor fill(60, 60, 60, 235);
            if (active[b]) {
                if (b == BtnOnAir) {
                    fill = QColor(210, 40, 40, 240);
                } else {
                    fill = QColor(200, 120, 0, 240);
                }
            }
            if (b == hoverButton) {
                fill = fill.lighter(140);
            }
            const QRect r = buttonRect(size, b);
            p.setPen(Qt::NoPen);
            p.setBrush(fill);
            p.drawRoundedRect(r, r.height() / 4.0, r.height() / 4.0);

            // Icon and text on one centred row. The text stays if the button
            // is too narrow for both.
            const int textW = bfm.horizontalAdvance(labels[b]);
            const bool showIcon = (iconPx + iconGap + textW) <= r.width() - 4;
            const int contentW = showIcon ? iconPx + iconGap + textW : textW;
            int x = r.left() + (r.width() - contentW) / 2;
            if (showIcon) {
                const QPixmap pm = DockIcons::pixmap(icons[b], iconPx, Qt::white);
                if (!pm.isNull()) {
                    p.drawPixmap(QPoint(x, r.top() + (r.height() - iconPx) / 2), pm);
                }
                x += iconPx + iconGap;
            }
            p.setPen(Qt::white);
            p.drawText(QRect(x, r.top(), r.right() - x + 1, r.height()),
                       Qt::AlignVCenter | Qt::AlignLeft, labels[b]);
        }
    }

    p.end();
    tile.dirty = false;
    ++tile.overlayGen;
}

// ===== Drawing (graphics thread) =====

void GuestWall::drawCallback(void* data, uint32_t cx, uint32_t cy) {
    UNUSED_PARAMETER(cx);
    UNUSED_PARAMETER(cy);
    auto* self = static_cast<GuestWall*>(data);

    // Free textures of removed tiles here, where the graphics context is ours.
    std::vector<gs_texture_t*> stale;
    {
        std::lock_guard<std::mutex> guard(self->lock_);
        stale.swap(self->staleTextures_);
    }
    for (gs_texture_t* texture : stale) {
        gs_texture_destroy(texture);
    }

    std::lock_guard<std::mutex> guard(self->lock_);
    gs_effect_t* effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);

    for (auto& tilePtr : self->tiles_) {
        Tile& tile = *tilePtr;
        const QRect r = tile.rect;
        if (r.width() < 8 || r.height() < 8) {
            continue;
        }

        // Video.
        if (tile.browser) {
            const uint32_t sw = obs_source_get_width(tile.browser);
            const uint32_t sh = obs_source_get_height(tile.browser);
            if (sw > 0 && sh > 0) {
                gs_viewport_push();
                gs_projection_push();
                gs_ortho(0.0f, static_cast<float>(sw), 0.0f, static_cast<float>(sh), -100.0f, 100.0f);
                gs_set_viewport(r.x(), r.y(), r.width(), r.height());
                obs_source_video_render(tile.browser);
                gs_projection_pop();
                gs_viewport_pop();
            }
        }

        // Overlay texture.
        if (!tile.overlay.isNull() && tile.uploadedGen != tile.overlayGen) {
            if (tile.texture) {
                gs_texture_destroy(tile.texture);
                tile.texture = nullptr;
            }
            const uint8_t* bits = tile.overlay.constBits();
            tile.texture = gs_texture_create(static_cast<uint32_t>(tile.overlay.width()),
                                             static_cast<uint32_t>(tile.overlay.height()),
                                             GS_BGRA, 1, &bits, 0);
            tile.uploadedGen = tile.overlayGen;
        }
        if (tile.texture && effect) {
            gs_viewport_push();
            gs_projection_push();
            gs_ortho(0.0f, static_cast<float>(r.width()), 0.0f, static_cast<float>(r.height()),
                     -100.0f, 100.0f);
            gs_set_viewport(r.x(), r.y(), r.width(), r.height());

            gs_blend_state_push();
            gs_enable_blending(true);
            // The image is premultiplied.
            gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);

            gs_eparam_t* image = gs_effect_get_param_by_name(effect, "image");
            gs_effect_set_texture(image, tile.texture);
            while (gs_effect_loop(effect, "Draw")) {
                gs_draw_sprite(tile.texture, 0, static_cast<uint32_t>(r.width()),
                               static_cast<uint32_t>(r.height()));
            }

            gs_blend_state_pop();
            gs_projection_pop();
            gs_viewport_pop();
        }
    }
}

// ===== Mouse =====

QPoint GuestWall::toDevice(const QPointF& position) const {
    const qreal ratio = devicePixelRatioF();
    return QPoint(static_cast<int>(position.x() * ratio), static_cast<int>(position.y() * ratio));
}

int GuestWall::tileAt(const QPoint& devicePos) const {
    for (size_t i = 0; i < tiles_.size(); ++i) {
        if (tiles_[i]->rect.contains(devicePos)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int GuestWall::buttonAt(const Tile& tile, const QPoint& devicePos) const {
    const QPoint local = devicePos - tile.rect.topLeft();
    for (int b = 0; b < BtnCount; ++b) {
        if (buttonRect(tile.rect.size(), b).contains(local)) {
            return b;
        }
    }
    return -1;
}

void GuestWall::mouseMoveEvent(QMouseEvent* event) {
    const QPoint device = toDevice(event->position());
    std::lock_guard<std::mutex> guard(lock_);

    // Drag a tile onto another tile to swap their slots.
    if (pressTile_ >= 0 && (event->buttons() & Qt::LeftButton)) {
        if (!dragging_) {
            if ((device - pressDevice_).manhattanLength() < 6) {
                return;
            }
            dragging_ = true;
            dragTile_ = pressTile_;
            dragTarget_ = -1;
            setCursor(Qt::ClosedHandCursor);
        }
        int target = tileAt(device);
        if (target == dragTile_) {
            target = -1;
        }
        if (target != dragTarget_) {
            if (dragTarget_ >= 0 && dragTarget_ < static_cast<int>(tiles_.size())) {
                tiles_[static_cast<size_t>(dragTarget_)]->dirty = true;
            }
            if (dragTile_ >= 0 && dragTile_ < static_cast<int>(tiles_.size())) {
                tiles_[static_cast<size_t>(dragTile_)]->dirty = true;
            }
            dragTarget_ = target;
            if (dragTarget_ >= 0) {
                tiles_[static_cast<size_t>(dragTarget_)]->dirty = true;
            }
            repaintOverlays();
        }
        return;
    }

    const int tileIndex = tileAt(device);
    const int button = tileIndex >= 0 ? buttonAt(*tiles_[static_cast<size_t>(tileIndex)], device) : -1;
    bool overSlot = false;
    if (tileIndex >= 0 && button < 0) {
        const Tile& tile = *tiles_[static_cast<size_t>(tileIndex)];
        overSlot = tile.slotRect.isValid() && tile.slotRect.contains(device - tile.rect.topLeft());
    }
    if (tileIndex != hoverTile_ || button != hoverButton_) {
        if (hoverTile_ >= 0 && hoverTile_ < static_cast<int>(tiles_.size())) {
            tiles_[static_cast<size_t>(hoverTile_)]->dirty = true;
        }
        hoverTile_ = tileIndex;
        hoverButton_ = button;
        if (hoverTile_ >= 0) {
            tiles_[static_cast<size_t>(hoverTile_)]->dirty = true;
        }
        repaintOverlays();
    }
    setCursor(button >= 0 || overSlot ? Qt::PointingHandCursor : Qt::ArrowCursor);
}

void GuestWall::leaveEvent(QEvent* event) {
    QWidget::leaveEvent(event);
    std::lock_guard<std::mutex> guard(lock_);
    if (hoverTile_ >= 0 && hoverTile_ < static_cast<int>(tiles_.size())) {
        tiles_[static_cast<size_t>(hoverTile_)]->dirty = true;
    }
    hoverTile_ = -1;
    hoverButton_ = -1;
    repaintOverlays();
    if (!dragging_) {
        setCursor(Qt::ArrowCursor);
    }
}

void GuestWall::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        return;
    }
    const QPoint device = toDevice(event->position());

    GuestTileState state;
    int button = -1;
    bool slotClick = false;
    {
        std::lock_guard<std::mutex> guard(lock_);
        const int tileIndex = tileAt(device);
        if (tileIndex < 0) {
            return;
        }
        Tile& tile = *tiles_[static_cast<size_t>(tileIndex)];
        button = buttonAt(tile, device);
        state = tile.state;
        if (button < 0) {
            if (tile.slotRect.isValid() && tile.slotRect.contains(device - tile.rect.topLeft())) {
                slotClick = true;
            } else {
                // Press on the tile body: a drag may start to swap slots.
                pressTile_ = tileIndex;
                pressDevice_ = device;
                dragging_ = false;
                dragTile_ = -1;
                dragTarget_ = -1;
                return;
            }
        } else if (button == BtnOnAir) {
            // Show the new state at once. The next poll corrects it if the
            // command did not take effect.
            tile.state.onAir = !tile.state.onAir;
            tile.dirty = true;
            repaintOverlays();
        } else if (button == BtnMute) {
            tile.state.muted = !tile.state.muted;
            tile.dirty = true;
            repaintOverlays();
        }
        // Hide and Blind change only when the page confirms the new state.
    }

    if (slotClick) {
        openSlotMenu(state);
        return;
    }
    if (button == BtnMore) {
        openMoreMenu(state);
        return;
    }
    runTileAction(button, state);
}

void GuestWall::openMoreMenu(const GuestTileState& state) {
    QMenu menu(this);
    auto add = [&menu](int action, const QString& text, const QString& iconName) {
        QAction* item = menu.addAction(text);
        if (!iconName.isEmpty()) item->setIcon(DockIcons::icon(iconName));
        item->setData(action);
        return item;
    };
    add(ActionBlind, state.blinded ? tr("Camera on") : tr("Camera off"), QStringLiteral("camera-off"));
    add(ActionHide, state.hidden ? tr("Show in room") : tr("Hide from room"), QStringLiteral("eye-off"));
    add(ActionHighlight, state.featured ? tr("Unhighlight") : tr("Highlight"), QStringLiteral("star"));
    menu.addSeparator();
    add(ActionCopyId, tr("Copy stream ID"), QStringLiteral("hash"));
    add(ActionCopySolo, tr("Copy solo link"), QStringLiteral("link"));
    add(ActionRename, tr("Rename\u2026"), QStringLiteral("pencil"));
    menu.addSeparator();

    // Kick is destructive: red text and red icon, alone below a separator. It asks first.
    int pending = -1;
    auto* kickAction = new QWidgetAction(&menu);
    auto* kickButton = new QPushButton(tr("Kick from room"), &menu);
    kickButton->setIcon(DockIcons::icon(QStringLiteral("user-minus"), 16,
                                        QColor(QStringLiteral("#ff6b6b"))));
    kickButton->setFlat(true);
    kickButton->setFocusPolicy(Qt::NoFocus);
    kickButton->setStyleSheet(QStringLiteral(
        "QPushButton { color: #ff6b6b; font-weight: bold; text-align: left;"
        " padding: 5px 24px 5px 12px; border: none; background: transparent; }"
        "QPushButton:hover { background-color: #3a3a3a; }"));
    kickAction->setData(ActionKick);
    kickAction->setDefaultWidget(kickButton);
    menu.addAction(kickAction);
    connect(kickButton, &QPushButton::clicked, &menu, [&menu, &pending]() {
        pending = ActionKick;
        menu.close();
    });

    QAction* chosen = menu.exec(QCursor::pos());
    const int action = pending >= 0 ? pending : (chosen ? chosen->data().toInt() : -1);
    if (action >= 0) {
        runTileAction(action, state);
    }
}

void GuestWall::runTileAction(int action, const GuestTileState& state) {
    switch (action) {
    case BtnMute:
        emit muteRequested(state.streamId, !state.muted);
        break;
    case BtnOnAir:
        emit onAirRequested(state.streamId, !state.onAir);
        break;
    case ActionBlind:
        emit blindRequested(state.streamId, !state.blinded);
        break;
    case ActionHide:
        emit hideRequested(state.streamId, !state.hidden);
        break;
    case ActionHighlight: {
        {
            std::lock_guard<std::mutex> guard(lock_);
            for (auto& tile : tiles_) {
                if (tile->state.streamId == state.streamId) {
                    tile->state.featured = !tile->state.featured;
                    tile->dirty = true;
                    break;
                }
            }
            repaintOverlays();
        }
        emit highlightRequested(state.streamId);
        break;
    }
    case ActionCopyId:
        QApplication::clipboard()->setText(QString::fromStdString(state.streamId));
        QToolTip::showText(QCursor::pos(), tr("Stream ID copied"), this);
        break;
    case ActionCopySolo:
        emit soloLinkRequested(state.streamId, state.label);
        break;
    case ActionRename: {
        bool ok = false;
        const QString current = QString::fromStdString(state.label);
        const QString text = QInputDialog::getText(this, tr("Rename guest"),
                                                   tr("New name:"), QLineEdit::Normal,
                                                   current, &ok);
        const QString newName = text.trimmed();
        if (ok && !newName.isEmpty() && newName != current) {
            {
                std::lock_guard<std::mutex> guard(lock_);
                for (auto& tile : tiles_) {
                    if (tile->state.streamId == state.streamId) {
                        tile->state.label = newName.toStdString();
                        tile->dirty = true;
                        break;
                    }
                }
                repaintOverlays();
            }
            emit renameRequested(state.streamId, newName.toStdString());
        }
        break;
    }
    case ActionKick: {
        const QString who = QString::fromStdString(state.label.empty() ? state.streamId : state.label);
        if (QMessageBox::question(this, tr("Kick from room"),
                                  tr("Kick %1 from the room?").arg(who),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes) {
            emit kickRequested(state.streamId);
        }
        break;
    }
    default:
        break;
    }
}

void GuestWall::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        return;
    }
    std::string idA;
    std::string idB;
    int slotA = 0;
    int slotB = 0;
    bool clickedTile = false;
    bool selectionChangedNow = false;
    std::vector<std::string> newSelection;
    {
        std::lock_guard<std::mutex> guard(lock_);
        if (!dragging_) {
            // A press and release on the tile body without a drag selects the guest.
            clickedTile = true;
            const int clicked = pressTile_;
            pressTile_ = -1;
            dragTile_ = -1;
            dragTarget_ = -1;
            if (clicked >= 0 && clicked < static_cast<int>(tiles_.size())) {
                const std::string& id = tiles_[static_cast<size_t>(clicked)]->state.streamId;
                const bool toggle = (event->modifiers() & Qt::ControlModifier) != 0;
                if (!toggle) {
                    selectedIds_.clear();
                    selectedIds_.insert(id);
                } else if (selectedIds_.count(id)) {
                    selectedIds_.erase(id);
                } else {
                    selectedIds_.insert(id);
                }
                for (auto& tile : tiles_) {
                    tile->dirty = true;
                }
                repaintOverlays();
                for (const auto& tile : tiles_) {
                    if (selectedIds_.count(tile->state.streamId)) {
                        newSelection.push_back(tile->state.streamId);
                    }
                }
                selectionChangedNow = true;
            }
        } else {
            const int dragged = dragTile_;
            const int target = dragTarget_;
            if (dragged >= 0 && dragged != target &&
                dragged < static_cast<int>(tiles_.size()) &&
                target >= 0 && target < static_cast<int>(tiles_.size())) {
                Tile& a = *tiles_[static_cast<size_t>(dragged)];
                Tile& b = *tiles_[static_cast<size_t>(target)];
                idA = a.state.streamId;
                slotA = a.state.slot;
                idB = b.state.streamId;
                slotB = b.state.slot;
                // Show the swapped slot numbers at once. The next poll corrects them.
                a.state.slot = slotB;
                b.state.slot = slotA;
                a.dirty = true;
                b.dirty = true;
            }
            if (dragTile_ >= 0 && dragTile_ < static_cast<int>(tiles_.size())) {
                tiles_[static_cast<size_t>(dragTile_)]->dirty = true;
            }
            if (dragTarget_ >= 0 && dragTarget_ < static_cast<int>(tiles_.size())) {
                tiles_[static_cast<size_t>(dragTarget_)]->dirty = true;
            }
            pressTile_ = -1;
            dragTile_ = -1;
            dragTarget_ = -1;
            dragging_ = false;
            repaintOverlays();
        }
    }
    if (clickedTile) {
        if (selectionChangedNow) {
            emit selectionChanged(newSelection);
        }
        return;
    }
    setCursor(Qt::ArrowCursor);
    if (!idA.empty() && !idB.empty()) {
        emit swapSlotsRequested(idA, slotA, idB, slotB);
    }
}

void GuestWall::openSlotMenu(const GuestTileState& state) {
    QMenu menu(this);
    QAction* none = menu.addAction(tr("No slot"));
    none->setCheckable(true);
    none->setChecked(state.slot == 0);
    none->setData(0);
    for (int slot = 1; slot <= kMaxSlot; ++slot) {
        QAction* action = menu.addAction(tr("Slot %1").arg(slot));
        action->setCheckable(true);
        action->setChecked(state.slot == slot);
        action->setData(slot);
    }
    QAction* chosen = menu.exec(QCursor::pos());
    if (!chosen) {
        return;
    }
    const int slot = chosen->data().toInt();
    {
        std::lock_guard<std::mutex> guard(lock_);
        for (auto& tile : tiles_) {
            if (tile->state.streamId == state.streamId) {
                tile->state.slot = slot;
                tile->dirty = true;
                break;
            }
        }
        repaintOverlays();
    }
    emit slotChangeRequested(state.streamId, slot);
}
