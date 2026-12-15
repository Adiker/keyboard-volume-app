#include "trayapp.h"
#include "aboutdialog.h"
#include "config.h"
#include "dbusinterface.h"
#include "volumecontroller.h"
#include "inputhandler.h"
#include "i18n.h"
#include "settingsdialog.h"
#include "appselectordialog.h"
#include "screenutils.h"

#include <QApplication>
#include <QCursor>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QSystemTrayIcon>
#include <QMenu>
#include <QActionGroup>
#include <QAction>
#include <QIcon>
#include <algorithm>

TrayApp::TrayApp(Config* config, VolumeController* volumeCtrl, InputHandler* inputHandler,
                 QObject* parent)
    : QObject(parent), m_config(config), m_volumeCtrl(volumeCtrl), m_inputHandler(inputHandler)
{
    m_tray = new QSystemTrayIcon(QIcon(QStringLiteral(":/icon.png")), this);
    m_tray->setToolTip(QStringLiteral("Keyboard Volume App"));

    m_menu = new QMenu();
    m_appGroup = new QActionGroup(m_menu);
    m_appGroup->setExclusive(true);

    m_tray->setContextMenu(m_menu);

    // Rebuild menu whenever the PA worker delivers a fresh app list.
    connect(m_volumeCtrl, &VolumeController::appsReady, this, &TrayApp::rebuildMenu);
    connect(m_volumeCtrl, &VolumeController::hiddenVolumeDetected, this,
            &TrayApp::onHiddenVolumeDetected);

    buildMenu(); // builds from cache (may be empty on first call; appsReady will refresh)
    m_tray->show();
    m_volumeCtrl->replayHiddenVolumeWarnings();
}

TrayApp::~TrayApp()
{
    m_tray->setContextMenu(nullptr);
    delete m_menu;
}

// ─── Menu ─────────────────────────────────────────────────────────────────────
void TrayApp::buildMenu()
{
    m_menuLanguage = currentLanguage();

    m_menu->addSection(::tr(QStringLiteral("tray.section.audio_app")));
    populateAppList();

    m_menu->addSeparator();

    QAction* refreshAct = m_menu->addAction(::tr(QStringLiteral("tray.action.refresh")));
    connect(refreshAct, &QAction::triggered, this, &TrayApp::onRefresh);

    QAction* changeAppAct = m_menu->addAction(::tr(QStringLiteral("tray.action.change_app")));
    connect(changeAppAct, &QAction::triggered, this, &TrayApp::openAppSelector);

    m_sceneBoundary = m_menu->addSeparator();
    populateScenesMenu();

    QAction* deviceAct = m_menu->addAction(::tr(QStringLiteral("tray.action.change_device")));
    connect(deviceAct, &QAction::triggered, this, &TrayApp::deviceChangeRequested);

    QAction* settingsAct = m_menu->addAction(::tr(QStringLiteral("tray.action.settings")));
    connect(settingsAct, &QAction::triggered, this, &TrayApp::openSettings);

    QAction* aboutAct = m_menu->addAction(::tr(QStringLiteral("tray.action.about")));
    connect(aboutAct, &QAction::triggered, this, &TrayApp::openAbout);

    m_menu->addSeparator();

    QAction* quitAct = m_menu->addAction(::tr(QStringLiteral("tray.action.quit")));
    connect(quitAct, &QAction::triggered, qApp, &QApplication::quit);
}

void TrayApp::populateAppList()
{
    const auto apps = m_volumeCtrl->listApps();

    // Insert before the first separator in the menu
    QAction* insertBefore = nullptr;
    for (QAction* a : m_menu->actions())
    {
        if (a->isSeparator())
        {
            insertBefore = a;
            break;
        }
    }

    for (const AudioApp& app : apps)
    {
        const QString target = app.binary.isEmpty() ? app.name : app.binary;
        QAction* act = new QAction(app.name, m_menu);
        act->setCheckable(true);
        act->setData(target);
        m_appGroup->addAction(act);
        m_appActions[target] = act;

        if (insertBefore)
            m_menu->insertAction(insertBefore, act);
        else
            m_menu->addAction(act);

        if (app.name.compare(currentApp(), Qt::CaseInsensitive) == 0 ||
            app.binary.compare(currentApp(), Qt::CaseInsensitive) == 0)
            act->setChecked(true);

        connect(act, &QAction::triggered, this, [this, target]() { onAppSelected(target); });
    }

    // Keep the user's configured app even if a transient refresh/reconnect
    // produces a list that does not currently contain it.
}

void TrayApp::populateScenesMenu()
{
    const auto scenes = m_config->scenes();
    if (scenes.isEmpty())
    {
        delete m_scenesMenu;
        m_scenesMenu = nullptr;
        return;
    }

    // Plasma exports a submenu by action ID. Detaching and reattaching it
    // leaves LayoutUpdated referring to the previous ID.
    if (!m_scenesMenu)
    {
        m_scenesMenu = new QMenu(::tr(QStringLiteral("tray.action.apply_scene")), m_menu);
        m_menu->insertMenu(m_sceneBoundary, m_scenesMenu);
    }
    const auto actions = m_scenesMenu->actions();
    if (actions.size() == scenes.size() &&
        std::equal(actions.cbegin(), actions.cend(), scenes.cbegin(),
                   [](const QAction* action, const AudioScene& scene)
                   {
                       return action->data().toString() == scene.id &&
                              action->text() == (scene.name.isEmpty() ? scene.id : scene.name);
                   }))
        return;

    m_scenesMenu->clear();
    for (const AudioScene& scene : scenes)
    {
        const QString id = scene.id;
        const QString label = scene.name.isEmpty() ? scene.id : scene.name;
        QAction* act = m_scenesMenu->addAction(label);
        act->setData(id);
        connect(act, &QAction::triggered, this, [this, id]() { onApplyScene(id); });
    }
}

void TrayApp::onApplyScene(const QString& sceneId)
{
    const AudioScene scene = m_config->findSceneById(sceneId);
    if (scene.id.isEmpty()) return;
    m_volumeCtrl->applyScene(scene);
}

void TrayApp::onHiddenVolumeDetected(const QString& app, double rawVolume, double visibleVolume,
                                     double effectiveVolume)
{
    const auto percent = [](double value) { return qRound(value * 100.0); };
    const QString text = ::tr(QStringLiteral("warn.hidden_volume.text"))
                             .arg(app)
                             .arg(percent(rawVolume))
                             .arg(percent(visibleVolume))
                             .arg(percent(effectiveVolume));
    const auto title = ::tr(QStringLiteral("warn.hidden_volume.title"));
    if (QSystemTrayIcon::isSystemTrayAvailable())
    {
        m_tray->showMessage(title, text, QSystemTrayIcon::Warning, 10000);
        return;
    }

    // Without a tray host Qt can wait synchronously for the notification daemon.
    auto message = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.Notifications"),
                                                  QStringLiteral("/org/freedesktop/Notifications"),
                                                  QStringLiteral("org.freedesktop.Notifications"),
                                                  QStringLiteral("Notify"));
    // Headless sessions may have Plasma activation files but no shell to own the service.
    if (qEnvironmentVariableIsEmpty("DISPLAY") && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY"))
        message.setAutoStartService(false);
    message << QStringLiteral("Keyboard Volume App") << 0u << QStringLiteral("dialog-warning")
            << title << text.toHtmlEscaped() << QStringList{} << QVariantMap{} << 10000;
    QDBusConnection::sessionBus().send(message);
}

void TrayApp::onRefresh()
{
    // Triggers an async PipeWire refresh in the PA worker thread.
    // Menu will be rebuilt automatically when appsReady fires.
    m_volumeCtrl->listApps(/*forceRefresh=*/true);
}

void TrayApp::onAppSelected(const QString& name)
{
    m_displayedApp.clear();
    m_config->setDefaultProfileApp(name);
    auto it = m_appActions.find(name);
    if (it != m_appActions.end()) it.value()->setChecked(true);
    emit appChanged(name);
}

void TrayApp::openSettings()
{
    const QPoint anchor = QCursor::pos();
    SettingsDialog dlg(m_config, m_inputHandler, m_volumeCtrl);
    connect(&dlg, &SettingsDialog::positionPreview, this, &TrayApp::osdPreviewRequested);
    connect(&dlg, &SettingsDialog::stylePreview, this, &TrayApp::osdStylePreviewRequested);
    connect(&dlg, &SettingsDialog::scalePreview, this, &TrayApp::osdScalePreviewRequested);
    connect(&dlg, &SettingsDialog::previewHeldRequested, this, &TrayApp::osdPreviewHeldRequested);
    connect(&dlg, &SettingsDialog::previewReleased, this, &TrayApp::osdPreviewReleased);
    connect(&dlg, &SettingsDialog::applySceneRequested, this,
            [this](const AudioScene& scene) { m_volumeCtrl->applyScene(scene); });
    connect(&dlg, &QDialog::finished, this, [this](int) { emit osdPreviewFinished(); });
    centerDialogOnScreenAt(&dlg, anchor);
    dlg.exec();
    // Reload styles regardless of accepted/rejected so preview colors revert
    emit settingsChanged();
    // Alias / filter edits change listApps() labels and targets — force a refresh
    // so the tray does not keep the old 5s cache until a manual Refresh.
    m_volumeCtrl->listApps(/*forceRefresh=*/true);
}

void TrayApp::openAppSelector()
{
    const QPoint anchor = QCursor::pos();
    AppSelectorDialog dlg(m_config);
    centerDialogOnScreenAt(&dlg, anchor);
    if (dlg.exec() == QDialog::Accepted) onAppSelected(dlg.selectedAppName());
}

void TrayApp::openAbout()
{
    const QPoint anchor = QCursor::pos();
    AboutDialog dlg;
    centerDialogOnScreenAt(&dlg, anchor);
    dlg.exec();
}

void TrayApp::rebuildMenu()
{
    m_appActions.clear();
    if (m_menuLanguage != currentLanguage())
    {
        delete m_scenesMenu;
        m_scenesMenu = nullptr;
        m_menu->clear();
        buildMenu();
        return;
    }

    const auto apps = m_appGroup->actions();
    qDeleteAll(apps);
    populateAppList();
    populateScenesMenu();
}

QString TrayApp::currentApp() const
{
    return m_displayedApp.isEmpty() ? m_config->defaultProfile().primaryApp() : m_displayedApp;
}

void TrayApp::setDisplayedApp(const QString& name)
{
    m_displayedApp = name;
    rebuildMenu();
}

void TrayApp::connectDbus(DbusInterface* dbus)
{
    connect(this, &TrayApp::appChanged, dbus, &DbusInterface::onActiveAppChanged);
    connect(dbus, &DbusInterface::manualAppSelected, this,
            [this](const QString&) { setDisplayedApp({}); });
}
