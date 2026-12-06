#pragma once

#include <QHash>
#include <QIcon>
#include <QImage>
#include <QJsonObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <functional>

class QFrame;
class QHBoxLayout;
class QLabel;
class QMenu;
class QToolButton;
class QVBoxLayout;

namespace dalinira::engine {
class ExtensionRegistry;
struct ExtensionInfo;
}  // namespace dalinira::engine

namespace dalinira::layout {

// The toolbar's WebExtension area, as in Chrome: one button per pinned
// extension (icon, badge, title; left click runs its action, right click its
// menu) and the extensions (puzzle) button, whose panel lists every extension
// with pin and "more" (⋮) buttons. Unpinned extensions are reached only from
// that panel. Everything it shows comes from the ExtensionRegistry and the
// current tab's per-extension actions (setPageState); everything it does goes
// through Hooks, so it holds no engine logic of its own.
class ExtensionsToolbar : public QWidget {
  Q_OBJECT

 public:
  // One of DaliNira's own toolbar features (layout/toolbar_features.h), as
  // the panel lists it: pinned = its button is shown in the toolbar.
  struct Feature {
    QString key;
    QString name;
    QIcon icon;
  };

  struct Hooks {
    // The extension's toolbar action on the current page (its popup).
    std::function<void(const QString &id)> clickAction;
    std::function<void(const QString &id)> openOptions;
    std::function<void(const QString &id, bool enabled)> setEnabled;
    // Called only after the user confirmed the removal.
    std::function<void(const QString &id)> remove;
    // "Manage extension(s)": the extensions settings (id empty: all of them).
    std::function<void(const QString &id)> manage;
    // The removal confirmation; unset: a standard Yes/No dialog (No default).
    std::function<bool(QWidget *parent, const QString &title, const QString &text)> confirm;
    // Gives a toolbar button the navigation bar's look.
    std::function<void(QToolButton *)> configureButton;
    // DaliNira's own features listed under the extensions, in toolbar order;
    // their pins are the Settings > Features switches.
    std::function<QList<Feature>()> features;
    // Opens a feature from the panel (its button may be hidden).
    std::function<void(const QString &key)> activateFeature;
    // An extension's sidebar (sidebar_action) in this window: whether it is
    // open, and opening or closing it. Unset: no sidebar item.
    std::function<bool(const QString &id)> sidebarOpen;
    std::function<void(const QString &id, bool open)> setSidebarOpen;
  };

  ExtensionsToolbar(engine::ExtensionRegistry *registry, Hooks hooks, QWidget *parent = nullptr);
  ~ExtensionsToolbar() override;

  // The current tab: the actions its page reported (extension id → host
  // extension-action event) and whether extensions run in it. Where they do
  // not (DaliNira's own pages, Tor tabs), the buttons stay but are inactive
  // and their tooltip says why.
  void setPageState(const QHash<QString, QJsonObject> &actions, bool available, const QString &unavailableReason);
  // Rebuilds buttons and panel from the registry (names, pins, icons).
  void refresh();
  // Texts after a language change; colours after a theme change.
  void retranslate();

  // The extensions (puzzle) button. It is not part of this widget's layout:
  // the window places it (at the toolbar's right end, as in Chrome).
  QToolButton *menuButton() const { return menuButton_; }
  // The toolbar button of a pinned, shown extension, or nullptr.
  QToolButton *actionButton(const QString &id) const;
  // Ids of the extension buttons shown, in toolbar order.
  QStringList shownIds() const;
  // Where a notice for this extension hangs: its button, else the puzzle one.
  QWidget *anchorFor(const QString &id) const;
  bool pageAvailable() const { return available_; }

  // The extensions panel (puzzle button). showPanel() opens it under the
  // button; the panel is rebuilt each time it opens.
  void showPanel();
  QFrame *panel() const { return panel_; }
  // The extension's "more" (⋮) menu; the caller owns it.
  QMenu *createExtensionMenu(const QString &id, QWidget *parent);

  // A PNG icon of an extension-action event (empty if none or unusable).
  static QImage actionImage(const QJsonObject &action);

 signals:
  // An action icon was seen for an extension (tab icons of its pages).
  void actionIconSeen(const QString &id, const QImage &image);

 private:
  void rebuildButtons();
  void updateButton(QToolButton *button, const engine::ExtensionInfo &info);
  void rebuildPanel();
  void rebuildFeatureRows();
  void applyPanelStyle();
  void activate(const QString &id, QWidget *anchor);
  void showMenuFor(const QString &id, QWidget *anchor, const QPoint &globalPos);
  QPixmap buttonPixmap(const engine::ExtensionInfo &info, const QJsonObject &action, const QSize &size,
                       const QColor &textColor) const;
  QIcon extensionIcon(const engine::ExtensionInfo &info) const;
  QString tooltipFor(const engine::ExtensionInfo &info, const QJsonObject &action) const;

  QPointer<engine::ExtensionRegistry> registry_;
  Hooks hooks_;
  QHBoxLayout *layout_ = nullptr;
  QToolButton *menuButton_ = nullptr;
  QHash<QString, QToolButton *> buttons_;
  QStringList order_;
  QFrame *panel_ = nullptr;
  QVBoxLayout *panelRows_ = nullptr;
  QVBoxLayout *featureRows_ = nullptr;
  QLabel *panelTitle_ = nullptr;
  QLabel *panelNote_ = nullptr;
  QLabel *panelEmpty_ = nullptr;
  QLabel *featuresTitle_ = nullptr;
  QToolButton *panelManage_ = nullptr;
  QHash<QString, QJsonObject> actions_;
  // The last action each extension's page reported, so its button keeps its
  // icon on pages where extensions do not run (without the page's badge).
  QHash<QString, QJsonObject> remembered_;
  bool available_ = true;
  QString unavailableReason_;
};

}  // namespace dalinira::layout
