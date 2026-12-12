#include "dbusinterface.h"
#include "config.h"
#include "mprisclient.h"
#include "volumecontroller.h"
#include "audioapp.h"

#include <QDebug>
#include <QVariantMap>
#include <algorithm>
#include <cmath>

namespace
{

QVariant hotkeyBindingVariant(const HotkeyBinding& binding)
{
    if (!binding.isAssigned()) return 0;
    if (binding.type == HotkeyBindingType::Key) return binding.code;

    QVariantMap out;
    out[QStringLiteral("type")] = QStringLiteral("rel");
    out[QStringLiteral("code")] = binding.code;
    out[QStringLiteral("direction")] = binding.direction < 0 ? -1 : 1;
    return out;
}

} // namespace

DbusInterface::DbusInterface(Config* config, VolumeController* volumeCtrl, QObject* parent)
    : QObject(parent), m_config(config), m_volumeCtrl(volumeCtrl)
{
    m_appCycleClock.start();
    m_activeApp = m_config->defaultProfile().primaryApp();
    m_volumeStep = m_config->volumeStep();
    m_progressEnabled = m_config->osd().progressEnabled;
    m_autoProfileSwitch = m_config->autoProfileSwitch();
    m_profilesProp = buildProfilesProp();
    m_scenesProp = buildScenesProp();

    if (m_volumeCtrl)
    {
        connect(m_volumeCtrl, &VolumeController::sinksReady, this,
                [this](const QList<SinkInfo>&) { reloadSinks(); });
        // Seed from any cache already populated on the controller side.
        reloadSinks();
    }

    const auto updateVolume = [this](const QString& app, double vol, bool muted)
    {
        if (app != m_activeApp) return;
        if (qAbs(m_volume - vol) > 0.0001)
        {
            m_volume = vol;
            emit volumeChanged(m_volume);
        }
        if (m_muted != muted)
        {
            m_muted = muted;
            emit mutedChanged(m_muted);
        }
    };
    connect(m_volumeCtrl, &VolumeController::volumeChanged, this, updateVolume);
    connect(m_volumeCtrl, &VolumeController::volumeQueriedSilently, this, updateVolume);

    connect(m_volumeCtrl, &VolumeController::appsReady, this,
            [this](const QList<AudioApp>& apps)
            {
                m_cycleApps = apps;
                QStringList names;
                names.reserve(apps.size());
                for (const auto& a : apps) names.append(a.name);
                if (m_apps != names)
                {
                    m_apps = names;
                    emit appsUpdated();
                }
            });
    connect(m_volumeCtrl, &VolumeController::appStarted, this, &DbusInterface::appStarted);
    connect(m_volumeCtrl, &VolumeController::appStopped, this, &DbusInterface::appStopped);
}

void DbusInterface::notifyDeviceConnected(const QString& path, const QString& name)
{
    emit deviceConnected(path, name);
}

void DbusInterface::notifyDeviceDisconnected(const QString& path, const QString& name)
{
    emit deviceDisconnected(path, name);
}

void DbusInterface::onActiveAppChanged(const QString& name)
{
    m_focusedAppActive = false;
    if (m_activeApp != name)
    {
        m_activeApp = name;
        m_volume = 0.0;
        m_muted = false;
        emit activeAppChanged(m_activeApp);
    }
    reloadProfiles();
}

void DbusInterface::setFocusedApp(const QString& name)
{
    const QString target = name.isEmpty() ? m_config->defaultProfile().primaryApp() : name;
    m_focusedAppActive = !name.isEmpty();
    if (m_activeApp != target)
    {
        m_activeApp = target;
        m_volume = 0.0;
        m_muted = false;
        emit activeAppChanged(m_activeApp);
    }
    if (!target.isEmpty()) m_volumeCtrl->queryVolumeSilently(target);
}

Profile DbusInterface::activeProfile() const
{
    if (m_focusedAppActive)
    {
        const Profile p = m_config->findProfileByApp(m_activeApp);
        if (!p.id.isEmpty()) return p;
    }
    return m_config->defaultProfile();
}

void DbusInterface::setVolume(double vol)
{
    vol = std::clamp(vol, 0.0, 1.0);
    if (m_activeApp.isEmpty()) return;
    // Absolute set — the cached m_volume can be stale (e.g. on startup before
    // the first volumeChanged signal, or after an external pavucontrol change),
    // so computing a delta against it would overshoot or undershoot the target.
    const Profile p = activeProfile();
    applyActiveProfileSink(p);
    m_volumeCtrl->setVolume(m_activeApp, vol, p.volMin / 100.0, p.volMax / 100.0);
}

void DbusInterface::setMuted(bool muted)
{
    if (m_activeApp.isEmpty()) return;
    // Absolute set — toggleMute() would flip whatever the real state is when
    // m_muted has drifted from the live sink-input (pavucontrol, PA reconnect).
    applyActiveProfileSink(activeProfile());
    m_volumeCtrl->setMuted(m_activeApp, muted);
}

void DbusInterface::setActiveApp(const QString& name)
{
    setActiveAppInternal(name, false);
}

void DbusInterface::setActiveAppInternal(const QString& name, bool allowSnapshotApp)
{
    if (m_activeApp == name && !m_focusedAppActive)
    {
        if (allowSnapshotApp) emit manualAppSelected(name);
        return;
    }
    if (!allowSnapshotApp && !m_apps.contains(name) && !m_apps.isEmpty())
    {
        qDebug() << "[DbusInterface] unknown app:" << name;
        return;
    }
    m_focusedAppActive = false;
    m_config->setSelectedApp(name);
    m_activeApp = name;
    m_volume = 0.0;
    m_muted = false;
    emit activeAppChanged(m_activeApp);
    emit manualAppSelected(name);
    reloadProfiles();
}

void DbusInterface::setVolumeStep(int step)
{
    m_config->setVolumeStep(step);
    m_volumeStep = m_config->volumeStep();
}

bool DbusInterface::progressEnabled() const
{
    return m_config->osd().progressEnabled;
}

bool DbusInterface::autoProfileSwitch() const
{
    return m_config->autoProfileSwitch();
}

void DbusInterface::setAutoProfileSwitch(bool on)
{
    const bool current = autoProfileSwitch();
    if (current == on)
    {
        if (m_autoProfileSwitch != current)
        {
            m_autoProfileSwitch = current;
            emit autoProfileSwitchChanged(m_autoProfileSwitch);
        }
        return;
    }

    m_config->setAutoProfileSwitch(on);
    m_autoProfileSwitch = on;
    emit autoProfileSwitchChanged(m_autoProfileSwitch);
}

void DbusInterface::reloadAutoProfileSwitch()
{
    const bool current = autoProfileSwitch();
    if (m_autoProfileSwitch == current) return;
    m_autoProfileSwitch = current;
    emit autoProfileSwitchChanged(m_autoProfileSwitch);
}

void DbusInterface::setProgressEnabled(bool on)
{
    const bool current = progressEnabled();
    if (current == on)
    {
        if (m_progressEnabled != current)
        {
            m_progressEnabled = current;
            emit progressEnabledChanged(m_progressEnabled);
        }
        return;
    }

    OsdConfig osd = m_config->osd();
    osd.progressEnabled = on;
    m_config->setOsd(osd);
    m_progressEnabled = progressEnabled();
    emit progressEnabledChanged(m_progressEnabled);
}

void DbusInterface::VolumeUp()
{
    if (m_activeApp.isEmpty()) return;
    double step = m_volumeStep / 100.0;
    // Use the focused profile in immediate mode, otherwise the default profile.
    const Profile p = activeProfile();
    applyActiveProfileSink(p);
    m_volumeCtrl->changeVolume(m_activeApp, step, p.volMin / 100.0, p.volMax / 100.0);
}

void DbusInterface::VolumeDown()
{
    if (m_activeApp.isEmpty()) return;
    double step = m_volumeStep / 100.0;
    const Profile p = activeProfile();
    applyActiveProfileSink(p);
    m_volumeCtrl->changeVolume(m_activeApp, -step, p.volMin / 100.0, p.volMax / 100.0);
}

void DbusInterface::ToggleMute()
{
    if (m_activeApp.isEmpty()) return;
    applyActiveProfileSink(activeProfile());
    m_volumeCtrl->toggleMute(m_activeApp);
}

void DbusInterface::SetMute(bool muted)
{
    if (m_activeApp.isEmpty()) return;
    applyActiveProfileSink(activeProfile());
    m_volumeCtrl->setMuted(m_activeApp, muted);
}

void DbusInterface::ToggleDucking()
{
    const Profile p = activeProfile();
    if (m_activeApp.isEmpty() || !p.ducking.enabled) return;
    applyActiveProfileSink(p);
    m_volumeCtrl->toggleDucking(m_activeApp, p.ducking.volume / 100.0, p.ducking.fadeOutMs,
                                p.ducking.fadeInMs);
}

void DbusInterface::RefreshApps()
{
    m_volumeCtrl->listApps(true);
}

QString DbusInterface::cycleActiveAppAt(int direction, qint64 nowMs)
{
    const auto keyFor = [](const AudioApp& app)
    { return app.binary.isEmpty() ? app.name : app.binary; };
    QStringList keys;
    keys.reserve(m_cycleApps.size());
    QString currentKey = m_activeApp;
    bool matchedKey = false;
    for (const AudioApp& app : m_cycleApps)
    {
        const QString key = keyFor(app);
        keys.append(key);
        if (key.compare(m_activeApp, Qt::CaseInsensitive) == 0)
        {
            currentKey = key;
            matchedKey = true;
        }
        else if (!matchedKey && app.name.compare(m_activeApp, Qt::CaseInsensitive) == 0)
            currentKey = key;
    }
    const QString next = m_appCycler.step(keys, currentKey, direction, nowMs);
    if (next.isEmpty()) return {};
    setActiveAppInternal(next, true);
    if (m_volumeCtrl) m_volumeCtrl->queryVolume(next);
    return next;
}

void DbusInterface::NextActiveApp()
{
    (void)cycleActiveAppAt(+1, m_appCycleClock.elapsed());
}

void DbusInterface::PreviousActiveApp()
{
    (void)cycleActiveAppAt(-1, m_appCycleClock.elapsed());
}

void DbusInterface::setMprisClient(MprisClient* client)
{
    m_mpris = client;
}

// ─── Media controls (MPRIS relay) ─────────────────────────────────────────────
// MprisClient lives in the main thread. These slots are invoked on the D-Bus
// dispatcher thread, so we use QMetaObject::invokeMethod with QueuedConnection
// to hop into the main thread before touching libdbus state.
void DbusInterface::MediaPlayPause()
{
    if (!m_mpris) return;
    QMetaObject::invokeMethod(m_mpris, "playPause", Qt::QueuedConnection);
}

void DbusInterface::MediaNext()
{
    if (!m_mpris) return;
    QMetaObject::invokeMethod(m_mpris, "next", Qt::QueuedConnection);
}

void DbusInterface::MediaPrevious()
{
    if (!m_mpris) return;
    QMetaObject::invokeMethod(m_mpris, "previous", Qt::QueuedConnection);
}

void DbusInterface::MediaStop()
{
    if (!m_mpris) return;
    QMetaObject::invokeMethod(m_mpris, "stop", Qt::QueuedConnection);
}

// ─── Profiles ────────────────────────────────────────────────────────────────
QVariantList DbusInterface::buildProfilesProp() const
{
    QVariantList out;
    for (const Profile& p : m_config->profiles())
    {
        QStringList mods;
        if (p.modifiers.contains(Modifier::Ctrl)) mods << QStringLiteral("ctrl");
        if (p.modifiers.contains(Modifier::Shift)) mods << QStringLiteral("shift");

        QVariantMap hk;
        hk[QStringLiteral("volume_up")] = hotkeyBindingVariant(p.hotkeys.volumeUp);
        hk[QStringLiteral("volume_down")] = hotkeyBindingVariant(p.hotkeys.volumeDown);
        hk[QStringLiteral("mute")] = hotkeyBindingVariant(p.hotkeys.mute);
        hk[QStringLiteral("show")] = hotkeyBindingVariant(p.hotkeys.show);
        hk[QStringLiteral("next_app")] = hotkeyBindingVariant(p.hotkeys.nextApp);
        hk[QStringLiteral("prev_app")] = hotkeyBindingVariant(p.hotkeys.prevApp);

        QVariantMap ducking;
        ducking[QStringLiteral("enabled")] = p.ducking.enabled;
        ducking[QStringLiteral("volume")] = p.ducking.volume;
        ducking[QStringLiteral("hotkey")] = hotkeyBindingVariant(p.ducking.hotkey);
        ducking[QStringLiteral("fade_out_ms")] = p.ducking.fadeOutMs;
        ducking[QStringLiteral("fade_in_ms")] = p.ducking.fadeInMs;

        QVariantMap m;
        m[QStringLiteral("id")] = p.id;
        m[QStringLiteral("name")] = p.name;
        // Keep the legacy scalar alongside the full identity fields.
        m[QStringLiteral("app")] = p.primaryApp();
        m[QStringLiteral("apps")] = p.apps;
        m[QStringLiteral("app_regex")] = p.appRegex;
        m[QStringLiteral("modifiers")] = mods;
        m[QStringLiteral("hotkeys")] = hk;
        m[QStringLiteral("ducking")] = ducking;
        m[QStringLiteral("sink")] = p.sink;
        out.append(m);
    }
    return out;
}

// ─── Scenes ──────────────────────────────────────────────────────────────────
QVariantList DbusInterface::buildScenesProp() const
{
    QVariantList out;
    for (const AudioScene& scene : m_config->scenes())
    {
        QVariantList targets;
        for (const SceneTarget& target : scene.targets)
        {
            QVariantMap tm;
            tm[QStringLiteral("match")] = target.match;
            if (target.volume) tm[QStringLiteral("volume")] = *target.volume;
            if (target.muted) tm[QStringLiteral("muted")] = *target.muted;
            if (target.sink && !target.sink->isEmpty()) tm[QStringLiteral("sink")] = *target.sink;
            targets.append(tm);
        }

        QVariantMap m;
        m[QStringLiteral("id")] = scene.id;
        m[QStringLiteral("name")] = scene.name;
        m[QStringLiteral("hotkey")] = hotkeyBindingVariant(scene.hotkey);
        m[QStringLiteral("targets")] = targets;
        out.append(m);
    }
    return out;
}

Profile DbusInterface::findProfile(const QString& id) const
{
    for (const Profile& p : m_config->profiles())
    {
        if (p.id == id) return p;
    }
    return Profile{};
}

void DbusInterface::applyProfileSink(const Profile& p)
{
    if (!m_volumeCtrl || p.sink.isEmpty()) return;
    for (const QString& app : p.apps)
    {
        if (!app.isEmpty()) m_volumeCtrl->setAppSink(app, p.sink);
    }
}

void DbusInterface::applyActiveProfileSink(const Profile& p)
{
    applyProfileSink(p);
    if (m_focusedAppActive && !m_activeApp.isEmpty() && !p.sink.isEmpty())
        m_volumeCtrl->setProfileAppSink(p.id, m_activeApp, p.sink);
}

void DbusInterface::reloadProfiles()
{
    QVariantList fresh = buildProfilesProp();
    if (fresh != m_profilesProp)
    {
        m_profilesProp = fresh;
        emit profilesChanged(m_profilesProp);
    }

    QVariantList freshScenes = buildScenesProp();
    if (freshScenes == m_scenesProp) return;
    m_scenesProp = freshScenes;
    emit scenesChanged(m_scenesProp);
}

void DbusInterface::reloadProgressEnabled()
{
    const bool current = progressEnabled();
    if (m_progressEnabled == current) return;
    m_progressEnabled = current;
    emit progressEnabledChanged(m_progressEnabled);
}

void DbusInterface::VolumeUpProfile(const QString& profileId)
{
    Profile p = findProfile(profileId);
    if (p.primaryApp().isEmpty()) return;
    applyProfileSink(p);
    double step = m_volumeStep / 100.0;
    m_volumeCtrl->changeVolume(p.primaryApp(), step, p.volMin / 100.0, p.volMax / 100.0);
}

void DbusInterface::VolumeDownProfile(const QString& profileId)
{
    Profile p = findProfile(profileId);
    if (p.primaryApp().isEmpty()) return;
    applyProfileSink(p);
    double step = m_volumeStep / 100.0;
    m_volumeCtrl->changeVolume(p.primaryApp(), -step, p.volMin / 100.0, p.volMax / 100.0);
}

void DbusInterface::ToggleMuteProfile(const QString& profileId)
{
    Profile p = findProfile(profileId);
    if (p.primaryApp().isEmpty()) return;
    applyProfileSink(p);
    m_volumeCtrl->toggleMute(p.primaryApp());
}

void DbusInterface::SetMuteProfile(const QString& profileId, bool muted)
{
    Profile p = findProfile(profileId);
    if (p.primaryApp().isEmpty()) return;
    applyProfileSink(p);
    m_volumeCtrl->setMuted(p.primaryApp(), muted);
}

void DbusInterface::ToggleDuckingProfile(const QString& profileId)
{
    Profile p = findProfile(profileId);
    if (p.primaryApp().isEmpty() || !p.ducking.enabled) return;
    applyProfileSink(p);
    m_volumeCtrl->toggleDucking(p.primaryApp(), p.ducking.volume / 100.0, p.ducking.fadeOutMs,
                                p.ducking.fadeInMs);
}

void DbusInterface::SetVolumeProfile(const QString& profileId, double vol)
{
    Profile p = findProfile(profileId);
    if (p.primaryApp().isEmpty()) return;
    applyProfileSink(p);
    m_volumeCtrl->setVolume(p.primaryApp(), std::clamp(vol, 0.0, 1.0), p.volMin / 100.0,
                            p.volMax / 100.0);
}

void DbusInterface::SetAppSink(const QString& app, const QString& sink)
{
    if (!m_volumeCtrl) return;
    if (app.trimmed().isEmpty() || sink.trimmed().isEmpty()) return;
    m_volumeCtrl->setAppSink(app.trimmed(), sink.trimmed());
}

void DbusInterface::reloadSinks()
{
    if (!m_volumeCtrl) return;
    QVariantList fresh;
    for (const SinkInfo& s : m_volumeCtrl->listSinks())
    {
        QVariantMap m;
        m[QStringLiteral("name")] = s.name;
        m[QStringLiteral("description")] = s.description;
        m[QStringLiteral("is_default")] = s.isDefault;
        fresh.append(m);
    }
    if (fresh != m_sinksProp)
    {
        m_sinksProp = fresh;
        emit sinksChanged(m_sinksProp);
    }
}

void DbusInterface::ApplyScene(const QString& sceneId)
{
    const AudioScene scene = m_config->findSceneById(sceneId);
    if (scene.id.isEmpty()) return;
    m_volumeCtrl->applyScene(scene);
}

void DbusInterface::ShowVolume()
{
    if (m_activeApp.isEmpty()) return;
    applyActiveProfileSink(activeProfile());
    m_volumeCtrl->queryVolume(m_activeApp);
}

void DbusInterface::ShowVolumeProfile(const QString& profileId)
{
    const Profile p = findProfile(profileId);
    if (p.primaryApp().isEmpty()) return;
    applyProfileSink(p);
    m_volumeCtrl->queryVolume(p.primaryApp());
}
