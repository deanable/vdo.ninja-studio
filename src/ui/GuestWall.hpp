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

#include <QImage>
#include <QPoint>
#include <QRect>
#include <QWidget>

#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

/// What a tile shows about one guest.
struct GuestTileState {
    std::string streamId;
    std::string label;
    bool muted = false;
    bool blinded = false;
    bool onAir = false;   ///< In the output scene (red border)
    int slot = 0;         ///< VDO.Ninja layout slot (0 = no slot)
    bool featured = false; ///< Highlight (solo video) for everyone
    bool hidden = false;  ///< Hidden from the room video
    int bitrateKbps = 0;
    float packetLossPct = 0.0f;
    std::string resolution;
};

/// @brief A wall of live guest tiles with an overlay toolbar on each tile.
///
/// One OBS display draws every tile, so there is only one native window. Each
/// tile shows a private browser_source with that guest's solo view. The name,
/// stats and toolbar are painted with QPainter into an image, uploaded as a
/// texture and drawn over the video. Clicks are hit-tested here.
class GuestWall : public QWidget {
    Q_OBJECT

public:
    /// Builds the solo view URL for a guest. Return an empty string to show
    /// the tile without video.
    using UrlFactory = std::function<std::string(const std::string& streamId,
                                                 const std::string& label)>;

    explicit GuestWall(QWidget* parent = nullptr);
    ~GuestWall() override;

    void setUrlFactory(UrlFactory factory);

    /// Turn the live video in the tiles on or off. Off keeps the overlay only.
    void setVideoEnabled(bool enabled);

    void addGuest(const GuestTileState& state);
    void updateGuest(const GuestTileState& state);
    void removeGuest(const std::string& streamId);
    void clear();
    std::vector<std::string> guestIds() const;
    /// Set the in-output state of one tile (red border) without sending a command.
    void setOnAir(const std::string& streamId, bool onAir);
    /// Mirror the shared selection (stream IDs) onto the tiles.
    void setSelectedIds(const std::vector<std::string>& ids);
    int guestCount() const;

    QPaintEngine* paintEngine() const override { return nullptr; }
    QSize sizeHint() const override { return QSize(640, 400); }

signals:
    void muteRequested(const std::string& streamId, bool mute);
    void blindRequested(const std::string& streamId, bool blind);
    void onAirRequested(const std::string& streamId, bool onAir);
    void kickRequested(const std::string& streamId);
    /// The user picked a slot for one guest (0 = no slot).
    void slotChangeRequested(const std::string& streamId, int slot);
    /// The user dropped guest A on guest B. The two slot numbers swap.
    void swapSlotsRequested(const std::string& streamA, int slotA,
                            const std::string& streamB, int slotB);
    /// The user asked to toggle the highlight (solo video) of one guest.
    void highlightRequested(const std::string& streamId);
    /// The user asked to copy the solo view link of one guest.
    void soloLinkRequested(const std::string& streamId, const std::string& label);
    /// The user asked to hide or unhide a guest in the room video.
    void hideRequested(const std::string& streamId, bool hide);
    /// The user gave a guest a new label.
    void renameRequested(const std::string& streamId, const std::string& label);
    /// The user clicked a tile body and changed the selection.
    void selectionChanged(const std::vector<std::string>& ids);
    void countChanged(int count);

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    /// The three tile overlay buttons. All other actions live in the More menu.
    enum Button {
        BtnMute = 0, BtnOnAir, BtnMore,
        BtnCount
    };
    /// Tile actions that are not drawn as buttons (More menu and clicks).
    enum Action {
        ActionBlind = 100, ActionHide, ActionKick, ActionHighlight,
        ActionCopyId, ActionCopySolo, ActionRename
    };

    struct Tile {
        GuestTileState state;
        obs_source_t* browser = nullptr;   ///< Strong reference, may be null
        QRect rect;                        ///< Device pixels
        QRect slotRect;                    ///< Slot badge in tile pixels
        QImage overlay;                    ///< Painted overlay, device pixels
        gs_texture_t* texture = nullptr;   ///< Graphics thread only
        uint64_t overlayGen = 0;           ///< Bumped when overlay changes
        uint64_t uploadedGen = 0;          ///< Generation held by texture
        bool dirty = true;
    };

    static void drawCallback(void* data, uint32_t cx, uint32_t cy);

    void createDisplay();
    void destroyDisplay();
    void updateDisplaySize();

    obs_source_t* makeBrowser(const std::string& streamId, const std::string& label) const;
    static void releaseBrowser(obs_source_t* browser);
    void relayout();
    void repaintOverlays();
    void paintOverlay(Tile& tile, bool hovered, int hoverButton,
                      bool dragged, bool dropTarget);
    void openSlotMenu(const GuestTileState& state);
    void openMoreMenu(const GuestTileState& state);
    void runTileAction(int action, const GuestTileState& state);
    void flushGraphics();

    static QRect buttonRect(const QSize& tile, int button);
    int tileAt(const QPoint& devicePos) const;
    int buttonAt(const Tile& tile, const QPoint& devicePos) const;
    QPoint toDevice(const QPointF& position) const;

    obs_display_t* display_ = nullptr;
    std::vector<std::unique_ptr<Tile>> tiles_;
    std::vector<gs_texture_t*> staleTextures_;  ///< Destroy on the graphics thread
    UrlFactory urlFactory_;
    bool videoEnabled_ = true;
    int hoverTile_ = -1;
    int hoverButton_ = -1;
    std::set<std::string> selectedIds_;  ///< Shared selection, by stream ID

    // Drag state: press a tile body, move to another tile, drop to swap slots.
    int pressTile_ = -1;
    QPoint pressDevice_;
    int dragTile_ = -1;
    int dragTarget_ = -1;
    bool dragging_ = false;

    mutable std::mutex lock_;
};
