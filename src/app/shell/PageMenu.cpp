// The workspace menu: go to one (the pointer over a name shows it), and make,
// copy, rename, delete, mirror, save and load workspaces.

#include "app/shell/PageManager.h"

#include <QFile>
#include <QFileDialog>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>

namespace wp {

void PageManager::showMenu(const QPoint &global, QWidget *parent)
{
    QMenu menu(parent);
    for (const PageDef &p : std::as_const(m_pages)) {
        QAction *a = menu.addAction(p.title);
        a->setData(p.id);
        a->setCheckable(true);
        a->setChecked(p.id == m_current);
    }
    menu.addSeparator();
    QAction *add = menu.addAction(tr("New Workspace..."));
    QAction *copy = menu.addAction(tr("Duplicate..."));
    QAction *rename = isOwn(m_current) ? menu.addAction(tr("Rename...")) : nullptr;
    QAction *remove = isOwn(m_current) ? menu.addAction(tr("Delete")) : nullptr;
    menu.addSeparator();
    QAction *flip = menu.addAction(tr("Swap Left and Right"));
    QAction *save = menu.addAction(tr("Save This Layout"));
    QAction *reset = menu.addAction(tr("Reset This Layout"));
    menu.addSeparator();
    QAction *out = menu.addAction(tr("Export..."));
    QAction *in = menu.addAction(tr("Import..."));

    connect(&menu, &QMenu::hovered, this, [this](QAction *a) {
        const QString id = a->data().toString();
        id.isEmpty() ? endPreview() : preview(id);
    });
    // The menu keeps its place while a preview moves the panels under it.
    QAction *chosen = menu.exec(global - QPoint(menu.sizeHint().width(), 0));
    endPreview();
    if (!chosen)
        return;

    const PageDef *here = page(m_current);
    const QString title = here ? here->title : QString();
    auto ask = [this, parent](const QString &heading, const QString &start, QString *name) {
        bool ok = false;
        *name = QInputDialog::getText(
            parent, heading, tr("Name"), QLineEdit::Normal, start, &ok)
                    .trimmed();
        return ok && !name->isEmpty();
    };
    const QString filter = tr("Workspaces (*.wpworkspace)");
    QString name;
    if (const QString id = chosen->data().toString(); !id.isEmpty())
        switchTo(id);
    else if (chosen == add && ask(tr("New Workspace"), QString(), &name))
        addPage(name);
    else if (chosen == copy && ask(tr("Duplicate Workspace"), tr("%1 copy").arg(title), &name))
        addPage(name);
    else if (rename && chosen == rename && ask(tr("Rename Workspace"), title, &name))
        renamePage(m_current, name);
    else if (remove && chosen == remove) {
        if (QMessageBox::question(parent, tr("Delete Workspace"), tr("Delete \"%1\"?").arg(title),
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel)
            == QMessageBox::Yes)
            removePage(m_current);
    } else if (chosen == flip) {
        mirror();
    } else if (chosen == save) {
        emit saveRequested();
    } else if (chosen == reset) {
        emit resetRequested();
    } else if (chosen == out) {
        QString path = QFileDialog::getSaveFileName(
            parent, tr("Export Workspace"), title + QStringLiteral(".wpworkspace"), filter);
        if (path.isEmpty())
            return;
        QFile file(path);
        const QByteArray data = exportPage(m_current);
        if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size())
            QMessageBox::warning(parent, tr("Export Workspace"), tr("The file could not be written."));
    } else if (chosen == in) {
        const QString path
            = QFileDialog::getOpenFileName(parent, tr("Import Workspace"), QString(), filter);
        if (path.isEmpty())
            return;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || importPage(file.readAll()).isEmpty())
            QMessageBox::warning(parent, tr("Import Workspace"), tr("This is not a workspace file."));
    }
}

} // namespace wp
