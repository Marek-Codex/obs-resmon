#pragma once

#include "resmon_ffi.h"

#include <QColor>
#include <QHash>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QString>

namespace SvgIcon {

inline QString take_str(char *p)
{
    if (!p) return {};
    QString s = QString::fromUtf8(p);
    resmon_free_string(p);
    return s;
}

inline QJsonObject parse_json_obj(char *raw)
{
    return QJsonDocument::fromJson(take_str(raw).toUtf8()).object();
}

inline QPainterPath build_path(const QString &ops_json, qreal ox, qreal oy, qreal size)
{
    QPainterPath path;
    path.setFillRule(Qt::OddEvenFill);
    const QJsonArray arr = QJsonDocument::fromJson(ops_json.toUtf8()).array();
    for (const auto &v : arr) {
        const QJsonObject o = v.toObject();
        const QString op = o["op"].toString();
        if (op == "move_to") {
            path.moveTo(ox + o["x"].toDouble() * size, oy + o["y"].toDouble() * size);
        } else if (op == "line_to") {
            path.lineTo(ox + o["x"].toDouble() * size, oy + o["y"].toDouble() * size);
        } else if (op == "cubic_to") {
            path.cubicTo(
                ox + o["x1"].toDouble() * size, oy + o["y1"].toDouble() * size,
                ox + o["x2"].toDouble() * size, oy + o["y2"].toDouble() * size,
                ox + o["x"].toDouble() * size, oy + o["y"].toDouble() * size);
        } else if (op == "close") {
            path.closeSubpath();
        }
    }
    return path;
}

inline QPixmap ui_pixmap(const QString &name, int px, const QColor &color)
{
    static QHash<QString, QPixmap> cache;
    const QString key = QString("%1|%2|%3").arg(name).arg(px).arg(color.name(QColor::HexArgb));
    if (!cache.contains(key)) {
        const QString ops = take_str(resmon_get_ui_icon_ops_json(name.toUtf8().constData()));
        QPixmap pm(px * 2, px * 2);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.scale(2.0, 2.0);
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawPath(build_path(ops, 0.0, 0.0, px));
        p.end();
        pm.setDevicePixelRatio(2.0);
        cache.insert(key, pm);
    }
    return cache.value(key);
}

inline QIcon ui_icon(const QString &name, int px, const QColor &color)
{
    return QIcon(ui_pixmap(name, px, color));
}

inline QIcon dot_icon(int px, const QColor &color, bool filled = true)
{
    static QHash<QString, QPixmap> cache;
    const QString key = QString("dot|%1|%2|%3").arg(px).arg(color.name(QColor::HexArgb)).arg(filled ? 1 : 0);
    if (!cache.contains(key)) {
        QPixmap pm(px * 2, px * 2);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.scale(2.0, 2.0);
        if (filled) {
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            p.drawEllipse(QRectF(1.0, 1.0, px - 2.0, px - 2.0));
        } else {
            p.setPen(QPen(color, 1.2));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(QRectF(1.5, 1.5, px - 3.0, px - 3.0));
        }
        p.end();
        pm.setDevicePixelRatio(2.0);
        cache.insert(key, pm);
    }
    return QIcon(cache.value(key));
}

} // namespace SvgIcon
