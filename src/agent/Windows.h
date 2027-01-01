#pragma once

#include "agent/Wpl.h"

#include <functional>

class QWidget;

namespace wp::agent {

// The dialog or menu that waits for an answer; null when none does.
QWidget *openWindow();
bool isForPersonOnly(const QWidget *window); // Consent and access: never for clients

// "win": what it says and its fields and buttons, numbered. "win 3 VALUE" sets a
// field or presses a button, "win TEXT" presses the button with this text,
// "win close" leaves it, "win file PATH" answers a file dialog.
Reply operateWindow(const QString &rest);

// Runs a desktop command so that its file dialogs can be operated too.
void withOwnDialogs(const std::function<void()> &action);

} // namespace wp::agent
