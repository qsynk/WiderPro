#include "tools/drawing/PresetBar.h"

#include "app/Theme.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QSettings>
#include <QToolButton>

namespace wp {

namespace {

QSettings openSettings()
{
    return QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("qsynk"),
        QStringLiteral("WiderPro"));
}

QString keyPrefix(const QString &toolId)
{
    return QStringLiteral("presets/") + toolId + QLatin1Char('/');
}

} // namespace

QString PresetBar::sanitizedName(const QString &name)
{
    QString n = name.trimmed();
    n.replace(QLatin1Char('/'), QLatin1Char('-'));
    n.replace(QLatin1Char('\\'), QLatin1Char('-'));
    return n;
}

QStringList PresetBar::userPresetNames(const QString &toolId)
{
    QSettings s = openSettings();
    s.beginGroup(QStringLiteral("presets/") + toolId);
    QStringList names = s.childKeys();
    names.removeDuplicates();
    names.sort(Qt::CaseInsensitive);
    return names;
}

QVariantMap PresetBar::userPreset(const QString &toolId, const QString &name)
{
    QSettings s = openSettings();
    return s.value(keyPrefix(toolId) + sanitizedName(name)).toMap();
}

void PresetBar::saveUserPreset(const QString &toolId, const QString &name, const QVariantMap &v)
{
    QSettings s = openSettings();
    s.setValue(keyPrefix(toolId) + sanitizedName(name), v);
    s.sync();
}

void PresetBar::removeUserPreset(const QString &toolId, const QString &name)
{
    QSettings s = openSettings();
    s.remove(keyPrefix(toolId) + sanitizedName(name));
    s.sync();
}

PresetBar::PresetBar(const QString &toolId, std::function<QVariantMap()> current,
    const QVector<Preset> &builtins, QWidget *parent)
    : QWidget(parent)
    , m_toolId(toolId)
    , m_current(std::move(current))
    , m_builtins(builtins)
{
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(4);
    m_combo = new QComboBox(this);
    m_combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_combo->setMinimumContentsLength(6);
    m_combo->setToolTip(tr("Presets"));
    m_combo->setPlaceholderText(tr("Presets"));
    h->addWidget(m_combo, 1);

    auto makeButton = [this, h](const QString &iconName, const QString &tip,
                          const QString &fallbackText) {
        auto *b = new QToolButton(this);
        b->setIcon(icon(iconName));
        if (b->icon().isNull())
            b->setText(fallbackText); // Icon files may be missing: keep the button usable
        b->setToolTip(tip);
        b->setAutoRaise(true);
        h->addWidget(b);
        return b;
    };
    m_save = makeButton(QStringLiteral("actions/add"), tr("Save current settings as a preset"), QStringLiteral("+"));
    m_rename = makeButton(QStringLiteral("actions/settings"), tr("Rename preset"), QStringLiteral("Aa"));
    m_delete = makeButton(QStringLiteral("actions/remove"), tr("Delete preset"), QStringLiteral("-"));

    connect(m_combo, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (m_updating || i < 0)
            return;
        selectPreset(m_combo->itemText(i));
    });
    connect(m_save, &QToolButton::clicked, this, &PresetBar::promptSave);
    connect(m_rename, &QToolButton::clicked, this, &PresetBar::promptRename);
    connect(m_delete, &QToolButton::clicked, this, [this]() { deleteCurrent(); });
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this]() {
        m_save->setIcon(icon(QStringLiteral("actions/add")));
        m_rename->setIcon(icon(QStringLiteral("actions/settings")));
        m_delete->setIcon(icon(QStringLiteral("actions/remove")));
    });
    rebuildCombo();
    updateButtons();
}

QStringList PresetBar::presetNames() const
{
    QStringList names;
    for (const Preset &p : m_builtins)
        names << p.name;
    for (const QString &n : userPresetNames(m_toolId))
        if (!names.contains(n))
            names << n;
    return names;
}

bool PresetBar::isBuiltin(const QString &name) const
{
    for (const Preset &p : m_builtins)
        if (p.name == name)
            return true;
    return false;
}

QString PresetBar::currentName() const
{
    return m_combo->currentIndex() >= 0 ? m_combo->currentText() : QString();
}

void PresetBar::rebuildCombo(const QString &select)
{
    m_updating = true;
    m_combo->clear();
    m_combo->addItems(presetNames());
    m_combo->setCurrentIndex(select.isEmpty() ? -1 : m_combo->findText(select));
    m_updating = false;
}

void PresetBar::updateButtons()
{
    const QString n = currentName();
    const bool user = !n.isEmpty() && !isBuiltin(n);
    m_rename->setEnabled(user);
    m_delete->setEnabled(user);
}

void PresetBar::selectPreset(const QString &name)
{
    const int idx = m_combo->findText(name);
    if (idx < 0)
        return;
    if (m_combo->currentIndex() != idx) {
        m_updating = true;
        m_combo->setCurrentIndex(idx);
        m_updating = false;
    }
    updateButtons();
    QVariantMap values;
    bool found = false;
    for (const Preset &p : m_builtins)
        if (p.name == name) {
            values = p.values;
            found = true;
        }
    if (!found)
        values = userPreset(m_toolId, name);
    emit presetChosen(values);
}

bool PresetBar::saveCurrentAs(const QString &rawName)
{
    const QString name = sanitizedName(rawName);
    if (name.isEmpty() || isBuiltin(name) || !m_current)
        return false;
    saveUserPreset(m_toolId, name, m_current());
    rebuildCombo(name);
    updateButtons();
    return true;
}

bool PresetBar::renameCurrent(const QString &rawName)
{
    const QString old = currentName();
    const QString name = sanitizedName(rawName);
    if (old.isEmpty() || isBuiltin(old) || name.isEmpty() || isBuiltin(name))
        return false;
    if (name == old)
        return true;
    saveUserPreset(m_toolId, name, userPreset(m_toolId, old));
    removeUserPreset(m_toolId, old);
    rebuildCombo(name);
    updateButtons();
    return true;
}

bool PresetBar::deleteCurrent()
{
    const QString old = currentName();
    if (old.isEmpty() || isBuiltin(old))
        return false;
    removeUserPreset(m_toolId, old);
    rebuildCombo();
    updateButtons();
    return true;
}

void PresetBar::promptSave()
{
    bool ok = false;
    const QString name = QInputDialog::getText(
        this, tr("Save Preset"), tr("Preset name:"), QLineEdit::Normal, currentName(), &ok);
    if (ok)
        saveCurrentAs(name);
}

void PresetBar::promptRename()
{
    bool ok = false;
    const QString name = QInputDialog::getText(
        this, tr("Rename Preset"), tr("Preset name:"), QLineEdit::Normal, currentName(), &ok);
    if (ok)
        renameCurrent(name);
}

} // namespace wp
