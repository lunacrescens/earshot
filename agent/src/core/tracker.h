#pragma once

#include "media.h"

#include <QHash>
#include <functional>

/// Decides what to tell the server, and when. It holds no timers and never
/// reads the clock: the caller passes the time in and calls tick() when
/// nextWake() says so. That keeps every rule testable.
class Tracker {
public:
    static constexpr qint64 AnnounceAfter = 5'000;
    static constexpr qint64 CountAfter = 30'000;
    static constexpr qint64 Heartbeat = 60'000;
    /// Players often stop for a moment between two songs.
    static constexpr qint64 PauseDelay = 2'000;

    using Allowed = std::function<bool(const QString &appId)>;
    using Send = std::function<void(const Report &)>;

    Tracker(Allowed allowed, Send send);

    void update(const Media &media, qint64 now);
    void remove(const QString &session, qint64 now);
    void tick(qint64 now);
    /// When to call tick() next, or 0 if nothing is pending.
    qint64 nextWake(qint64 now) const;

    /// Stops or resumes sharing. Songs are still followed, but nothing is sent.
    void setPaused(bool paused, qint64 now);
    bool isPaused() const { return m_paused; }

    /// Hides the current song until another one plays. Returns it, if any.
    std::optional<Media> hideCurrent(qint64 now);

    /// The song a person would call current: playing, or else the last one.
    std::optional<Media> current() const;
    bool isPlaying() const;
    bool isCurrentHidden() const;

private:
    struct Session {
        Media media;
        qint64 positionAt = 0;    ///< When media.positionMs was right.
        qint64 playingSince = 0;
        qint64 changedAt = 0;
        qint64 listened = 0;      ///< Time heard in this play.
        QString playId;
        bool playerHasPosition = false;
    };

    void advance(qint64 now);
    void startPlay(Session &session, qint64 now);
    qint64 position(const Session &session, qint64 now) const;
    const Session *active() const;
    static bool counted(const Session &session);
    static qint64 countThreshold(const Session &session);
    void sendPause(qint64 now);

    Allowed m_allowed;
    Send m_send;
    QHash<QString, Session> m_sessions;
    qint64 m_advancedAt = 0;
    qint64 m_plays = 0;
    bool m_paused = false;

    // What the server was last told.
    Report m_sent;
    bool m_serverPlaying = false;
    bool m_positionJumped = false;
    qint64 m_idleSince = 0;

    std::optional<Media> m_hidden;
};
