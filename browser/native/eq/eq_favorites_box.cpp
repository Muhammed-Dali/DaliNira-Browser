#include "eq_favorites_box.h"

#include "audio/web_audio_effects_controller.h"
#include "eq_preset_store.h"
#include "eq_used_preset.h"
#include "i18n/i18n.h"
#include "i18n/widget_i18n.h"

#include <QLabel>
#include <QPainter>
#include <QWheelEvent>

EqFavoritesBox::EqFavoritesBox(WebAudioEffectsController *controller, QLabel *label, QWidget *parent)
    : QComboBox(parent), controller_(controller), label_(label), store_(EqPresetStore::shared()) {
  setProperty(dalinira::i18n::kSkipRetranslationProperty, true);  // refresh() does it
  setFocusPolicy(Qt::StrongFocus);
  setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  setMinimumContentsLength(24);
  if (label_) label_->setBuddy(this);
  connect(this, &QComboBox::activated, this, [this](int index) {
    const QString id = itemData(index).toString();
    const auto preset = id.isEmpty() ? std::nullopt : store_->find(id);
    if (preset && controller_) useEqPreset(*store_, *controller_, id, preset->bands);
  });
  connect(store_.get(), &EqPresetStore::changed, this, &EqFavoritesBox::refresh);
  connect(store_.get(), &EqPresetStore::usedChanged, this, &EqFavoritesBox::refresh);
  if (controller_) connect(controller_, &WebAudioEffectsController::stateChanged, this, &EqFavoritesBox::refresh);
  refresh();
}

void EqFavoritesBox::wheelEvent(QWheelEvent *event) { event->ignore(); }

// The page's style sheet leaves the arrow out.
void EqFavoritesBox::paintEvent(QPaintEvent *event) {
  QComboBox::paintEvent(event);
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(QColor(0xffe4edf1), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  const QPointF arrow(width() - 15, height() / 2.0);
  painter.drawPolyline(QPolygonF({arrow + QPointF(-4, -2), arrow + QPointF(0, 2), arrow + QPointF(4, -2)}));
}

void EqFavoritesBox::refresh() {
  if (!controller_) return;
  const EqPreset used = usedEqPreset(*store_, *controller_);
  QVector<QPair<QString, QString>> entries;  // text, id
  int current = -1;
  for (const EqPreset &preset : store_->favoritePresets()) {
    if (preset.id == used.id) current = int(entries.size());
    const bool headphone = preset.id.endsWith(QLatin1String(".json"));
    entries.append({headphone ? QStringLiteral("%1 (%2)").arg(preset.name, EqPresetRepository::measurementSource(preset))
                              : preset.name, preset.id});
  }
  const bool any = !entries.isEmpty();
  if (current < 0) {
    // In use but no favourite: named at the top, nothing to choose.
    entries.prepend({used.name, QString()});
    current = 0;
  }
  bool same = entries.size() == count();
  for (int i = 0; same && i < count(); ++i) same = itemText(i) == entries[i].first && itemData(i).toString() == entries[i].second;
  if (!same) {
    clear();
    for (const auto &[text, id] : std::as_const(entries)) addItem(text, id);
  }
  setCurrentIndex(current);
  const QString name = I18n::text(QStringLiteral("eq.favorites"));
  setAccessibleName(name);
  setToolTip(name);
  setVisible(any);
  if (label_) label_->setVisible(any);
}
