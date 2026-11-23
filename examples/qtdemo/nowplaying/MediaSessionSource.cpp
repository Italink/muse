#include "MediaSessionSource.h"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>
#include <QDateTime>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace nowplaying {
namespace {
using Manager = winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionManager;
using Session = winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSession;
using Status =
    winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionPlaybackStatus;

struct Shared {
    mutable std::mutex mutex;
    std::condition_variable changed;
    bool stopping = false, enabled = false;
    QString selected;
    quint64 command = 0;
    std::atomic<quint64> wake{0};
    MediaSnapshot frame;

    bool interrupted(quint64 expected) const
    {
        std::lock_guard lock(mutex);
        return stopping || !enabled || command != expected;
    }
    void publish(MediaSnapshot value)
    {
        std::lock_guard lock(mutex);
        if (stopping || !enabled || command != value.command)
            return;
        value.revision = frame.revision + 1;
        frame = std::move(value);
    }
};

void wake(const std::weak_ptr<Shared> &weak)
{
    if (auto shared = weak.lock()) {
        ++shared->wake;
        shared->changed.notify_all();
    }
}

template <class Operation>
auto await(const Operation &operation, const std::shared_ptr<Shared> &shared, quint64 command)
    -> std::optional<decltype(operation.GetResults())>
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (operation.Status() == winrt::Windows::Foundation::AsyncStatus::Started) {
        if (shared->interrupted(command) || std::chrono::steady_clock::now() >= deadline) {
            try {
                operation.Cancel();
            } catch (...) {
            }
            return std::nullopt;
        }
        std::unique_lock lock(shared->mutex);
        shared->changed.wait_for(lock, std::chrono::milliseconds(25));
    }
    if (shared->interrupted(command))
        return std::nullopt;
    return operation.GetResults();
}

QString playerName(const QString &app)
{
    if (app.contains("QQMusic", Qt::CaseInsensitive))
        return "QQ音乐";
    if (app.contains("CloudMusic", Qt::CaseInsensitive) ||
        app.contains("Netease", Qt::CaseInsensitive))
        return "网易云音乐";
    auto name = app.section('\\', -1).section('/', -1);
    if (name.endsWith(".exe", Qt::CaseInsensitive))
        name.chop(4);
    return name.isEmpty() ? QString("媒体播放器") : name;
}

struct Entry {
    Session session{nullptr};
    QString id, name, appId;
    Track track;
    QByteArray cover;
    QString error;
    TimelineTracker clock;
    std::shared_ptr<std::atomic_bool> dirty = std::make_shared<std::atomic_bool>(true);
    Session::MediaPropertiesChanged_revoker metadataEvent;
    Session::TimelinePropertiesChanged_revoker timelineEvent;
    Session::PlaybackInfoChanged_revoker playbackEvent;
    qint64 lastMetadata = 0;
};

QByteArray
readCover(const winrt::Windows::Storage::Streams::IRandomAccessStreamReference &reference,
          const std::shared_ptr<Shared> &shared,
          quint64 command)
{
    if (!reference)
        return {};
    const auto stream = await(reference.OpenReadAsync(), shared, command);
    if (!stream || !*stream)
        return {};
    const auto size = (*stream).Size();
    if (size == 0 || size > 4 * 1024 * 1024)
        return {};
    winrt::Windows::Storage::Streams::DataReader reader((*stream).GetInputStreamAt(0));
    const auto loaded = await(reader.LoadAsync(uint32_t(size)), shared, command);
    if (!loaded || !*loaded)
        return {};
    QByteArray bytes(qsizetype(*loaded), Qt::Uninitialized);
    auto *first = reinterpret_cast<uint8_t *>(bytes.data());
    reader.ReadBytes(winrt::array_view<uint8_t>(first, first + bytes.size()));
    return bytes;
}

void run(const std::shared_ptr<Shared> &shared)
{
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        struct Apartment {
            ~Apartment()
            {
                winrt::uninit_apartment();
            }
        } apartment;
        Manager manager{nullptr};
        Manager::SessionsChanged_revoker sessionsEvent;
        Manager::CurrentSessionChanged_revoker currentEvent;
        std::vector<std::unique_ptr<Entry>> entries;
        quint64 nextId = 1;
        const std::weak_ptr<Shared> weak = shared;
        while (true) {
            quint64 command = 0;
            QString selected;
            {
                std::unique_lock lock(shared->mutex);
                if (!shared->enabled && !shared->stopping)
                    shared->changed.wait(lock, [&] { return shared->stopping || shared->enabled; });
                if (shared->stopping)
                    break;
                command = shared->command;
                selected = shared->selected;
            }
            const auto observedWake = shared->wake.load();
            MediaSnapshot frame;
            frame.command = command;
            try {
                if (!manager) {
                    const auto requested = await(Manager::RequestAsync(), shared, command);
                    if (!requested) {
                        frame.error = "系统媒体信息暂不可用";
                        shared->publish(std::move(frame));
                    } else {
                        manager = *requested;
                        sessionsEvent = manager.SessionsChanged(
                            winrt::auto_revoke, [weak](auto &&, auto &&) { wake(weak); });
                        currentEvent = manager.CurrentSessionChanged(
                            winrt::auto_revoke, [weak](auto &&, auto &&) { wake(weak); });
                    }
                }
                if (manager && !shared->interrupted(command)) {
                    const auto sessions = manager.GetSessions();
                    entries.erase(std::remove_if(entries.begin(),
                                                 entries.end(),
                                                 [&](const auto &entry) {
                                                     return std::none_of(
                                                         sessions.begin(),
                                                         sessions.end(),
                                                         [&](const auto &session) {
                                                             return entry->session == session;
                                                         });
                                                 }),
                                  entries.end());
                    for (const auto &session : sessions) {
                        const auto existing =
                            std::find_if(entries.begin(), entries.end(), [&](const auto &entry) {
                                return entry->session == session;
                            });
                        if (existing != entries.end())
                            continue;
                        auto entry = std::make_unique<Entry>();
                        entry->session = session;
                        const auto app =
                            QString::fromStdWString(std::wstring(session.SourceAppUserModelId()));
                        entry->appId = app;
                        entry->name = playerName(app);
                        entry->id = app + "#" + QString::number(nextId++);
                        const auto dirty = entry->dirty;
                        entry->metadataEvent = session.MediaPropertiesChanged(
                            winrt::auto_revoke, [weak, dirty](auto &&, auto &&) {
                                dirty->store(true);
                                wake(weak);
                            });
                        entry->timelineEvent = session.TimelinePropertiesChanged(
                            winrt::auto_revoke, [weak](auto &&, auto &&) { wake(weak); });
                        entry->playbackEvent = session.PlaybackInfoChanged(
                            winrt::auto_revoke, [weak](auto &&, auto &&) { wake(weak); });
                        entries.push_back(std::move(entry));
                    }
                    const auto automatic = manager.GetCurrentSession();
                    if (automatic)
                        frame.currentAppId =
                            QString::fromStdWString(std::wstring(automatic.SourceAppUserModelId()));
                    Entry *chosen = nullptr;
                    for (const auto &entry : entries) {
                        frame.sessions.push_back({entry->id, entry->name});
                        if ((selected.isEmpty() && automatic && entry->session == automatic) ||
                            entry->id == selected)
                            chosen = entry.get();
                    }
                    if (selected.isEmpty() && !chosen) {
                        for (const auto &entry : entries) {
                            if (!frame.currentAppId.isEmpty() &&
                                entry->appId == frame.currentAppId) {
                                chosen = entry.get();
                                break;
                            }
                        }
                        if (!chosen) {
                            for (const auto &entry : entries) {
                                try {
                                    if (entry->session.GetPlaybackInfo().PlaybackStatus() ==
                                        Status::Playing) {
                                        chosen = entry.get();
                                        if (entry->name == "QQ音乐" || entry->name == "网易云音乐")
                                            break;
                                    }
                                } catch (...) {
                                }
                            }
                        }
                        if (!chosen && !entries.empty())
                            chosen = entries.front().get();
                    }
                    if (chosen) {
                        frame.available = true;
                        const auto previousKey = chosen->track.contentKey();
                        const qint64 now = monotonicMilliseconds();
                        if (chosen->dirty->exchange(false) || now - chosen->lastMetadata >= 5000) {
                            chosen->lastMetadata = now;
                            try {
                                const auto properties = await(
                                    chosen->session.TryGetMediaPropertiesAsync(), shared, command);
                                if (!properties) {
                                    chosen->error = "曲目信息读取超时";
                                    chosen->track = {};
                                    chosen->cover.clear();
                                } else {
                                    chosen->track = {
                                        chosen->id,
                                        chosen->name,
                                        QString::fromStdWString(std::wstring(properties->Title())),
                                        QString::fromStdWString(std::wstring(properties->Artist())),
                                        QString::fromStdWString(
                                            std::wstring(properties->AlbumTitle())),
                                        0};
                                    chosen->error.clear();
                                    try {
                                        chosen->cover =
                                            readCover(properties->Thumbnail(), shared, command);
                                    } catch (...) {
                                        chosen->cover.clear();
                                    }
                                }
                            } catch (...) {
                                chosen->track = {};
                                chosen->cover.clear();
                                chosen->error = "暂时无法读取曲目信息";
                            }
                        }
                        if (shared->interrupted(command))
                            continue;
                        frame.track = chosen->track;
                        frame.track.sessionId = chosen->id;
                        frame.track.player = chosen->name;
                        frame.cover = chosen->cover;
                        frame.error = chosen->error;
                        RawTimeline raw;
                        try {
                            const auto timeline = chosen->session.GetTimelineProperties();
                            raw.position =
                                std::chrono::duration<double>(timeline.Position()).count();
                            raw.start = std::chrono::duration<double>(timeline.StartTime()).count();
                            raw.end = std::chrono::duration<double>(timeline.EndTime()).count();
                            raw.updatedUtcTicks =
                                timeline.LastUpdatedTime().time_since_epoch().count();
                            const auto info = chosen->session.GetPlaybackInfo();
                            raw.playing = info.PlaybackStatus() == Status::Playing;
                            if (const auto rate = info.PlaybackRate())
                                raw.rate = rate.Value();
                        } catch (...) {
                        }
                        frame.timeline =
                            chosen->clock.update(raw,
                                                 previousKey != chosen->track.contentKey(),
                                                 monotonicMilliseconds(),
                                                 QDateTime::currentMSecsSinceEpoch());
                        frame.track.duration = frame.timeline.duration;
                        if (frame.track.duration <= 0 && raw.end > raw.start)
                            frame.track.duration = raw.end - raw.start;
                    } else
                        frame.error = selected.isEmpty()
                                          ? "未发现当前媒体会话，请在播放器中开始播放"
                                          : "所选播放器当前不可用";
                    shared->publish(std::move(frame));
                }
            } catch (const winrt::hresult_error &) {
                frame.error = "系统媒体信息读取失败，正在重试";
                shared->publish(std::move(frame));
                entries.clear();
                sessionsEvent.revoke();
                currentEvent.revoke();
                manager = nullptr;
            } catch (...) {
                frame.error = "系统媒体信息暂不可用";
                shared->publish(std::move(frame));
            }
            std::unique_lock lock(shared->mutex);
            shared->changed.wait_for(lock, std::chrono::milliseconds(manager ? 500 : 1000), [&] {
                return shared->stopping || shared->command != command ||
                       shared->wake.load() != observedWake;
            });
        }
    } catch (...) {
        std::lock_guard lock(shared->mutex);
        shared->frame.command = shared->command;
        ++shared->frame.revision;
        shared->frame.error = "无法初始化系统媒体信息";
    }
}
} // namespace

struct MediaSessionSource::Impl {
    std::shared_ptr<Shared> shared = std::make_shared<Shared>();
    std::thread worker{[state = shared] { run(state); }};
    ~Impl()
    {
        {
            std::lock_guard lock(shared->mutex);
            shared->stopping = true;
        }
        shared->changed.notify_all();
        worker.join();
    }
};

MediaSessionSource::MediaSessionSource()
    : impl(std::make_unique<Impl>())
{
}
MediaSessionSource::~MediaSessionSource() = default;
quint64 MediaSessionSource::configure(bool enabled, const QString &selectedSession)
{
    quint64 command;
    {
        std::lock_guard lock(impl->shared->mutex);
        impl->shared->enabled = enabled;
        impl->shared->selected = selectedSession;
        command = ++impl->shared->command;
    }
    impl->shared->changed.notify_all();
    return command;
}
MediaSnapshot MediaSessionSource::snapshot() const
{
    std::lock_guard lock(impl->shared->mutex);
    return impl->shared->frame;
}

} // namespace nowplaying
