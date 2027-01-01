#pragma once

#include "lettering/TextList.h"
#include "panels/PanelRegistry.h"

#include <QTimer>
#include <QWidget>

class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;

namespace wp {

// Every text of the page, or of all pages, to read and correct in one place.
class ScriptPanel : public QWidget {
    Q_OBJECT

public:
    ScriptPanel(const AppContext &ctx, QWidget *parent = nullptr);

    const QVector<lettering::Line> &shown() const { return m_lines; }
    void setAllPages(bool on);
    void setSearch(const QString &text);
    void replaceAll(const QString &with);
    void setText(int row, const QString &text);
    void refresh();
    bool exportTo(const QString &path);
    bool importFrom(const QString &path);

protected:
    void showEvent(QShowEvent *event) override;

private:
    void later();
    void goTo(int row, bool leaf);
    void say(const QString &message);
    void report(const lettering::Applied &applied);

    AppContext m_ctx;
    QListWidget *m_list = nullptr;
    QWidget *m_replaceRow = nullptr;
    QLineEdit *m_replace = nullptr;
    QLabel *m_empty = nullptr;
    QTimer m_later;
    QVector<lettering::Line> m_lines;
    QString m_search;
    bool m_all = false, m_filling = false, m_stale = true;
};

} // namespace wp
