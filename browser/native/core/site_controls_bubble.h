#pragma once

#include <QFrame>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QComboBox>
#include <functional>

#include "browser_icons.h"
#include "browser_profile_service.h"

class SiteControlsBubble : public QFrame {
  Q_OBJECT

 public:
  explicit SiteControlsBubble(QWidget *parent = nullptr);
  ~SiteControlsBubble() override = default;

  void setProfileService(BrowserProfileService *service);

  // What "Cookies and site data" can do for the engine showing the page:
  // CookieStore counts and deletes cookies in a store DaliNira owns, ClearOnly
  // deletes a site's data without counting it. Gecko keeps its data in its
  // host process, with no operation for it here (Unavailable).
  enum class SiteDataSupport { CookieStore, ClearOnly, Unavailable };
  void setSiteDataSupport(SiteDataSupport support);
  SiteDataSupport siteDataSupport() const { return siteDataSupport_; }

  void updateForTab(uint64_t tabId,
                    const QUrl &url,
                    bool isHttps,
                    bool hasActiveCam,
                    bool hasActiveMic,
                    const std::function<bool(const QString &permKey)> &hasTempGrant);

  void setPermissionsSupported(bool supported);
  void refreshPermissions();
  void refreshAppearance();

  QString currentHost() const { return host_; }
  QString currentCanonicalOrigin() const { return canonicalOrigin_; }
  QUrl currentUrl() const { return url_; }
  bool isHttps() const { return isHttps_; }
  bool hasActiveCam() const { return hasActiveCam_; }
  bool hasActiveMic() const { return hasActiveMic_; }

  int permissionChoice(const QString &key) const;
  bool isTemporaryBadgeVisible(const QString &key) const;
  void setPermissionChoice(const QString &key, int choice);
  void triggerResetAllPermissions();

  // Main page Mikrofon row (Chrome style): switch + "Her zaman / Yalnız bu
  // sefer / Engellendi" + "İzni sıfırla".
  bool isMicrophoneRowVisible() const;
  bool microphoneSwitchChecked() const;
  bool microphoneSwitchEnabled() const;
  // The profile's microphone rules apply to this page (Gecko honours them
  // even though it reports no Permissions capability).
  void setMicrophoneRulesSupported(bool supported);

  // Chrome-style Mikrofon page (the row's ›): switch, "Her ziyarette izin
  // ver", the level the site hears, the device and "Yönet".
  void openMicrophonePage();
  bool isMicrophonePageShown() const;
  bool microphoneAlwaysChecked() const;
  void setMicrophoneAlways(bool always);
  // dB of what the site hears, or NaN when nothing is captured.
  void setMicrophoneLevelProvider(std::function<float()> provider);
  void pollMicrophoneLevelForTest() { pollMicrophoneLevel(); }
  int microphoneLevelPercent() const;
  QString microphoneDeviceText() const;
  void triggerMicrophoneManage();
  QString microphoneRowSubtitle() const;
  void setMicrophoneSwitch(bool on);
  void triggerMicrophoneReset();

  // Camera C1: the main page's Kamera row and the Chrome-style Kamera page,
  // the same choices as the microphone's (no level meter, no device line).
  bool isCameraRowVisible() const;
  bool cameraSwitchChecked() const;
  bool cameraSwitchEnabled() const;
  void setCameraRulesSupported(bool supported);
  void openCameraPage();
  bool isCameraPageShown() const;
  bool cameraAlwaysChecked() const;
  void setCameraAlways(bool always);
  void triggerCameraManage();
  QString cameraRowSubtitle() const;
  void setCameraSwitch(bool on);
  void triggerCameraReset();

  QString securityTitle() const;
  QString securityDescription() const;
  QString cookiesCountText() const;
  void triggerClearCookies();

  int stackIndex() const;
  void setStackIndex(int idx);

 signals:
  void permissionsResetRequested(const QString &canonicalOrigin);
  void permissionRuleChanged(const QString &key, const QString &canonicalOrigin, int choice);
  void cookiesClearedRequested(const QString &host);
  // ClearOnly: the window deletes the site's data in the page's engine.
  void siteDataClearRequested(const QString &host);
  // The tab's visit grant for this permission must go (switch off, reset).
  void permissionGrantRevoked(const QString &key, const QString &canonicalOrigin);
  // "Her ziyarette izin ver" unticked: this visit keeps the permission.
  void permissionVisitGrantRequested(const QString &key, const QString &canonicalOrigin);
  // "Yönet": Settings at the microphone's site list.
  void manageMicrophoneRequested();
  // "Yönet" on the Kamera page: Settings at the camera's site list.
  void manageCameraRequested();

 protected:
  void keyPressEvent(QKeyEvent *event) override;
  void hideEvent(QHideEvent *event) override;
  void paintEvent(QPaintEvent *event) override;

 private:
  void initializeUi();
  QWidget *createMainPage();
  QWidget *createSecurityPage();
  QWidget *createCookiesPage();
  QWidget *createPermissionsPage();
  QWidget *createAboutPage();

  void updateSecurityPageContent();
  void updateCookiesPageContent();
  void updatePermissionsPageContent();
  void updateAboutPageContent();
  QWidget *createMicrophoneRow();
  void updateMicrophoneRow();
  void setMicrophoneRule(int choice);  // 0 reset, 1 allow, 2 block, 3 allow this visit only
  QWidget *createMicrophonePage();
  void pollMicrophoneLevel();
  QWidget *createCameraRow();
  void updateCameraRow();
  void setCameraRule(int choice);  // 0 reset, 1 allow, 2 block, 3 allow this visit only
  QWidget *createCameraPage();

  QWidget *camRow_ = nullptr;
  bool cameraRulesSupported_ = false;
  bool camRowPinned_ = false;
  QLabel *camSubtitleLabel_ = nullptr;
  class GlowToggleSwitch *camSwitch_ = nullptr;
  QPushButton *camResetBtn_ = nullptr;
  QLabel *camPageHostLabel_ = nullptr;
  QLabel *camPageSubtitleLabel_ = nullptr;
  class GlowToggleSwitch *camPageSwitch_ = nullptr;
  class QCheckBox *camAlwaysBox_ = nullptr;
  QPushButton *camManageBtn_ = nullptr;
  int camPageIndex_ = -1;

  QLabel *micPageHostLabel_ = nullptr;
  QLabel *micPageSubtitleLabel_ = nullptr;
  class GlowToggleSwitch *micPageSwitch_ = nullptr;
  class QCheckBox *micAlwaysBox_ = nullptr;
  class QProgressBar *micLevelBar_ = nullptr;
  QLabel *micDeviceLabel_ = nullptr;
  QPushButton *micManageBtn_ = nullptr;
  class QTimer *micLevelTimer_ = nullptr;
  std::function<float()> micLevelProvider_;
  int micPageIndex_ = -1;

  QWidget *micRow_ = nullptr;
  bool microphoneRulesSupported_ = false;
  bool micRowPinned_ = false;
  QLabel *micSubtitleLabel_ = nullptr;
  class GlowToggleSwitch *micSwitch_ = nullptr;
  QPushButton *micResetBtn_ = nullptr;

  QPointer<BrowserProfileService> profileService_;

  uint64_t tabId_ = 0;
  QUrl url_;
  QString host_;
  QString canonicalOrigin_;
  bool isHttps_ = false;
  bool hasActiveCam_ = false;
  bool hasActiveMic_ = false;
  std::function<bool(const QString &permKey)> hasTempGrantCallback_;

  QStackedWidget *stack_ = nullptr;

  // Main page widgets
  QLabel *mainHostLabel_ = nullptr;
  QToolButton *mainCloseBtn_ = nullptr;
  QPushButton *mainSecurityRow_ = nullptr;
  QLabel *mainSecurityIconLabel_ = nullptr;
  QLabel *mainSecurityTitleLabel_ = nullptr;
  QLabel *mainSecuritySubLabel_ = nullptr;

  QPushButton *mainCookiesRow_ = nullptr;
  QLabel *mainCookiesSubLabel_ = nullptr;

  QPushButton *mainPermsRow_ = nullptr;
  QLabel *mainPermsSubLabel_ = nullptr;

  QPushButton *mainAboutRow_ = nullptr;

  // Security page widgets
  QLabel *secHostLabel_ = nullptr;
  QLabel *secStatusIconLabel_ = nullptr;
  QLabel *secStatusTitleLabel_ = nullptr;
  QLabel *secStatusDescLabel_ = nullptr;
  QLabel *secCertIconLabel_ = nullptr;
  QLabel *secCertTitleLabel_ = nullptr;
  QLabel *secCertDescLabel_ = nullptr;

  // Cookies page widgets
  QLabel *cookiesHostLabel_ = nullptr;
  QLabel *cookiesCountLabel_ = nullptr;
  QLabel *cookiesStatusLabel_ = nullptr;
  QPushButton *cookiesClearBtn_ = nullptr;
  SiteDataSupport siteDataSupport_ = SiteDataSupport::CookieStore;

  // Permissions page widgets
  QLabel *permsHostLabel_ = nullptr;
  QWidget *permsContainerWidget_ = nullptr;
  QVBoxLayout *permsListLayout_ = nullptr;
  bool permissionsSupported_ = true;
  QPushButton *resetAllPermsBtn_ = nullptr;

  struct PermissionRowWidgets {
    QString key;
    QLabel *iconLabel = nullptr;
    QLabel *titleLabel = nullptr;
    QLabel *tempBadgeLabel = nullptr;
    QComboBox *combo = nullptr;
  };
  QList<PermissionRowWidgets> permRows_;

  // About page widgets
  QLabel *aboutHostLabel_ = nullptr;
  QLabel *aboutUrlLabel_ = nullptr;
  QLabel *aboutProtocolLabel_ = nullptr;
  QLabel *aboutSecurityDetailLabel_ = nullptr;
};
