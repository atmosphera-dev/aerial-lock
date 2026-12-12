// SPDX-License-Identifier: LGPL-3.0-or-later
#include "ColorPlaneSurface.h"
#include <QPainter>
#include <QTest>

using InterActive::ColorPlaneSurface;

class ColorPlaneSurfaceTest : public QObject
{
    Q_OBJECT

private slots:
    void hueModels()
    {
        ColorPlaneSurface surface;
        surface.setSize(QSizeF(3, 3));
        surface.setHue(1.0 / 3);
        QCOMPARE(surface.model(), ColorPlaneSurface::Hsl);

        QImage image(3, 3, QImage::Format_RGB32);
        QPainter painter(&image);
        surface.paint(&painter);
        QCOMPARE(image.pixelColor(0, 0), QColor(Qt::black));
        QCOMPARE(image.pixelColor(2, 0), QColor(Qt::white));

        const auto rebuilds = surface.rebuildCount();
        surface.setModel(ColorPlaneSurface::Hsv);
        QCOMPARE(surface.rebuildCount(), rebuilds + 1);
        surface.setModel(ColorPlaneSurface::Hsv);
        QCOMPARE(surface.rebuildCount(), rebuilds + 1);
        surface.paint(&painter);
        QCOMPARE(image.pixelColor(0, 0), QColor(Qt::white));
        QCOMPARE(image.pixelColor(2, 0), QColor(Qt::green));
        QCOMPARE(image.pixelColor(0, 2), QColor(Qt::black));
        QCOMPARE(image.pixelColor(2, 2), QColor(Qt::black));

        surface.setHue(1.0);
        surface.paint(&painter);
        QCOMPARE(image.pixelColor(2, 0), QColor(Qt::red));
    }
};

QTEST_MAIN(ColorPlaneSurfaceTest)
#include "tst_color_plane_surface.moc"
