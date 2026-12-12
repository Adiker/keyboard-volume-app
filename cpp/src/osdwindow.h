#pragma once
#include <QWidget>
#include <QColor>
#include <QPoint>
#include <QPixmap>
#include <QRect>
#include <QTimer>
#include <cstdint>
#include <optional>

#ifdef HAVE_LAYER_SHELL_QT
#include <LayerShellQt/Window>
#endif

class QHBoxLayout;
class QHideEvent;
class QLabel;
class QMouseEvent;
class QPushButton;
class QProgressBar;
class QScreen;
class QVBoxLayout;
class Config;

// Frameless always-on-top OSD overlay.
// Base size: 220×70 (volume only).
// Expanded size: 220×112 (volume + progress row).
//
// Background is drawn manually in paintEvent — Qt skips stylesheet background
// painting on translucent top-level windows (WA_TranslucentBackground).
//
// Progress row (optional, controlled by OsdConfig::progressEnabled):
//   - Track label  — title / app name / both, per progressLabelMode
//   - QProgressBar — 0–1000 range for sub-second precision
//   - Time label   — "m:ss / m:ss"  (or "LIVE" for streams)
//
// Hover over the OSD suspends the hide timer so the user can read / seek.
// Compute screen-global top-left coordinates for a relative OSD anchor inside
// `avail`. Returns std::nullopt when `anchor` is "custom" or unknown.
std::optional<QPoint> computeAnchoredOsdPos(const QRect& avail, const QSize& osdSize,
                                            const QString& anchor, int marginX, int marginY);

class OSDWindow : public QWidget
{
    Q_OBJECT
    Q_PROPERTY(QColor panelBackground READ panelBackground WRITE setPanelBackground)
    Q_PROPERTY(QColor panelBorderColor READ panelBorderColor WRITE setPanelBorderColor)
    Q_PROPERTY(int panelBorderWidth READ panelBorderWidth WRITE setPanelBorderWidth)
    Q_PROPERTY(int panelRadius READ panelRadius WRITE setPanelRadius)
  public:
    explicit OSDWindow(Config* config, QWidget* parent = nullptr);

    QColor panelBackground() const
    {
        return m_panelBackground;
    }
    void setPanelBackground(const QColor& color)
    {
        m_panelBackground = color;
    }
    QColor panelBorderColor() const
    {
        return m_panelBorderColor;
    }
    void setPanelBorderColor(const QColor& color)
    {
        m_panelBorderColor = color;
    }
    int panelBorderWidth() const
    {
        return m_panelBorderWidth;
    }
    void setPanelBorderWidth(int width)
    {
        m_panelBorderWidth = std::max(0, width);
    }
    int panelRadius() const
    {
        return m_panelRadius;
    }
    void setPanelRadius(int radius)
    {
        m_panelRadius = radius;
    }

    // Display OSD at configured position.  volume is 0.0–1.0.
    void showVolume(const QString& appName, double volume, bool muted = false);

    // Show OSD for a media key action (play/pause/next/prev/stop). Shows only the label,
    // without volume bar, percentage, or progress row.
    void showMediaAction(const QString& actionLabel);

    // Show a preview OSD at the given screen-relative position.
    void showPreview(int screenIdx, int x, int y, int timeoutMs = 1500);

    // Hide the OSD if it is in preview mode.
    void hidePreview();

    // Show OSD without auto-hide (while Preview button is held).
    void showPreviewHeld(int screenIdx, int x, int y);

    // Start the hide timer after the Preview button is released.
    void releasePreview(int timeoutMs);

    // Apply colors live without saving — used for settings dialog preview.
    void applyPreviewColors(const QString& colorBg, const QString& colorText,
                            const QString& colorBar, int opacity = 85);

    // Apply scale live without saving — used for settings dialog preview.
    // Call before applyPreviewColors() so font sizes use the preview scale.
    void applyPreviewScale(double scale);

    // Call after config changes to refresh colors and position.
    void reloadStyles();

    // Initialize wlr-layer-shell surface. Must be called once from App::init()
    // before the first show(). No-op when g_nativeWayland is false or
    // HAVE_LAYER_SHELL_QT is not defined.
    void initLayerShell();

    // ── Progress row API ─────────────────────────────────────────────────────
    // Enable / disable the progress row (reads OsdConfig::progressEnabled).
    // Call after config changes.
    void setProgressEnabled(bool on);

    // Show or hide the progress row at runtime (e.g. when a player appears /
    // disappears). No-op when progressEnabled == false.
    void setProgressVisible(bool on);

    // Update track metadata. canSeek == false disables bar interaction.
    // lengthUs == 0 → live stream mode (bar greyed out, time shows "LIVE").
    void updateTrack(const QString& title, const QString& artist, qint64 lengthUs, bool canSeek);
    // Same as above + album field; used for {album} token in custom mode.
    void updateTrack(const QString& title, const QString& artist, const QString& album,
                     qint64 lengthUs, bool canSeek);

    // Update playback position. Ignored when no track is loaded or during drag.
    void updatePosition(qint64 positionUs);

    // Update the play/pause button icon. Call when MprisClient::playbackStatusChanged fires.
    void updatePlaybackStatus(const QString& status);

    // Show or hide the media control buttons (prev/play-pause/next).
    // No-op when the progress row is not enabled.
    void setMediaControlsEnabled(bool on);

    // Update the MPRIS player display name used by {player} token / presets.
    // Empty string clears any previously set name. Triggers label refresh.
    void setPlayerName(const QString& playerName);

    // ── Position controls (optional) ───────────────────────────────────────────
    void snapUp();
    void snapDown();
    void snapLeft();
    void snapRight();
    void stepScaleUp();
    void stepScaleDown();

  public slots:
    // Update the album art from a cached pixmap (called by App after
    // AlbumArtCache::ready). Passing an empty pixmap clears the image.
    void setAlbumArt(const QPixmap& pixmap);

  signals:
    // Emitted when the user starts a seek drag — caller should suspend polling.
    void seekStarted();
    // Emitted when the user releases the seek bar — caller should resume polling.
    void seekFinished();
    // Emitted on press and every drag move with the target position in µs.
    void seekRequested(qint64 positionUs);

    // Media control button clicks — connect to MprisClient slots.
    void playPauseRequested();
    void nextRequested();
    void previousRequested();

    // True while the OSD is visible and layout keyboard shortcuts may fire.
    void layoutKeysActiveChanged(bool active);

  protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    bool eventFilter(QObject* obj, QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

  private:
    enum ResizeEdge : std::uint8_t
    {
        EdgeNone = 0U,
        EdgeLeft = 1U << 0U,
        EdgeRight = 1U << 1U,
        EdgeTop = 1U << 2U,
        EdgeBottom = 1U << 3U,
    };

    enum ScreenEdge : std::uint8_t
    {
        ScreenTop,
        ScreenBottom,
        ScreenLeft,
        ScreenRight,
    };

    // ── Volume row ───────────────────────────────────────────────────────────
    Config* m_config;
    // Content host. On native Wayland drag this panel moves inside a fullscreen
    // layer-shell surface so pointer events stay screen-stable (margins do not).
    QWidget* m_panel = nullptr;
    QVBoxLayout* m_mainLayout = nullptr;
    QLabel* m_labelName = nullptr;
    QProgressBar* m_bar = nullptr;
    QLabel* m_labelPct = nullptr;
    QTimer* m_hideTimer = nullptr;
    QColor m_bgColor;
    QColor m_panelBackground;
    QColor m_panelBorderColor;
    int m_panelBorderWidth = 0;
    int m_panelRadius = -1;
    QString m_customCss;
    QString m_cachedStyleText;
    QString m_cachedStyleBar;
    bool m_previewMode = false;
    bool m_previewHeld = false;
    bool m_mediaActionMode = false;
    int m_previewTimeoutMs = 1500;
    double m_previewScale = -1.0; // overrides config scale during settings preview; -1 = inactive
    QPoint m_currentAbsPos;       // last clamped position applied through positionWindow()
    QTimer m_resizeUpdateTimer;
    QPoint m_pendingResizeGlobalPos;

    // ── Mouse resize ─────────────────────────────────────────────────────────
    bool m_resizing = false;
    unsigned int m_resizeEdges = EdgeNone;
    QPoint m_resizeStartGlobal;
    QRect m_resizeStartGeometry;
    QPoint m_resizeCurrentAbsPos;
    double m_resizeStartScale = 1.0;
    int m_resizeBaseHeight = 70;
    std::uint64_t m_resizeCachedLayoutKey = 0U;
    QPoint m_resizeLastAppliedPos{-1, -1};

    // ── Position controls (corner overlay arrows) ─────────────────────────────
    QPushButton* m_btnPosUp = nullptr;
    QPushButton* m_btnPosDown = nullptr;
    QPushButton* m_btnPosLeft = nullptr;
    QPushButton* m_btnPosRight = nullptr;
    bool m_positionControlsEnabled = false;
    bool m_positionArrowsEnabled = false;
    bool m_positionDragEnabled = false;
    bool m_layoutKeysActiveEmitted = false;

    // ── Mouse move (drag OSD interior) ───────────────────────────────────────
    bool m_moving = false;
    QPoint m_moveStartGlobal;
    QPoint m_moveStartAbsPos;
    QScreen* m_moveDragScreen = nullptr;
    QPoint m_moveLastAppliedPos{-1, -1};
    // Native Wayland pointer events are surface-local while layer-shell margins
    // move the surface under the cursor. Track consecutive local deltas and
    // absorb compositor catch-up that would otherwise yank the OSD backward.
    QPoint m_moveLastLocal;
    QPoint m_moveUncommitted;
    QPoint m_moveGrabLocal;
    bool m_dragOverlayActive = false;
    bool m_dragOverlayReady = false;
    bool m_dragOverlayFrameRequested = false;
    int m_dragOverlayFrameCount = 0;

    // ── Progress row ─────────────────────────────────────────────────────────
    QWidget* m_progressRow = nullptr; // container — show/hide as a unit
    QHBoxLayout* m_progressOuterLayout = nullptr;
    QWidget* m_progressContent = nullptr;
    QVBoxLayout* m_progressLayout = nullptr;
    QLabel* m_albumArt = nullptr;
    QPixmap m_albumArtSource;
    QLabel* m_labelTrack = nullptr;
    QProgressBar* m_progressBar = nullptr;
    QLabel* m_labelTime = nullptr;

    // ── Media controls row (within progress row) ──────────────────────────────
    QWidget* m_controlsRow = nullptr;
    QHBoxLayout* m_controlsLayout = nullptr;
    QPushButton* m_btnPrev = nullptr;
    QPushButton* m_btnPlayPause = nullptr;
    QPushButton* m_btnNext = nullptr;
    QString m_playbackStatus; // "Playing" / "Paused" / "Stopped"

    bool m_progressEnabled = false;
    bool m_progressVisible = false;
    bool m_mediaControlsEnabled = true;
    qint64 m_trackLengthUs = 0;
    qint64 m_lastPositionUs = 0;
    bool m_canSeek = false;
    bool m_seeking = false; // true while user is dragging the seek bar
    QString m_trackTitle;
    QString m_trackArtist;
    QString m_trackAlbum;
    QString m_currentAppName;       // last app name passed to showVolume()
    QString m_playerName;           // MPRIS displayName (for {player} token / presets)
    bool m_albumArtVisible = false; // controlled by progressLabelMode / custom toggle

    // ── Layer-shell ──────────────────────────────────────────────────────────
    bool m_layerShellActive = false;
    QScreen* m_lsScreen = nullptr;
#ifdef HAVE_LAYER_SHELL_QT
    LayerShellQt::Window* m_lsWindow = nullptr;
#endif

    // ── Helpers ──────────────────────────────────────────────────────────────
    void buildUi();
    void applyStyles();
    void applyColorStyles(const QString& colorBg, const QString& colorText, const QString& colorBar,
                          int opacity);
    void ensureColorCache();
    void applyScaleFonts();
    void applyResizeFontsFast(double scale);
    void enterResizeStyleMode();
    void positionWindow(int absX, int absY, bool showWindow = true);
    void positionWindowDuringMove(int absX, int absY);
    void positionWindowDuringResize(int absX, int absY, int w, int h);
    std::pair<int, int> absPos() const;
    // Clamp (absX, absY) so the window stays within its screen's available geometry.
    std::pair<int, int> clampedPos(int absX, int absY) const;
    std::pair<int, int> clampedPosOnScreen(int absX, int absY, QScreen* screen) const;
    QPoint layerShellAbsolutePos() const;

    // Resize OSD and re-apply position (handles both X11 and layer-shell).
    void applySize();
    void applySizeAt(int absX, int absY, bool restartHideTimer = false);

    // Scale a pixel dimension by the configured osdScale factor.
    int scaled(int base) const;
    double activeScale() const;
    int currentBaseHeight() const;

    // Re-apply all inner widget sizes/margins after osdScale changes.
    // Must be called from reloadStyles() whenever scale may have changed.
    void rescale();
    void rescaleAt(int absX, int absY, bool restartHideTimer = false);
    void rescaleDuringResize(int absX, int absY, int newW, int newH);

    // Manual resizing for the frameless OSD. Resize is proportional and persists
    // as OsdConfig::osdScale when the drag finishes.
    void installResizeEventFilters();
    bool handleResizeEvent(QObject* obj, QEvent* event);
    bool handleResizeMouseEvent(QObject* obj, QMouseEvent* event);
    QPoint resizeLocalPos(QObject* obj, QMouseEvent* event) const;
    unsigned int resizeEdgesAt(const QPoint& pos) const;
    int resizeHitMargin() const;
    Qt::CursorShape resizeCursorForEdges(unsigned int edges) const;
    void updateResizeCursor(QObject* obj, unsigned int edges);
    void startResize(unsigned int edges, const QPoint& globalPos);
    void scheduleResizeUpdate(const QPoint& globalPos);
    void applyPendingResizeUpdate();
    void updateResize(const QPoint& globalPos);
    void finishResize(bool persist);
    double scaleForResize(const QPoint& globalPos) const;
    QPoint anchoredResizePos(int newW, int newH) const;
    QPoint clampedResizePos(const QPoint& absPos, int newW, int newH) const;
    void persistResize(double scale, const QPoint& absPos, bool keepAnchor);
    void persistPosition(const QPoint& absPos);
    void restartHideTimerAfterResize();

    void snapToScreenEdge(ScreenEdge edge);
    void stepScale(double delta);
    void setPositionControlsEnabled(bool on);
    void updateLayoutKeysActive();
    bool positionArrowsVisible() const;
    void layoutPositionButtons();
    void updatePositionButtonsVisibility();
    bool isMoveDragBlocked(QObject* obj) const;
    bool isMoveDragZone(const QPoint& localPos) const;
    bool handleMoveMouseEvent(QObject* obj, QMouseEvent* event);
    void startMove(const QPoint& globalPos, const QPoint& localPos = QPoint());
    void updateMove(const QPoint& globalPos, const QPoint& localPos = QPoint());
    void scheduleMoveUpdate(const QPoint& globalPos, const QPoint& localPos = QPoint());
    void finishMove(bool persist);
    static QPoint absorbMoveCatchup(QPoint rawDelta, QPoint& uncommitted);
    void enterDragOverlay();
    void leaveDragOverlay();
    int osdWidth() const;
    int osdHeight() const;
    void setOsdSize(int w, int h);

    // Update m_labelName text based on progressLabelMode + cached track info.
    void refreshNameLabel();
    void finishSeeking();
    // Refresh m_albumArt visibility based on progressLabelMode / custom toggle.
    void refreshAlbumArtVisibility();
    // Fit the original album art into the current square widget without
    // changing its aspect ratio. Re-run after OSD scaling changes.
    void refreshAlbumArtPixmap();

    // Format microseconds → "m:ss".
    static QString formatTime(qint64 us);
};
