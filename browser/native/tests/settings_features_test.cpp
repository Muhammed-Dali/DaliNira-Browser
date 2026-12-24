// Settings › Features "DaliNira features": one on/off list of the optional
// features (docs/superpowers/specs/2026-12-20-features-off-switches-design.md).
// Engine-free: the page, the profile and the feature services only.
#include "audio/microphone_effects_controller.h"
#include "audio/web_audio_effects_controller.h"
#include "browser_profile_service.h"
#include "browser_window.h"
#include "core/simple_mode.h"
#include "core/workspace_registry.h"
#include "desktop_tabs/tab_hover_preview.h"
#include "i18n/i18n.h"
#include "i18n/language_manager.h"
#include "i18n/widget_i18n.h"
#include "layout/browser_layout.h"
#include "layout/toolbar_features.h"
#include "media/mpris_settings.h"
#include "notes/notes_settings.h"
#include "tiling/tiling_settings.h"
#include "settings_page.h"
#include "tab_manager.h"
#include "tab_performance_manager.h"
#include "translate/translate_service.h"
#include "webapp/web_app_quick_launcher_settings.h"

#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QFrame>
#include <QHash>
#include <QImage>
#include <QLabel>
#include <QListWidget>
#include <QMap>
#include <QPushButton>
#include <QRadioButton>
#include <QSet>
#include <QSettings>
#include <QTemporaryDir>

#include <cstdlib>
#include <functional>
#include <iostream>

namespace {

// A failed check ends the test (exit 1), never abort(): no core dump.
#define CHECK(expr)                                                                           \
  do {                                                                                        \
    if (!(expr)) {                                                                            \
      std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #expr << std::endl;       \
      std::_Exit(1);                                                                          \
    }                                                                                         \
  } while (0)

struct Source {
  QString id;
  std::function<bool()> get;
  std::function<void(bool)> set;
};

}  // namespace

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  QTemporaryDir settingsRoot;
  CHECK(settingsRoot.isValid());
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsRoot.path());
  app.setOrganizationName(QStringLiteral("DaliNiraTest"));
  app.setApplicationName(QStringLiteral("SettingsFeaturesTest"));

  QTemporaryDir profileDir;
  CHECK(profileDir.isValid());
  BrowserProfileService profile(profileDir.path(), nullptr, &app);
  TabManager tabs;
  auto *performance = tabs.performanceManager();
  CHECK(performance);
  WebAudioEffectsController audio(nullptr, false);
  dalinira::audio::MicrophoneEffectsController microphone(nullptr, nullptr, false);
  audio.setMicrophoneEffects(&microphone);
  auto *workspaces = profile.workspaces();
  auto *translation = profile.translateService();
  CHECK(workspaces && translation);
  int audioPagesOpened = 0;

  SettingsPage::Hooks hooks;
  hooks.searchEngine = [] { return QStringLiteral("DuckDuckGo"); };
  hooks.setSearchEngine = [](const QString &) {};
  hooks.syncNewTabs = [] {};
  hooks.refreshBookmarks = [] {};
  hooks.performanceManager = [performance] { return performance; };
  hooks.workspaceRegistry = [workspaces] { return workspaces; };
  hooks.audioEffects = [&audio] { return &audio; };
  hooks.openAudioEffects = [&audioPagesOpened] { ++audioPagesOpened; };
  SettingsPage page(&profile, hooks);
  page.resize(1000, 900);
  page.show();
  page.setCategory(SettingsPage::Category::Features);
  QApplication::processEvents();

  using dalinira::PerformancePolicyMode;
  auto &quick = dalinira::webapp::WebAppQuickLauncherSettings::instance();
  auto &mpris = dalinira::media::MprisSettings::instance();
  auto &tiling = dalinira::tiling::TilingSettings::instance();
  auto &notes = dalinira::notes::NotesSettings::instance();
  CHECK(!notes.enabled() && !dalinira::core::SimpleMode::enabled());  // off by default
  const QList<Source> sources = {
      {QStringLiteral("web_audio"), [&] { return audio.enabled(); }, [&](bool on) { audio.setEnabled(on); }},
      {QStringLiteral("mic_noise"), [&] { return microphone.noiseSuppression(); },
       [&](bool on) { microphone.setNoiseSuppression(on); }},
      {QStringLiteral("tab_previews"), [] { return dalinira::desktop_tabs::TabHoverPreview::enabled(); },
       [](bool on) { dalinira::desktop_tabs::TabHoverPreview::setEnabled(on); }},
      {QStringLiteral("tab_sleep"), [&] { return performance->policyMode() != PerformancePolicyMode::Off; },
       [&](bool on) { performance->setPolicyMode(on ? PerformancePolicyMode::Balanced : PerformancePolicyMode::Off); }},
      {QStringLiteral("translation"), [&] { return translation->isEnabled(); },
       [&](bool on) { translation->setEnabled(on); }},
      {QStringLiteral("workspaces"), [&] { return workspaces->enabled(); }, [&](bool on) { workspaces->setEnabled(on); }},
      {QStringLiteral("password_autofill"), [&] { return profile.isPasswordAutofillEnabled(); },
       [&](bool on) { profile.setPasswordAutofillEnabled(on); }},
      {QStringLiteral("media_controls"), [&] { return mpris.enabled(); }, [&](bool on) { mpris.setEnabled(on); }},
      {QStringLiteral("quick_launcher"), [&] { return quick.enabled(); }, [&](bool on) { quick.setEnabled(on); }},
      {QStringLiteral("tiling"), [&] { return tiling.enabled(); }, [&](bool on) { tiling.setEnabled(on); }},
      {QStringLiteral("notes"), [&] { return notes.enabled(); }, [&](bool on) { notes.setEnabled(on); }},
  };
  const auto row = [&page](const QString &id) {
    return page.findChild<QCheckBox *>(QStringLiteral("settings-feature-switch-") + id);
  };
  const auto showFeatures = [&page] {
    page.setCategory(SettingsPage::Category::Features);
    QApplication::processEvents();
  };

  CHECK(page.findChild<QFrame *>(QStringLiteral("settings-features-card")));
  for (const Source &source : sources) {
    std::cout << "  row " << source.id.toStdString() << std::endl;
    CHECK(row(source.id));
    CHECK(row(source.id)->isVisibleTo(&page));
  }
  std::cout << "PASS the card lists every feature" << std::endl;

  for (const Source &source : sources) {
    std::cout << "  shows " << source.id.toStdString() << std::endl;
    source.set(true);
    showFeatures();
    CHECK(row(source.id)->isChecked());
    source.set(false);
    showFeatures();
    CHECK(!row(source.id)->isChecked());
  }
  std::cout << "PASS every feature row shows its stored value" << std::endl;

  for (const Source &source : sources) {
    std::cout << "  writes " << source.id.toStdString() << std::endl;
    source.set(false);
    showFeatures();
    row(source.id)->click();
    QApplication::processEvents();
    CHECK(source.get());
    row(source.id)->click();
    QApplication::processEvents();
    CHECK(!source.get());
  }
  // Stored, too (a restart shows the same).
  CHECK(QSettings().value(QStringLiteral("media/mprisEnabled")).toBool() == false);
  CHECK(QSettings().value(QStringLiteral("performance/tabHoverPreviewImages")).toBool() == false);
  std::cout << "PASS a feature row writes the feature's own setting" << std::endl;

  // Simple mode: the extras off with one switch, back exactly as they were.
  {
    using dalinira::core::SimpleMode;
    using namespace dalinira::layout;
    const QStringList kept{QStringLiteral("tab_sleep"), QStringLiteral("password_autofill")};
    const QStringList hiddenButtons{QStringLiteral("pulse"), QStringLiteral("passwords"), QStringLiteral("tor")};
    auto *simple = page.findChild<QCheckBox *>(QStringLiteral("settings-simple-mode-switch"));
    CHECK(simple && !simple->isChecked());
    // Every second feature on: a mix, not one value for all.
    QHash<QString, bool> before;
    for (qsizetype i = 0; i < sources.size(); ++i) {
      const bool on = i % 2 == 0 || kept.contains(sources[i].id);
      sources[i].set(on);
      before.insert(sources[i].id, on);
    }
    setToolbarFeatureVisible(QStringLiteral("passwords"), false);
    translation->savePreferences();
    const auto stored = [&] {
      QMap<QString, QVariant> all;
      QSettings settings;
      settings.sync();
      for (const QString &key : settings.allKeys())
        if (!key.startsWith(QLatin1String("simpleMode/"))) all.insert(key, settings.value(key));
      QSettings preferences(profileDir.path() + QStringLiteral("/browser-preferences.ini"), QSettings::IniFormat);
      for (const QString &key : preferences.allKeys()) all.insert(QStringLiteral("p:") + key, preferences.value(key));
      return all;
    };
    const auto untouched = stored();
    CHECK(untouched.contains(QStringLiteral("p:workspaces/enabled")));
    showFeatures();
    simple->click();
    CHECK(SimpleMode::enabled());
    for (const Source &source : sources) {
      std::cout << "  simple " << source.id.toStdString() << std::endl;
      CHECK(source.get() == kept.contains(source.id));
      CHECK(row(source.id)->isChecked() == source.get());
    }
    for (const QString &key : hiddenButtons) CHECK(!isToolbarFeatureVisible(key));
    CHECK(isToolbarFeatureVisible(QStringLiteral("downloads")));
    translation->savePreferences();  // another setting of that page is saved
    CHECK(stored() == untouched);    // a crash now loses nothing
    // One feature by hand, and it alone; also after a restart.
    for (const Source &source : sources) {
      if (kept.contains(source.id)) continue;
      row(source.id)->click();
      CHECK(source.get());
      for (const Source &other : sources)
        CHECK(other.id == source.id || other.get() == kept.contains(other.id));
      row(source.id)->click();
      CHECK(!source.get());
    }
    row(QStringLiteral("tiling"))->click();
    SimpleMode::reload();
    CHECK(SimpleMode::enabled() && tiling.enabled() && !mpris.enabled());
    simple->click();
    CHECK(!SimpleMode::enabled());
    // The two services of this test that store nothing keep what was chosen
    // last in simple mode; every stored one is as before.
    for (const Source &source : sources) {
      if (source.id == QLatin1String("web_audio") || source.id == QLatin1String("mic_noise")) continue;
      CHECK(source.get() == before.value(source.id));
      CHECK(row(source.id)->isChecked() == source.get());
    }
    CHECK(isToolbarFeatureVisible(QStringLiteral("pulse")) && !isToolbarFeatureVisible(QStringLiteral("passwords")));
    CHECK(stored() == untouched);
    setToolbarFeatureVisible(QStringLiteral("passwords"), true);
    // The real sound effects and microphone settings, which are stored.
    QSettings().setValue(QStringLiteral("audioEffects/web/global/enabled"), true);
    QSettings().setValue(QStringLiteral("audioEffects/microphone/noiseSuppression"), true);
    {
      WebAudioEffectsController storedAudio;
      dalinira::audio::MicrophoneEffectsController storedMicrophone(nullptr);
      CHECK(storedAudio.enabled() && storedMicrophone.noiseSuppression());
      SimpleMode::setEnabled(true);
      CHECK(!storedAudio.enabled() && !storedMicrophone.noiseSuppression());
      storedAudio.resetOutput();  // saves the page's settings
      storedAudio.setEnabled(true);
      CHECK(storedAudio.enabled());
      storedAudio.setEnabled(false);
      WebAudioEffectsController restarted;
      CHECK(!restarted.enabled());
      CHECK(QSettings().value(QStringLiteral("audioEffects/web/global/enabled")).toBool());
      SimpleMode::setEnabled(false);
      CHECK(storedAudio.enabled() && storedMicrophone.noiseSuppression() && restarted.enabled());
    }
    QSettings().remove(QStringLiteral("audioEffects"));
    showFeatures();
  }
  std::cout << "PASS simple mode turns the extras off and brings every setting back" << std::endl;

  // Both places show the same value.
  {
    // Tab preview images: Performance's toggle and the Features row.
    dalinira::desktop_tabs::TabHoverPreview::setEnabled(true);
    page.setCategory(SettingsPage::Category::Performance);
    QApplication::processEvents();
    auto *detail = page.findChild<QCheckBox *>(QStringLiteral("settings-tab-preview-images-toggle"));
    CHECK(detail && detail->isChecked());
    detail->click();
    CHECK(!dalinira::desktop_tabs::TabHoverPreview::enabled());
    showFeatures();
    CHECK(!row(QStringLiteral("tab_previews"))->isChecked());
    row(QStringLiteral("tab_previews"))->click();
    page.setCategory(SettingsPage::Category::Performance);
    QApplication::processEvents();
    CHECK(detail->isChecked());

    // Tab sleeping: Performance's mode cards (Off, Balanced, Aggressive).
    auto *modes = page.findChild<QWidget *>(QStringLiteral("settings-mode-container"));
    CHECK(modes);
    const auto radios = modes->findChildren<QRadioButton *>();
    CHECK(radios.size() == 3);
    radios[0]->click();
    CHECK(performance->policyMode() == PerformancePolicyMode::Off);
    showFeatures();
    CHECK(!row(QStringLiteral("tab_sleep"))->isChecked());
    row(QStringLiteral("tab_sleep"))->click();
    CHECK(performance->policyMode() == PerformancePolicyMode::Balanced);
    page.setCategory(SettingsPage::Category::Performance);
    QApplication::processEvents();
    CHECK(!radios[0]->isChecked() && radios[1]->isChecked());

    // Translation: the Languages master switch.
    translation->setEnabled(true);
    page.setCategory(SettingsPage::Category::Languages);
    QApplication::processEvents();
    auto *master = page.findChild<QCheckBox *>(QStringLiteral("settings-translation-enabled"));
    CHECK(master && master->isChecked());
    master->click();
    CHECK(!translation->isEnabled());
    showFeatures();
    CHECK(!row(QStringLiteral("translation"))->isChecked());
    row(QStringLiteral("translation"))->click();
    CHECK(translation->isEnabled());
    page.setCategory(SettingsPage::Category::Languages);
    QApplication::processEvents();
    CHECK(master->isChecked());

    // Turned off elsewhere while the Features page is showing.
    showFeatures();
    mpris.setEnabled(true);
    QApplication::processEvents();
    CHECK(row(QStringLiteral("media_controls"))->isChecked());
    workspaces->setEnabled(true);
    QApplication::processEvents();
    CHECK(row(QStringLiteral("workspaces"))->isChecked());
  }
  std::cout << "PASS both places show the same value" << std::endl;

  // "Settings ›" opens the feature's own page; media controls has none.
  {
    const auto openButton = [&page](const QString &id) -> QPushButton * {
      for (auto *button : page.findChildren<QPushButton *>())
        if (button->property("featureOpen").toString() == id) return button;
      return nullptr;
    };
    CHECK(!openButton(QStringLiteral("media_controls")));
    CHECK(openButton(QStringLiteral("web_audio")));
    openButton(QStringLiteral("web_audio"))->click();
    CHECK(audioPagesOpened == 1);
    const QList<std::pair<QString, SettingsPage::Category>> targets = {
        {QStringLiteral("tab_sleep"), SettingsPage::Category::Performance},
        {QStringLiteral("translation"), SettingsPage::Category::Languages},
        {QStringLiteral("workspaces"), SettingsPage::Category::Containers},
        {QStringLiteral("password_autofill"), SettingsPage::Category::Passwords},
        {QStringLiteral("quick_launcher"), SettingsPage::Category::WebApps}};
    for (const auto &[id, category] : targets) {
      std::cout << "  opens " << id.toStdString() << std::endl;
      showFeatures();
      CHECK(openButton(id));
      openButton(id)->click();
      QApplication::processEvents();
      CHECK(page.currentCategory() == category);
    }
  }
  std::cout << "PASS each row opens its feature's own page" << std::endl;

  // A row whose feature is not there is not shown.
  {
    SettingsPage::Hooks bare;
    bare.performanceManager = [performance] { return performance; };
    SettingsPage other(&profile, bare);
    other.setCategory(SettingsPage::Category::Features);
    for (const char *absent : {"web_audio", "mic_noise", "workspaces"})
      CHECK(!other.findChild<QCheckBox *>(QStringLiteral("settings-feature-switch-") + QLatin1String(absent)));
    CHECK(other.findChild<QCheckBox *>(QStringLiteral("settings-feature-switch-media_controls")));
  }
  std::cout << "PASS rows without a source are hidden" << std::endl;

  // The card in every language and theme.
  {
    auto &language = dalinira::i18n::LanguageManager::instance();
    dalinira::i18n::installApplicationRetranslator();
    const QString outDir = qEnvironmentVariableIsSet("DALINIRA_FEATURES_SHOTS_OUT")
                               ? qEnvironmentVariable("DALINIRA_FEATURES_SHOTS_OUT")
                               : QDir::current().filePath(QStringLiteral("features-shots"));
    CHECK(QDir().mkpath(outDir));
    int shots = 0;
    showFeatures();
    for (const QString &lang : {QStringLiteral("tr"), QStringLiteral("en"), QStringLiteral("fr"), QStringLiteral("ar")}) {
      language.setLanguagePreference(lang);
      for (const QString &theme : {QStringLiteral("light"), QStringLiteral("dark")}) {
        dalinira::layout::setPersistedAppearanceTheme(dalinira::layout::appearanceThemeFromString(theme));
        BrowserWindow::applyAppearanceToAllWindows(theme);  // the application's palette and style
        page.refreshAppearance();
        QApplication::processEvents();
        auto *card = page.findChild<QFrame *>(QStringLiteral("settings-features-card"));
        CHECK(card && card->isVisibleTo(&page));
        const QImage image = card->grab().toImage();
        QSet<QRgb> colors;
        for (int y = 0; y < image.height(); y += 2)
          for (int x = 0; x < image.width(); x += 2) colors.insert(image.pixel(x, y));
        CHECK(colors.size() > 2);
        // The theme is really applied: a dark card is dark, a light one light.
        qint64 lightness = 0;
        for (int y = 0; y < image.height(); ++y)
          for (int x = 0; x < image.width(); ++x) lightness += QColor(image.pixel(x, y)).lightness();
        const qint64 average = lightness / (qint64(image.width()) * image.height());
        if ((theme == QLatin1String("dark")) != (average < 128))
          std::cout << "  " << theme.toStdString() << " card has average lightness " << average << std::endl;
        CHECK((theme == QLatin1String("dark")) == (average < 128));
        const QString where = lang + QLatin1Char('-') + theme;
        CHECK(image.save(QStringLiteral("%1/features-card-%2.png").arg(outDir, where)));
        ++shots;
        for (auto *label : card->findChildren<QLabel *>()) {
          if (label->wordWrap() || label->text().isEmpty() || !label->isVisibleTo(card)) continue;
          if (label->fontMetrics().horizontalAdvance(label->text()) > label->contentsRect().width())
            std::cout << "  at " << where.toStdString() << ": label clips \"" << label->text().toStdString() << "\"" << std::endl;
          CHECK(label->fontMetrics().horizontalAdvance(label->text()) <= label->contentsRect().width());
        }
        for (auto *button : card->findChildren<QAbstractButton *>()) {
          if (button->text().isEmpty() || !button->isVisibleTo(card)) continue;
          if (button->width() < button->sizeHint().width())
            std::cout << "  at " << where.toStdString() << ": button clips \"" << button->text().toStdString() << "\"" << std::endl;
          CHECK(button->width() >= button->sizeHint().width());
        }
        // Each text follows its own key (not another key with the same
        // Turkish words: "DaliNira özellikleri", "Ses efektleri").
        const auto *cardTitle = card->findChild<QLabel *>(QStringLiteral("settings-card-title"));
        CHECK(cardTitle && cardTitle->text() == I18n::text(QStringLiteral("settings.features.app_card")));
        bool soundTitleSeen = false;
        for (auto *label : card->findChildren<QLabel *>(QStringLiteral("settings-row-title")))
          soundTitleSeen = soundTitleSeen || label->text() == I18n::text(QStringLiteral("settings.features.app.web_audio"));
        CHECK(soundTitleSeen);
        // The labels speak the chosen language (the Turkish title is gone).
        if (lang != QLatin1String("tr")) {
          for (auto *label : card->findChildren<QLabel *>())
            CHECK(label->text() != QStringLiteral("DaliNira özellikleri"));
        }
      }
    }
    CHECK(shots == 8);
    language.setLanguagePreference(QStringLiteral("tr"));
    dalinira::layout::setPersistedAppearanceTheme(dalinira::layout::AppearanceTheme::System);
  }
  std::cout << "PASS the card in four languages and two themes (8 shots)" << std::endl;

  // A search that finds a shortcut inside the closed "Sekme numaraları (1–9)"
  // section opens it: the match is never left hidden.
  {
    page.setCategory(SettingsPage::Category::Shortcuts);
    QApplication::processEvents();
    auto *panel = page.findChild<QWidget *>(QStringLiteral("settings-shortcut-tab-numbers-panel"));
    auto *toggle = page.findChild<QAbstractButton *>(QStringLiteral("settings-shortcut-disclosure"));
    auto *search = page.findChild<QLineEdit *>(QStringLiteral("settings-search"));
    CHECK(panel && toggle && search && !toggle->isChecked() && !panel->isVisible());
    QString rowText;
    for (const QLabel *label : panel->findChildren<QLabel *>())
      if (label->text().size() > 3 && !label->text().contains(QLatin1Char('+'))) {
        rowText = label->text();
        break;
      }
    CHECK(!rowText.isEmpty());
    search->setText(rowText);
    QApplication::processEvents();
    CHECK(toggle->isChecked() && panel->isVisible());
    search->clear();
    QApplication::processEvents();
    std::cout << "PASS a search inside the closed tab-numbers section opens it" << std::endl;
  }

  // The empty Accessibility placeholder page is gone from Settings.
  {
    auto *sidebar = page.findChild<QListWidget *>(QStringLiteral("settings-sidebar"));
    CHECK(sidebar && sidebar->count() > 5);
    for (int row = 0; row < sidebar->count(); ++row)
      CHECK(sidebar->item(row)->text() != dalinira::i18n::LanguageManager::instance().translateIn(
                                              QStringLiteral("tr"), QStringLiteral("settings.category.accessibility")) &&
            sidebar->item(row)->text() != QStringLiteral("Erişilebilirlik"));
    std::cout << "PASS Settings has no Accessibility page" << std::endl;
  }

  // Downloads: "Open PDFs in DaliNira", on by default, a live content setting.
  {
    page.setCategory(SettingsPage::Category::Downloads);
    QApplication::processEvents();
    auto *pdf = page.findChild<QCheckBox *>(QStringLiteral("settings-downloads-open-pdf"));
    CHECK(pdf && pdf->isChecked() && profile.opensPdfInViewer());
    CHECK(pdf->accessibleName() == I18n::text(QStringLiteral("settings.downloads.open_pdf")));
    int changes = 0;
    QObject::connect(&profile, &BrowserProfileService::contentSettingsChanged, &page, [&] { ++changes; });
    pdf->click();
    CHECK(!profile.opensPdfInViewer() && changes == 1);
    pdf->click();
    CHECK(profile.opensPdfInViewer() && changes == 2);
    std::cout << "PASS Downloads: the PDF viewer switch is on by default and live" << std::endl;
  }
  return EXIT_SUCCESS;
}
