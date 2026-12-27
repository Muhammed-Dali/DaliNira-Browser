#pragma once

#include <QAbstractListModel>
#include <QListView>
#include <QVector>

// The rows on the EQ presets page: what they hold, how they are drawn, and
// how mouse and keyboard reach them. The page decides what a choice means.

struct EqPresetCard {
  QString id;
  QString name;
  QString detail;        // one short line under the name
  QVector<double> bands;
  QString source;        // headphones: whose measurement is shown
  bool hasMenu = false;  // other measurements, or rename and delete
  bool favorite = false;
};

class EqPresetCardModel final : public QAbstractListModel {
 public:
  enum Role { IdRole = Qt::UserRole, SelectedRole, FavoriteRole };

  using QAbstractListModel::QAbstractListModel;
  int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(cards_.size()); }
  QVariant data(const QModelIndex &index, int role) const override;

  void setCards(QVector<EqPresetCard> cards);
  void setSelectedId(const QString &id);
  const EqPresetCard &card(int row) const { return cards_.at(row); }
  int rowOf(const QString &id) const;
  // Some row names a measurement, so all rows leave that column free.
  bool hasSources() const { return hasSources_; }

 private:
  QVector<EqPresetCard> cards_;
  QString selectedId_;
  bool hasSources_ = false;
};

class EqPresetCardView final : public QListView {
  Q_OBJECT
 public:
  explicit EqPresetCardView(QWidget *parent = nullptr);

 signals:
  void chosen(int row);
  void favoriteToggled(int row);
  void menuRequested(int row, const QPoint &globalPosition);
  void renameRequested(int row);
  void deleteRequested(int row);

 protected:
  void resizeEvent(QResizeEvent *event) override;
  void focusInEvent(QFocusEvent *event) override;
  void keyPressEvent(QKeyEvent *event) override;
  void mousePressEvent(QMouseEvent *event) override;
  void mouseReleaseEvent(QMouseEvent *event) override;
  void contextMenuEvent(QContextMenuEvent *event) override;

 private:
  void updateGrid();
  void setFocusShown(bool shown);
  void openMenu(const QModelIndex &index);

  QPersistentModelIndex pressed_;
};
