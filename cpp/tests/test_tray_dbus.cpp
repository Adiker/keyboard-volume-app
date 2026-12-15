#include <gtest/gtest.h>

#include <QAction>
#include <QActionEvent>
#include <QApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QDBusVirtualObject>
#include <QTest>
#include <QEventLoop>
#include <QFile>
#include <QMenu>
#include <QPointer>
#include <QSignalSpy>
#include <QSystemTrayIcon>
#include <QTemporaryDir>

#include "config.h"
#include "dbusinterface.h"
#include "trayapp.h"
#include "volumecontroller.h"

namespace
{
class TestVolumeController : public VolumeController
{
  public:
    TestVolumeController()
    {
        close();
    }
    QList<AudioApp> listApps(bool = false) override
    {
        return apps;
    }
    QList<AudioApp> apps = {{std::nullopt, QStringLiteral("Spotify"), QStringLiteral("spotify")},
                            {std::nullopt, QStringLiteral("firefox"), QStringLiteral("firefox")}};
};

class TrayDbusTest : public ::testing::Test
{
  protected:
    QTemporaryDir tmp;
    Config config{tmp.path()};
    TestVolumeController volume;
    TrayApp tray{&config, &volume, nullptr};
    DbusInterface dbus{&config, &volume};
    QDBusConnection server = QDBusConnection::sessionBus();
    QDBusConnection client = QDBusConnection::connectToBus(QDBusConnection::SessionBus,
                                                           QStringLiteral("tray-test-client"));

    void SetUp() override
    {
        ASSERT_TRUE(server.isConnected());
        ASSERT_TRUE(client.isConnected());
        tray.connectDbus(&dbus);
        emit volume.appsReady(volume.apps);
        ASSERT_TRUE(server.registerService(QStringLiteral("org.keyboardvolumeapp.test")));
        ASSERT_TRUE(server.registerObject(QStringLiteral("/org/keyboardvolumeapp"), &dbus,
                                          QDBusConnection::ExportScriptableProperties));
    }

    void TearDown() override
    {
        server.unregisterObject(QStringLiteral("/org/keyboardvolumeapp"));
        server.unregisterService(QStringLiteral("org.keyboardvolumeapp.test"));
        QDBusConnection::disconnectFromBus(QStringLiteral("tray-test-client"));
    }

    bool setActiveApp(const QString& name)
    {
        auto message = QDBusMessage::createMethodCall(
            QStringLiteral("org.keyboardvolumeapp.test"), QStringLiteral("/org/keyboardvolumeapp"),
            QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Set"));
        message << QStringLiteral("org.keyboardvolumeapp.VolumeControl")
                << QStringLiteral("ActiveApp") << QVariant::fromValue(QDBusVariant(name));
        QDBusPendingCallWatcher watcher(client.asyncCall(message, 3000));
        QEventLoop loop;
        QObject::connect(&watcher, &QDBusPendingCallWatcher::finished, &loop, &QEventLoop::quit);
        if (!watcher.isFinished()) loop.exec();
        QDBusPendingReply<> reply = watcher;
        return !reply.isError();
    }

    QAction* action(const QString& label)
    {
        auto* icon = tray.findChild<QSystemTrayIcon*>();
        if (!icon || !icon->contextMenu()) return nullptr;
        for (QAction* item : icon->contextMenu()->actions())
            if (item->isCheckable() && item->text() == label) return item;
        return nullptr;
    }
};

TEST_F(TrayDbusTest, ExternalSelectionUpdatesMenuAndSurvivesRefresh)
{
    QSignalSpy manual(&dbus, &DbusInterface::manualAppSelected);
    QSignalSpy fromTray(&tray, &TrayApp::appChanged);
    ASSERT_TRUE(setActiveApp(QStringLiteral("Spotify")));
    ASSERT_NE(action(QStringLiteral("Spotify")), nullptr);
    EXPECT_TRUE(action(QStringLiteral("Spotify"))->isChecked());
    EXPECT_EQ(config.defaultProfile().primaryApp(), QStringLiteral("Spotify"));
    EXPECT_EQ(manual.count(), 1);
    EXPECT_EQ(fromTray.count(), 0);

    ASSERT_TRUE(setActiveApp(QStringLiteral("firefox")));
    ASSERT_NE(action(QStringLiteral("firefox")), nullptr);
    EXPECT_TRUE(action(QStringLiteral("firefox"))->isChecked());
    EXPECT_FALSE(action(QStringLiteral("Spotify"))->isChecked());
    EXPECT_EQ(config.selectedApp(), QStringLiteral("firefox"));
    QFile saved(tmp.path() + QStringLiteral("/config.json"));
    ASSERT_TRUE(saved.open(QIODevice::ReadOnly));
    const QByteArray beforeRefresh = saved.readAll();
    saved.close();
    tray.rebuildMenu();
    ASSERT_TRUE(saved.open(QIODevice::ReadOnly));
    EXPECT_EQ(saved.readAll(), beforeRefresh);
    EXPECT_TRUE(action(QStringLiteral("firefox"))->isChecked());
    ASSERT_TRUE(setActiveApp(QStringLiteral("firefox")));
    EXPECT_EQ(manual.count(), 2);
    ASSERT_TRUE(setActiveApp(QStringLiteral("spotify"))); // binary is not in the D-Bus Apps list
    EXPECT_EQ(dbus.activeApp(), QStringLiteral("firefox"));
    EXPECT_TRUE(action(QStringLiteral("firefox"))->isChecked());
    EXPECT_EQ(fromTray.count(), 0);

    const auto apps = volume.apps;
    volume.apps.clear();
    emit volume.appsReady(volume.apps);
    EXPECT_EQ(config.selectedApp(), QStringLiteral("firefox"));
    EXPECT_EQ(action(QStringLiteral("firefox")), nullptr);
    volume.apps = apps;
    emit volume.appsReady(volume.apps);
    ASSERT_NE(action(QStringLiteral("firefox")), nullptr);
    EXPECT_TRUE(action(QStringLiteral("firefox"))->isChecked());
}

TEST_F(TrayDbusTest, ManualSelectionClearsTemporaryFocusDisplay)
{
    ASSERT_TRUE(setActiveApp(QStringLiteral("Spotify")));
    tray.setDisplayedApp(QStringLiteral("firefox"));
    dbus.setFocusedApp(QStringLiteral("firefox"));
    ASSERT_TRUE(action(QStringLiteral("firefox"))->isChecked());
    ASSERT_TRUE(setActiveApp(QStringLiteral("Spotify")));
    EXPECT_TRUE(action(QStringLiteral("Spotify"))->isChecked());
    EXPECT_EQ(tray.currentApp(), QStringLiteral("Spotify"));
    tray.setDisplayedApp(QStringLiteral("firefox"));
    dbus.setFocusedApp(QStringLiteral("firefox"));
    ASSERT_TRUE(setActiveApp(QStringLiteral("firefox")));
    EXPECT_EQ(config.defaultProfile().primaryApp(), QStringLiteral("firefox"));
    EXPECT_EQ(tray.currentApp(), QStringLiteral("firefox"));
    tray.rebuildMenu();
    EXPECT_TRUE(action(QStringLiteral("firefox"))->isChecked());
}

TEST_F(TrayDbusTest, BinaryTargetMatchesDisplayNameWhenAppListWasEmpty)
{
    emit volume.appsReady({});
    ASSERT_TRUE(setActiveApp(QStringLiteral("spotify")));
    EXPECT_EQ(config.selectedApp(), QStringLiteral("spotify"));
    emit volume.appsReady(volume.apps);
    ASSERT_NE(action(QStringLiteral("Spotify")), nullptr);
    EXPECT_TRUE(action(QStringLiteral("Spotify"))->isChecked());
}
} // namespace

TEST(TrayOwnership, DestructionReleasesContextMenu)
{
    QTemporaryDir tmp;
    Config config(tmp.path());
    TestVolumeController volume;
    QPointer<QMenu> menu;
    {
        TrayApp tray(&config, &volume, nullptr);
        auto* icon = tray.findChild<QSystemTrayIcon*>();
        ASSERT_NE(icon, nullptr);
        menu = icon->contextMenu();
        ASSERT_FALSE(menu.isNull());
    }
    EXPECT_TRUE(menu.isNull());
}

int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", QByteArrayLiteral("offscreen"));
    qputenv("PULSE_SERVER", QByteArrayLiteral("unix:/nonexistent/keyboard-volume-test"));
    qputenv("PIPEWIRE_RUNTIME_DIR", QByteArrayLiteral("/nonexistent/keyboard-volume-test"));
    QApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

TEST_F(TrayDbusTest, RefreshKeepsOnlyOneSceneMenuAndNoStaleActions)
{
    auto* icon = tray.findChild<QSystemTrayIcon*>();
    ASSERT_NE(icon, nullptr);
    auto* root = icon->contextMenu();
    ASSERT_NE(root, nullptr);
    AudioScene scene;
    scene.id = QStringLiteral("meeting");
    scene.targets = {SceneTarget{QStringLiteral("Spotify"), 10, false, std::nullopt}};
    for (int i = 0; i < 50; ++i)
    {
        scene.name = QString::number(i);
        config.setScenes({scene});
        emit volume.appsReady(volume.apps);
        const auto menus = root->findChildren<QMenu*>();
        ASSERT_EQ(menus.size(), 1);
        ASSERT_TRUE(root->actions().contains(menus.first()->menuAction()));
        const auto actions = menus.first()->actions();
        ASSERT_EQ(actions.size(), 1);
        EXPECT_EQ(actions.first()->text(), scene.name);
    }
    config.setScenes({});
    tray.rebuildMenu();
    for (QMenu* menu : root->findChildren<QMenu*>())
    {
        EXPECT_FALSE(root->actions().contains(menu->menuAction()));
        EXPECT_TRUE(menu->actions().isEmpty());
    }
}

TEST_F(TrayDbusTest, AppRefreshPreservesExportedSceneAction)
{
    auto* icon = tray.findChild<QSystemTrayIcon*>();
    ASSERT_NE(icon, nullptr);
    auto* root = icon->contextMenu();
    ASSERT_NE(root, nullptr);
    AudioScene scene;
    scene.id = QStringLiteral("meeting");
    scene.targets = {SceneTarget{QStringLiteral("Spotify"), 10, false, std::nullopt}};
    config.setScenes({scene});
    tray.rebuildMenu();
    QPointer<QMenu> menu = root->findChild<QMenu*>();
    ASSERT_TRUE(menu);
    ASSERT_EQ(menu->actions().size(), 1);
    QPointer<QAction> entry = menu->actions().first();
    // Removing and reinserting the same QAction also changes its D-Bus ID.
    class RemovalObserver final : public QObject
    {
      public:
        QAction* watched = nullptr;
        bool removed = false;
        bool eventFilter(QObject*, QEvent* e) override
        {
            if (e->type() == QEvent::ActionRemoved &&
                static_cast<QActionEvent*>(e)->action() == watched)
                removed = true;
            return false;
        }
    } observer;
    observer.watched = menu->menuAction();
    root->installEventFilter(&observer);
    volume.apps.clear();
    emit volume.appsReady(volume.apps);
    tray.setDisplayedApp(QStringLiteral("Spotify"));
    root->removeEventFilter(&observer);
    EXPECT_FALSE(observer.removed);
    ASSERT_TRUE(menu);
    ASSERT_TRUE(entry);
    EXPECT_EQ(menu->actions().first(), entry.data());
    config.setScenes({});
    tray.rebuildMenu();
    EXPECT_TRUE(entry.isNull());
    config.setScenes({scene});
    tray.rebuildMenu();
    ASSERT_EQ(root->findChildren<QMenu*>().size(), 1);
    EXPECT_TRUE(root->actions().contains(root->findChild<QMenu*>()->menuAction()));
}

TEST_F(TrayDbusTest, HiddenVolumeNotificationDoesNotWaitForTraylessServer)
{
    class NotificationServer final : public QDBusVirtualObject
    {
      public:
        QDBusMessage received;
        QString introspect(const QString&) const override
        {
            return {};
        }
        bool handleMessage(const QDBusMessage& message, const QDBusConnection&) override
        {
            if (message.member() != QStringLiteral("Notify")) return false;
            received = message;
            return true;
        }
    } notifications;
    const auto service = QStringLiteral("org.freedesktop.Notifications");
    const auto path = QStringLiteral("/org/freedesktop/Notifications");
    ASSERT_TRUE(client.registerVirtualObject(path, &notifications));
    ASSERT_TRUE(client.registerService(service));
    emit volume.hiddenVolumeDetected(QStringLiteral("Spotify"), 0.25, 1.0, 0.63);
    const bool delivered = QTest::qWaitFor(
        [&] { return notifications.received.type() == QDBusMessage::MethodCallMessage; }, 1000);
    client.unregisterService(service);
    client.unregisterObject(path);
    ASSERT_TRUE(delivered);
    EXPECT_FALSE(notifications.received.isReplyRequired());
    EXPECT_EQ(notifications.received.signature(), QStringLiteral("susssasa{sv}i"));
    EXPECT_TRUE(
        notifications.received.arguments().at(4).toString().contains(QStringLiteral("Spotify")));
}
