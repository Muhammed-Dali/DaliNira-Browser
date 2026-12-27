#include "eq_curve.h"

#include <QColor>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace dalinira::eq {

namespace {
struct Line { QRgb color; double offset; double bandGain; double detailGain; double width; };
constexpr Line kLines[] = {
    {0xff35f467, -1.7, 1.00, 1.16, 1.28},
    {0xffd9ef3d, -0.3, 0.98, 1.02, 1.13},
    {0xff1680ff, 1.3, 0.92, 1.45, 1.08},
    {0xffc73ad9, 2.1, 0.88, 1.52, 1.02},
    {0xfff6f6f6, 2.3, 0.62, 0.82, 0.72},
};

double zeroLine(const QRect &area) { return area.center().y() + area.height() * 0.06; }

QPainterPath smoothPath(const QVector<QPointF> &points) {
  QPainterPath path;
  if (points.isEmpty()) return path;
  path.moveTo(points.first());
  for (int i = 1; i < points.size(); ++i) path.quadTo(points[i - 1], (points[i - 1] + points[i]) * 0.5);
  path.lineTo(points.last());
  return path;
}
}  // namespace

QVector<QVector<QPointF>> curveLines(const QVector<double> &bands, const QRect &area) {
  QVector<QVector<QPointF>> lines;
  const int last = int(bands.size()) - 1;
  for (int line = 0; line < int(std::size(kLines)); ++line) {
    const Line &look = kLines[line];
    QVector<QPointF> points;
    points.reserve(bands.size());
    for (int i = 0; i <= last; ++i) {
      const double band = bands[i], previous = bands[std::max(0, i - 1)], next = bands[std::min(last, i + 1)];
      const double structure = (next - previous) * 0.48 + (next - 2.0 * band + previous) * 0.72;
      const double micro = std::sin(i * (0.57 + line * 0.10) + line * 1.13) * 0.68 +
                           std::cos(i * (1.26 + line * 0.14) - line * 0.71) * 0.42;
      const double highDetail = i >= 15 ? std::sin((i - 15) * (1.32 + line * 0.13)) * 0.62 : 0.0;
      const double gain = band * look.bandGain + structure * 2.9 * look.detailGain + (micro + highDetail) * look.detailGain;
      points.append({area.left() + area.width() * i / double(std::max(1, last)),
                     std::clamp(zeroLine(area) - gain * area.height() / 21.0 + look.offset, area.top() + 2.0, area.bottom() - 2.0)});
    }
    lines.append(points);
  }
  return lines;
}

void paintCurve(QPainter &painter, const QRect &area, const QVector<double> &bands) {
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(QColor(0x30, 0x39, 0x40), 0.9));
  painter.drawLine(area.left(), int(zeroLine(area)), area.right(), int(zeroLine(area)));
  const auto lines = curveLines(bands, area);
  for (int line = 0; line < lines.size(); ++line) {
    painter.setPen(QPen(QColor(kLines[line].color), kLines[line].width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPath(smoothPath(lines[line]));
  }
  painter.restore();
}

}  // namespace dalinira::eq
