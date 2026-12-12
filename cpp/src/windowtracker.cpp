#include <sys/eventfd.h>
#include <unistd.h>
#include "windowtracker.h"
#include "windowtracker_ipc.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDebug>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QList>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QUuid>
#include <QXmlStreamReader>
#include <QString>
#include <QTemporaryFile>
#include <QTimer>

#include <xcb/xcb.h>

#include <algorithm>
#include <cstring>
#include <optional>
#include <cstdlib>

#ifdef HAVE_WAYLAND_FOREIGN_TOPLEVEL
#include "wlr-foreign-toplevel-management-unstable-v1-client-protocol.h"

#include <poll.h>
#include <wayland-client.h>

#include <cerrno>
#include <cstdint>
#endif

namespace
{
constexpr auto KWinTrackerObjectPath = "/org/keyboardvolumeapp/WindowTracker";

class KWinFocusReceiver : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.keyboardvolumeapp.WindowTracker")

  public:
    explicit KWinFocusReceiver(const QString& token, QObject* parent = nullptr)
        : QObject(parent), m_token(token)
    {
    }

  public slots:
    Q_SCRIPTABLE void ReportFocusedApp(const QString& appId, const QString& token)
    {
        if (token == m_token) emit focusedAppReported(appId);
    }
    Q_SCRIPTABLE void TrackerReady(const QString& token)
    {
        emit trackerReady(token);
    }

  signals:
    void focusedAppReported(const QString& appId);
    void trackerReady(const QString& token);

  private:
    QString m_token;
};

QString windowToBinary(xcb_connection_t* conn, xcb_window_t win, xcb_atom_t pidAtom)
{
    if (win == 0) return {};

    auto cookie = xcb_get_property(conn, 0, win, pidAtom, XCB_ATOM_CARDINAL, 0, 1);
    auto reply = xcb_get_property_reply(conn, cookie, nullptr);
    if (!reply)
    {
        return {};
    }

    uint32_t pid = 0;
    if (reply->type == XCB_ATOM_CARDINAL && reply->format == 32)
    {
        const auto* data = static_cast<const uint32_t*>(xcb_get_property_value(reply));
        if (data) pid = *data;
    }
    free(reply);

    if (pid == 0) return {};

    const QString procPath = QStringLiteral("/proc/%1/comm").arg(pid);
    QFile f(procPath);
    if (f.open(QIODevice::ReadOnly))
    {
        return QString::fromUtf8(f.readAll()).trimmed();
    }
    return {};
}

bool isServiceRegistered(const QString& service)
{
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() || !bus.interface()) return false;
    QDBusReply<bool> reply = bus.interface()->isServiceRegistered(service);
    return reply.isValid() && reply.value();
}

bool probeKWinScripting()
{
    if (!isServiceRegistered(QStringLiteral("org.kde.KWin"))) return false;

    QDBusInterface scripting(QStringLiteral("org.kde.KWin"), QStringLiteral("/Scripting"),
                             QStringLiteral("org.kde.kwin.Scripting"),
                             QDBusConnection::sessionBus());
    return scripting.isValid();
}

QString jsString(const QString& value)
{
    const QByteArray json = QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(json.mid(1, json.size() - 2));
}

QString kwinFocusScriptSource(const QString& service, const QString& token)
{
    return QStringLiteral(R"JS(
const service = %1;
const path = "/org/keyboardvolumeapp/WindowTracker";
const token = %2;
const iface = "org.keyboardvolumeapp.WindowTracker";

function firstText(window, names) {
    if (!window) {
        return "";
    }
    for (let i = 0; i < names.length; ++i) {
        try {
            const value = window[names[i]];
            if (value !== undefined && value !== null && String(value).length > 0) {
                return String(value);
            }
        } catch (error) {
        }
    }
    return "";
}

function appIdForWindow(window) {
    return firstText(window, [
        "desktopFileName",
        "resourceClass",
        "resourceName",
        "windowClass"
    ]);
}

function report(window) {
    callDBus(service, path, iface, "ReportFocusedApp", appIdForWindow(window), token);
}

let connected = false;
try {
    workspace.windowActivated.connect(report);
    connected = true;
} catch (error) {
    try {
        workspace.clientActivated.connect(report);
        connected = true;
    } catch (fallbackError) {
    }
}

if (connected) {
    callDBus(service, path, iface, "TrackerReady", token);
    try {
        report(workspace.activeWindow || workspace.activeClient);
    } catch (error) {
        report(null);
    }
}
)JS")
        .arg(jsString(service), jsString(token));
}

#ifdef HAVE_WAYLAND_FOREIGN_TOPLEVEL
constexpr uint32_t WlrForeignToplevelVersion = 3;

struct RegistryProbe
{
    bool foundWlr = false;
    bool foundExtList = false;
};

void probeRegistryGlobal(void* data, wl_registry*, uint32_t, const char* interface, uint32_t)
{
    auto* probe = static_cast<RegistryProbe*>(data);
    if (std::strcmp(interface, zwlr_foreign_toplevel_manager_v1_interface.name) == 0)
    {
        probe->foundWlr = true;
    }
    else if (std::strcmp(interface, "ext_foreign_toplevel_list_v1") == 0)
    {
        probe->foundExtList = true;
    }
}

void probeRegistryRemove(void*, wl_registry*, uint32_t) {}

const wl_registry_listener ProbeRegistryListener = {
    probeRegistryGlobal,
    probeRegistryRemove,
};

bool probeWaylandForeignToplevel()
{
    wl_display* display = wl_display_connect(nullptr);
    if (!display) return false;

    wl_registry* registry = wl_display_get_registry(display);
    if (!registry)
    {
        wl_display_disconnect(display);
        return false;
    }

    RegistryProbe probe;
    wl_registry_add_listener(registry, &ProbeRegistryListener, &probe);
    const int rc = wl_display_roundtrip(display);

    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    if (rc >= 0 && !probe.foundWlr && probe.foundExtList)
    {
        qInfo() << "[WindowTracker] Compositor exposes ext_foreign_toplevel_list_v1 without "
                   "zwlr_foreign_toplevel_manager_v1 (ext v1 has no focus/activation event); "
                   "trying fallback backends";
    }
    return rc >= 0 && probe.foundWlr;
}

struct WaylandToplevel;

struct WaylandState
{
    WindowTracker* tracker = nullptr;
    wl_display* display = nullptr;
    wl_registry* registry = nullptr;
    zwlr_foreign_toplevel_manager_v1* manager = nullptr;
    QList<WaylandToplevel*> toplevels;
    WaylandToplevel* focusedToplevel = nullptr;
    QString lastFocusedApp;
    bool managerFinished = false;
};

struct WaylandToplevel
{
    WaylandState* state = nullptr;
    zwlr_foreign_toplevel_handle_v1* handle = nullptr;
    QString appId;
    bool activated = false;
};

void emitFocusedApp(WaylandState* state, const QString& appId)
{
    if (state->lastFocusedApp == appId) return;
    state->lastFocusedApp = appId;
    emit state->tracker->focusedBinaryChanged(appId);
}

void handleToplevelTitle(void*, zwlr_foreign_toplevel_handle_v1*, const char*) {}

void handleToplevelAppId(void* data, zwlr_foreign_toplevel_handle_v1*, const char* appId)
{
    auto* toplevel = static_cast<WaylandToplevel*>(data);
    toplevel->appId = QString::fromUtf8(appId ? appId : "");
}

void handleToplevelOutputEnter(void*, zwlr_foreign_toplevel_handle_v1*, wl_output*) {}

void handleToplevelOutputLeave(void*, zwlr_foreign_toplevel_handle_v1*, wl_output*) {}

void handleToplevelState(void* data, zwlr_foreign_toplevel_handle_v1*, wl_array* states)
{
    auto* toplevel = static_cast<WaylandToplevel*>(data);
    toplevel->activated = false;

    const auto* pos = static_cast<const char*>(states->data);
    if (!pos) return;
    const auto* end = pos + states->size;
    while (pos + sizeof(uint32_t) <= end)
    {
        uint32_t state = 0;
        std::memcpy(&state, pos, sizeof(state));
        if (state == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_ACTIVATED)
        {
            toplevel->activated = true;
            return;
        }
        pos += sizeof(state);
    }
}

void handleToplevelDone(void* data, zwlr_foreign_toplevel_handle_v1*)
{
    auto* toplevel = static_cast<WaylandToplevel*>(data);
    if (toplevel->activated)
    {
        toplevel->state->focusedToplevel = toplevel;
        emitFocusedApp(toplevel->state, toplevel->appId);
    }
    else if (toplevel->state->focusedToplevel == toplevel)
    {
        toplevel->state->focusedToplevel = nullptr;
        emitFocusedApp(toplevel->state, {});
    }
}

void handleToplevelClosed(void* data, zwlr_foreign_toplevel_handle_v1*)
{
    auto* toplevel = static_cast<WaylandToplevel*>(data);
    WaylandState* state = toplevel->state;

    if (state->focusedToplevel == toplevel)
    {
        state->focusedToplevel = nullptr;
        emitFocusedApp(state, {});
    }

    state->toplevels.removeOne(toplevel);
    if (toplevel->handle)
    {
        zwlr_foreign_toplevel_handle_v1_destroy(toplevel->handle);
        toplevel->handle = nullptr;
    }
    delete toplevel;
}

void handleToplevelParent(void*, zwlr_foreign_toplevel_handle_v1*, zwlr_foreign_toplevel_handle_v1*)
{
}

const zwlr_foreign_toplevel_handle_v1_listener ToplevelListener = {
    handleToplevelTitle, handleToplevelAppId, handleToplevelOutputEnter, handleToplevelOutputLeave,
    handleToplevelState, handleToplevelDone,  handleToplevelClosed,      handleToplevelParent,
};

void handleManagerToplevel(void* data, zwlr_foreign_toplevel_manager_v1*,
                           zwlr_foreign_toplevel_handle_v1* handle)
{
    auto* state = static_cast<WaylandState*>(data);
    auto* toplevel = new WaylandToplevel;
    toplevel->state = state;
    toplevel->handle = handle;
    state->toplevels.append(toplevel);
    zwlr_foreign_toplevel_handle_v1_add_listener(handle, &ToplevelListener, toplevel);
}

void handleManagerFinished(void* data, zwlr_foreign_toplevel_manager_v1*)
{
    auto* state = static_cast<WaylandState*>(data);
    state->managerFinished = true;
}

const zwlr_foreign_toplevel_manager_v1_listener ManagerListener = {
    handleManagerToplevel,
    handleManagerFinished,
};

void handleRegistryGlobal(void* data, wl_registry* registry, uint32_t name, const char* interface,
                          uint32_t version)
{
    auto* state = static_cast<WaylandState*>(data);
    if (state->manager ||
        std::strcmp(interface, zwlr_foreign_toplevel_manager_v1_interface.name) != 0)
        return;

    const uint32_t bindVersion = std::min(version, WlrForeignToplevelVersion);
    state->manager = static_cast<zwlr_foreign_toplevel_manager_v1*>(
        wl_registry_bind(registry, name, &zwlr_foreign_toplevel_manager_v1_interface, bindVersion));
    zwlr_foreign_toplevel_manager_v1_add_listener(state->manager, &ManagerListener, state);
}

void handleRegistryRemove(void*, wl_registry*, uint32_t) {}

const wl_registry_listener RegistryListener = {
    handleRegistryGlobal,
    handleRegistryRemove,
};

bool dispatchWaylandPending(wl_display* display)
{
    while (wl_display_dispatch_pending(display) > 0)
    {
    }
    return wl_display_get_error(display) == 0;
}

void cleanupWaylandState(WaylandState* state)
{
    for (WaylandToplevel* toplevel : std::as_const(state->toplevels))
    {
        if (toplevel->handle)
        {
            zwlr_foreign_toplevel_handle_v1_destroy(toplevel->handle);
        }
        delete toplevel;
    }
    state->toplevels.clear();

    if (state->manager)
    {
        if (!state->managerFinished)
        {
            zwlr_foreign_toplevel_manager_v1_stop(state->manager);
        }
        zwlr_foreign_toplevel_manager_v1_destroy(state->manager);
        state->manager = nullptr;
    }

    if (state->registry)
    {
        wl_registry_destroy(state->registry);
        state->registry = nullptr;
    }

    if (state->display)
    {
        wl_display_flush(state->display);
        wl_display_disconnect(state->display);
        state->display = nullptr;
    }
}
#endif
} // namespace

WindowTracker::WindowTracker(QObject* parent, const QString& serviceName, const QString& pluginName)
    : QThread(parent), m_token(QUuid::createUuid().toString(QUuid::WithoutBraces)),
      m_serviceName(serviceName), m_pluginName(pluginName + QLatin1Char('-') +
                                               QUuid::createUuid().toString(QUuid::WithoutBraces))
{
    m_kwinReceiver = new KWinFocusReceiver(m_token, this);
    connect(m_kwinReceiver, SIGNAL(focusedAppReported(QString)), this,
            SIGNAL(focusedBinaryChanged(QString)));
}

WindowTracker::~WindowTracker()
{
    stop();
    if (m_ipcWakeFd >= 0) ::close(m_ipcWakeFd);
}

void WindowTracker::stop()
{
    m_running = false;
    if (m_ipcWakeFd >= 0)
    {
        const uint64_t wake = 1;
        const auto written = ::write(m_ipcWakeFd, &wake, sizeof(wake));
        Q_UNUSED(written);
    }
    if (!wait(2000))
    {
        qWarning() << "[WindowTracker] Waiting for backend shutdown";
        wait();
    }
    if (m_kwinReceiverRegistered)
    {
        QDBusConnection::sessionBus().unregisterObject(QString::fromLatin1(KWinTrackerObjectPath));
        m_kwinReceiverRegistered = false;
    }
}

void WindowTracker::start()
{
    if (isRunning()) return;
    if (m_ipcWakeFd < 0)
        m_ipcWakeFd = eventfd(0, static_cast<int>(static_cast<unsigned int>(EFD_NONBLOCK) |
                                                  static_cast<unsigned int>(EFD_CLOEXEC)));
    if (m_ipcWakeFd >= 0)
    {
        uint64_t wake = 0;
        const auto drained = ::read(m_ipcWakeFd, &wake, sizeof(wake));
        Q_UNUSED(drained);
    }
    if (!m_kwinReceiverRegistered)
    {
        auto bus = QDBusConnection::sessionBus();
        bus.unregisterObject(QString::fromLatin1(KWinTrackerObjectPath));
        m_kwinReceiverRegistered =
            bus.registerObject(QString::fromLatin1(KWinTrackerObjectPath), m_kwinReceiver,
                               QDBusConnection::ExportScriptableSlots);
    }
    m_running = true;
    QThread::start();
}

namespace
{

QString hyprlandEventSocketFromEnv()
{
    const QString sig = QString::fromLocal8Bit(qgetenv("HYPRLAND_INSTANCE_SIGNATURE")).trimmed();
    const QString runtimeDir = QString::fromLocal8Bit(qgetenv("XDG_RUNTIME_DIR")).trimmed();
    return windowtracker_ipc::hyprlandSocketPath(sig, runtimeDir, /*eventSocket=*/true);
}

QString hyprlandCmdSocketFromEnv()
{
    const QString sig = QString::fromLocal8Bit(qgetenv("HYPRLAND_INSTANCE_SIGNATURE")).trimmed();
    const QString runtimeDir = QString::fromLocal8Bit(qgetenv("XDG_RUNTIME_DIR")).trimmed();
    return windowtracker_ipc::hyprlandSocketPath(sig, runtimeDir, /*eventSocket=*/false);
}

QString niriSocketFromEnv()
{
    return QString::fromLocal8Bit(qgetenv("NIRI_SOCKET")).trimmed();
}

QString swaySocketFromEnv(bool includeI3Fallback)
{
    QString sway = QString::fromLocal8Bit(qgetenv("SWAYSOCK")).trimmed();
    if (!sway.isEmpty()) return sway;
    if (includeI3Fallback) return QString::fromLocal8Bit(qgetenv("I3SOCK")).trimmed();
    return {};
}

} // namespace

WindowTracker::Backend WindowTracker::chooseBackend() const
{
    if (windowtracker_ipc::probeUnixSocket(hyprlandEventSocketFromEnv()))
        return Backend::HyprlandIpc;

    if (windowtracker_ipc::probeUnixSocket(niriSocketFromEnv())) return Backend::NiriIpc;

    if (windowtracker_ipc::probeUnixSocket(swaySocketFromEnv(/*includeI3Fallback=*/false)))
        return Backend::SwayIpc;

    if (!qgetenv("WAYLAND_DISPLAY").isEmpty() && probeKWinScripting())
    {
        return Backend::KWinScript;
    }

#ifdef HAVE_WAYLAND_FOREIGN_TOPLEVEL
    if (!qgetenv("WAYLAND_DISPLAY").isEmpty() && probeWaylandForeignToplevel())
    {
        return Backend::WaylandForeignToplevel;
    }
#endif

    if (windowtracker_ipc::probeUnixSocket(swaySocketFromEnv(/*includeI3Fallback=*/true)))
        return Backend::SwayIpc;

    if (!qgetenv("DISPLAY").isEmpty())
    {
        return Backend::Xcb;
    }

    return Backend::None;
}

void WindowTracker::run()
{
    auto tryFallbacks = [this]()
    {
        if (!m_running) return;
#ifdef HAVE_WAYLAND_FOREIGN_TOPLEVEL
        if (!qgetenv("WAYLAND_DISPLAY").isEmpty() && probeWaylandForeignToplevel())
        {
            if (runWayland()) return;
        }
#endif
        if (!qgetenv("DISPLAY").isEmpty())
            runXcb();
        else
            emit error(QStringLiteral("No supported window tracking backend found"));
    };

    const Backend backend = chooseBackend();
    switch (backend)
    {
    case Backend::HyprlandIpc:
        if (!runHyprland()) tryFallbacks();
        break;
    case Backend::NiriIpc:
        if (!runNiri()) tryFallbacks();
        break;
    case Backend::SwayIpc:
        if (!runSway()) tryFallbacks();
        break;
    case Backend::KWinScript:
        if (!runKWinScript()) tryFallbacks();
        break;
    case Backend::WaylandForeignToplevel:
        if (!runWayland() && !qgetenv("DISPLAY").isEmpty()) runXcb();
        break;
    case Backend::Xcb:
        runXcb();
        break;
    case Backend::None:
        emit error(QStringLiteral("No supported window tracking backend found"));
        break;
    }
    m_running = false;
}

bool WindowTracker::runHyprland()
{
    return windowtracker_ipc::runHyprlandIpc(
        hyprlandCmdSocketFromEnv(), hyprlandEventSocketFromEnv(), m_running,
        [this](const QString& app) { emit focusedBinaryChanged(app); },
        [this](const QString& msg) { emit error(msg); }, m_ipcWakeFd);
}

bool WindowTracker::runNiri()
{
    return windowtracker_ipc::runNiriIpc(
        niriSocketFromEnv(), m_running,
        [this](const QString& app) { emit focusedBinaryChanged(app); },
        [this](const QString& msg) { emit error(msg); }, m_ipcWakeFd);
}

bool WindowTracker::runSway()
{
    return windowtracker_ipc::runSwayIpc(
        swaySocketFromEnv(/*includeI3Fallback=*/true), m_running,
        [this](const QString& app) { emit focusedBinaryChanged(app); },
        [this](const QString& msg) { emit error(msg); }, m_ipcWakeFd);
}

bool WindowTracker::runKWinScript()
{
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
    {
        emit error(QStringLiteral("KWin scripting backend requires a session D-Bus"));
        return false;
    }

    if (!m_kwinReceiverRegistered)
    {
        emit error(QStringLiteral("Cannot register KWin focus tracker D-Bus object"));
        return false;
    }

    const QString& token = m_token;
    QTemporaryFile scriptFile(QDir::tempPath() +
                              QStringLiteral("/keyboard-volume-app-kwin-XXXXXX.js"));
    QTemporaryFile reservationFile(QDir::tempPath() +
                                   QStringLiteral("/keyboard-volume-app-kwin-reserve-XXXXXX.js"));
    const QByteArray source = kwinFocusScriptSource(m_serviceName, token).toUtf8();
    const QByteArray reservationSource("// inert reservation\n");
    if (!scriptFile.open() || !reservationFile.open() ||
        scriptFile.write(source) != source.size() ||
        reservationFile.write(reservationSource) != reservationSource.size() ||
        !scriptFile.flush() || !reservationFile.flush())
    {
        emit error(QStringLiteral("Cannot create KWin focus tracker scripts"));
        return false;
    }

    auto busInterface = QDBusInterface(QStringLiteral("org.kde.KWin"), QStringLiteral("/Scripting"),
                                       QStringLiteral("org.kde.kwin.Scripting"), bus);
    QDBusInterface introspection(QStringLiteral("org.kde.KWin"), QStringLiteral("/Scripting"),
                                 QStringLiteral("org.freedesktop.DBus.Introspectable"), bus);
    if (!busInterface.isValid() || !introspection.isValid())
    {
        emit error(QStringLiteral("KWin scripting D-Bus interface unavailable"));
        return false;
    }

    // Do not unload a different application instance's tracker.
    QDBusReply<bool> alreadyLoaded =
        busInterface.call(QStringLiteral("isScriptLoaded"), m_pluginName);
    if (!alreadyLoaded.isValid() || alreadyLoaded.value())
    {
        emit error(QStringLiteral("KWin focus tracker name is already in use or unavailable"));
        return false;
    }

    auto waitUnloaded = [&](const QString& name)
    {
        for (int i = 0; i < 50; ++i)
        {
            QDBusReply<bool> loaded = busInterface.call(QStringLiteral("isScriptLoaded"), name);
            if (!loaded.isValid()) return false;
            if (!loaded.value()) return true;
            QThread::msleep(20);
        }
        return false;
    };
    auto unload = [&](const QString& name)
    {
        QDBusReply<bool> reply = busInterface.call(QStringLiteral("unloadScript"), name);
        return reply.isValid() && (!reply.value() || waitUnloaded(name));
    };
    auto occupiedPaths = [&]() -> std::optional<QSet<QString>>
    {
        QDBusReply<QString> reply = introspection.call(QStringLiteral("Introspect"));
        if (!reply.isValid()) return std::nullopt;
        QSet<QString> paths;
        QXmlStreamReader xml(reply.value());
        while (!xml.atEnd())
        {
            xml.readNext();
            if (xml.isStartElement() && xml.name() == QLatin1String("node"))
            {
                const QString name = xml.attributes().value(QLatin1String("name")).toString();
                if (name.startsWith(QLatin1String("Script"))) paths.insert(name);
            }
        }
        if (xml.hasError()) return std::nullopt;
        return paths;
    };

    QStringList reservations;
    bool trackerLoaded = false;
    auto cleanup = [&]()
    {
        if (trackerLoaded && !unload(m_pluginName))
            emit error(QStringLiteral("Cannot unload KWin focus tracker"));
        for (auto it = reservations.crbegin(); it != reservations.crend(); ++it)
            if (!unload(*it)) emit error(QStringLiteral("Cannot unload KWin script reservation"));
    };

    int scriptId = -1;
    // KWin versions using scripts.size() can return an ID already registered by
    // another script. Keep inert reservations alive to advance past occupied IDs.
    constexpr int maxAttempts = 16;
    for (int attempt = 0; attempt < maxAttempts && m_running; ++attempt)
    {
        const auto before = occupiedPaths();
        if (!before) break;
        QDBusReply<int> load =
            busInterface.call(QStringLiteral("loadScript"), scriptFile.fileName(), m_pluginName);
        if (!load.isValid() || load.value() < 0) break;
        trackerLoaded = true;
        scriptId = load.value();
        if (!before->contains(QStringLiteral("Script%1").arg(scriptId))) break;

        // Never call run() on a path owned by another script.
        qInfo() << "[WindowTracker] KWin script path is occupied; reserving another ID";
        scriptId = -1;
        if (!unload(m_pluginName)) break;
        trackerLoaded = false;
        const QString reservation =
            m_pluginName + QStringLiteral("-reserve-") + token + QStringLiteral("-%1").arg(attempt);
        QDBusReply<int> reserved = busInterface.call(QStringLiteral("loadScript"),
                                                     reservationFile.fileName(), reservation);
        if (!reserved.isValid() || reserved.value() < 0) break;
        reservations.append(reservation);
        scriptId = -1;
    }

    if (!m_running || !trackerLoaded || scriptId < 0)
    {
        cleanup();
        if (m_running) emit error(QStringLiteral("Cannot obtain an unoccupied KWin script path"));
        return false;
    }

    // A unique handshake also detects races with other script loaders and a
    // successful run() delivered to the wrong object. Receive it on this thread.
    QEventLoop readyLoop;
    bool ready = false;
    auto* receiver = static_cast<KWinFocusReceiver*>(m_kwinReceiver);
    QObject::connect(
        receiver, &KWinFocusReceiver::trackerReady, &readyLoop,
        [&](const QString& value)
        {
            if (value != token) return;
            ready = true;
            readyLoop.quit();
        },
        Qt::QueuedConnection);
    QTimer deadline;
    deadline.setSingleShot(true);
    QObject::connect(&deadline, &QTimer::timeout, &readyLoop, &QEventLoop::quit);
    QTimer stopPoll;
    QObject::connect(&stopPoll, &QTimer::timeout, &readyLoop,
                     [&]()
                     {
                         if (!m_running) readyLoop.quit();
                     });
    QDBusInterface scriptObject(QStringLiteral("org.kde.KWin"),
                                QStringLiteral("/Scripting/Script%1").arg(scriptId),
                                QStringLiteral("org.kde.kwin.Script"), bus);
    QDBusMessage runReply = scriptObject.call(QStringLiteral("run"));
    if (runReply.type() != QDBusMessage::ErrorMessage && m_running)
    {
        deadline.start(2000);
        stopPoll.start(50);
        readyLoop.exec();
    }
    if (!ready || !m_running)
    {
        cleanup();
        if (m_running) emit error(QStringLiteral("KWin focus tracker did not confirm startup"));
        return false;
    }

    qInfo() << "[WindowTracker] KWin focus tracker confirmed startup";
    QEventLoop loop;
    QTimer poll;
    poll.setInterval(50);
    connect(&poll, &QTimer::timeout, &loop,
            [this, &loop]()
            {
                if (!m_running) loop.quit();
            });
    poll.start();
    loop.exec();
    cleanup();
    return true;
}

void WindowTracker::runXcb()
{
    xcb_connection_t* conn = xcb_connect(nullptr, nullptr);
    if (int err = xcb_connection_has_error(conn); err != 0)
    {
        emit error(QStringLiteral("XCB connection failed (error %1)").arg(err));
        xcb_disconnect(conn);
        return;
    }

    const xcb_setup_t* setup = xcb_get_setup(conn);
    if (!setup)
    {
        emit error(QStringLiteral("XCB setup failed"));
        xcb_disconnect(conn);
        return;
    }

    xcb_screen_iterator_t iter = xcb_setup_roots_iterator(setup);
    if (iter.rem == 0)
    {
        emit error(QStringLiteral("No XCB screens found"));
        xcb_disconnect(conn);
        return;
    }
    xcb_screen_t* screen = iter.data;

    auto internActive =
        xcb_intern_atom(conn, 0, std::strlen("_NET_ACTIVE_WINDOW"), "_NET_ACTIVE_WINDOW");
    auto internPid = xcb_intern_atom(conn, 0, std::strlen("_NET_WM_PID"), "_NET_WM_PID");

    auto* replyActive = xcb_intern_atom_reply(conn, internActive, nullptr);
    if (!replyActive)
    {
        emit error(QStringLiteral("_NET_ACTIVE_WINDOW atom failed"));
        xcb_disconnect(conn);
        return;
    }
    xcb_atom_t atomActive = replyActive->atom;
    free(replyActive);

    auto* replyPid = xcb_intern_atom_reply(conn, internPid, nullptr);
    if (!replyPid)
    {
        emit error(QStringLiteral("_NET_WM_PID atom failed"));
        xcb_disconnect(conn);
        return;
    }
    xcb_atom_t atomPid = replyPid->atom;
    free(replyPid);

    xcb_window_t lastWindow = 0;
    QString lastBinary;

    while (m_running)
    {
        auto propCookie =
            xcb_get_property(conn, 0, screen->root, atomActive, XCB_ATOM_WINDOW, 0, 1);
        auto* propReply = xcb_get_property_reply(conn, propCookie, nullptr);
        if (propReply && propReply->type == XCB_ATOM_WINDOW && propReply->format == 32)
        {
            xcb_window_t win = *static_cast<const xcb_window_t*>(xcb_get_property_value(propReply));
            if (win != lastWindow)
            {
                lastWindow = win;
                QString binary = windowToBinary(conn, win, atomPid);

                // Avoid emitting when binary didn't actually change
                // (some WMs may report same window even when atom doesn't change)
                if (binary != lastBinary)
                {
                    lastBinary = binary;
                    emit focusedBinaryChanged(binary);
                }
            }
        }
        if (propReply) free(propReply);

        QThread::msleep(500);
    }

    xcb_disconnect(conn);
}

bool WindowTracker::runWayland()
{
#ifdef HAVE_WAYLAND_FOREIGN_TOPLEVEL
    WaylandState state;
    state.tracker = this;
    state.display = wl_display_connect(nullptr);
    if (!state.display)
    {
        emit error(QStringLiteral("Wayland connection failed"));
        return false;
    }

    state.registry = wl_display_get_registry(state.display);
    if (!state.registry)
    {
        emit error(QStringLiteral("Wayland registry failed"));
        cleanupWaylandState(&state);
        return false;
    }

    wl_registry_add_listener(state.registry, &RegistryListener, &state);
    if (wl_display_roundtrip(state.display) < 0)
    {
        emit error(QStringLiteral("Wayland registry roundtrip failed"));
        cleanupWaylandState(&state);
        return false;
    }

    if (!state.manager)
    {
        emit error(QStringLiteral("Wayland foreign-toplevel protocol unavailable"));
        cleanupWaylandState(&state);
        return false;
    }

    if (wl_display_roundtrip(state.display) < 0)
    {
        emit error(QStringLiteral("Wayland foreign-toplevel initialization failed"));
        cleanupWaylandState(&state);
        return false;
    }

    const int fd = wl_display_get_fd(state.display);
    while (m_running && !state.managerFinished)
    {
        if (!dispatchWaylandPending(state.display))
        {
            emit error(QStringLiteral("Wayland event dispatch failed"));
            break;
        }
        if (state.managerFinished) break;

        while (m_running && wl_display_prepare_read(state.display) != 0)
        {
            if (!dispatchWaylandPending(state.display))
            {
                emit error(QStringLiteral("Wayland event dispatch failed"));
                cleanupWaylandState(&state);
                return false;
            }
        }
        if (!m_running)
        {
            wl_display_cancel_read(state.display);
            break;
        }

        if (wl_display_flush(state.display) < 0 && errno != EAGAIN)
        {
            wl_display_cancel_read(state.display);
            emit error(QStringLiteral("Wayland display flush failed"));
            break;
        }

        pollfd pfd = {fd, POLLIN, 0};
        const int pollResult = poll(&pfd, 1, 50);
        const auto revents = static_cast<unsigned int>(pfd.revents);
        const auto errMask = static_cast<unsigned int>(POLLERR) |
                             static_cast<unsigned int>(POLLHUP) |
                             static_cast<unsigned int>(POLLNVAL);
        if (pollResult > 0 && (revents & errMask) != 0U)
        {
            wl_display_cancel_read(state.display);
            emit error(QStringLiteral("Wayland display connection closed"));
            break;
        }
        if (pollResult > 0 && (revents & static_cast<unsigned int>(POLLIN)) != 0U)
        {
            if (wl_display_read_events(state.display) < 0)
            {
                emit error(QStringLiteral("Wayland event read failed"));
                break;
            }
            continue;
        }

        wl_display_cancel_read(state.display);
        if (pollResult < 0 && errno != EINTR)
        {
            emit error(QStringLiteral("Wayland display poll failed"));
            break;
        }
    }

    cleanupWaylandState(&state);
    return true;
#else
    emit error(QStringLiteral("Wayland foreign-toplevel backend not compiled in"));
    return false;
#endif
}

#include "windowtracker.moc"
