#include "app/shell/CutInfoDialog.h"

#include "core/Document.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QVBoxLayout>

namespace wp {

namespace {
    bool same(const CutInfo &a, const CutInfo &b)
    {
        return a.title == b.title && a.episode == b.episode && a.part == b.part
            && a.scene == b.scene && a.cut == b.cut && a.artist == b.artist && a.memo == b.memo
            && a.slateOnRenders == b.slateOnRenders && a.lengthLocked == b.lengthLocked;
    }
} // namespace

CutInfoDialog::CutInfoDialog(Document *doc, QWidget *parent)
    : QDialog(parent)
    , m_doc(doc)
{
    setWindowTitle(tr("Cut Information"));
    setMinimumWidth(420);
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 12);
    v->setSpacing(12);

    auto *form = new QFormLayout;
    form->setHorizontalSpacing(12);
    form->setVerticalSpacing(8);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    auto line = [this, form](const QString &label, const QString &placeholder = {}) {
        auto *e = new QLineEdit(this);
        e->setPlaceholderText(placeholder);
        form->addRow(label, e);
        return e;
    };
    m_title = line(tr("Title"), tr("Production title"));
    m_episode = line(tr("Episode"), tr("e.g. 05"));
    m_part = line(tr("Part"), tr("A / B"));
    m_scene = line(tr("Scene"), tr("S."));
    m_cut = line(tr("Cut"), tr("C. e.g. 068"));
    m_artist = line(tr("Artist"), tr("Assigned animator"));
    m_memo = new QPlainTextEdit(this);
    m_memo->setFixedHeight(72);
    m_memo->setPlaceholderText(tr("Notes for this cut"));
    m_memo->setTabChangesFocus(true);
    form->addRow(tr("Memo"), m_memo);
    m_slate = new QCheckBox(tr("Burn the slate into exported frames"), this);
    form->addRow(QString(), m_slate);
    v->addLayout(form);

    const Scene &scene = doc->scene();
    m_duration = new QLabel(tr("Duration %1  ·  %2 fps  ·  %3 × %4")
                                .arg(secondsPlusFrames(scene.frameCount, scene.fps))
                                .arg(scene.fps)
                                .arg(scene.width)
                                .arg(scene.height),
        this);
    m_duration->setProperty("dim", true);
    v->addWidget(m_duration);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &CutInfoDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &CutInfoDialog::reject);
    v->addWidget(buttons);

    setInfo(scene.cut);
}

CutInfo CutInfoDialog::info() const
{
    CutInfo c;
    c.title = m_title->text().trimmed();
    c.episode = m_episode->text().trimmed();
    c.part = m_part->text().trimmed();
    c.scene = m_scene->text().trimmed();
    c.cut = m_cut->text().trimmed();
    c.artist = m_artist->text().trimmed();
    c.memo = m_memo->toPlainText();
    c.slateOnRenders = m_slate->isChecked();
    c.lengthLocked = m_doc->scene().cut.lengthLocked;
    c.workSeconds = m_doc->scene().cut.workSeconds;
    return c;
}

void CutInfoDialog::setInfo(const CutInfo &c)
{
    m_title->setText(c.title);
    m_episode->setText(c.episode);
    m_part->setText(c.part);
    m_scene->setText(c.scene);
    m_cut->setText(c.cut);
    m_artist->setText(c.artist);
    m_memo->setPlainText(c.memo);
    m_slate->setChecked(c.slateOnRenders);
}

bool CutInfoDialog::apply()
{
    const CutInfo now = info();
    if (same(now, m_doc->scene().cut))
        return false;
    m_doc->setCutInfo(now);
    return true;
}

void CutInfoDialog::accept()
{
    apply();
    QDialog::accept();
}

QString CutInfoDialog::chipText(const CutInfo &info)
{
    QStringList parts;
    if (!info.cut.isEmpty())
        parts << QStringLiteral("C.%1").arg(info.cut);
    if (!info.part.isEmpty())
        parts << info.part;
    return parts.join(QStringLiteral(" · "));
}

} // namespace wp
