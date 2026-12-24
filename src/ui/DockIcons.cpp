#include "DockIcons.hpp"

#include <QtCore/QFile>
#include <QtCore/QHash>
#include <QtCore/QByteArray>
#include <QtGui/QGuiApplication>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtGui/QPalette>
#include <QtGui/QScreen>
#include <QtSvg/QSvgRenderer>

namespace {

// Text colour of the current theme. Falls back to light grey when no
// application palette is available.
QColor themeColor()
{
    if (auto* app = qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        const QColor c = app->palette().color(QPalette::WindowText);
        if (c.isValid()) {
            // On a dark OBS theme this is near white; on a light theme it is
            // near black. Both read well on their own background.
            return c;
        }
    }
    return QColor(0xe8, 0xeb, 0xf0);
}

// Raw SVG text for one icon, read once from the resource.
const QByteArray& svgSource(const QString& name)
{
    static QHash<QString, QByteArray> cache;
    auto it = cache.find(name);
    if (it != cache.end()) {
        return it.value();
    }
    QFile file(QStringLiteral(":/vdoninja/icons/%1.svg").arg(name));
    QByteArray data;
    if (file.open(QIODevice::ReadOnly)) {
        data = file.readAll();
    }
    return *cache.insert(name, data);
}

} // namespace

namespace DockIcons {

QPixmap pixmap(const QString& name, int size, const QColor& color)
{
    const QByteArray& source = svgSource(name);
    if (source.isEmpty() || size <= 0) {
        return QPixmap();
    }

    // Render at the screen's pixel density so the 1.75 stroke stays crisp.
    qreal dpr = 1.0;
    if (auto* screen = QGuiApplication::primaryScreen()) {
        dpr = screen->devicePixelRatio();
    }
    if (dpr <= 0.0) {
        dpr = 1.0;
    }

    // Qt's SVG renderer does not resolve currentColor; use a real colour.
    QByteArray svg = source;
    svg.replace("currentColor", color.name(QColor::HexRgb).toLatin1());

    QSvgRenderer renderer(svg);
    if (!renderer.isValid()) {
        return QPixmap();
    }

    const int pixels = qMax(1, qRound(size * dpr));
    QImage image(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    renderer.render(&painter);
    painter.end();

    QPixmap result = QPixmap::fromImage(image);
    result.setDevicePixelRatio(dpr);
    return result;
}

QPixmap pixmap(const QString& name, int size)
{
    return pixmap(name, size, themeColor());
}

QIcon icon(const QString& name, int size, const QColor& color)
{
    QIcon result;
    const QPixmap pm = pixmap(name, size, color);
    if (!pm.isNull()) {
        result.addPixmap(pm, QIcon::Normal);
    }
    return result;
}

QIcon icon(const QString& name, int size)
{
    return icon(name, size, themeColor());
}

} // namespace DockIcons
