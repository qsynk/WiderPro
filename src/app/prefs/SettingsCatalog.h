#pragma once

#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVector>

#include <functional>

class QWidget;

namespace wp {

// Every setting of the program in one list: the settings window is built from
// it and the search can find, and switch, what is in it.
struct Setting {
    enum class Type { Toggle, Choice, Slider, Colour, Widget };

    QString id; // "general.theme"
    int page = 0; // PreferencesDialog::Page
    QString section;
    QString label;
    QString hint; // One short line, may be empty
    QString keywords; // Extra words that find it
    Type type = Type::Toggle;

    std::function<QVariant()> get;
    std::function<void(const QVariant &)> set; // Takes effect at once
    QVariant def; // For "Reset Defaults"

    QStringList choices; // Choice: get/set the index
    double min = 0, max = 1; // Slider
    int decimals = 0;
    QString suffix;
    std::function<QWidget *(QWidget *)> make; // Widget
};

QVector<Setting> settingsCatalog();
// Whether every word of `query` is in the label, hint, section or keywords.
bool settingMatches(const Setting &setting, const QString &query);
// True when all words of `query` are in `text`.
bool wordsMatch(const QString &query, const QString &text);

} // namespace wp
