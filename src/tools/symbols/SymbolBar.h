#pragma once

#include <QWidget>

class QHBoxLayout;

namespace wp {

class Document;

// "Page > Butterfly" at the top of the canvas while a symbol is edited.
class SymbolBar : public QWidget {
    Q_OBJECT

public:
    SymbolBar(Document &doc, QWidget *parent);

    // What it says, for tests: the names from the page to the open symbol.
    QStringList crumbs() const { return m_crumbs; }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void rebuild();

    Document &m_doc;
    QHBoxLayout *m_row;
    QStringList m_crumbs;
};

} // namespace wp
