#pragma once

#include <QColor>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QVector>

#include <optional>

class QApplication;

namespace dalinira::theme {

struct ThemeDefinition {
  QString id;
  QString name;        // User-facing name (custom) or fallback display name
  QString nameKey;     // I18n key for built-in presets; empty for custom themes
  QString category;    // "classic", "colorful", "gradient", "custom"
  QString accent;          // Primary accent (#rrggbb)
  QString accentSecondary; // Secondary accent (#rrggbb)
  QString background;      // Base background color (#rrggbb)
  QString text;            // Foreground text color (#rrggbb)
  QString card;            // Card/surface color (#rrggbb)
  QString border;          // Border color (#rrggbb)
  QString gradientStart;   // Gradient start (#rrggbb)
  QString gradientEnd;     // Gradient end (#rrggbb)
  bool builtin = true;

  QString displayName() const;
  QString swatchCss() const;
  QJsonObject toJson() const;
};

struct ResolvedThemePalette {
  QString id;
  QString name;
  QString category;
  bool isLight = false;
  bool isDefault = true;
  bool custom = false;

  // Browser chrome (Qt) & New Tab shared semantic tokens
  QColor windowBg;
  QColor toolbarBg;
  QColor omniboxBg;
  QColor omniboxFocusBg;
  QColor omniboxBorder;
  QColor text;
  QColor mutedText;
  QColor accent;
  QColor accentSecondary;
  QColor accentFg;         // High-contrast foreground on top of `accent`
  QColor accentHover;      // Hover fill for primary accent controls
  QColor accentFocus;      // Focus ring / outline color
  QColor accentSoftBg;     // Soft tinted fill for selected sidebar/cards/rows
  QColor accentSoftBorder; // Border for selected items / badges / notices
  QColor accentSoftText;   // High-contrast text on `accentSoftBg` / `toolbarBg`
  QColor cardBg;
  QColor border;
  QColor activeTabBg;
  QColor gradientStart;
  QColor gradientEnd;

  QJsonObject toNewTabJson() const;
};

// Returns the 28 built-in DaliNira theme presets (6 classic, 14 colorful, 8 gradient).
const QVector<ThemeDefinition> &builtinThemes();

// Loads user-created custom themes from QSettings ("appearance/customThemes").
QVector<ThemeDefinition> loadCustomThemes();

// Returns all available themes (built-in + custom).
QVector<ThemeDefinition> allThemes();

// Finds a theme by ID (returns default theme if not found).
ThemeDefinition themeById(const QString &id);

bool isBuiltinThemeId(const QString &id);
bool isValidThemeId(const QString &id);
bool isValidHexColor(const QString &hex);

// Active theme persistence ("appearance/activeThemeId").
QString activeThemeId();
bool setActiveThemeId(const QString &id);

// Custom theme CRUD (built-in themes are never modified or deleted).
// When `input.id` is empty, creates a new custom theme with a generated ID.
// When `input.id` matches an existing custom theme, updates/renames it.
// Returns saved theme ID on success, or empty string on validation failure.
QString saveCustomTheme(const ThemeDefinition &input, QString *errorOut = nullptr);
bool deleteCustomTheme(const QString &id);

// WCAG 2.1 contrast utilities (ensures safe readability).
double contrastRatio(const QColor &a, const QColor &b);
QColor ensureTextContrast(const QColor &preferredText, const QColor &background, double minRatio = 4.5);

// Resolves a ThemeDefinition for the current effective light/dark appearance.
ResolvedThemePalette resolveTheme(const ThemeDefinition &def, bool isLight);
ResolvedThemePalette resolveActiveTheme(bool isLight);

// A Firefox theme the user wears (installed in the Gecko profile): its name
// and Firefox theme.colors ("#rrggbb" by Firefox key). While one is stored
// it is DaliNira's chrome theme (resolveActiveTheme) and decides light or
// dark; the DaliNira theme chosen before stays stored for afterwards.
struct FirefoxTheme {
  QString id;
  QString name;
  QString colorScheme;             // "", light or dark
  QHash<QString, QString> colors;  // frame, toolbar, toolbar_field, tab_line, ...

  // Light or dark: the theme's color_scheme, else its toolbar's (or frame's)
  // lightness; std::nullopt when it names neither.
  std::optional<bool> isLight() const;
  // The color as the theme gives it ("#rrggbb", or "#rrggbbaa" with alpha);
  // invalid when it names none.
  QColor color(const char *key) const;
  bool operator==(const FirefoxTheme &) const = default;
};

// "appearance/firefoxTheme": the worn Firefox theme, validated on read.
std::optional<FirefoxTheme> activeFirefoxTheme();
// Stores (or, with an empty id, clears) the worn Firefox theme. Returns
// whether anything changed. Call syncFirefoxThemeAppearance() after it.
bool setActiveFirefoxTheme(const FirefoxTheme &theme);
bool clearActiveFirefoxTheme();
// Sets layout::setAppearanceSchemeOverride from the stored Firefox theme.
void syncFirefoxThemeAppearance();
// DaliNira's palette from a Firefox theme's own colors (as Firefox paints
// its tab strip, toolbar and address bar), readable whatever they are.
ResolvedThemePalette resolveFirefoxTheme(const FirefoxTheme &theme);

// Synchronizes QApplication::palette() Highlight/Link roles with the active
// resolved theme accent so Qt widgets, toggles, icons, and popups stay unified.
void applyActiveThemeToApplicationPalette(QApplication *app);

// Serializes active + custom themes for GeckoNewTabController IPC state.
QJsonObject buildNewTabThemesPayload(bool isLight);

}  // namespace dalinira::theme
