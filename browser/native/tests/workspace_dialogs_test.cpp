// Settings › Workspaces and containers and the windows that add, rename and
// delete: texts are never cut (languages, themes, font sizes, narrow page),
// keyboard and accessible names, and what is stored. With
// DALINIRA_WORKSPACE_DIALOGS_SHOTS=<directory> it also saves pictures.
#include "core/browser_profile_service.h"
#include "i18n/i18n.h"
#include "i18n/language_manager.h"
#include "layout/browser_layout.h"
#include "settings/settings_page.h"
#include "settings/workspace_dialogs.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QScrollArea>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>

#include <functional>
#include <iostream>

using dalinira::core::WorkspaceRegistry;
using dalinira::engine::ContainerRegistry;
using dalinira::i18n::LanguageManager;
using dalinira::settings_ui::IdentityDialog;
using dalinira::settings_ui::IdentityWindow;
using Kind = IdentityDialog::Kind;

namespace {

int failures = 0;
QString where;

#define EXPECT(condition)                                                                        \
  do {                                                                                           \
    if (!(condition)) {                                                                          \
      std::cerr << "[FAIL] line " << __LINE__ << " " << where.toStdString() << ": " #condition "\n"; \
      ++failures;                                                                                \
    }                                                                                            \
  } while (false)
#define REQUIRE(condition)   \
  do {                       \
    EXPECT(condition);       \
    if (!(condition)) return; \
  } while (false)

void settle() {
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  for (int i = 0; i < 4; ++i) QCoreApplication::processEvents();
}

void press(QWidget *widget, int key) {
  QKeyEvent down(QEvent::KeyPress, key, Qt::NoModifier), up(QEvent::KeyRelease, key, Qt::NoModifier);
  QCoreApplication::sendEvent(widget, &down);
  QCoreApplication::sendEvent(widget, &up);
}

void picture(QWidget *widget, const QString &name) {
  const QString directory = qEnvironmentVariable("DALINIRA_WORKSPACE_DIALOGS_SHOTS");
  if (directory.isEmpty() || !QDir().mkpath(directory)) return;
  EXPECT(widget->grab().save(QStringLiteral("%1/%2-%3.png").arg(directory, name, where)));
}

// Every visible text has the room it needs, and nothing leaves its parent.
void nothingIsCut(QWidget *root) {
  for (auto *button : root->findChildren<QPushButton *>()) {
    if (!button->isVisible() || button->text().isEmpty()) continue;
    if (button->width() < button->sizeHint().width() || button->height() < button->fontMetrics().height()) {
      std::cerr << "  button \"" << button->text().toStdString() << "\"\n";
      EXPECT(!"button text is cut");
    }
  }
  for (auto *label : root->findChildren<QLabel *>()) {
    if (!label->isVisible() || label->text().isEmpty() || label->text().startsWith(QLatin1Char('<'))) continue;
    const int height = label->wordWrap() ? label->heightForWidth(label->width()) : label->sizeHint().height();
    const int width = label->wordWrap() ? 0 : label->sizeHint().width();
    if (label->height() < height || label->width() < width) {
      std::cerr << "  label \"" << label->text().toStdString() << "\"\n";
      EXPECT(!"label text is cut");
    }
  }
  for (auto *child : root->findChildren<QWidget *>())
    if (child->isVisible() && !child->isWindow() && child->parentWidget()->inherits("QWidget") &&
        (qobject_cast<QPushButton *>(child) || qobject_cast<QComboBox *>(child) || qobject_cast<QLineEdit *>(child)))
      EXPECT(child->parentWidget()->rect().contains(child->geometry()));
}

// Opens a modal window with `open` and hands it to `use`.
void whileOpen(const std::function<void()> &open, const std::function<void(QDialog *)> &use) {
  bool seen = false;
  QTimer look;
  QObject::connect(&look, &QTimer::timeout, [&] {
    auto *window = qobject_cast<QDialog *>(QApplication::activeModalWidget());
    if (!window || seen) return;
    seen = true;
    look.stop();
    settle();
    use(window);
    if (window->isVisible()) window->reject();
  });
  look.start(1);
  open();
  EXPECT(seen);
}

struct Fixture {
  QTemporaryDir directory;
  BrowserProfileService profile{directory.path(), nullptr, nullptr, false};
  ContainerRegistry containers;
  QStringList containerCalls;
  std::unique_ptr<SettingsPage> page;

  Fixture() {
    containers.replace({{1, QStringLiteral("Kişisel"), QStringLiteral("yellow"), QStringLiteral("circle")},
                        {2, QStringLiteral("İş"), QStringLiteral("orange"), QStringLiteral("circle")}});
    registry()->setEnabled(true);
    SettingsPage::Hooks hooks;
    hooks.containerRegistry = [this] { return &containers; };
    hooks.workspaceRegistry = [this] { return registry(); };
    hooks.workspaceTabCount = [](const QUuid &) { return 3; };
    hooks.containerTabCount = [](int) { return 4; };
    hooks.addContainer = [this](const QString &name, const QString &color) {
      containerCalls << QStringLiteral("add %1 %2").arg(name, color);
    };
    hooks.updateContainer = [this](int id, const QString &name, const QString &color, const QString &) {
      containerCalls << QStringLiteral("update %1 %2 %3").arg(id).arg(name, color);
    };
    hooks.deleteContainer = [this](int id, std::function<void(bool)> done) {
      containerCalls << QStringLiteral("delete %1").arg(id);
      done(true);
    };
    page = std::make_unique<SettingsPage>(&profile, std::move(hooks));
    page->resize(1100, 1000);
    page->setCategory(SettingsPage::Category::Containers);
    page->show();
    settle();
  }
  WorkspaceRegistry *registry() { return profile.workspaces(); }
  template <typename T>
  T *find(const char *name) {
    auto *found = page->findChild<T *>(QString::fromLatin1(name));
    if (!found) {
      std::cerr << "missing " << name << std::endl;
      std::exit(1);
    }
    return found;
  }
  void click(const char *name) { find<QPushButton>(name)->click(); }
};

QLineEdit *edit(QDialog *window, const char *name) { return window->findChild<QLineEdit *>(QString::fromLatin1(name)); }
QComboBox *combo(QDialog *window, const char *name) { return window->findChild<QComboBox *>(QString::fromLatin1(name)); }
QPushButton *accept(QDialog *window) { return window->findChild<QPushButton *>(QStringLiteral("identity-accept")); }

void workspaces() {
  where = QStringLiteral("workspaces");
  Fixture f;
  const QUuid general = f.registry()->first().id;
  // Add: nothing to confirm without a name; the keyboard is enough.
  whileOpen([&] { f.click("workspaces-add-button"); }, [&](QDialog *window) {
    EXPECT(window->objectName() == QLatin1String("workspaceNameDialog"));
    EXPECT(window->width() >= 420);
    EXPECT(edit(window, "identity-name")->hasFocus());
    EXPECT(!accept(window)->isEnabled() && accept(window)->text() == I18n::text(QStringLiteral("workspaces.create")));
    press(edit(window, "identity-name"), Qt::Key_Return);
    EXPECT(window->isVisible());
    edit(window, "identity-name")->setText(QStringLiteral("   "));
    EXPECT(!accept(window)->isEnabled());
    edit(window, "identity-name")->setText(QStringLiteral(" okul "));
    EXPECT(accept(window)->isEnabled() && edit(window, "identity-icon")->placeholderText() == QLatin1String("O"));
    edit(window, "identity-icon")->setText(QStringLiteral("ab"));
    EXPECT(!accept(window)->isEnabled());
    edit(window, "identity-icon")->setText(QStringLiteral("📚"));
    EXPECT(accept(window)->isEnabled());
    combo(window, "identity-color")->setCurrentIndex(combo(window, "identity-color")->findData(QStringLiteral("red")));
    combo(window, "identity-container")->setCurrentIndex(combo(window, "identity-container")->findData(2));
    press(edit(window, "identity-name"), Qt::Key_Return);
    EXPECT(!window->isVisible());
  });
  REQUIRE(f.registry()->workspaces().size() == 2);
  auto school = f.registry()->workspaces().last();
  EXPECT(school.name == QLatin1String("okul") && school.icon == QStringLiteral("📚") &&
         school.color == QLatin1String("red") && school.defaultContainer == 2);
  auto *list = f.find<QListWidget>("workspaces-list");
  EXPECT(list->currentItem() && list->currentItem()->data(Qt::UserRole).toUuid() == school.id);
  EXPECT(list->currentItem()->data(Qt::AccessibleTextRole).toString().contains(QStringLiteral("İş")));

  // Rename: Escape changes nothing; what another window changed stays.
  whileOpen([&] { f.click("workspaces-rename-button"); }, [&](QDialog *window) {
    EXPECT(accept(window)->text() == I18n::text(QStringLiteral("common.save")));
    EXPECT(edit(window, "identity-name")->selectedText() == QLatin1String("okul"));
    edit(window, "identity-name")->setText(QStringLiteral("x"));
    press(edit(window, "identity-name"), Qt::Key_Escape);
    EXPECT(!window->isVisible());
  });
  EXPECT(*f.registry()->find(school.id) == school);
  whileOpen([&] { f.click("workspaces-rename-button"); }, [&](QDialog *window) {
    auto elsewhere = school;
    elsewhere.color = QStringLiteral("green");
    f.registry()->update(elsewhere);
    edit(window, "identity-name")->setText(QStringLiteral("Lise"));
    accept(window)->click();
  });
  school = *f.registry()->find(school.id);
  EXPECT(school.name == QLatin1String("Lise") && school.color == QLatin1String("green") && school.defaultContainer == 2);

  // A container the engine has not listed yet is kept.
  {
    ContainerRegistry notYet;
    whileOpen([&] { dalinira::settings_ui::editWorkspaceInteractively(nullptr, f.registry(), school.id, &notYet); },
              [&](QDialog *window) {
                EXPECT(!combo(window, "identity-container")->isEnabled());
                EXPECT(combo(window, "identity-container")->currentText() ==
                       I18n::text(QStringLiteral("settings.workspaces.container_waiting")));
                edit(window, "identity-name")->setText(QStringLiteral("Üniversite"));
                accept(window)->click();
              });
    EXPECT(f.registry()->find(school.id)->defaultContainer == 2);
  }

  // Delete: Cancel is the default; the question says what happens.
  const auto question = [](QDialog *window) { return window->findChild<QLabel *>(QStringLiteral("identity-question"))->text(); };
  whileOpen([&] { f.click("workspaces-delete-button"); }, [&](QDialog *window) {
    EXPECT(window->objectName() == QLatin1String("workspaces-delete-confirm"));
    EXPECT(question(window) == I18n::text(QStringLiteral("workspaces.delete_confirm"))
                                   .arg(QStringLiteral("Üniversite"), f.registry()->first().name).arg(3));
    EXPECT(window->findChild<QPushButton *>(QStringLiteral("identity-cancel"))->hasFocus());
    press(window->focusWidget(), Qt::Key_Return);
    EXPECT(!window->isVisible());
  });
  EXPECT(f.registry()->workspaces().size() == 2);
  whileOpen([&] { f.click("workspaces-delete-button"); }, [&](QDialog *window) {
    window->findChild<QPushButton *>(QStringLiteral("workspaceDeleteConfirmButton"))->click();
  });
  EXPECT(f.registry()->workspaces().size() == 1 && f.registry()->first().id == general);
  EXPECT(!f.find<QPushButton>("workspaces-delete-button")->isEnabled());
}

void containers() {
  where = QStringLiteral("containers");
  Fixture f;
  whileOpen([&] { f.click("containers-add-button"); }, [&](QDialog *window) {
    EXPECT(window->objectName() == QLatin1String("containers-name-dialog"));
    EXPECT(!edit(window, "identity-icon") && !combo(window, "identity-container"));
    EXPECT(!accept(window)->isEnabled());
    edit(window, "identity-name")->setText(QStringLiteral("Banka"));
    accept(window)->click();
  });
  EXPECT(f.containerCalls == QStringList{QStringLiteral("add Banka blue")});  // the first unused color
  f.containerCalls.clear();
  EXPECT(f.find<QComboBox>("containers-color-combo")->currentText().isEmpty());  // nothing is selected yet
  EXPECT(f.find<QComboBox>("containers-color-combo")->placeholderText() == I18n::text(QStringLiteral("settings.containers.choose_first")));
  f.find<QListWidget>("containers-list")->setCurrentRow(1);
  whileOpen([&] { f.click("containers-rename-button"); }, [&](QDialog *window) { accept(window)->click(); });
  EXPECT(f.containerCalls.isEmpty());  // nothing changed
  whileOpen([&] { f.click("containers-rename-button"); }, [&](QDialog *window) {
    edit(window, "identity-name")->setText(QStringLiteral("Ofis"));
    accept(window)->click();
  });
  EXPECT(f.containerCalls == QStringList{QStringLiteral("update 2 Ofis orange")});
  f.containerCalls.clear();
  whileOpen([&] { f.click("containers-delete-button"); }, [&](QDialog *window) { window->reject(); });
  EXPECT(f.containerCalls.isEmpty());
  whileOpen([&] { f.click("containers-delete-button"); }, [&](QDialog *window) {
    EXPECT(window->findChild<QLabel *>(QStringLiteral("identity-question"))->text() ==
           I18n::text(QStringLiteral("settings.containers.delete_confirm")).arg(QStringLiteral("İş")).arg(4));
    window->findChild<QPushButton *>(QStringLiteral("workspaceDeleteConfirmButton"))->click();
  });
  EXPECT(f.containerCalls == QStringList{QStringLiteral("delete 2")});
}

void lists() {
  where = QStringLiteral("lists");
  Fixture f;
  auto *list = f.find<QListWidget>("workspaces-list");
  const auto hintShown = [&] {
    for (auto *label : f.page->findChildren<QLabel *>())
      if (label->text() == I18n::text(QStringLiteral("settings.workspaces.swipe_hint"))) return label->isVisible();
    return false;
  };
  EXPECT(hintShown());
  f.page->resize(1100, 1300);
  settle();
  picture(f.page.get(), QStringLiteral("single"));
  const int one = list->height();
  EXPECT(one < 80);
  QList<int> heights;
  for (int i = 0; i < 9; ++i) {
    f.registry()->add(QStringLiteral("Alan %1").arg(i), {}, QStringLiteral("blue"), 0);
    for (int waited = 0; list->height() != list->sizeHint().height() && waited < 100; ++waited) {
      QThread::msleep(10);
      settle();
    }
    heights << list->height();
  }
  EXPECT(!hintShown());
  EXPECT(heights[0] > one && heights[4] > heights[3]);  // six rows
  EXPECT(heights[5] == heights[4] && heights[8] == heights[4]);
}

// Every language and theme, also with large text and in a narrow page.
void looks(const QFont &font) {
  Fixture f;
  f.registry()->add(QStringLiteral("Okul işleri"), QStringLiteral("📚"), QStringLiteral("red"), 2);
  for (const QString &language : {QStringLiteral("tr"), QStringLiteral("en"), QStringLiteral("fr"), QStringLiteral("ar")})
    for (const QString &theme : {QStringLiteral("light"), QStringLiteral("dark")})
      for (const bool large : {false, true}) {
        where = language + QLatin1Char('-') + theme + (large ? QStringLiteral("-large") : QString());
        QFont used = font;
        if (large) used.setPointSizeF(font.pointSizeF() * 1.6);
        QApplication::setFont(used);
        LanguageManager::instance().setLanguagePreference(language);
        dalinira::layout::setPersistedAppearanceTheme(dalinira::layout::appearanceThemeFromString(theme));
        dalinira::layout::applyApplicationTheme(qApp, dalinira::layout::appearanceThemeFromString(theme));
        f.page->refreshAppearance();
        EXPECT(QGuiApplication::layoutDirection() == Qt::LeftToRight);
        f.registry()->setSwipeSwitch(false);
        for (const int width : {1100, 640}) {
          f.page->resize(width, 1000);
          settle();
          auto *card = f.find<QWidget>("workspaces-card")->parentWidget();
          auto *section = card->parentWidget();
          nothingIsCut(section);
          for (const char *name : {"workspaces-add-button", "workspaces-rename-button", "workspaces-delete-button",
                                   "containers-add-button", "containers-rename-button", "containers-delete-button"})
            EXPECT(!f.find<QPushButton>(name)->icon().isNull());
          EXPECT(f.find<QPushButton>("workspaces-delete-button")->text() !=
                 f.find<QPushButton>("containers-delete-button")->text());
          // Live language change: the rows and the fields follow.
          EXPECT(f.find<QPushButton>("workspaces-add-button")->text() == I18n::text(QStringLiteral("workspaces.name_title")));
          EXPECT(f.find<QListWidget>("workspaces-list")->item(0)->data(Qt::AccessibleTextRole).toString() ==
                 I18n::text(QStringLiteral("settings.workspaces.row_accessible"))
                     .arg(f.registry()->first().name, I18n::text(QStringLiteral("containers.none"))));
          if (!large) picture(f.page.get(), width > 700 ? QStringLiteral("page") : QStringLiteral("narrow"));
        }
        f.find<QListWidget>("workspaces-list")->setCurrentRow(1);
        f.find<QListWidget>("containers-list")->setCurrentRow(0);
        for (const char *button : {"workspaces-add-button", "workspaces-rename-button", "workspaces-delete-button",
                                   "containers-add-button", "containers-rename-button", "containers-delete-button"})
          whileOpen([&] { f.click(button); }, [&](QDialog *window) {
            EXPECT(window->width() >= 420 && !window->accessibleName().isEmpty() &&
                   !window->accessibleDescription().isEmpty());
            for (auto *control : window->findChildren<QWidget *>())
              if (qobject_cast<QComboBox *>(control) || (qobject_cast<QLineEdit *>(control)))
                EXPECT(!control->accessibleName().isEmpty());
            nothingIsCut(window);
            if (!large) picture(window, QString::fromLatin1(button).remove(QStringLiteral("-button")));
          });
      }
  QApplication::setFont(font);
}

}  // namespace

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  LanguageManager::instance().setLanguagePreference(QStringLiteral("tr"));
  workspaces();
  containers();
  lists();
  looks(app.font());
  std::cout << failures << " failed checks" << std::endl;
  return failures == 0 ? 0 : 1;
}
