#pragma once
#include <QObject>
#include <QMap>

class QSystemTrayIcon;
class QMenu;
class QActionGroup;
class QAction;
class Config;
class VolumeController;
class InputHandler;
class DbusInterface;

// System tray icon with context menu.
// Emits signals for device/settings changes and OSD previews.
class TrayApp : public QObject
{
    Q_OBJECT
  public:
    explicit TrayApp(Config* config, VolumeController* volumeCtrl, InputHandler* inputHandler,
                     QObject* parent = nullptr);
    ~TrayApp() override;

    // Return the name of the currently selected audio app (may be empty).
    QString currentApp() const;

    // Rebuild the tray menu — call after language change.
    void rebuildMenu();
    void setDisplayedApp(const QString& name);
    void connectDbus(DbusInterface* dbus);

  signals:
    void appChanged(const QString& name);
    void deviceChangeRequested();
    void settingsChanged();
    void osdPreviewRequested(int screenIdx, int x, int y);
    void osdPreviewFinished();
    void osdStylePreviewRequested(const QString& colorBg, const QString& colorText,
                                  const QString& colorBar, int opacity);
    void osdScalePreviewRequested(double scale);
    void osdPreviewHeldRequested(int screenIdx, int x, int y);
    void osdPreviewReleased(int timeoutMs);

  private slots:
    void onRefresh();
    void onAppSelected(const QString& name);
    void openSettings();
    void openAppSelector();
    void openAbout();
    void onApplyScene(const QString& sceneId);
    void onHiddenVolumeDetected(const QString& app, double rawVolume, double visibleVolume,
                                double effectiveVolume);

  private:
    void buildMenu();
    void populateAppList();
    void populateScenesMenu();

    Config* m_config;
    VolumeController* m_volumeCtrl;
    InputHandler* m_inputHandler;

    QSystemTrayIcon* m_tray = nullptr;
    QMenu* m_menu = nullptr;
    QString m_menuLanguage;
    QAction* m_sceneBoundary = nullptr;
    QMenu* m_scenesMenu = nullptr;
    QActionGroup* m_appGroup = nullptr;
    QMap<QString, QAction*> m_appActions;
    QString m_displayedApp;
};
