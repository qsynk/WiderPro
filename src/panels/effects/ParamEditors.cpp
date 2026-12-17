#include "panels/effects/ParamEditors.h"

#include "app/Theme.h"
#include "core/Document.h"
#include "core/EffectParams.h"
#include "widgets/OptionsForm.h"
#include "widgets/ResponseCurveEditor.h"

#include <QColorDialog>
#include <QPointer>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>

namespace wp {

namespace {

    QIcon swatchIcon(const QColor &c)
    {
        QPixmap px(14, 14);
        px.fill(c.isValid() ? c : QColor(Qt::magenta));
        return QIcon(px);
    }

    // Combo box listing every swatch of the palettes; the current id is selected.
    void fillSwatchCombo(QComboBox *combo, const PaletteList &palettes, ColorId current)
    {
        for (const Palette &pal : palettes.palettes)
            for (const Swatch &sw : pal.swatches) {
                const QString name = sw.name.isEmpty() ? QString::number(sw.id, 16) : sw.name;
                combo->addItem(swatchIcon(sw.representativeColor()),
                    pal.name.isEmpty() ? name : QStringLiteral("%1 / %2").arg(pal.name, name),
                    QVariant::fromValue<qulonglong>(sw.id));
            }
        const int idx = combo->findData(QVariant::fromValue<qulonglong>(current));
        if (idx >= 0)
            combo->setCurrentIndex(idx);
        else
            combo->setCurrentIndex(-1);
    }

    // Lists colour override pairs: source swatch, target swatch or colour.
    class ColorMapEditor : public QWidget {
    public:
        ColorMapEditor(const PaletteList &palettes, const QVariantList &value,
            std::function<void(const QVariantList &)> set, QWidget *parent)
            : QWidget(parent)
            , m_palettes(palettes)
            , m_pairs(colorOverridesFromVariant(value))
            , m_set(std::move(set))
        {
            m_layout = new QVBoxLayout(this);
            m_layout->setContentsMargins(0, 0, 0, 0);
            m_layout->setSpacing(3);
            rebuild();
        }

    private:
        void commit() { m_set(colorOverridesToVariant(m_pairs)); }

        void rebuild()
        {
            ++m_generation;
            while (QLayoutItem *it = m_layout->takeAt(0)) {
                if (QWidget *w = it->widget())
                    w->deleteLater();
                delete it;
            }
            for (int i = 0; i < m_pairs.size(); ++i)
                m_layout->addWidget(makeRow(i));
            auto *add = new QPushButton(tr("Add colour pair"), this);
            add->setEnabled(!m_palettes.isEmpty());
            connect(add, &QPushButton::clicked, this, [this]() {
                ColorOverridePair p;
                for (const Palette &pal : m_palettes.palettes)
                    if (!pal.swatches.isEmpty()) {
                        p.from = pal.swatches.first().id;
                        break;
                    }
                p.toColor = QColor(255, 0, 0);
                m_pairs.push_back(p);
                commit();
                rebuild();
            });
            m_layout->addWidget(add);
        }

        QWidget *makeRow(int i)
        {
            auto *row = new QWidget(this);
            auto *h = new QHBoxLayout(row);
            h->setContentsMargins(0, 0, 0, 0);
            h->setSpacing(3);
            auto *from = new QComboBox(row);
            fillSwatchCombo(from, m_palettes, m_pairs[i].from);
            from->setToolTip(tr("Colour to replace"));
            connect(from, &QComboBox::activated, this, [this, i, from]() {
                m_pairs[i].from = from->currentData().toULongLong();
                commit();
            });
            auto *arrow = new QLabel(QStringLiteral("→"), row);
            auto *to = new QComboBox(row);
            to->addItem(tr("Custom colour"), QVariant::fromValue<qulonglong>(0));
            fillSwatchCombo(to, m_palettes, m_pairs[i].toId);
            if (!m_pairs[i].toId)
                to->setCurrentIndex(0);
            to->setToolTip(tr("Replace with a swatch or a custom colour"));
            auto *color = new QToolButton(row);
            color->setFixedSize(28, 22);
            auto paint = [color](const QColor &c) {
                color->setStyleSheet(QStringLiteral(
                    "QToolButton { background: %1; border: 1px solid %2; border-radius: 4px; }")
                                         .arg(c.name(QColor::HexArgb), Theme::colors().border.name()));
            };
            paint(m_pairs[i].toColor.isValid() ? m_pairs[i].toColor : QColor(Qt::red));
            color->setVisible(!m_pairs[i].toId);
            connect(to, &QComboBox::activated, this, [this, i, to, color, paint]() {
                m_pairs[i].toId = to->currentData().toULongLong();
                if (!m_pairs[i].toId && !m_pairs[i].toColor.isValid())
                    m_pairs[i].toColor = QColor(255, 0, 0);
                color->setVisible(!m_pairs[i].toId);
                paint(m_pairs[i].toColor.isValid() ? m_pairs[i].toColor : QColor(Qt::red));
                commit();
            });
            connect(color, &QToolButton::clicked, this, [this, i, paint, color]() {
                // The modal dialog spins an event loop: a rebuild may deleteLater() this editor
                // and the button meanwhile, so guard both and re-check the index afterwards.
                QPointer<ColorMapEditor> self(this);
                QPointer<QToolButton> btn(color);
                const int generation = m_generation;
                if (i < 0 || i >= m_pairs.size())
                    return;
                const QColor c = QColorDialog::getColor(m_pairs[i].toColor, color, QString(),
                    QColorDialog::ShowAlphaChannel);
                // A rebuild meanwhile may have re-indexed the pairs: then `i` is another pair.
                if (!c.isValid() || !self || self->m_generation != generation
                    || i >= self->m_pairs.size())
                    return;
                m_pairs[i].toColor = c;
                if (btn)
                    paint(c);
                commit();
            });
            auto *del = new QToolButton(row);
            del->setText(QStringLiteral("✕"));
            del->setAutoRaise(true);
            del->setToolTip(tr("Remove pair"));
            connect(del, &QToolButton::clicked, this, [this, i]() {
                m_pairs.removeAt(i);
                commit();
                rebuild();
            });
            h->addWidget(from, 1);
            h->addWidget(arrow);
            h->addWidget(to, 1);
            h->addWidget(color);
            h->addWidget(del);
            return row;
        }

        PaletteList m_palettes;
        QVector<ColorOverridePair> m_pairs;
        int m_generation = 0;
        std::function<void(const QVariantList &)> m_set;
        QVBoxLayout *m_layout = nullptr;
    };

} // namespace

void addEffectParamEditors(OptionsForm *form, const QVector<ParamSpec> &specs,
    const QVariantMap &values, const Document *doc,
    const std::function<void(const QString &, const QVariant &)> &set)
{
    for (const ParamSpec &spec : specs) {
        const QString key = spec.key;
        switch (spec.kind) {
        case ParamSpec::Kind::Number:
            form->addSlider(spec.label, spec.min, spec.max, values.value(key).toDouble(),
                spec.decimals, [set, key](double v) { set(key, v); });
            break;
        case ParamSpec::Kind::Color:
            form->addColor(spec.label, values.value(key).value<QColor>(),
                [set, key](const QColor &c) { set(key, c); });
            break;
        case ParamSpec::Kind::Bool:
            form->addCheck(
                spec.label, values.value(key).toBool(), [set, key](bool v) { set(key, v); });
            break;
        case ParamSpec::Kind::Choice: {
            const QVariant cur = values.value(key);
            const QStringList choices = spec.choices;
            // Effect choices are translated display strings: never store one (the
            // renderer reads an index). Generator choices are untranslated keys that
            // the renderer compares as strings, so those are stored as the key.
            int curIndex = -1;
            if (cur.typeId() == QMetaType::QString) {
                curIndex = int(choices.indexOf(cur.toString()));
                if (curIndex < 0)
                    for (int i = 0; i < choices.size(); ++i)
                        if (choices[i].startsWith(cur.toString(), Qt::CaseInsensitive)) {
                            curIndex = i;
                            break;
                        }
            }
            const bool asIndex = !spec.choicesAreKeys;
            QStringList shown;
            for (const QString &c : choices)
                shown << (c.isEmpty() ? c : c.left(1).toUpper() + c.mid(1));
            const int idx = cur.typeId() != QMetaType::QString ? cur.toInt() : curIndex;
            form->addCombo(spec.label, shown, std::max(0, idx), [set, key, choices, asIndex](int i) {
                set(key, asIndex ? QVariant(i) : QVariant(choices.value(i)));
            });
            break;
        }
        case ParamSpec::Kind::Curve: {
            auto *editor = new ResponseCurveEditor(form);
            editor->setMinimumHeight(130);
            editor->setCurve(curveFromVariant(values.value(key)));
            QObject::connect(editor, &ResponseCurveEditor::curveChanged, editor,
                [set, key](const ResponseCurve &c) { set(key, curveToVariant(c)); });
            form->addWidget(spec.label, editor);
            break;
        }
        case ParamSpec::Kind::Layer: {
            QStringList names { QObject::tr("(none)") };
            QVector<Uid> uids { 0 };
            if (doc)
                doc->scene().forEachLayer([&](Layer *l) {
                    if (l == doc->scene().root.get())
                        return;
                    names << QString(l->depth() * 2, QLatin1Char(' ')) + l->name;
                    uids << l->uid;
                });
            const int idx = std::max(0, int(uids.indexOf(layerRefFromString(values.value(key)))));
            form->addCombo(spec.label, names, idx, [set, key, uids](int i) {
                set(key, layerRefToString(uids.value(i)));
            });
            break;
        }
        case ParamSpec::Kind::ColorMap: {
            auto *editor = new ColorMapEditor(doc ? doc->scene().palettes : PaletteList(),
                values.value(key).toList(),
                [set, key](const QVariantList &v) { set(key, v); }, form);
            form->addFullWidthWidget(editor);
            break;
        }
        }
    }
}

} // namespace wp
