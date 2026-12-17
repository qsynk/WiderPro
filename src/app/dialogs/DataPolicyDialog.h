#pragma once

// Help > Local Data & AI Policy... (G201): clearly states WiderPro's strict
// no-generative-AI commitment, offline-first design, zero telemetry policy,
// and exact local storage locations on disk.

#include <QDialog>
#include <QString>

class QTextBrowser;

namespace wp {

class DataPolicyDialog : public QDialog {
    Q_OBJECT

public:
    explicit DataPolicyDialog(QWidget *parent = nullptr);

    static QString buildHtml();
    static QString plainSummary();

    QTextBrowser *browser() const { return m_browser; }

private:
    QTextBrowser *m_browser = nullptr;
};

} // namespace wp
