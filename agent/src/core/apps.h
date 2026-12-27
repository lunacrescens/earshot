#pragma once

#include "media.h"

/// True for apps that only play music. Browsers, video players and unknown
/// apps are not, so they stay private until the user says otherwise.
bool isKnownMusicApp(const QString &appId);

/// Corrects known quirks of single players and marks ads.
Media fixUp(Media media);
