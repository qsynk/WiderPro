#pragma once

#include <QDialog>

class QTextBrowser;

namespace wp {

// "Getting Started": a styled, scrollable guide to the workspace.
class HelpDialog : public QDialog {
    Q_OBJECT

public:
    explicit HelpDialog(QWidget *parent = nullptr);
    static QString buildHtml(); // Themed HTML of the guide
    QString plainText() const;

private:
    void refresh();
    QTextBrowser *m_browser;
};

} // namespace wp
