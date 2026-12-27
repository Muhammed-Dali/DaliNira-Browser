#pragma once

#include <QPointF>
#include <QRect>
#include <QVector>

class QPainter;

// The small picture of an equalizer preset: five thin lines that follow its 32
// bands, each with a small fixed wave of its own.
namespace dalinira::eq {

// The size the picture is made for.
constexpr int kCurveWidth = 304, kCurveHeight = 58;

// One point per band for each line, inside `area`.
QVector<QVector<QPointF>> curveLines(const QVector<double> &bands, const QRect &area);

// The lines over a faint 0 dB line.
void paintCurve(QPainter &painter, const QRect &area, const QVector<double> &bands);

}  // namespace dalinira::eq
