#include <QSignalBlocker>
#include "site_controls_bubble.h"

#include <QCoreApplication>
#include <QGraphicsDropShadowEffect>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QStyle>
#include <QStyleOption>
#include <QScrollBar>
#include "i18n/i18n.h"
#include "glow_toggle_switch.h"
#include <QCheckBox>
#include <QProgressBar>
#include <QTimer>
#include <QToolButton>
#include <QDateTime>
#include <QLocale>
#include <cmath>

namespace {

// Camera C2: "<date> tarihine kadar izin verildi" for a timed allow rule
// ("24 saat", "1 hafta"); "" for a rule without an end.
QString allowedUntilText(BrowserProfileService *profile, const QString &key, const QString &origin) {
  const qint64 expiry = profile ? profile->sitePermissionExpiry(key, origin) : 0;
  if (expiry <= 0) return {};
  return I18n::text(QStringLiteral("site.permission_allowed_until"))
      .arg(QLocale().toString(QDateTime::fromSecsSinceEpoch(expiry), QLocale::ShortFormat));
}

QPushButton *createNavRowButton(BrowserIcon iconId, const QString &title, const QString &subtitle, QLabel **outSubLabel, QLabel **outIconLabel = nullptr, QLabel **outTitleLabel = nullptr) {
  auto *btn = new QPushButton();
  btn->setObjectName(QStringLiteral("site-controls-nav-row"));
  btn->setCursor(Qt::PointingHandCursor);
  btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  btn->setFixedHeight(50);

  auto *layout = new QHBoxLayout(btn);
  layout->setContentsMargins(12, 6, 12, 6);
  layout->setSpacing(12);

  auto *iconLbl = new QLabel(btn);
  iconLbl->setFixedSize(22, 22);
  iconLbl->setPixmap(BrowserIcons::icon(iconId).pixmap(QSize(20, 20)));
  if (outIconLabel) *outIconLabel = iconLbl;
  layout->addWidget(iconLbl);

  auto *textCol = new QVBoxLayout();
  textCol->setContentsMargins(0, 0, 0, 0);
  textCol->setSpacing(1);

  auto *titleLbl = new QLabel(title, btn);
  titleLbl->setObjectName(QStringLiteral("site-controls-row-title"));
  if (outTitleLabel) *outTitleLabel = titleLbl;
  textCol->addWidget(titleLbl);

  auto *subLbl = new QLabel(subtitle, btn);
  subLbl->setObjectName(QStringLiteral("site-controls-row-subtitle"));
  if (outSubLabel) *outSubLabel = subLbl;
  textCol->addWidget(subLbl);

  layout->addLayout(textCol, 1);

  auto *chevronLbl = new QLabel(btn);
  chevronLbl->setFixedSize(16, 16);
  chevronLbl->setPixmap(BrowserIcons::icon(BrowserIcon::ChevronRight).pixmap(QSize(14, 14)));
  layout->addWidget(chevronLbl);

  return btn;
}

QWidget *createSubpageHeader(const QString &title, QLabel **outHostLabel, std::function<void()> onBack) {
  auto *header = new QWidget();
  auto *hLayout = new QHBoxLayout(header);
  hLayout->setContentsMargins(10, 8, 10, 6);
  hLayout->setSpacing(8);

  auto *backBtn = new QToolButton(header);
  backBtn->setObjectName(QStringLiteral("site-controls-back-btn"));
  backBtn->setIcon(BrowserIcons::icon(BrowserIcon::ArrowLeft));
  backBtn->setIconSize(QSize(18, 18));
  backBtn->setToolTip(I18n::text(QStringLiteral("common.back")));
  backBtn->setCursor(Qt::PointingHandCursor);
  QObject::connect(backBtn, &QToolButton::clicked, onBack);
  hLayout->addWidget(backBtn);

  auto *vLayout = new QVBoxLayout();
  vLayout->setContentsMargins(0, 0, 0, 0);
  vLayout->setSpacing(1);

  auto *titleLbl = new QLabel(title, header);
  titleLbl->setObjectName(QStringLiteral("site-controls-header-title"));
  vLayout->addWidget(titleLbl);

  auto *hostLbl = new QLabel(header);
  hostLbl->setObjectName(QStringLiteral("site-controls-header-host"));
  if (outHostLabel) *outHostLabel = hostLbl;
  vLayout->addWidget(hostLbl);

  hLayout->addLayout(vLayout, 1);

  return header;
}

}  // namespace

SiteControlsBubble::SiteControlsBubble(QWidget *parent)
    : QFrame(parent, Qt::FramelessWindowHint) {
  initializeUi();
}

void SiteControlsBubble::setProfileService(BrowserProfileService *service) {
  profileService_ = service;
}

void SiteControlsBubble::initializeUi() {
  setObjectName(QStringLiteral("site-controls-bubble"));
  setAttribute(Qt::WA_StyledBackground, true);
  setFixedWidth(360);

  auto *shadow = new QGraphicsDropShadowEffect(this);
  shadow->setBlurRadius(20);
  shadow->setOffset(0, 6);
  shadow->setColor(QColor(0, 0, 0, 160));
  setGraphicsEffect(shadow);
  refreshAppearance();

  auto *rootLayout = new QVBoxLayout(this);
  rootLayout->setContentsMargins(4, 4, 4, 4);
  rootLayout->setSpacing(0);

  stack_ = new QStackedWidget(this);
  stack_->addWidget(createMainPage());         // Index 0
  stack_->addWidget(createSecurityPage());     // Index 1
  stack_->addWidget(createCookiesPage());      // Index 2
  stack_->addWidget(createPermissionsPage());  // Index 3
  stack_->addWidget(createAboutPage());        // Index 4
  micPageIndex_ = stack_->addWidget(createMicrophonePage());  // Index 5
  camPageIndex_ = stack_->addWidget(createCameraPage());      // Index 6
  // The bubble is as tall as the page it shows: QStackedLayout skips pages
  // whose size policy is Ignored when it sizes itself.
  const auto fitToPage = [this](int index) {
    for (int i = 0; i < stack_->count(); ++i) {
      const auto policy = i == index ? QSizePolicy::Preferred : QSizePolicy::Ignored;
      stack_->widget(i)->setSizePolicy(policy, policy);
    }
    stack_->adjustSize();
    adjustSize();
  };
  connect(stack_, &QStackedWidget::currentChanged, this, fitToPage);
  fitToPage(0);

  rootLayout->addWidget(stack_);
}

QWidget *SiteControlsBubble::createMainPage() {
  auto *page = new QWidget();
  auto *layout = new QVBoxLayout(page);
  layout->setContentsMargins(12, 12, 12, 12);
  layout->setSpacing(6);

  // Top header row: Host + Close button
  auto *topRow = new QHBoxLayout();
  topRow->setContentsMargins(4, 0, 0, 4);
  mainHostLabel_ = new QLabel(page);
  mainHostLabel_->setObjectName(QStringLiteral("site-controls-main-host"));
  topRow->addWidget(mainHostLabel_, 1);

  mainCloseBtn_ = new QToolButton(page);
  mainCloseBtn_->setObjectName(QStringLiteral("site-controls-close-btn"));
  mainCloseBtn_->setText(QStringLiteral("×"));
  mainCloseBtn_->setToolTip(I18n::text(QStringLiteral("permission.close_tooltip")));
  mainCloseBtn_->setCursor(Qt::PointingHandCursor);
  connect(mainCloseBtn_, &QToolButton::clicked, this, &QWidget::hide);
  topRow->addWidget(mainCloseBtn_);

  layout->addLayout(topRow);

  // Row 1: Connection Security
  mainSecurityRow_ = createNavRowButton(
      BrowserIcon::Privacy, I18n::text(QStringLiteral("site.protocol_https")),
      I18n::text(QStringLiteral("site.info_secure")), &mainSecuritySubLabel_,
      &mainSecurityIconLabel_, &mainSecurityTitleLabel_);
  connect(mainSecurityRow_, &QPushButton::clicked, this, [this] {
    stack_->setCurrentIndex(1);
  });
  layout->addWidget(mainSecurityRow_);

  // Mikrofon row: shown while the site records or has a microphone choice.
  layout->addWidget(createMicrophoneRow());
  // Kamera row (camera C1): the same, for the camera.
  layout->addWidget(createCameraRow());

  // Row 2: Cookies and site data
  mainCookiesRow_ = createNavRowButton(
      BrowserIcon::Cookie, I18n::text(QStringLiteral("settings.privacy.cookies_and_site_data")),
      I18n::text(QStringLiteral("site.cookies_zero")), &mainCookiesSubLabel_);
  connect(mainCookiesRow_, &QPushButton::clicked, this, [this] {
    stack_->setCurrentIndex(2);
  });
  layout->addWidget(mainCookiesRow_);

  // Row 3: Site permissions
  mainPermsRow_ = createNavRowButton(
      BrowserIcon::Tune, I18n::text(QStringLiteral("site.permissions")),
      I18n::text(QStringLiteral("site.manage_permissions")), &mainPermsSubLabel_);
  connect(mainPermsRow_, &QPushButton::clicked, this, [this] {
    stack_->setCurrentIndex(3);
  });
  layout->addWidget(mainPermsRow_);

  // Separator
  auto *sep = new QFrame(page);
  sep->setObjectName(QStringLiteral("site-controls-sep"));
  sep->setFrameShape(QFrame::HLine);
  layout->addWidget(sep);

  // Row 4: About this page
  mainAboutRow_ = createNavRowButton(
      BrowserIcon::Info, I18n::text(QStringLiteral("site.about_this_page")),
      I18n::text(QStringLiteral("site.connection_and_details")), nullptr);
  connect(mainAboutRow_, &QPushButton::clicked, this, [this] {
    stack_->setCurrentIndex(4);
  });
  layout->addWidget(mainAboutRow_);

  return page;
}

QWidget *SiteControlsBubble::createSecurityPage() {
  auto *page = new QWidget();
  auto *layout = new QVBoxLayout(page);
  layout->setContentsMargins(10, 10, 10, 12);
  layout->setSpacing(10);

  layout->addWidget(createSubpageHeader(I18n::text(QStringLiteral("site.security")), &secHostLabel_, [this] {
    stack_->setCurrentIndex(0);
  }));

  // Connection Card
  auto *connCard = new QFrame(page);
  connCard->setObjectName(QStringLiteral("site-controls-card"));
  auto *cLayout = new QVBoxLayout(connCard);
  cLayout->setContentsMargins(10, 10, 10, 10);
  cLayout->setSpacing(6);

  auto *cTop = new QHBoxLayout();
  secStatusIconLabel_ = new QLabel(connCard);
  secStatusIconLabel_->setFixedSize(22, 22);
  cTop->addWidget(secStatusIconLabel_);

  secStatusTitleLabel_ = new QLabel(connCard);
  secStatusTitleLabel_->setObjectName(QStringLiteral("site-controls-row-title"));
  cTop->addWidget(secStatusTitleLabel_, 1);
  cLayout->addLayout(cTop);

  secStatusDescLabel_ = new QLabel(connCard);
  secStatusDescLabel_->setObjectName(QStringLiteral("site-controls-row-subtitle"));
  secStatusDescLabel_->setWordWrap(true);
  cLayout->addWidget(secStatusDescLabel_);

  layout->addWidget(connCard);

  // Certificate Card
  auto *certCard = new QFrame(page);
  certCard->setObjectName(QStringLiteral("site-controls-card"));
  auto *certLayout = new QVBoxLayout(certCard);
  certLayout->setContentsMargins(10, 10, 10, 10);
  certLayout->setSpacing(6);

  auto *certTop = new QHBoxLayout();
  secCertIconLabel_ = new QLabel(certCard);
  secCertIconLabel_->setFixedSize(22, 22);
  certTop->addWidget(secCertIconLabel_);

  secCertTitleLabel_ = new QLabel(certCard);
  secCertTitleLabel_->setObjectName(QStringLiteral("site-controls-row-title"));
  certTop->addWidget(secCertTitleLabel_, 1);
  certLayout->addLayout(certTop);

  secCertDescLabel_ = new QLabel(certCard);
  secCertDescLabel_->setObjectName(QStringLiteral("site-controls-row-subtitle"));
  secCertDescLabel_->setWordWrap(true);
  certLayout->addWidget(secCertDescLabel_);

  layout->addWidget(certCard);
  layout->addStretch();

  return page;
}

QWidget *SiteControlsBubble::createCookiesPage() {
  auto *page = new QWidget();
  auto *layout = new QVBoxLayout(page);
  layout->setContentsMargins(10, 10, 10, 12);
  layout->setSpacing(10);

  layout->addWidget(createSubpageHeader(I18n::text(QStringLiteral("settings.privacy.cookies_and_site_data")), &cookiesHostLabel_, [this] {
    stack_->setCurrentIndex(0);
  }));

  auto *card = new QFrame(page);
  card->setObjectName(QStringLiteral("site-controls-card"));
  auto *cLayout = new QVBoxLayout(card);
  cLayout->setContentsMargins(10, 10, 10, 10);
  cLayout->setSpacing(6);

  auto *top = new QHBoxLayout();
  auto *cIcon = new QLabel(card);
  cIcon->setFixedSize(22, 22);
  cIcon->setPixmap(BrowserIcons::icon(BrowserIcon::Cookie).pixmap(QSize(20, 20)));
  top->addWidget(cIcon);

  cookiesCountLabel_ = new QLabel(card);
  cookiesCountLabel_->setObjectName(QStringLiteral("site-controls-row-title"));
  cookiesCountLabel_->setWordWrap(true);
  top->addWidget(cookiesCountLabel_, 1);
  cLayout->addLayout(top);

  auto *descLbl = new QLabel(I18n::text(QStringLiteral("site.cookies_desc")), card);
  descLbl->setObjectName(QStringLiteral("site-controls-row-subtitle"));
  descLbl->setWordWrap(true);
  cLayout->addWidget(descLbl);

  layout->addWidget(card);

  cookiesStatusLabel_ = new QLabel(page);
  cookiesStatusLabel_->setObjectName(QStringLiteral("site-controls-accent"));
  cookiesStatusLabel_->hide();
  layout->addWidget(cookiesStatusLabel_);

  cookiesClearBtn_ = new QPushButton(I18n::text(QStringLiteral("site.delete_site_data")), page);
  cookiesClearBtn_->setObjectName(QStringLiteral("site-controls-action-btn"));
  cookiesClearBtn_->setCursor(Qt::PointingHandCursor);
  connect(cookiesClearBtn_, &QPushButton::clicked, this, [this] {
    if (siteDataSupport_ == SiteDataSupport::Unavailable) return;
    if (siteDataSupport_ == SiteDataSupport::ClearOnly) {
      emit siteDataClearRequested(host_);
      cookiesStatusLabel_->setText(I18n::text(QStringLiteral("site.data_clear_requested")));
      cookiesStatusLabel_->show();
      return;
    }
    if (profileService_) {
      profileService_->clearCookiesForHost(host_);
    }
    emit cookiesClearedRequested(host_);
    cookiesCountLabel_->setText(I18n::text(QStringLiteral("site.cookies_stored_zero")));
    if (mainCookiesSubLabel_) {
      mainCookiesSubLabel_->setText(I18n::text(QStringLiteral("site.cookies_zero")));
    }
    cookiesStatusLabel_->setText(I18n::text(QStringLiteral("site.data_cleared")));
    cookiesStatusLabel_->show();
  });
  layout->addWidget(cookiesClearBtn_);

  layout->addStretch();
  return page;
}

QWidget *SiteControlsBubble::createPermissionsPage() {
  auto *page = new QWidget();
  auto *layout = new QVBoxLayout(page);
  layout->setContentsMargins(10, 10, 10, 12);
  layout->setSpacing(8);

  layout->addWidget(createSubpageHeader(I18n::text(QStringLiteral("site.permissions")), &permsHostLabel_, [this] {
    stack_->setCurrentIndex(0);
  }));

  auto *scrollArea = new QScrollArea(page);
  scrollArea->setWidgetResizable(true);
  scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);

  permsContainerWidget_ = new QWidget();
  permsListLayout_ = new QVBoxLayout(permsContainerWidget_);
  permsListLayout_->setContentsMargins(4, 2, 4, 4);
  permsListLayout_->setSpacing(6);

  static const struct PermDef {
    QString key;
    QString title;
    BrowserIcon icon;
  } kSupportedPerms[] = {
    {QStringLiteral("geolocation"), I18n::text(QStringLiteral("settings.site.location")), BrowserIcon::Location},
    {QStringLiteral("camera"), I18n::text(QStringLiteral("settings.site.camera")), BrowserIcon::Camera},
    {QStringLiteral("microphone"), I18n::text(QStringLiteral("settings.site.microphone")), BrowserIcon::Microphone},
    {QStringLiteral("notifications"), I18n::text(QStringLiteral("settings.site.notifications")), BrowserIcon::Notification},
    {QStringLiteral("clipboard"), I18n::text(QStringLiteral("site.clipboard_access")), BrowserIcon::Clipboard},
    {QStringLiteral("localFonts"), I18n::text(QStringLiteral("settings.site.local_fonts")), BrowserIcon::Fonts},
    {QStringLiteral("mouseLock"), I18n::text(QStringLiteral("settings.site.pointer_lock")), BrowserIcon::Mouse},
    {QStringLiteral("screenShare"), I18n::text(QStringLiteral("settings.site.screen_sharing")), BrowserIcon::Video}
  };

  permRows_.clear();

  for (const auto &def : kSupportedPerms) {
    auto *rowWidget = new QWidget(permsContainerWidget_);
    auto *rLayout = new QHBoxLayout(rowWidget);
    rLayout->setContentsMargins(6, 4, 6, 4);
    rLayout->setSpacing(10);

    auto *iconLbl = new QLabel(rowWidget);
    iconLbl->setFixedSize(20, 20);
    iconLbl->setPixmap(BrowserIcons::icon(def.icon).pixmap(QSize(18, 18)));
    rLayout->addWidget(iconLbl);

    auto *textCol = new QVBoxLayout();
    textCol->setContentsMargins(0, 0, 0, 0);
    textCol->setSpacing(1);

    auto *nameLbl = new QLabel(def.title, rowWidget);
    nameLbl->setObjectName(QStringLiteral("site-controls-row-title"));
    nameLbl->setStyleSheet(QStringLiteral("font-size: 12px; font-weight: 550;"));
    textCol->addWidget(nameLbl);

    auto *badgeLbl = new QLabel(I18n::text(QStringLiteral("site.allowed_this_visit")), rowWidget);
    badgeLbl->setObjectName(QStringLiteral("site-controls-temp-badge"));
    badgeLbl->hide();
    textCol->addWidget(badgeLbl);

    rLayout->addLayout(textCol, 1);

    auto *combo = new QComboBox(rowWidget);
    combo->addItems({I18n::text(QStringLiteral("site.ask")), I18n::text(QStringLiteral("site.allow")), I18n::text(QStringLiteral("permission.block"))});
    combo->setCursor(Qt::PointingHandCursor);

    PermissionRowWidgets prw;
    prw.key = def.key;
    prw.iconLabel = iconLbl;
    prw.titleLabel = nameLbl;
    prw.tempBadgeLabel = badgeLbl;
    prw.combo = combo;
    permRows_.append(prw);

    const QString key = def.key;
    connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, key, combo, badgeLbl](int index) {
      if (!permissionsSupported_ || !profileService_ || canonicalOrigin_.isEmpty()) return;
      if (index == 1) { // İzin ver (persistent Allow)
        profileService_->addSitePermissionRule(key, canonicalOrigin_, true);
        badgeLbl->hide();
        emit permissionRuleChanged(key, canonicalOrigin_, 1);
      } else if (index == 2) { // Engelle (persistent Block)
        profileService_->addSitePermissionRule(key, canonicalOrigin_, false);
        badgeLbl->hide();
        emit permissionRuleChanged(key, canonicalOrigin_, 2);
      } else { // Sor (Reset persistent rule)
        profileService_->removeSitePermissionRule(key, canonicalOrigin_);
        emit permissionRuleChanged(key, canonicalOrigin_, 0);
      }
    });

    rLayout->addWidget(combo);
    permsListLayout_->addWidget(rowWidget);
  }

  permsListLayout_->addStretch();
  scrollArea->setWidget(permsContainerWidget_);
  layout->addWidget(scrollArea, 1);

  // Bottom action: Reset all site permissions
  resetAllPermsBtn_ = new QPushButton(I18n::text(QStringLiteral("site.reset_all_permissions")), page);
  resetAllPermsBtn_->setObjectName(QStringLiteral("site-controls-reset-link"));
  resetAllPermsBtn_->setCursor(Qt::PointingHandCursor);
  connect(resetAllPermsBtn_, &QPushButton::clicked, this, [this] {
    if (canonicalOrigin_.isEmpty()) return;
    if (profileService_) {
      for (const auto &row : permRows_) {
        profileService_->removeSitePermissionRule(row.key, canonicalOrigin_);
      }
      profileService_->removeSitePermissionRule(QStringLiteral("cameraMicrophone"), canonicalOrigin_);
    }
    emit permissionsResetRequested(canonicalOrigin_);
    refreshPermissions();
  });
  layout->addWidget(resetAllPermsBtn_);

  return page;
}

QWidget *SiteControlsBubble::createAboutPage() {
  auto *page = new QWidget();
  auto *layout = new QVBoxLayout(page);
  layout->setContentsMargins(10, 10, 10, 12);
  layout->setSpacing(10);

  layout->addWidget(createSubpageHeader(I18n::text(QStringLiteral("site.about_this_page")), &aboutHostLabel_, [this] {
    stack_->setCurrentIndex(0);
  }));

  auto *card = new QFrame(page);
  card->setObjectName(QStringLiteral("site-controls-card"));
  auto *cLayout = new QVBoxLayout(card);
  cLayout->setContentsMargins(10, 10, 10, 10);
  cLayout->setSpacing(8);

  auto *urlTitle = new QLabel(I18n::text(QStringLiteral("site.full_url")), card);
  urlTitle->setObjectName(QStringLiteral("site-controls-row-subtitle"));
  cLayout->addWidget(urlTitle);

  aboutUrlLabel_ = new QLabel(card);
  aboutUrlLabel_->setObjectName(QStringLiteral("site-controls-row-title"));
  aboutUrlLabel_->setWordWrap(true);
  aboutUrlLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  cLayout->addWidget(aboutUrlLabel_);

  auto *protoTitle = new QLabel(I18n::text(QStringLiteral("site.protocol_security")), card);
  protoTitle->setObjectName(QStringLiteral("site-controls-row-subtitle"));
  cLayout->addWidget(protoTitle);

  aboutProtocolLabel_ = new QLabel(card);
  aboutProtocolLabel_->setObjectName(QStringLiteral("site-controls-row-title"));
  cLayout->addWidget(aboutProtocolLabel_);

  aboutSecurityDetailLabel_ = new QLabel(card);
  aboutSecurityDetailLabel_->setObjectName(QStringLiteral("site-controls-row-subtitle"));
  aboutSecurityDetailLabel_->setWordWrap(true);
  cLayout->addWidget(aboutSecurityDetailLabel_);

  layout->addWidget(card);
  layout->addStretch();

  return page;
}

void SiteControlsBubble::refreshAppearance() {
  const bool light = qobject_cast<QGuiApplication *>(QCoreApplication::instance()) &&
                     QGuiApplication::palette().color(QPalette::Window).lightness() >= 128;
  if (auto *shadow = qobject_cast<QGraphicsDropShadowEffect *>(graphicsEffect())) {
    shadow->setColor(light ? QColor(15, 23, 42, 42) : QColor(0, 0, 0, 160));
  }
  QColor accent = qobject_cast<QGuiApplication *>(QCoreApplication::instance())
                      ? QGuiApplication::palette().color(QPalette::Highlight)
                      : QColor();
  if (!accent.isValid()) {
    accent = light ? QColor(QStringLiteral("#1873d1")) : QColor(QStringLiteral("#58a6c7"));
  }
  const QString accentHex = accent.name(QColor::HexRgb);
  const QColor accentTextColor = light
      ? (accent.lightness() > 118 ? accent.darker(135) : accent)
      : (accent.lightness() < 142 ? accent.lighter(132) : accent);
  const QString accentTextHex = accentTextColor.name(QColor::HexRgb);
  const QString accentSoftBg = QStringLiteral("rgba(%1, %2, %3, %4)")
                                   .arg(accent.red())
                                   .arg(accent.green())
                                   .arg(accent.blue())
                                   .arg(light ? QStringLiteral("0.14") : QStringLiteral("0.24"));
  const QString accentSoftHover = QStringLiteral("rgba(%1, %2, %3, %4)")
                                      .arg(accent.red())
                                      .arg(accent.green())
                                      .arg(accent.blue())
                                      .arg(light ? QStringLiteral("0.22") : QStringLiteral("0.34"));
  const QString accentSoftBorder = QStringLiteral("rgba(%1, %2, %3, %4)")
                                       .arg(accent.red())
                                       .arg(accent.green())
                                       .arg(accent.blue())
                                       .arg(light ? QStringLiteral("0.38") : QStringLiteral("0.52"));
  if (light) {
    setStyleSheet(QStringLiteral(
        "QFrame#site-controls-bubble {"
        "  background-color: #ffffff;"
        "  border: 1px solid #c7d1dc;"
        "  border-radius: 12px;"
        "  color: #17212b;"
        "}"
        "QLabel {"
        "  color: #17212b;"
        "  background: transparent;"
        "}"
        "QLabel#site-controls-main-host {"
        "  font-size: 14px;"
        "  font-weight: 700;"
        "  color: #17212b;"
        "}"
        "QLabel#site-controls-header-title {"
        "  font-size: 13px;"
        "  font-weight: 700;"
        "  color: #17212b;"
        "}"
        "QLabel#site-controls-header-host {"
        "  font-size: 11px;"
        "  color: #526274;"
        "}"
        "QLabel#site-controls-row-title {"
        "  font-size: 13px;"
        "  font-weight: 600;"
        "  color: #17212b;"
        "}"
        "QLabel#site-controls-row-subtitle {"
        "  font-size: 11px;"
        "  color: #526274;"
        "}"
        "QLabel#site-controls-accent {"
        "  font-size: 11px;"
        "  color: %2;"
        "  font-weight: 500;"
        "}"
        "QLabel#site-controls-temp-badge {"
        "  color: %2;"
        "  font-size: 10px;"
        "  font-weight: 600;"
        "}"
        "QFrame#site-controls-sep {"
        "  background-color: #e1e6ec;"
        "  max-height: 1px;"
        "  margin: 4px 6px;"
        "}"
        "QPushButton#site-controls-nav-row {"
        "  background-color: transparent;"
        "  border: 1px solid transparent;"
        "  border-radius: 8px;"
        "  text-align: left;"
        "}"
        "QPushButton#site-controls-nav-row:hover {"
        "  background-color: #edf2f7;"
        "  border-color: #d6dee8;"
        "}"
        "QPushButton#site-controls-nav-row:focus {"
        "  border-color: %1;"
        "}"
        "QToolButton#site-controls-close-btn, QToolButton#site-controls-back-btn {"
        "  background: transparent;"
        "  border: none;"
        "  border-radius: 6px;"
        "  color: #526274;"
        "  font-size: 16px;"
        "  font-weight: bold;"
        "  padding: 2px;"
        "  min-width: 26px;"
        "  max-width: 26px;"
        "  min-height: 26px;"
        "  max-height: 26px;"
        "}"
        "QToolButton#site-controls-close-btn:hover, QToolButton#site-controls-back-btn:hover {"
        "  background-color: #edf2f7;"
        "  color: #17212b;"
        "}"
        "QFrame#site-controls-card {"
        "  background-color: #f4f7fa;"
        "  border: 1px solid #d6dee8;"
        "  border-radius: 8px;"
        "  padding: 10px;"
        "}"
        "QComboBox {"
        "  background-color: #f4f7fa;"
        "  border: 1px solid #c7d1dc;"
        "  border-radius: 6px;"
        "  color: #17212b;"
        "  padding: 4px 8px;"
        "  font-size: 12px;"
        "  min-width: 82px;"
        "}"
        "QComboBox:hover {"
        "  border-color: %1;"
        "}"
        "QComboBox::drop-down {"
        "  border: none;"
        "  width: 18px;"
        "}"
        "QComboBox QAbstractItemView {"
        "  background-color: #ffffff;"
        "  border: 1px solid #c7d1dc;"
        "  selection-background-color: %3;"
        "  selection-color: %2;"
        "  color: #17212b;"
        "}"
        "QPushButton#site-controls-action-btn {"
        "  background-color: %3;"
        "  border: 1px solid %5;"
        "  border-radius: 7px;"
        "  color: #17212b;"
        "  font-size: 12px;"
        "  font-weight: 600;"
        "  padding: 7px 14px;"
        "  min-height: 30px;"
        "}"
        "QPushButton#site-controls-action-btn:hover {"
        "  background-color: %4;"
        "  border-color: %1;"
        "}"
        "QPushButton#site-controls-action-btn:focus {"
        "  border: 2px solid %1;"
        "}"
        "QScrollArea {"
        "  background: transparent;"
        "  border: none;"
        "}"
        // Reset: understated neutral button, no accent glow.
        "QPushButton#site-controls-reset-link {"
        "  background-color: transparent;"
        "  border: 1px solid #cfd8e3;"
        "  border-radius: 6px;"
        "  color: #475569;"
        "  font-size: 11px;"
        "  font-weight: 500;"
        "  padding: 3px 10px;"
        "}"
        "QPushButton#site-controls-reset-link:hover {"
        "  background-color: #edf2f7;"
        "  border-color: #b6c4d4;"
        "  color: #17212b;"
        "}"
        "QPushButton#site-controls-reset-link:pressed {"
        "  background-color: #e2e8f0;"
        "}"
        "QPushButton#site-controls-reset-link:focus {"
        "  border-color: #8899ad;"
        "}"
        "QPushButton#site-controls-reset-link:disabled {"
        "  border-color: #e2e8f0;"
        "  color: #9aa7b6;"
        "}"
    ).arg(accentHex, accentTextHex, accentSoftBg, accentSoftHover, accentSoftBorder));
  } else {
    setStyleSheet(QStringLiteral(
        "QFrame#site-controls-bubble {"
        "  background-color: #181f28;"
        "  border: 1px solid #2e3b49;"
        "  border-radius: 12px;"
        "  color: #e4ebf5;"
        "}"
        "QLabel {"
        "  color: #e4ebf5;"
        "  background: transparent;"
        "}"
        "QLabel#site-controls-main-host {"
        "  font-size: 14px;"
        "  font-weight: 700;"
        "  color: #f3f7fc;"
        "}"
        "QLabel#site-controls-header-title {"
        "  font-size: 13px;"
        "  font-weight: 700;"
        "  color: #f3f7fc;"
        "}"
        "QLabel#site-controls-header-host {"
        "  font-size: 11px;"
        "  color: #92a1b3;"
        "}"
        "QLabel#site-controls-row-title {"
        "  font-size: 13px;"
        "  font-weight: 600;"
        "  color: #e4ebf5;"
        "}"
        "QLabel#site-controls-row-subtitle {"
        "  font-size: 11px;"
        "  color: #92a1b3;"
        "}"
        "QLabel#site-controls-accent {"
        "  font-size: 11px;"
        "  color: %2;"
        "  font-weight: 500;"
        "}"
        "QLabel#site-controls-temp-badge {"
        "  color: %2;"
        "  font-size: 10px;"
        "  font-weight: 600;"
        "}"
        "QFrame#site-controls-sep {"
        "  background-color: #2e3b49;"
        "  max-height: 1px;"
        "  margin: 4px 6px;"
        "}"
        "QPushButton#site-controls-nav-row {"
        "  background-color: transparent;"
        "  border: 1px solid transparent;"
        "  border-radius: 8px;"
        "  text-align: left;"
        "}"
        "QPushButton#site-controls-nav-row:hover {"
        "  background-color: #222d3b;"
        "  border-color: #2e3b49;"
        "}"
        "QPushButton#site-controls-nav-row:focus {"
        "  border-color: %1;"
        "}"
        "QToolButton#site-controls-close-btn, QToolButton#site-controls-back-btn {"
        "  background: transparent;"
        "  border: none;"
        "  border-radius: 6px;"
        "  color: #92a1b3;"
        "  font-size: 16px;"
        "  font-weight: bold;"
        "  padding: 2px;"
        "  min-width: 26px;"
        "  max-width: 26px;"
        "  min-height: 26px;"
        "  max-height: 26px;"
        "}"
        "QToolButton#site-controls-close-btn:hover, QToolButton#site-controls-back-btn:hover {"
        "  background-color: #273444;"
        "  color: #ffffff;"
        "}"
        "QFrame#site-controls-card {"
        "  background-color: #1c2633;"
        "  border: 1px solid #2e3b49;"
        "  border-radius: 8px;"
        "  padding: 10px;"
        "}"
        "QComboBox {"
        "  background-color: #1e2836;"
        "  border: 1px solid #3c4f64;"
        "  border-radius: 6px;"
        "  color: #e4ebf5;"
        "  padding: 4px 8px;"
        "  font-size: 12px;"
        "  min-width: 82px;"
        "}"
        "QComboBox:hover {"
        "  border-color: %1;"
        "}"
        "QComboBox::drop-down {"
        "  border: none;"
        "  width: 18px;"
        "}"
        "QComboBox QAbstractItemView {"
        "  background-color: #181f28;"
        "  border: 1px solid #2e3b49;"
        "  selection-background-color: %3;"
        "  selection-color: #edf5fc;"
        "  color: #e4ebf5;"
        "}"
        "QPushButton#site-controls-action-btn {"
        "  background-color: %3;"
        "  border: 1px solid %5;"
        "  border-radius: 7px;"
        "  color: #edf5fc;"
        "  font-size: 12px;"
        "  font-weight: 600;"
        "  padding: 7px 14px;"
        "  min-height: 30px;"
        "}"
        "QPushButton#site-controls-action-btn:hover {"
        "  background-color: %4;"
        "  border-color: %1;"
        "}"
        "QPushButton#site-controls-action-btn:focus {"
        "  border: 2px solid %1;"
        "}"
        "QScrollArea {"
        "  background: transparent;"
        "  border: none;"
        "}"
        // Reset: understated neutral button, no accent glow.
        "QPushButton#site-controls-reset-link {"
        "  background-color: transparent;"
        "  border: 1px solid #324050;"
        "  border-radius: 6px;"
        "  color: #b8c4d4;"
        "  font-size: 11px;"
        "  font-weight: 500;"
        "  padding: 3px 10px;"
        "}"
        "QPushButton#site-controls-reset-link:hover {"
        "  background-color: #222d3b;"
        "  border-color: #46586c;"
        "  color: #e4ebf5;"
        "}"
        "QPushButton#site-controls-reset-link:pressed {"
        "  background-color: #273444;"
        "}"
        "QPushButton#site-controls-reset-link:focus {"
        "  border-color: #6b7d92;"
        "}"
        "QPushButton#site-controls-reset-link:disabled {"
        "  border-color: #24303e;"
        "  color: #5d6a7a;"
        "}"
    ).arg(accentHex, accentTextHex, accentSoftBg, accentSoftHover, accentSoftBorder));
  }
}

void SiteControlsBubble::updateForTab(uint64_t tabId,
                                      const QUrl &url,
                                      bool isHttps,
                                      bool hasActiveCam,
                                      bool hasActiveMic,
                                      const std::function<bool(const QString &permKey)> &hasTempGrant) {
  refreshAppearance();
  if (tabId != tabId_ || BrowserProfileService::canonicalOrigin(url) != canonicalOrigin_) {
    micRowPinned_ = false;
    camRowPinned_ = false;
  }
  tabId_ = tabId;
  url_ = url;
  host_ = url.host().toLower();
  if (host_.isEmpty()) host_ = url.toString();
  canonicalOrigin_ = BrowserProfileService::canonicalOrigin(url);
  isHttps_ = isHttps;
  hasActiveCam_ = hasActiveCam;
  hasActiveMic_ = hasActiveMic;
  hasTempGrantCallback_ = hasTempGrant;

  if (mainHostLabel_) mainHostLabel_->setText(host_);
  if (secHostLabel_) secHostLabel_->setText(host_);
  if (cookiesHostLabel_) cookiesHostLabel_->setText(host_);
  if (permsHostLabel_) permsHostLabel_->setText(host_);
  if (aboutHostLabel_) aboutHostLabel_->setText(host_);

  updateSecurityPageContent();
  updateCookiesPageContent();
  updatePermissionsPageContent();
  updateMicrophoneRow();
  updateCameraRow();
  updateAboutPageContent();

  stack_->setCurrentIndex(0);
  adjustSize();
}

void SiteControlsBubble::updateSecurityPageContent() {
  if (url_.scheme() != QLatin1String("http") && url_.scheme() != QLatin1String("https")) {
    const QString unavailable = I18n::text(QStringLiteral("site.connection_details_unavailable"));
    for (auto *label : {mainSecurityTitleLabel_, mainSecuritySubLabel_, secStatusTitleLabel_, secStatusDescLabel_, secCertDescLabel_})
      if (label) label->setText(unavailable);
    if (secCertTitleLabel_) secCertTitleLabel_->setText(I18n::text(QStringLiteral("site.certificate_details")));
    for (auto *label : {mainSecurityIconLabel_, secStatusIconLabel_, secCertIconLabel_})
      if (label) label->setPixmap(BrowserIcons::icon(BrowserIcon::Info).pixmap(QSize(20, 20)));
    return;
  }
  if (isHttps_) {
    if (mainSecurityIconLabel_) {
      mainSecurityIconLabel_->setPixmap(BrowserIcons::icon(BrowserIcon::Privacy).pixmap(QSize(20, 20)));
    }
    if (mainSecurityTitleLabel_) {
      mainSecurityTitleLabel_->setText(I18n::text(QStringLiteral("site.protocol_https")));
    }
    if (mainSecuritySubLabel_) {
      mainSecuritySubLabel_->setText(I18n::text(QStringLiteral("site.connection_details_unavailable")));
    }
    if (secStatusIconLabel_) {
      secStatusIconLabel_->setPixmap(BrowserIcons::icon(BrowserIcon::Privacy).pixmap(QSize(20, 20)));
    }
    if (secStatusTitleLabel_) {
      secStatusTitleLabel_->setText(I18n::text(QStringLiteral("site.protocol_https")));
    }
    if (secStatusDescLabel_) {
      secStatusDescLabel_->setText(I18n::text(QStringLiteral("site.connection_details_unavailable")));
    }
    if (secCertIconLabel_) {
      secCertIconLabel_->setPixmap(BrowserIcons::icon(BrowserIcon::ProtectedContent).pixmap(QSize(20, 20)));
    }
    if (secCertTitleLabel_) {
      secCertTitleLabel_->setText(I18n::text(QStringLiteral("site.certificate_details")));
    }
    if (secCertDescLabel_) {
      secCertDescLabel_->setText(I18n::text(QStringLiteral("site.connection_details_unavailable")));
    }
  } else {
    if (mainSecurityIconLabel_) {
      mainSecurityIconLabel_->setPixmap(BrowserIcons::icon(BrowserIcon::InsecureContent).pixmap(QSize(20, 20)));
    }
    if (mainSecurityTitleLabel_) {
      mainSecurityTitleLabel_->setText(I18n::text(QStringLiteral("site.connection_not_secure")));
    }
    if (mainSecuritySubLabel_) {
      mainSecuritySubLabel_->setText(I18n::text(QStringLiteral("site.info_not_encrypted")));
    }
    if (secStatusIconLabel_) {
      secStatusIconLabel_->setPixmap(BrowserIcons::icon(BrowserIcon::InsecureContent).pixmap(QSize(20, 20)));
    }
    if (secStatusTitleLabel_) {
      secStatusTitleLabel_->setText(I18n::text(QStringLiteral("site.connection_not_secure")));
    }
    if (secStatusDescLabel_) {
      secStatusDescLabel_->setText(I18n::text(QStringLiteral("site.insecure_warning")));
    }
    if (secCertIconLabel_) {
      secCertIconLabel_->setPixmap(BrowserIcons::icon(BrowserIcon::InsecureContent).pixmap(QSize(20, 20)));
    }
    if (secCertTitleLabel_) {
      secCertTitleLabel_->setText(I18n::text(QStringLiteral("site.no_certificate")));
    }
    if (secCertDescLabel_) {
      secCertDescLabel_->setText(I18n::text(QStringLiteral("site.no_certificate_desc")));
    }
  }
}

void SiteControlsBubble::setSiteDataSupport(SiteDataSupport support) {
  if (siteDataSupport_ == support) return;
  siteDataSupport_ = support;
  updateCookiesPageContent();
}

void SiteControlsBubble::updateCookiesPageContent() {
  if (cookiesStatusLabel_) {
    cookiesStatusLabel_->hide();
  }
  if (cookiesClearBtn_) cookiesClearBtn_->setEnabled(siteDataSupport_ != SiteDataSupport::Unavailable);
  // Show a cookie count only for data in a store DaliNira owns, never for a
  // page whose engine keeps its data itself.
  if (siteDataSupport_ != SiteDataSupport::CookieStore) {
    const QString key = siteDataSupport_ == SiteDataSupport::ClearOnly ? QStringLiteral("site.data_engine_managed")
                                                                     : QStringLiteral("site.data_unavailable_engine");
    if (mainCookiesSubLabel_) mainCookiesSubLabel_->setText(I18n::text(key));
    if (cookiesCountLabel_) cookiesCountLabel_->setText(I18n::text(key));
    return;
  }
  const int count = profileService_ ? profileService_->cookiesCountForHost(host_) : 0;
  if (mainCookiesSubLabel_) {
    mainCookiesSubLabel_->setText(I18n::text(QStringLiteral("site.cookies_in_use")).arg(count));
  }
  if (cookiesCountLabel_) {
    cookiesCountLabel_->setText(I18n::text(QStringLiteral("site.cookies_stored")).arg(count));
  }
}

void SiteControlsBubble::updatePermissionsPageContent() {
  refreshPermissions();
}

void SiteControlsBubble::setPermissionsSupported(bool supported) {
  permissionsSupported_ = supported;
  for (const auto &row : permRows_) {
    row.combo->setEnabled(supported);
    if (!supported) {
      const QSignalBlocker blocker(row.combo);
      row.combo->setCurrentIndex(0);
      if (row.tempBadgeLabel) row.tempBadgeLabel->hide();
    }
    row.combo->setToolTip(supported ? QString{} : I18n::text(QStringLiteral("site.permissions_unavailable")));
  }
  if (resetAllPermsBtn_) resetAllPermsBtn_->setEnabled(supported);
}

void SiteControlsBubble::refreshPermissions() {
  if (!permissionsSupported_ || !profileService_ || canonicalOrigin_.isEmpty()) return;

  for (const auto &row : permRows_) {
    const QStringList allowed = profileService_->allowedOrigins(row.key);
    const QStringList denied = profileService_->deniedOrigins(row.key);

    const bool isAllowed = allowed.contains(canonicalOrigin_);
    const bool isDenied = denied.contains(canonicalOrigin_);

    row.combo->blockSignals(true);
    if (isAllowed) {
      row.combo->setCurrentIndex(1); // İzin ver
      if (row.tempBadgeLabel) row.tempBadgeLabel->hide();
    } else if (isDenied) {
      row.combo->setCurrentIndex(2); // Engelle
      if (row.tempBadgeLabel) row.tempBadgeLabel->hide();
    } else {
      row.combo->setCurrentIndex(0); // Sor
      const bool hasTemp = hasTempGrantCallback_ && hasTempGrantCallback_(row.key);
      if (row.tempBadgeLabel) {
        row.tempBadgeLabel->setVisible(hasTemp);
      }
    }
    row.combo->blockSignals(false);
  }
}

void SiteControlsBubble::updateAboutPageContent() {
  if (aboutUrlLabel_) aboutUrlLabel_->setText(url_.adjusted(QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment).toDisplayString());
  if (aboutProtocolLabel_) {
    aboutProtocolLabel_->setText(url_.scheme() != QLatin1String("http") && url_.scheme() != QLatin1String("https") ? url_.scheme().toUpper() : isHttps_ ? I18n::text(QStringLiteral("site.protocol_https")) : I18n::text(QStringLiteral("site.protocol_http")));
  }
  if (aboutSecurityDetailLabel_) {
    aboutSecurityDetailLabel_->setText(
        url_.scheme() != QLatin1String("http") ? I18n::text(QStringLiteral("site.connection_details_unavailable"))
                 : I18n::text(QStringLiteral("site.protocol_http_desc")));
  }
}

void SiteControlsBubble::keyPressEvent(QKeyEvent *event) {
  if (event->key() == Qt::Key_Escape) {
    hide();
    event->accept();
    return;
  }
  if (event->key() == Qt::Key_Back || event->key() == Qt::Key_Backspace) {
    if (stack_ && stack_->currentIndex() != 0) {
      stack_->setCurrentIndex(0);
      event->accept();
      return;
    }
  }
  QFrame::keyPressEvent(event);
}

void SiteControlsBubble::hideEvent(QHideEvent *event) {
  hasTempGrantCallback_ = nullptr;
  micRowPinned_ = false;
  camRowPinned_ = false;
  QFrame::hideEvent(event);
}

void SiteControlsBubble::paintEvent(QPaintEvent *event) {
  Q_UNUSED(event);
  QStyleOption opt;
  opt.initFrom(this);
  QPainter p(this);
  style()->drawPrimitive(QStyle::PE_Widget, &opt, &p, this);
}

int SiteControlsBubble::permissionChoice(const QString &key) const {
  for (const auto &row : permRows_) {
    if (row.key == key && row.combo) {
      return row.combo->currentIndex();
    }
  }
  return -1;
}

bool SiteControlsBubble::isTemporaryBadgeVisible(const QString &key) const {
  for (const auto &row : permRows_) {
    if (row.key == key && row.tempBadgeLabel) {
      return !row.tempBadgeLabel->isHidden();
    }
  }
  return false;
}

void SiteControlsBubble::setPermissionChoice(const QString &key, int choice) {
  for (const auto &row : permRows_) {
    if (row.key == key && row.combo) {
      row.combo->setCurrentIndex(choice);
      return;
    }
  }
}

void SiteControlsBubble::triggerResetAllPermissions() {
  if (resetAllPermsBtn_) {
    resetAllPermsBtn_->click();
  }
}

QString SiteControlsBubble::securityTitle() const {
  return secStatusTitleLabel_ ? secStatusTitleLabel_->text() : QString();
}

QString SiteControlsBubble::securityDescription() const {
  return secStatusDescLabel_ ? secStatusDescLabel_->text() : QString();
}

QString SiteControlsBubble::cookiesCountText() const {
  return cookiesCountLabel_ ? cookiesCountLabel_->text() : QString();
}

void SiteControlsBubble::triggerClearCookies() {
  if (cookiesClearBtn_) {
    cookiesClearBtn_->click();
  }
}

int SiteControlsBubble::stackIndex() const {
  return stack_ ? stack_->currentIndex() : 0;
}

void SiteControlsBubble::setStackIndex(int idx) {
  if (stack_) {
    stack_->setCurrentIndex(idx);
  }
}

QWidget *SiteControlsBubble::createMicrophoneRow() {
  micRow_ = new QWidget();
  micRow_->setObjectName(QStringLiteral("site-controls-mic-row"));
  auto *column = new QVBoxLayout(micRow_);
  column->setContentsMargins(12, 4, 12, 6);
  column->setSpacing(6);

  auto *row = new QHBoxLayout();
  row->setSpacing(12);
  auto *iconLbl = new QLabel(micRow_);
  iconLbl->setFixedSize(20, 20);
  iconLbl->setPixmap(BrowserIcons::icon(BrowserIcon::Microphone).pixmap(QSize(18, 18)));
  row->addWidget(iconLbl);

  auto *text = new QVBoxLayout();
  text->setSpacing(1);
  auto *title = new QLabel(I18n::text(QStringLiteral("settings.site.microphone")), micRow_);
  title->setObjectName(QStringLiteral("site-controls-row-title"));
  text->addWidget(title);
  micSubtitleLabel_ = new QLabel(micRow_);
  micSubtitleLabel_->setObjectName(QStringLiteral("site-controls-row-subtitle"));
  text->addWidget(micSubtitleLabel_);
  row->addLayout(text, 1);

  micSwitch_ = new GlowToggleSwitch(micRow_);
  micSwitch_->setAccessibleName(I18n::text(QStringLiteral("settings.site.microphone")));
  connect(micSwitch_, &QCheckBox::toggled, this, [this](bool on) { setMicrophoneRule(on ? 1 : 2); });
  row->addWidget(micSwitch_);
  auto *more = new QToolButton(micRow_);
  more->setObjectName(QStringLiteral("site-controls-mic-more"));
  more->setAutoRaise(true);
  more->setCursor(Qt::PointingHandCursor);
  more->setIcon(BrowserIcons::icon(BrowserIcon::ChevronRight));
  more->setIconSize(QSize(14, 14));
  more->setAccessibleName(I18n::text(QStringLiteral("settings.site.microphone")));
  connect(more, &QToolButton::clicked, this, &SiteControlsBubble::openMicrophonePage);
  row->addWidget(more);
  column->addLayout(row);

  micResetBtn_ = new QPushButton(I18n::text(QStringLiteral("site.mic_reset")), micRow_);
  micResetBtn_->setObjectName(QStringLiteral("site-controls-reset-link"));
  micResetBtn_->setCursor(Qt::PointingHandCursor);
  micResetBtn_->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  connect(micResetBtn_, &QPushButton::clicked, this, [this] { setMicrophoneRule(0); });
  auto *resetRow = new QHBoxLayout();
  resetRow->setContentsMargins(32, 0, 0, 0);
  resetRow->addWidget(micResetBtn_);
  resetRow->addStretch(1);
  column->addLayout(resetRow);

  micRow_->hide();
  return micRow_;
}

void SiteControlsBubble::updateMicrophoneRow() {
  if (!micRow_) return;
  const QString key = QStringLiteral("microphone");
  const bool usable = microphoneRulesSupported_ && profileService_ && !canonicalOrigin_.isEmpty();
  const bool allowed = usable && profileService_->allowedOrigins(key).contains(canonicalOrigin_);
  const bool denied = usable && profileService_->deniedOrigins(key).contains(canonicalOrigin_);
  const bool visit = usable && hasTempGrantCallback_ && hasTempGrantCallback_(key);
  // Once shown, the row keeps its place while the bubble stays open (a reset
  // must not slide "Çerezler" under the pointer).
  micRowPinned_ = micRowPinned_ || hasActiveMic_ || allowed || denied || visit;
  micRow_->setVisible(micRowPinned_);
  {
    const QSignalBlocker blocker(micSwitch_);
    micSwitch_->setChecked(!denied && (allowed || visit || hasActiveMic_));
  }
  micSwitch_->setEnabled(usable);
  micResetBtn_->setEnabled(usable && (allowed || denied || visit));
  const QString micUntil = allowed ? allowedUntilText(profileService_, key, canonicalOrigin_) : QString();
  micSubtitleLabel_->setText(denied    ? I18n::text(QStringLiteral("site.mic_blocked"))
                             : !micUntil.isEmpty() ? micUntil
                             : allowed ? I18n::text(QStringLiteral("site.mic_always"))
                             : visit || hasActiveMic_ ? I18n::text(QStringLiteral("site.mic_once"))
                                                      : I18n::text(QStringLiteral("site.ask")));
  // The Mikrofon page mirrors the row.
  if (micPageSwitch_) {
    const QSignalBlocker pageBlocker(micPageSwitch_);
    micPageSwitch_->setChecked(micSwitch_->isChecked());
    micPageSwitch_->setEnabled(usable);
  }
  if (micAlwaysBox_) {
    const QSignalBlocker boxBlocker(micAlwaysBox_);
    micAlwaysBox_->setChecked(allowed);
    micAlwaysBox_->setEnabled(usable && !denied);
  }
  if (micPageSubtitleLabel_)
    micPageSubtitleLabel_->setText(denied ? I18n::text(QStringLiteral("site.mic_blocked"))
                                   : (allowed || visit || hasActiveMic_) ? I18n::text(QStringLiteral("site.mic_allowed"))
                                                                         : I18n::text(QStringLiteral("site.ask")));
  if (micPageHostLabel_) micPageHostLabel_->setText(host_);
}

void SiteControlsBubble::setMicrophoneRule(int choice) {
  if (!microphoneRulesSupported_ || !profileService_ || canonicalOrigin_.isEmpty()) return;
  const QString key = QStringLiteral("microphone");
  if (choice == 1) {
    profileService_->addSitePermissionRule(key, canonicalOrigin_, true);
  } else if (choice == 2) {
    profileService_->addSitePermissionRule(key, canonicalOrigin_, false);
    emit permissionGrantRevoked(key, canonicalOrigin_);
  } else if (choice == 3) {
    // "Her ziyarette izin ver" unticked: no rule, this visit stays allowed.
    profileService_->removeSitePermissionRule(key, canonicalOrigin_);
    emit permissionVisitGrantRequested(key, canonicalOrigin_);
  } else {
    profileService_->removeSitePermissionRule(key, canonicalOrigin_);
    emit permissionGrantRevoked(key, canonicalOrigin_);
  }
  emit permissionRuleChanged(key, canonicalOrigin_, choice == 3 ? 0 : choice);
  refreshPermissions();
  updateMicrophoneRow();
  adjustSize();
}

bool SiteControlsBubble::isMicrophoneRowVisible() const { return micRow_ && !micRow_->isHidden(); }
bool SiteControlsBubble::microphoneSwitchChecked() const { return micSwitch_ && micSwitch_->isChecked(); }
bool SiteControlsBubble::microphoneSwitchEnabled() const { return micSwitch_ && micSwitch_->isEnabled(); }
void SiteControlsBubble::setMicrophoneRulesSupported(bool supported) {
  microphoneRulesSupported_ = supported;
}
QString SiteControlsBubble::microphoneRowSubtitle() const {
  return micSubtitleLabel_ ? micSubtitleLabel_->text() : QString();
}
void SiteControlsBubble::setMicrophoneSwitch(bool on) {
  if (micSwitch_) micSwitch_->setChecked(on);
}
void SiteControlsBubble::triggerMicrophoneReset() {
  if (micResetBtn_) micResetBtn_->click();
}

QWidget *SiteControlsBubble::createMicrophonePage() {
  auto *page = new QWidget();
  auto *layout = new QVBoxLayout(page);
  layout->setContentsMargins(10, 10, 10, 12);
  layout->setSpacing(10);
  layout->addWidget(createSubpageHeader(I18n::text(QStringLiteral("settings.site.microphone")), &micPageHostLabel_,
                                        [this] { stack_->setCurrentIndex(0); }));

  // Switch row: the same choice as the main page's row.
  auto *switchRow = new QHBoxLayout();
  switchRow->setContentsMargins(12, 0, 12, 0);
  switchRow->setSpacing(12);
  auto *icon = new QLabel(page);
  icon->setFixedSize(20, 20);
  icon->setPixmap(BrowserIcons::icon(BrowserIcon::Microphone).pixmap(QSize(18, 18)));
  switchRow->addWidget(icon);
  auto *text = new QVBoxLayout();
  text->setSpacing(1);
  auto *title = new QLabel(I18n::text(QStringLiteral("settings.site.microphone")), page);
  title->setObjectName(QStringLiteral("site-controls-row-title"));
  text->addWidget(title);
  micPageSubtitleLabel_ = new QLabel(page);
  micPageSubtitleLabel_->setObjectName(QStringLiteral("site-controls-row-subtitle"));
  text->addWidget(micPageSubtitleLabel_);
  switchRow->addLayout(text, 1);
  micPageSwitch_ = new GlowToggleSwitch(page);
  micPageSwitch_->setAccessibleName(I18n::text(QStringLiteral("settings.site.microphone")));
  connect(micPageSwitch_, &QCheckBox::toggled, this, [this](bool on) { setMicrophoneRule(on ? 1 : 2); });
  switchRow->addWidget(micPageSwitch_);
  layout->addLayout(switchRow);

  micAlwaysBox_ = new QCheckBox(I18n::text(QStringLiteral("site.mic_every_visit")), page);
  micAlwaysBox_->setCursor(Qt::PointingHandCursor);
  connect(micAlwaysBox_, &QCheckBox::toggled, this, [this](bool on) { setMicrophoneRule(on ? 1 : 3); });
  auto *alwaysRow = new QHBoxLayout();
  alwaysRow->setContentsMargins(44, 0, 12, 0);
  alwaysRow->addWidget(micAlwaysBox_);
  layout->addLayout(alwaysRow);

  // What the site hears (after DaliNira's microphone effects) and from where.
  auto *meterRow = new QHBoxLayout();
  meterRow->setContentsMargins(12, 4, 12, 0);
  meterRow->setSpacing(12);
  auto *meterIcon = new QLabel(page);
  meterIcon->setFixedSize(20, 20);
  meterIcon->setPixmap(BrowserIcons::icon(BrowserIcon::Microphone).pixmap(QSize(18, 18)));
  meterRow->addWidget(meterIcon);
  micLevelBar_ = new QProgressBar(page);
  micLevelBar_->setObjectName(QStringLiteral("site-controls-mic-level"));
  micLevelBar_->setRange(0, 100);
  micLevelBar_->setValue(0);
  micLevelBar_->setTextVisible(false);
  micLevelBar_->setFixedHeight(6);
  micLevelBar_->setStyleSheet(QStringLiteral(
      "QProgressBar#site-controls-mic-level { border: none; border-radius: 3px; background: rgba(128,128,128,0.35); }"
      "QProgressBar#site-controls-mic-level::chunk { border-radius: 3px; background: #8ab4f8; }"));
  meterRow->addWidget(micLevelBar_, 1);
  layout->addLayout(meterRow);
  micDeviceLabel_ = new QLabel(I18n::text(QStringLiteral("site.mic_system_default")), page);
  micDeviceLabel_->setObjectName(QStringLiteral("site-controls-row-subtitle"));
  micDeviceLabel_->setContentsMargins(44, 0, 12, 0);
  layout->addWidget(micDeviceLabel_);

  micManageBtn_ = new QPushButton(I18n::text(QStringLiteral("site.mic_manage")), page);
  micManageBtn_->setObjectName(QStringLiteral("site-controls-nav-row"));
  micManageBtn_->setCursor(Qt::PointingHandCursor);
  micManageBtn_->setIcon(BrowserIcons::icon(BrowserIcon::Settings));
  connect(micManageBtn_, &QPushButton::clicked, this, &SiteControlsBubble::manageMicrophoneRequested);
  layout->addWidget(micManageBtn_);
  layout->addStretch(1);

  micLevelTimer_ = new QTimer(page);
  micLevelTimer_->setInterval(80);
  connect(micLevelTimer_, &QTimer::timeout, this, &SiteControlsBubble::pollMicrophoneLevel);
  connect(stack_, &QStackedWidget::currentChanged, this, [this](int index) {
    if (index == micPageIndex_) {
      pollMicrophoneLevel();
      micLevelTimer_->start();
    } else {
      micLevelTimer_->stop();
    }
  });
  return page;
}

void SiteControlsBubble::openMicrophonePage() {
  if (!stack_ || micPageIndex_ < 0) return;
  updateMicrophoneRow();
  stack_->setCurrentIndex(micPageIndex_);
  adjustSize();
}

bool SiteControlsBubble::isMicrophonePageShown() const {
  return stack_ && micPageIndex_ >= 0 && stack_->currentIndex() == micPageIndex_;
}

bool SiteControlsBubble::microphoneAlwaysChecked() const { return micAlwaysBox_ && micAlwaysBox_->isChecked(); }

void SiteControlsBubble::setMicrophoneAlways(bool always) {
  if (micAlwaysBox_) micAlwaysBox_->setChecked(always);
}

void SiteControlsBubble::setMicrophoneLevelProvider(std::function<float()> provider) {
  micLevelProvider_ = std::move(provider);
}

void SiteControlsBubble::pollMicrophoneLevel() {
  if (!micLevelBar_) return;
  const float db = micLevelProvider_ ? micLevelProvider_() : NAN;
  // -60 dB (silence) .. 0 dB (full scale), as the Ses Efektleri meters.
  const int percent = std::isfinite(db) ? std::clamp(qRound((db + 60.0f) * 100.0f / 60.0f), 0, 100) : 0;
  micLevelBar_->setValue(percent);
}

int SiteControlsBubble::microphoneLevelPercent() const { return micLevelBar_ ? micLevelBar_->value() : 0; }

QString SiteControlsBubble::microphoneDeviceText() const { return micDeviceLabel_ ? micDeviceLabel_->text() : QString(); }

void SiteControlsBubble::triggerMicrophoneManage() {
  if (micManageBtn_) micManageBtn_->click();
}

// ---- Kamera (camera C1) ----------------------------------------------------
// The Mikrofon row and page, for the camera: the same rules and strings,
// without the level meter and device line. Kept apart from the microphone
// code so the user-confirmed microphone controls stay as they are.

QWidget *SiteControlsBubble::createCameraRow() {
  camRow_ = new QWidget();
  camRow_->setObjectName(QStringLiteral("site-controls-cam-row"));
  auto *column = new QVBoxLayout(camRow_);
  column->setContentsMargins(12, 4, 12, 6);
  column->setSpacing(6);

  auto *row = new QHBoxLayout();
  row->setSpacing(12);
  auto *iconLbl = new QLabel(camRow_);
  iconLbl->setFixedSize(20, 20);
  iconLbl->setPixmap(BrowserIcons::icon(BrowserIcon::Camera).pixmap(QSize(18, 18)));
  row->addWidget(iconLbl);

  auto *text = new QVBoxLayout();
  text->setSpacing(1);
  auto *title = new QLabel(I18n::text(QStringLiteral("settings.site.camera")), camRow_);
  title->setObjectName(QStringLiteral("site-controls-row-title"));
  text->addWidget(title);
  camSubtitleLabel_ = new QLabel(camRow_);
  camSubtitleLabel_->setObjectName(QStringLiteral("site-controls-row-subtitle"));
  text->addWidget(camSubtitleLabel_);
  row->addLayout(text, 1);

  camSwitch_ = new GlowToggleSwitch(camRow_);
  camSwitch_->setAccessibleName(I18n::text(QStringLiteral("settings.site.camera")));
  connect(camSwitch_, &QCheckBox::toggled, this, [this](bool on) { setCameraRule(on ? 1 : 2); });
  row->addWidget(camSwitch_);
  auto *more = new QToolButton(camRow_);
  more->setObjectName(QStringLiteral("site-controls-cam-more"));
  more->setAutoRaise(true);
  more->setCursor(Qt::PointingHandCursor);
  more->setIcon(BrowserIcons::icon(BrowserIcon::ChevronRight));
  more->setIconSize(QSize(14, 14));
  more->setAccessibleName(I18n::text(QStringLiteral("settings.site.camera")));
  connect(more, &QToolButton::clicked, this, &SiteControlsBubble::openCameraPage);
  row->addWidget(more);
  column->addLayout(row);

  camResetBtn_ = new QPushButton(I18n::text(QStringLiteral("site.mic_reset")), camRow_);
  camResetBtn_->setObjectName(QStringLiteral("site-controls-reset-link"));
  camResetBtn_->setCursor(Qt::PointingHandCursor);
  camResetBtn_->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  connect(camResetBtn_, &QPushButton::clicked, this, [this] { setCameraRule(0); });
  auto *resetRow = new QHBoxLayout();
  resetRow->setContentsMargins(32, 0, 0, 0);
  resetRow->addWidget(camResetBtn_);
  resetRow->addStretch(1);
  column->addLayout(resetRow);

  camRow_->hide();
  return camRow_;
}

void SiteControlsBubble::updateCameraRow() {
  if (!camRow_) return;
  const QString key = QStringLiteral("camera");
  const bool usable = cameraRulesSupported_ && profileService_ && !canonicalOrigin_.isEmpty();
  const bool allowed = usable && profileService_->allowedOrigins(key).contains(canonicalOrigin_);
  const bool denied = usable && profileService_->deniedOrigins(key).contains(canonicalOrigin_);
  const bool visit = usable && hasTempGrantCallback_ && hasTempGrantCallback_(key);
  // As the Mikrofon row: once shown it keeps its place while the bubble is open.
  camRowPinned_ = camRowPinned_ || hasActiveCam_ || allowed || denied || visit;
  camRow_->setVisible(camRowPinned_);
  {
    const QSignalBlocker blocker(camSwitch_);
    camSwitch_->setChecked(!denied && (allowed || visit || hasActiveCam_));
  }
  camSwitch_->setEnabled(usable);
  camResetBtn_->setEnabled(usable && (allowed || denied || visit));
  const QString camUntil = allowed ? allowedUntilText(profileService_, key, canonicalOrigin_) : QString();
  camSubtitleLabel_->setText(denied    ? I18n::text(QStringLiteral("site.mic_blocked"))
                             : !camUntil.isEmpty() ? camUntil
                             : allowed ? I18n::text(QStringLiteral("site.mic_always"))
                             : visit || hasActiveCam_ ? I18n::text(QStringLiteral("site.mic_once"))
                                                      : I18n::text(QStringLiteral("site.ask")));
  if (camPageSwitch_) {
    const QSignalBlocker pageBlocker(camPageSwitch_);
    camPageSwitch_->setChecked(camSwitch_->isChecked());
    camPageSwitch_->setEnabled(usable);
  }
  if (camAlwaysBox_) {
    const QSignalBlocker boxBlocker(camAlwaysBox_);
    camAlwaysBox_->setChecked(allowed);
    camAlwaysBox_->setEnabled(usable && !denied);
  }
  if (camPageSubtitleLabel_)
    camPageSubtitleLabel_->setText(denied ? I18n::text(QStringLiteral("site.mic_blocked"))
                                   : (allowed || visit || hasActiveCam_) ? I18n::text(QStringLiteral("site.mic_allowed"))
                                                                         : I18n::text(QStringLiteral("site.ask")));
  if (camPageHostLabel_) camPageHostLabel_->setText(host_);
}

void SiteControlsBubble::setCameraRule(int choice) {
  if (!cameraRulesSupported_ || !profileService_ || canonicalOrigin_.isEmpty()) return;
  const QString key = QStringLiteral("camera");
  if (choice == 1) {
    profileService_->addSitePermissionRule(key, canonicalOrigin_, true);
  } else if (choice == 2) {
    profileService_->addSitePermissionRule(key, canonicalOrigin_, false);
    emit permissionGrantRevoked(key, canonicalOrigin_);
  } else if (choice == 3) {
    // "Her ziyarette izin ver" unticked: no rule, this visit stays allowed.
    profileService_->removeSitePermissionRule(key, canonicalOrigin_);
    emit permissionVisitGrantRequested(key, canonicalOrigin_);
  } else {
    profileService_->removeSitePermissionRule(key, canonicalOrigin_);
    emit permissionGrantRevoked(key, canonicalOrigin_);
  }
  emit permissionRuleChanged(key, canonicalOrigin_, choice == 3 ? 0 : choice);
  refreshPermissions();
  updateCameraRow();
  adjustSize();
}

bool SiteControlsBubble::isCameraRowVisible() const { return camRow_ && !camRow_->isHidden(); }
bool SiteControlsBubble::cameraSwitchChecked() const { return camSwitch_ && camSwitch_->isChecked(); }
bool SiteControlsBubble::cameraSwitchEnabled() const { return camSwitch_ && camSwitch_->isEnabled(); }
void SiteControlsBubble::setCameraRulesSupported(bool supported) { cameraRulesSupported_ = supported; }
QString SiteControlsBubble::cameraRowSubtitle() const {
  return camSubtitleLabel_ ? camSubtitleLabel_->text() : QString();
}
void SiteControlsBubble::setCameraSwitch(bool on) {
  if (camSwitch_) camSwitch_->setChecked(on);
}
void SiteControlsBubble::triggerCameraReset() {
  if (camResetBtn_) camResetBtn_->click();
}

QWidget *SiteControlsBubble::createCameraPage() {
  auto *page = new QWidget();
  auto *layout = new QVBoxLayout(page);
  layout->setContentsMargins(10, 10, 10, 12);
  layout->setSpacing(10);
  layout->addWidget(createSubpageHeader(I18n::text(QStringLiteral("settings.site.camera")), &camPageHostLabel_,
                                        [this] { stack_->setCurrentIndex(0); }));

  auto *switchRow = new QHBoxLayout();
  switchRow->setContentsMargins(12, 0, 12, 0);
  switchRow->setSpacing(12);
  auto *icon = new QLabel(page);
  icon->setFixedSize(20, 20);
  icon->setPixmap(BrowserIcons::icon(BrowserIcon::Camera).pixmap(QSize(18, 18)));
  switchRow->addWidget(icon);
  auto *text = new QVBoxLayout();
  text->setSpacing(1);
  auto *title = new QLabel(I18n::text(QStringLiteral("settings.site.camera")), page);
  title->setObjectName(QStringLiteral("site-controls-row-title"));
  text->addWidget(title);
  camPageSubtitleLabel_ = new QLabel(page);
  camPageSubtitleLabel_->setObjectName(QStringLiteral("site-controls-row-subtitle"));
  text->addWidget(camPageSubtitleLabel_);
  switchRow->addLayout(text, 1);
  camPageSwitch_ = new GlowToggleSwitch(page);
  camPageSwitch_->setAccessibleName(I18n::text(QStringLiteral("settings.site.camera")));
  connect(camPageSwitch_, &QCheckBox::toggled, this, [this](bool on) { setCameraRule(on ? 1 : 2); });
  switchRow->addWidget(camPageSwitch_);
  layout->addLayout(switchRow);

  camAlwaysBox_ = new QCheckBox(I18n::text(QStringLiteral("site.mic_every_visit")), page);
  camAlwaysBox_->setCursor(Qt::PointingHandCursor);
  connect(camAlwaysBox_, &QCheckBox::toggled, this, [this](bool on) { setCameraRule(on ? 1 : 3); });
  auto *alwaysRow = new QHBoxLayout();
  alwaysRow->setContentsMargins(44, 0, 12, 0);
  alwaysRow->addWidget(camAlwaysBox_);
  layout->addLayout(alwaysRow);

  camManageBtn_ = new QPushButton(I18n::text(QStringLiteral("site.mic_manage")), page);
  camManageBtn_->setObjectName(QStringLiteral("site-controls-nav-row"));
  camManageBtn_->setCursor(Qt::PointingHandCursor);
  camManageBtn_->setIcon(BrowserIcons::icon(BrowserIcon::Settings));
  connect(camManageBtn_, &QPushButton::clicked, this, &SiteControlsBubble::manageCameraRequested);
  layout->addWidget(camManageBtn_);
  layout->addStretch(1);
  return page;
}

void SiteControlsBubble::openCameraPage() {
  if (!stack_ || camPageIndex_ < 0) return;
  updateCameraRow();
  stack_->setCurrentIndex(camPageIndex_);
  adjustSize();
}

bool SiteControlsBubble::isCameraPageShown() const {
  return stack_ && camPageIndex_ >= 0 && stack_->currentIndex() == camPageIndex_;
}

bool SiteControlsBubble::cameraAlwaysChecked() const { return camAlwaysBox_ && camAlwaysBox_->isChecked(); }

void SiteControlsBubble::setCameraAlways(bool always) {
  if (camAlwaysBox_) camAlwaysBox_->setChecked(always);
}

void SiteControlsBubble::triggerCameraManage() {
  if (camManageBtn_) camManageBtn_->click();
}
