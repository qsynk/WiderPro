#pragma once

#include <QString>

class QWidget;

namespace wp::agent {
// The export of a recording: choose, then it runs while drawing goes on.
void exportRecordingVideo(QWidget *parent, const QString &database);
// The dataset export asks first: it makes a copy that may be shared.
void exportRecordingDataset(QWidget *parent, const QString &database);
}
