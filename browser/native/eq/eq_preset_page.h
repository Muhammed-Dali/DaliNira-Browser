#pragma once

#include "eq_preset_repository.h"

#include <QFutureWatcher>
#include <QHash>
#include <QPointer>
#include <QTimer>
#include <QWidget>

#include <memory>

class EqPresetCardModel;
class EqPresetCardView;
class EqPresetStore;
class QFrame;
class QLabel;
class QLineEdit;
class QPushButton;
class WebAudioEffectsController;
struct EqPresetCard;

// dalinira://eq-presets: every equalizer preset in one list, with filters. A
// click applies and saves a preset at once; for a few seconds it can be undone.
class EqPresetPage final : public QWidget {
  Q_OBJECT
  Q_PROPERTY(bool headphonesLoaded READ headphonesLoaded)
 public:
  // Embedded: inside a panel that already shows a title and a way back.
  explicit EqPresetPage(WebAudioEffectsController *controller, QWidget *parent = nullptr, bool embedded = false);
  ~EqPresetPage() override;
  bool headphonesLoaded() const { return headphones_ != nullptr; }

 signals:
  void backRequested();

 protected:
  void resizeEvent(QResizeEvent *event) override;

 private:
  enum class Filter { Favorites, All, Music, Headphones };
  enum class Editing { None, Save, Rename, Delete };
  enum class Scroll { Keep, ToUsed };

  void buildTopBar();
  void buildFilters();
  void buildEditor();
  void buildSearch();
  void buildList();
  void buildToast();

  // The sound.
  void choose(int row);
  void chooseMeasurement(int model, const QString &oldId, int index);
  void apply(const EqPreset &preset);
  void undo();
  void soundChanged();

  // What is on the screen.
  void setFilter(Filter filter);
  void chooseFilter(Filter filter);  // and remember it
  bool searching() const;
  void refreshCards(Scroll scroll);
  void refreshUsed();
  QVector<EqPresetCard> cards() const;
  EqPresetCard headphoneCard(int model, int index) const;
  int shownMeasurement(int model) const;
  void loadHeadphones();
  void headphonesArrived();
  void createBrandButtons();
  void setBrand(const QString &brand);
  void toggleFavorite(const QString &id);
  void openMenu(int row, const QPoint &globalPosition);
  void showToast();
  void hideToast();
  void placeToast();

  void startEditing(Editing what, int row = -1);
  void finishEditing(bool accepted);

  QPointer<WebAudioEffectsController> controller_;
  bool embedded_ = false;
  std::shared_ptr<EqPresetStore> store_;
  std::shared_ptr<const EqHeadphones> headphones_;
  QFutureWatcher<std::shared_ptr<const EqHeadphones>> headphoneLoad_;
  QStringList searchKeys_;            // one per headphone model
  QHash<QString, int> modelOf_;       // headphone preset id -> model
  QHash<int, int> chosenMeasurement_;  // model -> preset the user picked here

  Filter filter_ = Filter::All;
  QString brand_;
  EqPreset used_;  // an empty id: set by hand
  bool changingSound_ = false;
  struct {
    QString id;
    QVector<double> bands;
    int model = -1;  // another measurement was chosen for this headphone,
    QString oldFavorite, newFavorite;  // and the favourite followed it
  } undo_;
  QTimer toastTimer_;
  Editing editing_ = Editing::None;
  QString editedId_;

  EqPresetCardModel *model_ = nullptr;
  EqPresetCardView *list_ = nullptr;
  QLabel *usedText_ = nullptr;
  QPushButton *filterButtons_[4] = {};
  QLineEdit *search_ = nullptr;
  QWidget *brands_ = nullptr;
  QLabel *results_ = nullptr;
  QPushButton *saveCurrent_ = nullptr;
  QWidget *editor_ = nullptr;
  QLabel *editorText_ = nullptr;
  QLineEdit *nameEdit_ = nullptr;
  QPushButton *editorConfirm_ = nullptr;
  QLabel *error_ = nullptr;
  QLabel *empty_ = nullptr;
  QFrame *toast_ = nullptr;
  QLabel *toastText_ = nullptr;
  QPushButton *undoButton_ = nullptr;
};
