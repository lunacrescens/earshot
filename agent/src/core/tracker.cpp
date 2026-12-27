#include "tracker.h"

#include <QUuid>
#include <algorithm>

namespace {
/// Longer gaps mean the computer slept, so nobody was listening.
constexpr qint64 LongestGap = 90'000;
constexpr qint64 JumpTolerance = 3'000;
/// How close to its end a song must have been to count as looped, not rewound.
constexpr qint64 LoopMargin = 10'000;
}

Tracker::Tracker(Allowed allowed, Send send)
    : m_allowed(std::move(allowed)), m_send(std::move(send))
{
}

qint64 Tracker::position(const Session &session, qint64 now) const
{
    const qint64 base = session.media.positionMs.value_or(0);
    return session.media.playing ? base + std::max<qint64>(0, now - session.positionAt) : base;
}

qint64 Tracker::countThreshold(const Session &session)
{
    const qint64 duration = session.media.durationMs;
    return duration > 0 ? std::min(CountAfter, duration / 2) : CountAfter;
}

bool Tracker::counted(const Session &session)
{
    return session.listened >= countThreshold(session);
}

void Tracker::startPlay(Session &session, qint64 now)
{
    session.listened = 0;
    session.changedAt = now;
    // The random part keeps plays apart when the agent restarts.
    static const QString run = QUuid::createUuid().toString(QUuid::Id128).left(12);
    session.playId = run + '-' + QString::number(++m_plays);
}

void Tracker::advance(qint64 now)
{
    const qint64 gap = now - m_advancedAt;
    m_advancedAt = now;
    if (gap <= 0 || gap > LongestGap) return;
    for (Session &session : m_sessions)
        if (session.media.playing) session.listened += gap;
}

void Tracker::update(const Media &media, qint64 now)
{
    advance(now);
    if (media.title.isEmpty() || media.isAd) {
        m_sessions.remove(media.session);
        tick(now);
        return;
    }

    const auto found = m_sessions.constFind(media.session);
    const bool known = found != m_sessions.constEnd();
    Session session = known ? *found : Session{};
    const Media old = session.media;
    const qint64 expected = known ? position(session, now) : 0;
    const bool sameSong = known && old.sameSong(media) && old.appId == media.appId;

    session.media = media;
    session.positionAt = now;
    session.playerHasPosition = media.positionMs.has_value();

    if (!sameSong) {
        startPlay(session, now);
    } else {
        if (media.durationMs <= 0) session.media.durationMs = old.durationMs;
        if (!media.positionMs) {
            session.media.positionMs = expected;
        } else {
            const qint64 position = *media.positionMs;
            const qint64 duration = session.media.durationMs;
            const bool looped = position < AnnounceAfter && duration > 0
                && expected >= duration - LoopMargin && expected - position > JumpTolerance;
            if (looped) startPlay(session, now);
            else if (session.playId == m_sent.playId
                     && std::abs(position - expected) > JumpTolerance) {
                m_positionJumped = true;
            }
        }
    }
    if (media.playing && !(known && old.playing)) {
        session.playingSince = now;
        session.changedAt = now;
    }
    m_sessions.insert(media.session, session);
    tick(now);
}

void Tracker::remove(const QString &session, qint64 now)
{
    advance(now);
    m_sessions.remove(session);
    tick(now);
}

const Tracker::Session *Tracker::active() const
{
    const Session *best = nullptr;
    for (const Session &session : m_sessions) {
        if (!session.media.playing || !m_allowed(session.media.appId)) continue;
        if (!best || session.playingSince > best->playingSince) best = &session;
    }
    return best;
}

void Tracker::tick(qint64 now)
{
    advance(now);
    // Without a position from the player, notice loops by the length alone.
    for (Session &session : m_sessions) {
        if (session.media.playing && !session.playerHasPosition && session.media.durationMs > 0
            && position(session, now) > session.media.durationMs + JumpTolerance) {
            session.media.positionMs = 0;
            session.positionAt = now;
            startPlay(session, now);
        }
    }

    const Session *session = active();
    if (session && m_hidden && !m_hidden->sameSong(session->media)) m_hidden.reset();
    if (m_paused) return;

    if (!session || m_hidden) {
        if (!m_serverPlaying) return;
        if (m_idleSince == 0) m_idleSince = now;
        if (now - m_idleSince >= PauseDelay) sendPause(m_idleSince);
        return;
    }
    m_idleSince = 0;
    if (session->listened < AnnounceAfter) return;

    const bool newPlay = m_sent.playId != session->playId;
    const bool due = newPlay || !m_serverPlaying || m_positionJumped
        || (counted(*session) && !m_sent.counted) || now - m_sent.at >= Heartbeat;
    if (!due) return;

    m_sent = Report{true, session->playId, counted(*session), position(*session, now), now, session->media};
    m_serverPlaying = true;
    m_positionJumped = false;
    m_send(m_sent);
}

void Tracker::sendPause(qint64 now)
{
    m_sent.positionMs += std::max<qint64>(0, now - m_sent.at);
    m_sent.at = now;
    m_sent.playing = false;
    m_serverPlaying = false;
    m_idleSince = 0;
    m_send(m_sent);
}

qint64 Tracker::nextWake(qint64 now) const
{
    if (m_paused) return 0;
    const Session *session = active();
    if (!session || m_hidden)
        return m_serverPlaying && m_idleSince ? m_idleSince + PauseDelay : 0;

    // `listened` is only current as of the last advance().
    const qint64 base = m_advancedAt - session->listened;
    if (session->listened < AnnounceAfter) return base + AnnounceAfter;
    qint64 wake = m_sent.at + Heartbeat;
    if (!m_sent.counted) wake = std::min(wake, base + countThreshold(*session));
    if (!session->playerHasPosition && session->media.durationMs > 0) {
        const qint64 end = session->positionAt - session->media.positionMs.value_or(0)
            + session->media.durationMs + JumpTolerance + 1;
        wake = std::min(wake, end);
    }
    return std::max(wake, now + 1);
}

void Tracker::setPaused(bool paused, qint64 now)
{
    advance(now);
    if (paused && !m_paused && m_serverPlaying) sendPause(now);
    m_paused = paused;
    tick(now);
}

std::optional<Media> Tracker::current() const
{
    if (const Session *session = active()) return session->media;
    const Session *latest = nullptr;
    for (const Session &session : m_sessions) {
        if (!m_allowed(session.media.appId)) continue;
        if (!latest || session.changedAt > latest->changedAt) latest = &session;
    }
    if (latest) return latest->media;
    if (!m_sent.playId.isEmpty()) return m_sent.media;
    return std::nullopt;
}

bool Tracker::isPlaying() const
{
    return active() != nullptr;
}

bool Tracker::isCurrentHidden() const
{
    const auto song = current();
    return song && m_hidden && m_hidden->sameSong(*song);
}

std::optional<Media> Tracker::hideCurrent(qint64 now)
{
    advance(now);
    const auto song = current();
    if (!song) return std::nullopt;
    m_hidden = song;
    if (m_sent.media.sameSong(*song)) {
        // The server drops it, so there is nothing left to pause.
        m_serverPlaying = false;
        m_idleSince = 0;
    }
    tick(now);
    return song;
}
