#pragma once

#include <QIcon>

/// A one-colour ear for the menu bar or tray, faded while sharing is paused.
QIcon trayIcon(bool active);
/// The coloured app icon at the given size.
QPixmap appIcon(int size);
