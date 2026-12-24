#pragma once

#include <QtGui/QColor>
#include <QtGui/QIcon>
#include <QtGui/QPixmap>
#include <QtCore/QString>

// Line icons for the director dock and the guest tiles.
// The SVG files live in src/ui/icons and are built into the plugin as a
// resource: ":/vdoninja/icons/<name>.svg". The SVGs use currentColor; this
// loader replaces that with a real colour because Qt's SVG renderer does not
// resolve currentColor.
namespace DockIcons {

// Icon in the default text colour of the current theme.
QIcon icon(const QString& name, int size = 16);

// Icon in a given colour (for example white on a coloured button, or red for
// a destructive action).
QIcon icon(const QString& name, int size, const QColor& color);

// The same icon as a pixmap, for widgets that draw it themselves.
QPixmap pixmap(const QString& name, int size = 16);
QPixmap pixmap(const QString& name, int size, const QColor& color);

} // namespace DockIcons
