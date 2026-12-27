#include "platform/linux/mpris_source.h"

std::unique_ptr<MediaSource> createPlatformSource()
{
    return std::make_unique<MprisSource>(QDBusConnection::sessionBus());
}
