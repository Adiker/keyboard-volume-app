#include "regularfile.h"
#include "osdwindow.h"
#include "config.h"
#include "i18n.h"
#include "osdlabelformat.h"
#include "waylandstate.h"

#ifdef HAVE_LAYER_SHELL_QT
#include <LayerShellQt/Window>
#endif

#include <QApplication>
#include <QEnterEvent>
#include <QFile>
#include <QFont>
#include <QLabel>
#include <QHideEvent>
#include <QMouseEvent>
#include <QResizeEvent>
#include <QProgressBar>
#include <QPushButton>
#include <QDebug>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPainter>
#include <QPen>
#include <QScreen>
#include <QStyle>
#include <QWindow>
#include <QPaintEvent>

#include <cmath>

std::optional<QPoint> computeAnchoredOsdPos(const QRect& avail, const QSize& osdSize,
                                            const QString& anchor, int marginX, int marginY)
{
    const QString norm = anchor.trimmed().toLower();
    if (norm.isEmpty() || norm == QLatin1String("custom")) return std::nullopt;

    const int w = std::max(0, osdSize.width());
    const int h = std::max(0, osdSize.height());
    const int mx = std::max(0, marginX);
    const int my = std::max(0, marginY);

    int x;
    int y;

    if (norm == QLatin1String("top-left"))
    {
        x = avail.left() + mx;
        y = avail.top() + my;
    }
    else if (norm == QLatin1String("top-center"))
    {
        x = avail.left() + (avail.width() - w) / 2;
        y = avail.top() + my;
    }
    else if (norm == QLatin1String("top-right"))
    {
        x = avail.right() - w + 1 - mx;
        y = avail.top() + my;
    }
    else if (norm == QLatin1String("center-left"))
    {
        x = avail.left() + mx;
        y = avail.top() + (avail.height() - h) / 2;
    }
    else if (norm == QLatin1String("center"))
    {
        x = avail.left() + (avail.width() - w) / 2;
        y = avail.top() + (avail.height() - h) / 2;
    }
    else if (norm == QLatin1String("center-right"))
    {
        x = avail.right() - w + 1 - mx;
        y = avail.top() + (avail.height() - h) / 2;
    }
    else if (norm == QLatin1String("bottom-left"))
    {
        x = avail.left() + mx;
        y = avail.bottom() - h + 1 - my;
    }
    else if (norm == QLatin1String("bottom-center"))
    {
        x = avail.left() + (avail.width() - w) / 2;
        y = avail.bottom() - h + 1 - my;
    }
    else if (norm == QLatin1String("bottom-right"))
    {
        x = avail.right() - w + 1 - mx;
        y = avail.bottom() - h + 1 - my;
    }
    else
    {
        return std::nullopt;
    }

    const int maxX = std::max(avail.left(), avail.right() - w + 1);
    const int maxY = std::max(avail.top(), avail.bottom() - h + 1);
    return QPoint(std::clamp(x, avail.left(), maxX), std::clamp(y, avail.top(), maxY));
}

namespace
{

constexpr qint64 kMaxCustomCssBytes = 256LL * 1024LL;

QString loadCustomOsdCss(const QString& path)
{
    const QString trimmed = path.trimmed();
    if (trimmed.isEmpty()) return {};

    QFile file;
    if (!openRegularFile(file, trimmed, QIODevice::ReadOnly))
    {
        qWarning() << "[OSDWindow] Cannot open a regular custom CSS file:" << trimmed;
        return {};
    }
    const QByteArray css = file.read(kMaxCustomCssBytes + 1);
    if (file.error() != QFileDevice::NoError || css.size() > kMaxCustomCssBytes)
    {
        qWarning() << "[OSDWindow] Cannot read custom CSS within 256 KB limit:" << trimmed;
        return {};
    }
    return QString::fromUtf8(css);
}

} // namespace

static bool progressDebugEnabled()
{
    return qEnvironmentVariableIsSet("KVA_DEBUG_PROGRESS");
}

// ─── MarqueeLabel ─────────────────────────────────────────────────────────────
// QLabel that scrolls its text horizontally when the text is wider than the
// widget.  State machine: pause 1.5 s → scroll left → pause 1 s → reset.
// No Q_OBJECT needed — uses a lambda slot on the timer.
class MarqueeLabel : public QLabel
{
  public:
    explicit MarqueeLabel(QWidget* parent = nullptr) : QLabel(parent)
    {
        m_timer = new QTimer(this);
        m_timer->setInterval(30); // ~33 fps
        QObject::connect(m_timer, &QTimer::timeout, m_timer, [this] { tick(); });
    }

  protected:
    void paintEvent(QPaintEvent* event) override
    {
        // Detect text changes (QLabel::setText is not virtual).
        const QString cur = text();
        if (cur != m_lastText)
        {
            m_lastText = cur;
            reset();
        }

        const int textW = fontMetrics().horizontalAdvance(cur);
        if (textW <= width())
        {
            // Text fits — stop any animation and let QLabel render normally.
            if (m_timer->isActive()) reset();
            QLabel::paintEvent(event);
            return;
        }

        // Text overflows — clip and draw at current scroll offset.
        if (!m_timer->isActive())
        {
            m_state = PauseStart;
            m_pauseMs = 0;
            m_timer->start();
        }
        QPainter p(this);
        p.setClipRect(rect());
        p.setPen(palette().color(QPalette::WindowText));
        p.setFont(font());
        p.drawText(QRect(-m_offset, 0, textW, height()), Qt::AlignVCenter | Qt::AlignLeft, cur);
    }

    void resizeEvent(QResizeEvent* event) override
    {
        QLabel::resizeEvent(event);
        reset();
    }

    void hideEvent(QHideEvent* event) override
    {
        QLabel::hideEvent(event);
        m_timer->stop(); // no wakeups while invisible
    }

    void showEvent(QShowEvent* event) override
    {
        QLabel::showEvent(event);
        reset(); // restart from the beginning when the label reappears
    }

  private:
    void tick()
    {
        const int textW = fontMetrics().horizontalAdvance(text());
        const int maxOff = textW - width();
        if (maxOff <= 0)
        {
            reset();
            return;
        }
        switch (m_state)
        {
        case PauseStart:
            m_pauseMs += 30;
            if (m_pauseMs >= 1500) m_state = Scrolling;
            break;
        case Scrolling:
            ++m_offset;
            if (m_offset >= maxOff)
            {
                m_offset = maxOff;
                m_state = PauseEnd;
                m_pauseMs = 0;
            }
            break;
        case PauseEnd:
            m_pauseMs += 30;
            if (m_pauseMs >= 1000)
            {
                m_offset = 0;
                m_state = PauseStart;
                m_pauseMs = 0;
            }
            break;
        }
        update();
    }

    void reset()
    {
        m_timer->stop();
        m_offset = 0;
        m_state = PauseStart;
        m_pauseMs = 0;
        update();
    }

    enum State : std::uint8_t
    {
        PauseStart,
        Scrolling,
        PauseEnd
    };
    QTimer* m_timer = nullptr;
    int m_offset = 0;
    int m_pauseMs = 0;
    State m_state = PauseStart;
    QString m_lastText;
};

static constexpr int OSD_W = 220;
static constexpr int OSD_H_BASE = 70;      // volume only
static constexpr int OSD_H_PROGRESS = 112; // volume + progress row
static constexpr int OSD_H_CONTROLS = 138; // volume + progress row + controls row
static constexpr int OSD_POS_BTN_W = 22;
static constexpr int OSD_POS_BTN_H = 18;
static constexpr int OSD_POS_INSET = 3;

// ─── Construction ─────────────────────────────────────────────────────────────

OSDWindow::OSDWindow(Config* config, QWidget* parent) : QWidget(parent), m_config(config)
{
    m_resizeUpdateTimer.setSingleShot(true);
    m_resizeUpdateTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_resizeUpdateTimer, &QTimer::timeout, this, &OSDWindow::applyPendingResizeUpdate);
    buildUi();
    applyStyles();
    const OsdConfig osd = m_config->osd();
    m_mediaControlsEnabled = osd.mediaControlsEnabled;
    setProgressEnabled(osd.progressEnabled);
    setPositionControlsEnabled(osd.positionControlsEnabled);

    if (auto* app = qobject_cast<QGuiApplication*>(QCoreApplication::instance()))
    {
        auto repositionIfVisible = [this]()
        {
            if (isVisible() && !m_moving && !m_resizing && !m_previewMode)
            {
                auto [ax, ay] = absPos();
                positionWindow(ax, ay, /*showWindow=*/false);
            }
        };
        connect(app, &QGuiApplication::screenAdded, this, repositionIfVisible);
        connect(app, &QGuiApplication::screenRemoved, this, repositionIfVisible);
    }
}

void OSDWindow::buildUi()
{
    Qt::WindowFlags flags = Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool;
    if (!g_nativeWayland) flags |= Qt::BypassWindowManagerHint;
    setWindowFlags(flags);
    setAttribute(Qt::WA_TranslucentBackground);
    setMouseTracking(true);

    m_panel = new QWidget(this);
    m_panel->setObjectName(QStringLiteral("osd_panel"));
    m_panel->setAttribute(Qt::WA_TranslucentBackground);
    m_panel->setMouseTracking(true);
    m_panel->setFixedSize(scaled(OSD_W), scaled(OSD_H_BASE));
    m_panel->move(0, 0);
    setFixedSize(scaled(OSD_W), scaled(OSD_H_BASE));

    m_mainLayout = new QVBoxLayout(m_panel);
    m_mainLayout->setContentsMargins(scaled(10), scaled(8), scaled(10), scaled(8));
    m_mainLayout->setSpacing(scaled(4));

    // ── Volume row ────────────────────────────────────────────────────────────
    m_labelName = new MarqueeLabel(m_panel);
    m_labelName->setAlignment(Qt::AlignCenter);
    m_labelName->setObjectName(QStringLiteral("name_label"));

    m_bar = new QProgressBar(m_panel);
    m_bar->setRange(0, 100);
    m_bar->setTextVisible(false);
    m_bar->setFixedHeight(scaled(10));

    m_labelPct = new QLabel(m_panel);
    m_labelPct->setAlignment(Qt::AlignCenter);
    m_labelPct->setObjectName(QStringLiteral("pct_label"));

    m_mainLayout->addWidget(m_labelName);
    m_mainLayout->addWidget(m_bar);
    m_mainLayout->addWidget(m_labelPct);

    // ── Progress row (hidden by default) ─────────────────────────────────────
    m_progressRow = new QWidget(m_panel);
    m_progressRow->setVisible(false);

    m_progressOuterLayout = new QHBoxLayout(m_progressRow);
    m_progressOuterLayout->setContentsMargins(0, scaled(2), 0, 0);
    m_progressOuterLayout->setSpacing(scaled(6));

    m_albumArt = new QLabel(m_progressRow);
    m_albumArt->setObjectName(QStringLiteral("album_art"));
    m_albumArt->setFixedSize(scaled(36), scaled(36));
    m_albumArt->setAlignment(Qt::AlignCenter);
    m_albumArt->setScaledContents(false);
    m_albumArt->setVisible(false);

    m_progressContent = new QWidget(m_progressRow);
    m_progressLayout = new QVBoxLayout(m_progressContent);
    m_progressLayout->setContentsMargins(0, 0, 0, 0);
    m_progressLayout->setSpacing(scaled(2));

    m_labelTrack = new MarqueeLabel(m_progressContent);
    m_labelTrack->setAlignment(Qt::AlignCenter);
    m_labelTrack->setObjectName(QStringLiteral("track_label"));

    m_progressBar = new QProgressBar(m_progressContent);
    m_progressBar->setRange(0, 1000);
    m_progressBar->setValue(0);
    m_progressBar->setTextVisible(false);
    m_progressBar->setFixedHeight(scaled(8));
    m_progressBar->installEventFilter(this); // seek interaction

    m_labelTime = new QLabel(m_progressContent);
    m_labelTime->setAlignment(Qt::AlignCenter);
    m_labelTime->setObjectName(QStringLiteral("time_label"));

    // ── Media controls row ────────────────────────────────────────────────────
    m_controlsRow = new QWidget(m_progressContent);
    m_controlsRow->setObjectName(QStringLiteral("controls_row"));
    m_controlsLayout = new QHBoxLayout(m_controlsRow);
    m_controlsLayout->setContentsMargins(0, 0, 0, 0);
    m_controlsLayout->setSpacing(scaled(8));
    m_controlsLayout->addStretch();

    m_btnPrev = new QPushButton(QStringLiteral("\u23EE"), m_controlsRow);      // ⏮
    m_btnPlayPause = new QPushButton(QStringLiteral("\u23F5"), m_controlsRow); // ⏵
    m_btnNext = new QPushButton(QStringLiteral("\u23ED"), m_controlsRow);      // ⏭

    for (auto* btn : {m_btnPrev, m_btnPlayPause, m_btnNext})
    {
        btn->setFixedSize(scaled(24), scaled(20));
        btn->setCursor(Qt::PointingHandCursor);
        btn->setFlat(true);
        btn->setObjectName(QStringLiteral("ctrl_btn"));
    }

    m_controlsLayout->addWidget(m_btnPrev);
    m_controlsLayout->addWidget(m_btnPlayPause);
    m_controlsLayout->addWidget(m_btnNext);
    m_controlsLayout->addStretch();

    connect(m_btnPrev, &QPushButton::clicked, this, &OSDWindow::previousRequested);
    connect(m_btnPlayPause, &QPushButton::clicked, this, &OSDWindow::playPauseRequested);
    connect(m_btnNext, &QPushButton::clicked, this, &OSDWindow::nextRequested);

    m_progressLayout->addWidget(m_labelTrack);
    m_progressLayout->addWidget(m_progressBar);
    m_progressLayout->addWidget(m_controlsRow);
    m_progressLayout->addWidget(m_labelTime);

    m_progressOuterLayout->addWidget(m_albumArt, 0, Qt::AlignVCenter);
    m_progressOuterLayout->addWidget(m_progressContent, 1);

    m_mainLayout->addWidget(m_progressRow);

    // ── Position controls (corner overlay — not in layout flow) ─────────────
    m_btnPosUp = new QPushButton(QStringLiteral("\u2191"), m_panel);
    m_btnPosLeft = new QPushButton(QStringLiteral("\u2190"), m_panel);
    m_btnPosDown = new QPushButton(QStringLiteral("\u2193"), m_panel);
    m_btnPosRight = new QPushButton(QStringLiteral("\u2192"), m_panel);
    for (auto* btn : {m_btnPosUp, m_btnPosLeft, m_btnPosDown, m_btnPosRight})
    {
        btn->setObjectName(QStringLiteral("pos_btn"));
        btn->setFixedSize(scaled(OSD_POS_BTN_W), scaled(OSD_POS_BTN_H));
        btn->setCursor(Qt::PointingHandCursor);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->hide();
    }

    connect(m_btnPosUp, &QPushButton::clicked, this, &OSDWindow::snapUp);
    connect(m_btnPosDown, &QPushButton::clicked, this, &OSDWindow::snapDown);
    connect(m_btnPosLeft, &QPushButton::clicked, this, &OSDWindow::snapLeft);
    connect(m_btnPosRight, &QPushButton::clicked, this, &OSDWindow::snapRight);

    // ── Hide timer ────────────────────────────────────────────────────────────
    m_hideTimer = new QTimer(this);
    m_hideTimer->setSingleShot(true);
    connect(m_hideTimer, &QTimer::timeout, this,
            [this]
            {
                m_mediaActionMode = false;
                hide();
            });

    installResizeEventFilters();
}

// ─── Styles ───────────────────────────────────────────────────────────────────

void OSDWindow::applyStyles()
{
    OsdConfig osd = m_config->osd();
    m_customCss = loadCustomOsdCss(osd.customCssPath);
    applyColorStyles(osd.colorBg, osd.colorText, osd.colorBar, osd.opacity);
}

void OSDWindow::applyColorStyles(const QString& colorBg, const QString& colorText,
                                 const QString& colorBar, int opacity)
{
    m_bgColor = QColor(colorBg);
    m_bgColor.setAlpha(qRound(opacity / 100.0 * 255));

    m_cachedStyleText = colorText;
    if (m_cachedStyleText.startsWith(QLatin1Char('#'))) m_cachedStyleText.remove(0, 1);
    m_cachedStyleBar = colorBar;
    if (m_cachedStyleBar.startsWith(QLatin1Char('#'))) m_cachedStyleBar.remove(0, 1);
    applyScaleFonts();
}

void OSDWindow::ensureColorCache()
{
    if (!m_cachedStyleText.isEmpty() && !m_cachedStyleBar.isEmpty()) return;

    const OsdConfig osd = m_config->osd();
    m_cachedStyleText = osd.colorText;
    if (m_cachedStyleText.startsWith(QLatin1Char('#'))) m_cachedStyleText.remove(0, 1);
    m_cachedStyleBar = osd.colorBar;
    if (m_cachedStyleBar.startsWith(QLatin1Char('#'))) m_cachedStyleBar.remove(0, 1);
}

void OSDWindow::applyScaleFonts()
{
    ensureColorCache();

    const double s = activeScale();
    const int ptName = qMax(6, qRound(11 * s));
    const int ptPct = qMax(5, qRound(9 * s));
    const int ptTrack = qMax(5, qRound(9 * s));
    const int ptTime = qMax(4, qRound(8 * s));
    const int ptCtrl = qMax(6, qRound(12 * s));

    const QString& text = m_cachedStyleText;
    const QString& bar = m_cachedStyleBar;

    // Reset custom QSS panel tokens before re-applying stylesheet so removing
    // or editing a rule falls back cleanly to the built-in colors and radius.
    m_panelBackground = QColor();
    m_panelBorderColor = QColor();
    m_panelBorderWidth = 0;
    m_panelRadius = -1;

    QString rootStyle =
        QStringLiteral(
            "QLabel { color: #%1; background: transparent; }"
            "QLabel#name_label  { font-size: %3pt; font-weight: bold; font-family: 'Noto Sans', "
            "'Segoe UI', sans-serif; }"
            "QLabel#pct_label   { font-size: %4pt; font-family: 'Noto Sans', 'Segoe UI', "
            "sans-serif; }"
            "QLabel#track_label { font-size: %5pt; font-family: 'Noto Sans', 'Segoe UI', "
            "sans-serif; }"
            "QLabel#time_label  { font-size: %6pt; font-family: 'Noto Sans', 'Segoe UI', "
            "sans-serif; }"
            "QProgressBar { background-color: #333333; border: none; border-radius: 3px; }"
            "QProgressBar::chunk { background-color: #%2; border-radius: 3px; }")
            .arg(text, bar)
            .arg(ptName)
            .arg(ptPct)
            .arg(ptTrack)
            .arg(ptTime);
    m_labelName->setStyleSheet(
        QStringLiteral("font-size: %2pt; font-weight: bold; color: #%1; background: transparent;")
            .arg(text)
            .arg(ptName));
    m_labelPct->setStyleSheet(
        QStringLiteral("font-size: %2pt; color: #%1; background: transparent;")
            .arg(text)
            .arg(ptPct));
    if (m_labelTrack)
        m_labelTrack->setStyleSheet(
            QStringLiteral("font-size: %2pt; color: #%1; background: transparent;")
                .arg(text)
                .arg(ptTrack));
    if (m_labelTime)
        m_labelTime->setStyleSheet(
            QStringLiteral("font-size: %2pt; color: #%1; background: transparent;")
                .arg(text)
                .arg(ptTime));
    const QString ctrlStyle =
        QStringLiteral("QPushButton#ctrl_btn { background: transparent; border: none; "
                       "color: #%1; font-size: %3pt; font-family: 'Noto Sans', 'Segoe UI', "
                       "sans-serif; padding: 0; }"
                       "QPushButton#ctrl_btn:hover { color: #%2; }")
            .arg(text, bar)
            .arg(ptCtrl);
    if (m_controlsRow) m_controlsRow->setStyleSheet(ctrlStyle);
    const QString posStyle =
        QStringLiteral("QPushButton#pos_btn { background: rgba(0,0,0,40); border: none; "
                       "border-radius: %4px; color: #%1; font-size: %3pt; "
                       "font-family: 'Noto Sans', 'Segoe UI', sans-serif; padding: 0; }"
                       "QPushButton#pos_btn:hover { background: rgba(0,0,0,64); color: #%2; }")
            .arg(text, bar)
            .arg(ptCtrl)
            .arg(qMax(2, scaled(3)));
    for (auto* btn : {m_btnPosUp, m_btnPosDown, m_btnPosLeft, m_btnPosRight})
        if (btn) btn->setStyleSheet(posStyle);
    if (!m_customCss.isEmpty())
    {
        // A widget's own stylesheet outranks inherited selectors even when
        // the latter are more specific. Move defaults to the root for themes.
        for (auto* label : {m_labelName, m_labelPct, m_labelTrack, m_labelTime})
            if (label) label->setStyleSheet({});
        if (m_controlsRow) m_controlsRow->setStyleSheet({});
        for (auto* btn : {m_btnPosUp, m_btnPosDown, m_btnPosLeft, m_btnPosRight})
            if (btn) btn->setStyleSheet({});
        rootStyle += ctrlStyle + posStyle + QLatin1Char('\n') + m_customCss;
    }
    setStyleSheet(rootStyle);
    if (QStyle* st = style())
    {
        st->unpolish(this);
        st->polish(this);
    }
    update();
}

void OSDWindow::applyResizeFontsFast(double scale)
{
    const auto setPt = [](QWidget* widget, int basePt, int minPt, double s)
    {
        if (!widget) return;
        // Match applyScaleFonts(): fractional sizes otherwise invalidate text
        // layout on every pixel of the drag and jump when styles are restored.
        const int pointSize = std::max(minPt, qRound(basePt * s));
        QFont font = widget->font();
        if (font.pointSizeF() == pointSize) return;
        font.setPointSize(pointSize);
        widget->setFont(font);
    };

    setPt(m_labelName, 11, 6, scale);
    setPt(m_labelPct, 9, 5, scale);
    if (m_labelTrack) setPt(m_labelTrack, 9, 5, scale);
    if (m_labelTime) setPt(m_labelTime, 8, 4, scale);
    for (auto* btn : {m_btnPrev, m_btnPlayPause, m_btnNext}) setPt(btn, 12, 6, scale);
    for (auto* btn : {m_btnPosUp, m_btnPosDown, m_btnPosLeft, m_btnPosRight})
        setPt(btn, 12, 6, scale);
}

void OSDWindow::enterResizeStyleMode()
{
    ensureColorCache();

    const QString& text = m_cachedStyleText;
    const QString& bar = m_cachedStyleBar;
    const QString labelBase = QStringLiteral("color: #%1; background: transparent;").arg(text);

    setStyleSheet(
        QStringLiteral(
            "QLabel { color: #%1; background: transparent; }"
            "QProgressBar { background-color: #333333; border: none; border-radius: 3px; }"
            "QProgressBar::chunk { background-color: #%2; border-radius: 3px; }")
            .arg(text, bar));

    m_labelName->setStyleSheet(QStringLiteral("font-weight: bold; ") + labelBase);
    m_labelPct->setStyleSheet(labelBase);
    if (m_labelTrack) m_labelTrack->setStyleSheet(labelBase);
    if (m_labelTime) m_labelTime->setStyleSheet(labelBase);
    if (m_controlsRow)
    {
        m_controlsRow->setStyleSheet(
            QStringLiteral("QPushButton#ctrl_btn { background: transparent; border: none; "
                           "color: #%1; padding: 0; }"
                           "QPushButton#ctrl_btn:hover { color: #%2; }")
                .arg(text, bar));
    }
    for (auto* btn : {m_btnPosUp, m_btnPosDown, m_btnPosLeft, m_btnPosRight})
    {
        if (!btn) continue;
        btn->setStyleSheet(
            QStringLiteral("QPushButton#pos_btn { background: rgba(0,0,0,40); border: none; "
                           "color: #%1; padding: 0; }"
                           "QPushButton#pos_btn:hover { color: #%2; }")
                .arg(text, bar));
    }
}

// ─── paintEvent ───────────────────────────────────────────────────────────────

void OSDWindow::paintEvent(QPaintEvent* event)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor fillColor = m_panelBackground.isValid() ? m_panelBackground : m_bgColor;
    const qreal radius =
        m_panelRadius >= 0 ? static_cast<qreal>(m_panelRadius) : static_cast<qreal>(scaled(8));
    QRectF bg(m_panel ? m_panel->geometry() : rect());
    if (m_panelBorderWidth > 0 && m_panelBorderColor.isValid())
    {
        const qreal inset = static_cast<qreal>(m_panelBorderWidth) / 2.0;
        bg.adjust(inset, inset, -inset, -inset);
        painter.setPen(QPen(m_panelBorderColor, static_cast<qreal>(m_panelBorderWidth)));
    }
    else
    {
        painter.setPen(Qt::NoPen);
    }
    painter.setBrush(fillColor);
    painter.drawRoundedRect(bg, radius, radius);
    QWidget::paintEvent(event);
    if (m_dragOverlayActive && !m_dragOverlayFrameRequested && windowHandle())
    {
        // Wait for a frame opportunity after painting the enlarged surface.
        // Until then pointer coordinates may still belong to the old surface.
        m_dragOverlayFrameRequested = true;
        windowHandle()->requestUpdate();
    }
}

void OSDWindow::hideEvent(QHideEvent* event)
{
    m_mediaActionMode = false;
    if (m_moving) finishMove(false);
    updateLayoutKeysActive();
    QWidget::hideEvent(event);
}

void OSDWindow::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    layoutPositionButtons();
}

// ─── Hover — suspend hide timer ───────────────────────────────────────────────

void OSDWindow::enterEvent(QEnterEvent* /*event*/)
{
    if (m_hideTimer->isActive()) m_hideTimer->stop();
}

void OSDWindow::leaveEvent(QEvent* /*event*/)
{
    if (!isVisible()) return;
    if (m_resizing || m_moving) return;
    if (m_previewMode)
    {
        if (!m_previewHeld) m_hideTimer->start(m_previewTimeoutMs);
        return;
    }
    m_hideTimer->start(m_config->osd().timeoutMs);
}

void OSDWindow::mousePressEvent(QMouseEvent* event)
{
    if (handleResizeMouseEvent(this, event)) return;
    QWidget::mousePressEvent(event);
}

void OSDWindow::mouseMoveEvent(QMouseEvent* event)
{
    if (handleResizeMouseEvent(this, event)) return;
    QWidget::mouseMoveEvent(event);
}

void OSDWindow::mouseReleaseEvent(QMouseEvent* event)
{
    if (handleResizeMouseEvent(this, event)) return;
    QWidget::mouseReleaseEvent(event);
}

// ─── Size helpers ─────────────────────────────────────────────────────────────

void OSDWindow::rescale()
{
    auto [absX, absY] = absPos();
    rescaleAt(absX, absY);
}

void OSDWindow::rescaleAt(int absX, int absY, bool restartHideTimer)
{
    // reloadStyles() / applyPreviewScale() can fire while a resize drag is active.
    if (m_resizing)
    {
        rescaleDuringResize(absX, absY, qRound(OSD_W * activeScale()),
                            qRound(m_resizeBaseHeight * activeScale()));
        return;
    }

    // Re-apply all inner widget sizes that were baked in buildUi() with the
    // scale at construction time.  Must be called whenever osdScale changes.
    m_mainLayout->setContentsMargins(scaled(10), scaled(8), scaled(10), scaled(8));
    m_mainLayout->setSpacing(scaled(4));

    m_bar->setFixedHeight(scaled(10));

    if (m_progressOuterLayout)
    {
        m_progressOuterLayout->setContentsMargins(0, scaled(2), 0, 0);
        m_progressOuterLayout->setSpacing(scaled(6));
    }
    if (m_progressLayout)
    {
        m_progressLayout->setContentsMargins(0, 0, 0, 0);
        m_progressLayout->setSpacing(scaled(2));
    }
    if (m_albumArt)
    {
        m_albumArt->setFixedSize(scaled(36), scaled(36));
        refreshAlbumArtPixmap();
    }
    if (m_progressBar) m_progressBar->setFixedHeight(scaled(8));
    if (m_controlsLayout) m_controlsLayout->setSpacing(scaled(8));
    for (auto* btn : {m_btnPrev, m_btnPlayPause, m_btnNext})
        if (btn) btn->setFixedSize(scaled(24), scaled(20));
    for (auto* btn : {m_btnPosUp, m_btnPosDown, m_btnPosLeft, m_btnPosRight})
        if (btn) btn->setFixedSize(scaled(OSD_POS_BTN_W), scaled(OSD_POS_BTN_H));

    applySizeAt(absX, absY, restartHideTimer);
    layoutPositionButtons();
}

void OSDWindow::rescaleDuringResize(int absX, int absY, int newW, int newH)
{
    const std::uint64_t layoutKey =
        (static_cast<std::uint64_t>(static_cast<std::uint32_t>(newW)) << 32U) |
        static_cast<std::uint32_t>(newH);

    if (layoutKey != m_resizeCachedLayoutKey)
    {
        m_resizeCachedLayoutKey = layoutKey;
        m_mainLayout->setContentsMargins(scaled(10), scaled(8), scaled(10), scaled(8));
        m_mainLayout->setSpacing(scaled(4));
        m_bar->setFixedHeight(scaled(10));

        if (m_progressOuterLayout)
        {
            m_progressOuterLayout->setContentsMargins(0, scaled(2), 0, 0);
            m_progressOuterLayout->setSpacing(scaled(6));
        }
        if (m_progressLayout)
        {
            m_progressLayout->setContentsMargins(0, 0, 0, 0);
            m_progressLayout->setSpacing(scaled(2));
        }
        if (m_albumArt)
        {
            m_albumArt->setFixedSize(scaled(36), scaled(36));
            refreshAlbumArtPixmap();
        }
        if (m_progressBar) m_progressBar->setFixedHeight(scaled(8));
        if (m_controlsLayout) m_controlsLayout->setSpacing(scaled(8));
        for (auto* btn : {m_btnPrev, m_btnPlayPause, m_btnNext})
            if (btn) btn->setFixedSize(scaled(24), scaled(20));
    }

    const bool sizeChanged = size() != QSize(newW, newH);
    if (sizeChanged) setOsdSize(newW, newH);
    const bool posChanged = m_resizeLastAppliedPos != QPoint(absX, absY);
    if (posChanged || sizeChanged) positionWindowDuringResize(absX, absY, newW, newH);
    applyResizeFontsFast(activeScale());
    layoutPositionButtons();
}

void OSDWindow::applySize()
{
    auto [absX, absY] = absPos();
    applySizeAt(absX, absY);
}

void OSDWindow::applySizeAt(int absX, int absY, bool restartHideTimer)
{
    const QSize oldSize(osdWidth(), osdHeight());
    const int h = currentBaseHeight();
    setOsdSize(scaled(OSD_W), scaled(h));
    const bool sizeChanged = oldSize != QSize(osdWidth(), osdHeight());

#ifdef HAVE_LAYER_SHELL_QT
    if (m_layerShellActive && m_lsWindow && isVisible())
    {
        positionWindow(absX, absY);
        if (sizeChanged && restartHideTimer) restartHideTimerAfterResize();
        return;
    }
#endif
    if (isVisible())
    {
        auto [x, y] = clampedPos(absX, absY);
        m_currentAbsPos = QPoint(x, y);
        move(x, y);
        setGeometry(x, y, scaled(OSD_W), scaled(h));
        if (QWindow* wh = windowHandle()) wh->setPosition(x, y);
        if (sizeChanged && restartHideTimer) restartHideTimerAfterResize();
    }
}

// ─── Wayland layer-shell initialisation ───────────────────────────────────────

void OSDWindow::initLayerShell()
{
#ifdef HAVE_LAYER_SHELL_QT
    if (!g_nativeWayland) return;

    if (QGuiApplication::platformName() != QLatin1String("wayland"))
    {
        qDebug() << "[OSDWindow] initLayerShell: Qt platform is" << QGuiApplication::platformName()
                 << "— skipping layer-shell";
        return;
    }

    (void)winId();
    QWindow* win = windowHandle();
    if (!win)
    {
        qWarning() << "[OSDWindow] initLayerShell: no windowHandle() after winId()";
        return;
    }

    m_lsWindow = LayerShellQt::Window::get(win);
    if (!m_lsWindow)
    {
        qWarning() << "[OSDWindow] initLayerShell: LayerShellQt::Window::get() returned null";
        return;
    }

    m_lsWindow->setLayer(LayerShellQt::Window::LayerOverlay);
    m_lsWindow->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop |
                                                         LayerShellQt::Window::AnchorLeft));
    m_lsWindow->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
    m_lsWindow->setExclusiveZone(0);
    m_lsWindow->setActivateOnShow(false);
    m_lsWindow->setScope(QStringLiteral("keyboard-volume-app-osd"));

    m_layerShellActive = true;
    win->installEventFilter(this);
    qDebug() << "[OSDWindow] layer-shell initialised (native Wayland OSD)";
#endif
}

// ─── Position helpers ─────────────────────────────────────────────────────────

std::pair<int, int> OSDWindow::absPos() const
{
    const OsdConfig osd = m_config->osd();
    const QList<QScreen*> screens = QApplication::screens();
    if (screens.isEmpty()) return {osd.x, osd.y};
    int idx = osd.screen;
    if (idx < 0 || idx >= screens.size()) idx = 0;
    if (const auto anchored =
            computeAnchoredOsdPos(screens[idx]->availableGeometry(), QSize(osdWidth(), osdHeight()),
                                  osd.anchor, osd.marginX, osd.marginY))
    {
        return {anchored->x(), anchored->y()};
    }
    const QRect geo = screens[idx]->geometry();
    return {geo.x() + osd.x, geo.y() + osd.y};
}

int OSDWindow::osdWidth() const
{
    return m_panel ? m_panel->width() : width();
}

int OSDWindow::osdHeight() const
{
    return m_panel ? m_panel->height() : height();
}

void OSDWindow::setOsdSize(int w, int h)
{
    if (m_panel) m_panel->setFixedSize(w, h);
    if (!m_dragOverlayActive) setFixedSize(w, h);
}

// Clamp absX/absY so the OSD window (osdWidth × osdHeight) stays fully within
// the available geometry of the screen that contains the requested position.
std::pair<int, int> OSDWindow::clampedPosOnScreen(int absX, int absY, QScreen* screen) const
{
    if (!screen) return {absX, absY};

    const int w = osdWidth();
    const int h = osdHeight();
    const QRect avail = screen->availableGeometry();
    const int maxX = std::max(avail.left(), avail.right() - w + 1);
    const int maxY = std::max(avail.top(), avail.bottom() - h + 1);
    const int x = std::clamp(absX, avail.left(), maxX);
    const int y = std::clamp(absY, avail.top(), maxY);
    return {x, y};
}

std::pair<int, int> OSDWindow::clampedPos(int absX, int absY) const
{
    const int w = osdWidth();
    const int h = osdHeight();
    const QPoint center(absX + w / 2, absY + h / 2);
    QScreen* screen = QApplication::screenAt(center);
    if (!screen && !QApplication::screens().isEmpty()) screen = QApplication::screens().first();
    return clampedPosOnScreen(absX, absY, screen);
}

QPoint OSDWindow::layerShellAbsolutePos() const
{
#ifdef HAVE_LAYER_SHELL_QT
    if (m_layerShellActive && m_lsWindow && m_lsScreen)
    {
        const auto topLeft = LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop |
                                                           LayerShellQt::Window::AnchorLeft);
        if (m_lsWindow->anchors() == topLeft)
        {
            const QMargins margins = m_lsWindow->margins();
            const QRect geo = m_lsScreen->geometry();
            return geo.topLeft() + QPoint(margins.left(), margins.top());
        }
    }
#endif
    return m_currentAbsPos;
}

void OSDWindow::positionWindow(int absX, int absY, bool showWindow)
{
    // Content refreshes may request the saved idle position during a drag.
    // Keep the fullscreen surface and the live panel position intact.
    if (m_dragOverlayActive) return;

    auto [x, y] = clampedPos(absX, absY);
    m_currentAbsPos = QPoint(x, y);

#ifdef HAVE_LAYER_SHELL_QT
    if (m_layerShellActive && m_lsWindow)
    {
        QScreen* screen = QApplication::screenAt(QPoint(x, y));
        if (!screen && !QApplication::screens().isEmpty()) screen = QApplication::screens().first();

        if (screen && screen != m_lsScreen)
        {
            m_lsWindow->setScreen(screen);
            m_lsScreen = screen;
        }

        const OsdConfig osd = m_config->osd();
        const QString anchor = osd.anchor.trimmed().toLower();
        const bool useNativeAnchor = !m_previewMode && !m_resizing && !m_moving &&
                                     !anchor.isEmpty() && anchor != QLatin1String("custom");
        if (useNativeAnchor)
        {
            LayerShellQt::Window::Anchors anchors;
            int left = 0;
            int top = 0;
            int right = 0;
            int bottom = 0;
            if (anchor.startsWith(QLatin1String("top")))
            {
                anchors |= LayerShellQt::Window::AnchorTop;
                top = osd.marginY;
            }
            else if (anchor.startsWith(QLatin1String("bottom")))
            {
                anchors |= LayerShellQt::Window::AnchorBottom;
                bottom = osd.marginY;
            }
            if (anchor.endsWith(QLatin1String("left")))
            {
                anchors |= LayerShellQt::Window::AnchorLeft;
                left = osd.marginX;
            }
            else if (anchor.endsWith(QLatin1String("right")))
            {
                anchors |= LayerShellQt::Window::AnchorRight;
                right = osd.marginX;
            }
            m_lsWindow->setAnchors(anchors);
            m_lsWindow->setMargins(QMargins(left, top, right, bottom));
        }
        else
        {
            m_lsWindow->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop |
                                                                 LayerShellQt::Window::AnchorLeft));
            int relX = x;
            int relY = y;
            if (screen)
            {
                const QRect geo = screen->geometry();
                relX = x - geo.x();
                relY = y - geo.y();
            }
            m_lsWindow->setMargins(QMargins(relX, relY, 0, 0));
        }

        if (showWindow && !m_resizing)
        {
            show();
            raise();
        }
        return;
    }
#endif
    move(x, y);
    setGeometry(x, y, width(), height());
    if (showWindow && !m_resizing)
    {
        show();
        raise();
    }
    if (QWindow* wh = windowHandle()) wh->setPosition(x, y);
}

void OSDWindow::positionWindowDuringMove(int absX, int absY)
{
    m_currentAbsPos = QPoint(absX, absY);
    const int w = osdWidth();
    const int h = osdHeight();

#ifdef HAVE_LAYER_SHELL_QT
    if (m_layerShellActive && m_lsWindow)
    {
        QScreen* screen = m_moving && m_moveDragScreen ? m_moveDragScreen : nullptr;
        if (!screen)
        {
            const QPoint center(absX + w / 2, absY + h / 2);
            screen = QApplication::screenAt(center);
        }
        if (!screen && !QApplication::screens().isEmpty()) screen = QApplication::screens().first();

        if (m_dragOverlayActive && m_panel && screen)
        {
            const QRect geo = screen->geometry();
            m_panel->move(absX - geo.x(), absY - geo.y());
            update();
            return;
        }

        if (screen && screen != m_lsScreen)
        {
            m_lsWindow->setScreen(screen);
            m_lsScreen = screen;
        }

        int relX = absX;
        int relY = absY;
        if (screen)
        {
            const QRect geo = screen->geometry();
            relX = absX - geo.x();
            relY = absY - geo.y();
        }
        m_lsWindow->setMargins(QMargins(relX, relY, 0, 0));
        // Layer-shell margins are double-buffered. setMargins() alone does not
        // commit the surface. Repaint the whole translucent buffer at the
        // compositor's frame cadence, including its transparent corners;
        // tiny damage can leave stale content/trails during movement.
        update();
        return;
    }
#endif
    setGeometry(absX, absY, w, h);
    if (QWindow* wh = windowHandle()) wh->setPosition(absX, absY);
}

void OSDWindow::positionWindowDuringResize(int absX, int absY, int w, int h)
{
    m_resizeLastAppliedPos = QPoint(absX, absY);
    m_currentAbsPos = QPoint(absX, absY);

#ifdef HAVE_LAYER_SHELL_QT
    if (m_layerShellActive && m_lsWindow)
    {
        QScreen* screen = QApplication::screenAt(QPoint(absX, absY));
        if (!screen && !QApplication::screens().isEmpty()) screen = QApplication::screens().first();

        if (screen && screen != m_lsScreen)
        {
            m_lsWindow->setScreen(screen);
            m_lsScreen = screen;
        }

        if (QWindow* wh = windowHandle()) wh->resize(w, h);

        int relX = absX;
        int relY = absY;
        if (screen)
        {
            const QRect geo = screen->geometry();
            relX = absX - geo.x();
            relY = absY - geo.y();
        }
        m_lsWindow->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop |
                                                             LayerShellQt::Window::AnchorLeft));
        m_lsWindow->setMargins(QMargins(relX, relY, 0, 0));
        return;
    }
#endif
    setGeometry(absX, absY, w, h);
    if (QWindow* wh = windowHandle()) wh->setPosition(absX, absY);
}

// ─── Manual mouse resize ──────────────────────────────────────────────────────

void OSDWindow::installResizeEventFilters()
{
    for (QWidget* child : findChildren<QWidget*>())
    {
        child->setMouseTracking(true);
        child->installEventFilter(this);
    }
}

bool OSDWindow::handleResizeEvent(QObject* obj, QEvent* event)
{
    if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease ||
        event->type() == QEvent::MouseMove)
    {
        return handleResizeMouseEvent(obj, static_cast<QMouseEvent*>(event));
    }
    const bool cancelled =
        event->type() == QEvent::UngrabMouse || (event->type() == QEvent::Hide && obj == this);
    if (m_resizing && cancelled)
    {
        finishResize(false);
    }
    if (m_moving && cancelled)
    {
        finishMove(false);
    }
    return false;
}

bool OSDWindow::handleResizeMouseEvent(QObject* obj, QMouseEvent* event)
{
    if (!isVisible()) return false;

    if (handleMoveMouseEvent(obj, event)) return true;

    if (m_resizing)
    {
        if (event->type() == QEvent::MouseMove)
        {
            scheduleResizeUpdate(event->globalPosition().toPoint());
            return true;
        }
        if (event->type() == QEvent::MouseButtonRelease && event->button() == Qt::LeftButton)
        {
            updateResize(event->globalPosition().toPoint());
            finishResize(true);
            return true;
        }
        return true;
    }

    const unsigned int edges = resizeEdgesAt(resizeLocalPos(obj, event));
    if (event->type() == QEvent::MouseMove)
    {
        const bool openHand = m_positionDragEnabled && m_positionControlsEnabled &&
                              !m_previewMode && edges == EdgeNone &&
                              isMoveDragZone(resizeLocalPos(obj, event)) && !isMoveDragBlocked(obj);
        updateResizeCursor(obj, edges);
        if (openHand)
        {
            auto* widget = qobject_cast<QWidget*>(obj);
            if (widget) widget->setCursor(Qt::OpenHandCursor);
        }
        return false;
    }

    if (event->type() == QEvent::MouseButtonPress && event->button() == Qt::LeftButton &&
        edges != EdgeNone)
    {
        if (isMoveDragBlocked(obj)) return false;
        startResize(edges, event->globalPosition().toPoint());
        return true;
    }
    return false;
}

QPoint OSDWindow::resizeLocalPos(QObject* obj, QMouseEvent* event) const
{
    auto* widget = qobject_cast<QWidget*>(obj);
    if (!widget || widget == this) return event->position().toPoint();
    return widget->mapTo(const_cast<OSDWindow*>(this), event->position().toPoint());
}

unsigned int OSDWindow::resizeEdgesAt(const QPoint& pos) const
{
    if (pos.x() < 0 || pos.y() < 0 || pos.x() >= osdWidth() || pos.y() >= osdHeight())
        return EdgeNone;

    const int margin = resizeHitMargin();
    unsigned int edges = EdgeNone;
    if (pos.x() <= margin) edges |= EdgeLeft;
    if (pos.x() >= osdWidth() - margin) edges |= EdgeRight;
    if (pos.y() <= margin) edges |= EdgeTop;
    if (pos.y() >= osdHeight() - margin) edges |= EdgeBottom;
    return edges;
}

int OSDWindow::resizeHitMargin() const
{
    return std::clamp(scaled(8), 6, 18);
}

Qt::CursorShape OSDWindow::resizeCursorForEdges(unsigned int edges) const
{
    const bool left = (edges & EdgeLeft) != 0U;
    const bool right = (edges & EdgeRight) != 0U;
    const bool top = (edges & EdgeTop) != 0U;
    const bool bottom = (edges & EdgeBottom) != 0U;

    if ((left && top) || (right && bottom)) return Qt::SizeFDiagCursor;
    if ((right && top) || (left && bottom)) return Qt::SizeBDiagCursor;
    if (left || right) return Qt::SizeHorCursor;
    if (top || bottom) return Qt::SizeVerCursor;
    return Qt::ArrowCursor;
}

void OSDWindow::updateResizeCursor(QObject* obj, unsigned int edges)
{
    auto* widget = qobject_cast<QWidget*>(obj);
    if (!widget) return;
    if (edges != EdgeNone)
    {
        widget->setCursor(resizeCursorForEdges(edges));
        return;
    }
    if (widget == m_btnPrev || widget == m_btnPlayPause || widget == m_btnNext ||
        widget == m_btnPosUp || widget == m_btnPosDown || widget == m_btnPosLeft ||
        widget == m_btnPosRight)
        widget->setCursor(Qt::PointingHandCursor);
    else
        widget->unsetCursor();
}

void OSDWindow::startResize(unsigned int edges, const QPoint& globalPos)
{
    if (edges == EdgeNone) return;
    finishSeeking();
    m_resizeCachedLayoutKey = 0U;
    m_resizeLastAppliedPos = QPoint(-1, -1);
    m_resizing = true;
    m_resizeEdges = edges;
    m_resizeStartGlobal = globalPos;
    m_resizeStartGeometry = QRect(m_currentAbsPos, size());
    m_resizeCurrentAbsPos = m_resizeStartGeometry.topLeft();
    m_resizeStartScale = activeScale();
    m_resizeBaseHeight = currentBaseHeight();
    m_hideTimer->stop();
    enterResizeStyleMode();
    setCursor(resizeCursorForEdges(edges));
    grabMouse();
}

void OSDWindow::scheduleResizeUpdate(const QPoint& globalPos)
{
    if (!m_resizing) return;
    m_pendingResizeGlobalPos = globalPos;
    if (m_resizeUpdateTimer.isActive()) return;

    QScreen* screen = QApplication::screenAt(m_currentAbsPos + rect().center());
    const double rate = screen ? screen->refreshRate() : 60.0;
    const double refreshRate = std::isfinite(rate) && rate > 0.0 ? rate : 60.0;
    // Bound layout/platform requests to the display cadence, using the newest
    // event's global coordinates rather than replaying a backlog of mouse moves.
    m_resizeUpdateTimer.start(std::max(1, qRound(1000.0 / refreshRate)));
}

void OSDWindow::applyPendingResizeUpdate()
{
    m_resizeUpdateTimer.stop();
    if (m_resizing) updateResize(m_pendingResizeGlobalPos);
}

void OSDWindow::updateResize(const QPoint& globalPos)
{
    const double scale = scaleForResize(globalPos);
    const int newW = qRound(OSD_W * scale);
    const int newH = qRound(m_resizeBaseHeight * scale);
    const QPoint anchored = anchoredResizePos(newW, newH);
    const QPoint pos = clampedResizePos(anchored, newW, newH);
    if (scale == activeScale() && size() == QSize(newW, newH) && m_resizeLastAppliedPos == pos)
        return;
    m_previewScale = scale;
    m_resizeCurrentAbsPos = pos;
    rescaleDuringResize(pos.x(), pos.y(), newW, newH);
    // Let Qt coalesce dirty regions. Toggling updates recursively schedules a
    // full repaint of every child, including when geometry did not change.
    update();
}

void OSDWindow::finishResize(bool persist)
{
    if (!m_resizing) return;

    const double finalScale = std::clamp(activeScale(), 0.5, 3.0);
    const QPoint finalPos = m_resizeCurrentAbsPos;
    m_resizeUpdateTimer.stop();
    m_resizing = false;
    releaseMouse();
    m_resizeEdges = EdgeNone;
    m_resizeCachedLayoutKey = 0U;
    m_resizeLastAppliedPos = QPoint(-1, -1);
    unsetCursor();

    if (persist)
    {
        persistResize(finalScale, finalPos, /*keepAnchor=*/false);
        m_previewScale = -1.0;
        applyStyles();
        rescaleAt(finalPos.x(), finalPos.y());
        restartHideTimerAfterResize();
        return;
    }

    m_previewScale = -1.0;
    applyStyles();
    rescale();
}

double OSDWindow::scaleForResize(const QPoint& globalPos) const
{
    const QPoint delta = globalPos - m_resizeStartGlobal;
    const bool horiz = (m_resizeEdges & (static_cast<unsigned int>(EdgeLeft) | EdgeRight)) != 0U;
    const bool vert = (m_resizeEdges & (static_cast<unsigned int>(EdgeTop) | EdgeBottom)) != 0U;

    if (horiz && vert)
    {
        const int anchorX = (m_resizeEdges & EdgeLeft) != 0U ? m_resizeStartGeometry.right()
                                                             : m_resizeStartGeometry.left();
        const int anchorY = (m_resizeEdges & EdgeTop) != 0U ? m_resizeStartGeometry.bottom()
                                                            : m_resizeStartGeometry.top();
        const QPoint anchor(anchorX, anchorY);
        const double startDist =
            std::hypot(m_resizeStartGlobal.x() - anchor.x(), m_resizeStartGlobal.y() - anchor.y());
        const double currentDist =
            std::hypot(globalPos.x() - anchor.x(), globalPos.y() - anchor.y());
        if (startDist < 1.0) return std::clamp(m_resizeStartScale, 0.5, 3.0);

        // Empirically tuned: sqrt(2)≈1.41 felt too fast; 1.0 felt sluggish on diagonal drags.
        constexpr double kCornerGain = 1.18;
        const double ratio = currentDist / startDist;
        const double boosted = 1.0 + (ratio - 1.0) * kCornerGain;
        return std::clamp(m_resizeStartScale * boosted, 0.5, 3.0);
    }

    double scale = m_resizeStartScale;
    if ((m_resizeEdges & EdgeLeft) != 0U)
        scale = static_cast<double>(m_resizeStartGeometry.width() - delta.x()) / OSD_W;
    else if ((m_resizeEdges & EdgeRight) != 0U)
        scale = static_cast<double>(m_resizeStartGeometry.width() + delta.x()) / OSD_W;
    else if ((m_resizeEdges & EdgeTop) != 0U)
        scale =
            static_cast<double>(m_resizeStartGeometry.height() - delta.y()) / m_resizeBaseHeight;
    else if ((m_resizeEdges & EdgeBottom) != 0U)
        scale =
            static_cast<double>(m_resizeStartGeometry.height() + delta.y()) / m_resizeBaseHeight;

    return std::clamp(scale, 0.5, 3.0);
}

QPoint OSDWindow::anchoredResizePos(int newW, int newH) const
{
    const int startRight = m_resizeStartGeometry.x() + m_resizeStartGeometry.width();
    const int startBottom = m_resizeStartGeometry.y() + m_resizeStartGeometry.height();

    QPoint pos = m_resizeStartGeometry.topLeft();
    if ((m_resizeEdges & EdgeLeft) != 0U) pos.setX(startRight - newW);
    if ((m_resizeEdges & EdgeTop) != 0U) pos.setY(startBottom - newH);
    return pos;
}

QPoint OSDWindow::clampedResizePos(const QPoint& absPos, int newW, int newH) const
{
    QScreen* screen = QApplication::screenAt(absPos);
    if (!screen) screen = QApplication::screenAt(m_resizeStartGeometry.center());
    if (!screen && !QApplication::screens().isEmpty()) screen = QApplication::screens().first();
    if (!screen) return absPos;

    const QRect avail = screen->availableGeometry();
    const int maxX = std::max(avail.left(), avail.left() + avail.width() - newW);
    const int maxY = std::max(avail.top(), avail.top() + avail.height() - newH);
    return {std::clamp(absPos.x(), avail.left(), maxX), std::clamp(absPos.y(), avail.top(), maxY)};
}

void OSDWindow::persistResize(double scale, const QPoint& absPos, bool keepAnchor)
{
    OsdConfig osd = m_config->osd();
    const QList<QScreen*> screens = QApplication::screens();
    QScreen* screen = QApplication::screenAt(absPos);
    int screenIdx = osd.screen;
    if (screen)
    {
        const int idx = static_cast<int>(screens.indexOf(screen));
        if (idx >= 0) screenIdx = idx;
    }
    if (screenIdx < 0 || screenIdx >= screens.size()) screenIdx = 0;

    osd.screen = screenIdx;
    if (!keepAnchor) osd.anchor = QStringLiteral("custom");
    if (screenIdx >= 0 && screenIdx < screens.size())
    {
        const QRect geo = screens[screenIdx]->geometry();
        osd.x = absPos.x() - geo.x();
        osd.y = absPos.y() - geo.y();
    }
    else
    {
        osd.x = absPos.x();
        osd.y = absPos.y();
    }
    osd.osdScale = std::clamp(scale, 0.5, 3.0);
    m_config->setOsd(osd);
}

void OSDWindow::persistPosition(const QPoint& absPos)
{
    OsdConfig osd = m_config->osd();
    const QList<QScreen*> screens = QApplication::screens();
    QScreen* screen = QApplication::screenAt(absPos);
    int screenIdx = osd.screen;
    if (screen)
    {
        const int idx = static_cast<int>(screens.indexOf(screen));
        if (idx >= 0) screenIdx = idx;
    }
    if (screenIdx < 0 || screenIdx >= screens.size()) screenIdx = 0;

    osd.screen = screenIdx;
    osd.anchor = QStringLiteral("custom");
    if (screenIdx >= 0 && screenIdx < screens.size())
    {
        const QRect geo = screens[screenIdx]->geometry();
        osd.x = absPos.x() - geo.x();
        osd.y = absPos.y() - geo.y();
    }
    else
    {
        osd.x = absPos.x();
        osd.y = absPos.y();
    }
    m_config->setOsd(osd);
}

void OSDWindow::restartHideTimerAfterResize()
{
    if (!isVisible() || m_moving) return;
    if (m_previewMode)
    {
        if (!m_previewHeld) m_hideTimer->start(m_previewTimeoutMs);
        return;
    }
    m_hideTimer->start(m_config->osd().timeoutMs);
}

// ─── Progress row API ─────────────────────────────────────────────────────────

void OSDWindow::setProgressEnabled(bool on)
{
    m_progressEnabled = on;
    if (!on)
    {
        finishSeeking();
        m_progressVisible = false;
        m_progressRow->setVisible(false);
        if (m_controlsRow) m_controlsRow->setVisible(false);
        if (m_albumArt)
        {
            m_albumArtVisible = false;
            m_albumArt->setVisible(false);
        }
        if (m_mediaActionMode) return;
        refreshAlbumArtVisibility();
        refreshNameLabel();
        applySize();
    }
}

void OSDWindow::setProgressVisible(bool on)
{
    if (!m_progressEnabled) return;
    if (m_progressVisible == on) return;
    if (!on) finishSeeking();
    m_progressVisible = on;
    if (!on && m_albumArt)
    {
        m_albumArtVisible = false;
        m_albumArt->setVisible(false);
    }
    if (m_mediaActionMode) return;
    m_progressRow->setVisible(on);
    if (m_controlsRow) m_controlsRow->setVisible(on && m_mediaControlsEnabled);
    refreshAlbumArtVisibility();
    refreshNameLabel();
    applySize();
}

void OSDWindow::updateTrack(const QString& title, const QString& artist, qint64 lengthUs,
                            bool canSeek)
{
    updateTrack(title, artist, QString{}, lengthUs, canSeek);
}

void OSDWindow::updateTrack(const QString& title, const QString& artist, const QString& album,
                            qint64 lengthUs, bool canSeek)
{
    m_trackAlbum = album;
    const qint64 oldLengthUs = m_trackLengthUs;
    const qint64 oldPositionUs = m_lastPositionUs;
    const int oldProgressValue = m_progressBar ? m_progressBar->value() : -1;
    const QString oldTitle = m_trackTitle;
    const QString oldArtist = m_trackArtist;
    const bool oldCanSeek = m_canSeek;

    const bool identityChanged = m_trackTitle != title || m_trackArtist != artist;
    const bool transientMissingLength = !identityChanged && m_trackLengthUs > 0 && lengthUs <= 0;
    if (transientMissingLength)
    {
        lengthUs = m_trackLengthUs;
        canSeek = m_canSeek;
    }

    const bool trackChanged =
        identityChanged || m_trackLengthUs != lengthUs || m_canSeek != canSeek;
    if (m_seeking && trackChanged) finishSeeking();

    if (identityChanged) m_lastPositionUs = 0;

    m_trackTitle = title;
    m_trackArtist = artist;
    m_trackLengthUs = lengthUs;
    m_canSeek = canSeek;
    if (!m_canSeek || m_trackLengthUs <= 0) finishSeeking();

    refreshNameLabel();

    if (lengthUs <= 0)
    {
        // Live stream
        m_progressBar->setEnabled(false);
        m_progressBar->setValue(0);
        m_labelTime->setText(QStringLiteral("LIVE"));
    }
    else
    {
        m_progressBar->setEnabled(true);
        const qint64 posUs = identityChanged ? 0 : std::clamp(m_lastPositionUs, 0LL, lengthUs);
        m_lastPositionUs = posUs;
        const int val = static_cast<int>(std::clamp(posUs * 1000LL / lengthUs, 0LL, 1000LL));
        m_progressBar->setValue(val);
        m_labelTime->setText(
            QStringLiteral("%1 / %2").arg(formatTime(posUs), formatTime(lengthUs)));
    }

    if (progressDebugEnabled())
    {
        qDebug() << "[ProgressDebug][OSD] updateTrack oldTitle=" << oldTitle << "newTitle=" << title
                 << "oldArtist=" << oldArtist << "newArtist=" << artist << "oldLen=" << oldLengthUs
                 << "newLen=" << lengthUs << "oldPos=" << oldPositionUs
                 << "newPos=" << m_lastPositionUs << "oldCanSeek=" << oldCanSeek
                 << "newCanSeek=" << canSeek << "identityChanged=" << identityChanged
                 << "transientMissingLength=" << transientMissingLength
                 << "oldBar=" << oldProgressValue << "newBar=" << m_progressBar->value()
                 << "time=" << m_labelTime->text();
    }
}

void OSDWindow::updatePosition(qint64 positionUs)
{
    if (m_trackLengthUs <= 0 || m_seeking) return;

    const qint64 oldPositionUs = m_lastPositionUs;
    const int oldProgressValue = m_progressBar ? m_progressBar->value() : -1;
    m_lastPositionUs = std::clamp(positionUs, 0LL, m_trackLengthUs);
    const int val =
        static_cast<int>(std::clamp(m_lastPositionUs * 1000LL / m_trackLengthUs, 0LL, 1000LL));
    m_progressBar->setValue(val);
    m_labelTime->setText(
        QStringLiteral("%1 / %2").arg(formatTime(m_lastPositionUs), formatTime(m_trackLengthUs)));

    if (progressDebugEnabled() &&
        (m_lastPositionUs + 2000000LL < oldPositionUs || val + 20 < oldProgressValue))
    {
        qDebug() << "[ProgressDebug][OSD] positionBackwards oldPos=" << oldPositionUs
                 << "newPos=" << m_lastPositionUs << "oldBar=" << oldProgressValue
                 << "newBar=" << val << "title=" << m_trackTitle << "artist=" << m_trackArtist
                 << "len=" << m_trackLengthUs;
    }
}

// ─── Seek interaction (event filter on m_progressBar) ─────────────────────────

bool OSDWindow::eventFilter(QObject* obj, QEvent* event)
{
    if (obj == windowHandle())
    {
        if (event->type() == QEvent::UpdateRequest && m_dragOverlayActive &&
            m_dragOverlayFrameRequested && !m_dragOverlayReady)
        {
            // The first opportunity can belong to a frame requested before
            // the overlay was painted. Wait for the following opportunity.
            if (++m_dragOverlayFrameCount < 2)
                windowHandle()->requestUpdate();
            else
                m_dragOverlayReady = true;
        }
        // Let QWidgetWindow route pointer events to the actual child widget
        // first, preserving seek/media controls and resize hit-testing.
        return QWidget::eventFilter(obj, event);
    }
    if (handleResizeEvent(obj, event)) return true;
    if (obj != m_progressBar) return QWidget::eventFilter(obj, event);

    auto posFromMouseX = [this](int mouseX) -> qint64
    {
        const int w = m_progressBar->width();
        if (w <= 0) return 0;
        const double ratio = std::clamp(static_cast<double>(mouseX) / w, 0.0, 1.0);
        return static_cast<qint64>(ratio * static_cast<double>(m_trackLengthUs));
    };

    // Update the OSD display only — no D-Bus call. Used during press and drag
    // to show the seek preview without spamming SetPosition to the player.
    auto previewSeekPosition = [this, &posFromMouseX](int mouseX)
    {
        const qint64 posUs = posFromMouseX(mouseX);
        const int val = static_cast<int>(posUs * 1000LL / m_trackLengthUs);
        m_progressBar->setValue(val);
        m_labelTime->setText(
            QStringLiteral("%1 / %2").arg(formatTime(posUs), formatTime(m_trackLengthUs)));
    };

    if (m_seeking)
    {
        if (event->type() == QEvent::MouseButtonRelease)
        {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton)
            {
                // Commit the seek exactly once on release. Using the release
                // coordinate (not the press coordinate) so drag-to-seek always
                // commits at the position the user chose.
                if (m_canSeek && m_trackLengthUs > 0 && m_config->osd().progressInteractive)
                {
                    const qint64 posUs = posFromMouseX(me->position().toPoint().x());
                    previewSeekPosition(me->position().toPoint().x());
                    emit seekRequested(posUs);
                }
                finishSeeking();
                return true;
            }
        }
        else if (event->type() == QEvent::UngrabMouse || event->type() == QEvent::Hide)
        {
            finishSeeking();
        }
    }

    if (!m_canSeek || m_trackLengthUs <= 0 || !m_config->osd().progressInteractive)
        return QWidget::eventFilter(obj, event);

    if (event->type() == QEvent::MouseButtonPress)
    {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::LeftButton)
        {
            m_seeking = true;
            emit seekStarted();
            // Show visual preview immediately on press — no D-Bus call yet.
            previewSeekPosition(me->position().toPoint().x());
            return true;
        }
    }
    else if (event->type() == QEvent::MouseMove && m_seeking)
    {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->buttons() & Qt::LeftButton)
        {
            // Update preview during drag — still no D-Bus call until release.
            previewSeekPosition(me->position().toPoint().x());
            return true;
        }
        finishSeeking();
        return true;
    }
    return QWidget::eventFilter(obj, event);
}

void OSDWindow::refreshNameLabel()
{
    if (m_mediaActionMode) return;

    const OsdConfig osd = m_config->osd();
    const QString& mode = osd.progressLabelMode;

    LabelTokens tokens;
    tokens.app = m_currentAppName;
    tokens.player = m_playerName;
    tokens.title = m_trackTitle;
    tokens.artist = m_trackArtist;
    tokens.album = m_trackAlbum;

    // Default to the simple "app" template; presets below may override.
    QString topTpl = QStringLiteral("{app}");
    QString bottomTpl;

    if (!m_progressEnabled || !m_progressVisible || mode == QLatin1String("app"))
    {
        // already set above
    }
    else if (mode == QLatin1String("title_artist"))
    {
        topTpl = QStringLiteral("{title} \u2014 {artist}");
    }
    else if (mode == QLatin1String("artist_title"))
    {
        topTpl = QStringLiteral("{artist} \u2014 {title}");
    }
    else if (mode == QLatin1String("app_track"))
    {
        bottomTpl = QStringLiteral("{title} \u2014 {artist}");
    }
    else if (mode == QLatin1String("player_track") || mode == QLatin1String("player_track_art"))
    {
        topTpl = QStringLiteral("{player}");
        bottomTpl = QStringLiteral("{title} \u2014 {artist}");
    }
    else if (mode == QLatin1String("custom"))
    {
        topTpl = osd.customLabelTop;
        bottomTpl = osd.customLabelBottom;
    }
    // Unknown mode falls through with the default "{app}" template.

    const QString top = formatOsdLabelTemplate(topTpl, tokens);
    const QString bottom = formatOsdLabelTemplate(bottomTpl, tokens);

    m_labelName->setText(top);
    if (m_labelTrack)
    {
        m_labelTrack->setText(bottom);
        // Hide an empty bottom line so spacing collapses cleanly.
        m_labelTrack->setVisible(m_progressEnabled && m_progressVisible && !bottom.isEmpty());
    }
}

void OSDWindow::refreshAlbumArtVisibility()
{
    if (!m_albumArt) return;
    if (m_mediaActionMode) return;
    const OsdConfig osd = m_config->osd();
    const bool wantArt =
        m_progressEnabled && m_progressVisible &&
        (osd.progressLabelMode == QLatin1String("player_track_art") ||
         (osd.progressLabelMode == QLatin1String("custom") && osd.customLabelShowArt));
    if (m_albumArtVisible == wantArt) return;
    m_albumArtVisible = wantArt;
    m_albumArt->setVisible(wantArt);
}

int OSDWindow::scaled(int base) const
{
    return qRound(base * activeScale());
}

double OSDWindow::activeScale() const
{
    return m_previewScale > 0.0 ? m_previewScale : m_config->osd().osdScale;
}

int OSDWindow::currentBaseHeight() const
{
    int h = OSD_H_BASE;
    if (m_progressEnabled && m_progressVisible)
        h = (m_mediaControlsEnabled && m_controlsRow) ? OSD_H_CONTROLS : OSD_H_PROGRESS;
    return h;
}

bool OSDWindow::positionArrowsVisible() const
{
    return m_positionControlsEnabled && m_positionArrowsEnabled && !m_previewMode &&
           m_btnPosUp != nullptr;
}

void OSDWindow::layoutPositionButtons()
{
    if (!positionArrowsVisible()) return;

    const int btnW = scaled(OSD_POS_BTN_W);
    const int btnH = scaled(OSD_POS_BTN_H);
    const int inset = scaled(OSD_POS_INSET);

    // Corner placement: each arrow sits in the corner toward its snap direction.
    m_btnPosUp->setGeometry(inset, inset, btnW, btnH);
    m_btnPosRight->setGeometry(osdWidth() - inset - btnW, inset, btnW, btnH);
    m_btnPosLeft->setGeometry(inset, osdHeight() - inset - btnH, btnW, btnH);
    m_btnPosDown->setGeometry(osdWidth() - inset - btnW, osdHeight() - inset - btnH, btnW, btnH);

    for (auto* btn : {m_btnPosUp, m_btnPosDown, m_btnPosLeft, m_btnPosRight})
        if (btn) btn->raise();
}

void OSDWindow::updatePositionButtonsVisibility()
{
    const bool show = positionArrowsVisible();
    for (auto* btn : {m_btnPosUp, m_btnPosDown, m_btnPosLeft, m_btnPosRight})
        if (btn) btn->setVisible(show);
    if (show) layoutPositionButtons();
}

void OSDWindow::applyPreviewScale(double scale)
{
    m_previewScale = std::clamp(scale, 0.5, 3.0);
    applyStyles();
    rescale();
}

void OSDWindow::finishSeeking()
{
    if (!m_seeking) return;
    m_seeking = false;
    emit seekFinished();
}

void OSDWindow::updatePlaybackStatus(const QString& status)
{
    m_playbackStatus = status;
    if (m_btnPlayPause)
    {
        m_btnPlayPause->setText(status == QLatin1String("Playing") ? QStringLiteral("\u23F8")
                                                                   : QStringLiteral("\u23F5"));
    }
}

void OSDWindow::setMediaControlsEnabled(bool on)
{
    m_mediaControlsEnabled = on;
    if (m_mediaActionMode) return;
    if (m_controlsRow) m_controlsRow->setVisible(on && m_progressVisible);
    applySize();
}

void OSDWindow::setPlayerName(const QString& playerName)
{
    if (m_playerName == playerName) return;
    m_playerName = playerName;
    refreshNameLabel();
}

void OSDWindow::setAlbumArt(const QPixmap& pixmap)
{
    if (!m_albumArt) return;
    m_albumArtSource = pixmap;
    refreshAlbumArtPixmap();
}

void OSDWindow::refreshAlbumArtPixmap()
{
    if (!m_albumArt) return;
    if (m_albumArtSource.isNull() || m_albumArt->size().isEmpty())
    {
        m_albumArt->clear();
        return;
    }

    // QLabel::setScaledContents(true) stretches non-square artwork. Keep the
    // source pixmap so a later OSD scale always starts from the original image.
    const QPixmap fitted =
        m_albumArtSource.scaled(m_albumArt->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
    m_albumArt->setPixmap(fitted);
}

// static
QString OSDWindow::formatTime(qint64 us)
{
    if (us < 0) us = 0;
    const qint64 totalSec = us / 1000000LL;
    const qint64 min = totalSec / 60;
    const qint64 sec = totalSec % 60;
    return QStringLiteral("%1:%2").arg(min).arg(sec, 2, 10, QLatin1Char('0'));
}

// ─── Position controls ────────────────────────────────────────────────────────

void OSDWindow::setPositionControlsEnabled(bool on)
{
    const OsdConfig osd = m_config->osd();
    m_positionControlsEnabled = on;
    m_positionArrowsEnabled = osd.positionArrowsEnabled;
    m_positionDragEnabled = osd.positionDragEnabled;
    updatePositionButtonsVisibility();
    if (!on && m_moving) finishMove(false);
}

void OSDWindow::updateLayoutKeysActive()
{
    const OsdConfig osd = m_config->osd();
    const bool active =
        isVisible() && !m_previewMode && osd.positionControlsEnabled && osd.positionKeyboardEnabled;
    if (active == m_layoutKeysActiveEmitted) return;
    m_layoutKeysActiveEmitted = active;
    emit layoutKeysActiveChanged(active);
}

void OSDWindow::snapToScreenEdge(ScreenEdge edge)
{
    if (!m_positionControlsEnabled || m_previewMode) return;

#ifdef HAVE_LAYER_SHELL_QT
    const QPoint absPos =
        (m_layerShellActive && m_lsWindow) ? layerShellAbsolutePos() : m_currentAbsPos;
#else
    const QPoint absPos = m_currentAbsPos;
#endif
    QScreen* screen = QApplication::screenAt(absPos);
    if (!screen && !QApplication::screens().isEmpty()) screen = QApplication::screens().first();
    if (!screen) return;

    const QRect avail = screen->availableGeometry();
    int absX = absPos.x();
    int absY = absPos.y();
    const int w = osdWidth();
    const int h = osdHeight();

    switch (edge)
    {
    case ScreenTop:
        absY = avail.top();
        break;
    case ScreenBottom:
        absY = avail.top() + std::max(0, avail.height() - h);
        break;
    case ScreenLeft:
        absX = avail.left();
        break;
    case ScreenRight:
        absX = avail.left() + std::max(0, avail.width() - w);
        break;
    }

    auto [x, y] = clampedPos(absX, absY);
    persistPosition(QPoint(x, y));
    positionWindow(x, y);
    restartHideTimerAfterResize();
}

void OSDWindow::snapUp()
{
    snapToScreenEdge(ScreenTop);
}
void OSDWindow::snapDown()
{
    snapToScreenEdge(ScreenBottom);
}
void OSDWindow::snapLeft()
{
    snapToScreenEdge(ScreenLeft);
}
void OSDWindow::snapRight()
{
    snapToScreenEdge(ScreenRight);
}

void OSDWindow::stepScale(double delta)
{
    if (!m_positionControlsEnabled || m_previewMode) return;

    const double current = activeScale();
    const double next = std::clamp(current + delta, 0.5, 3.0);
    if (qFuzzyCompare(next, current)) return;

    const QPoint center = m_currentAbsPos + QPoint(osdWidth() / 2, osdHeight() / 2);
    m_previewScale = -1.0;

    const int newW = qRound(OSD_W * next);
    const int newH = qRound(currentBaseHeight() * next);
    const QPoint newTopLeft(center.x() - newW / 2, center.y() - newH / 2);
    const QPoint pos = clampedResizePos(newTopLeft, newW, newH);

    persistResize(next, pos, /*keepAnchor=*/true);
    applyStyles();
    rescaleAt(pos.x(), pos.y());
    restartHideTimerAfterResize();
}

void OSDWindow::stepScaleUp()
{
    stepScale(0.1);
}
void OSDWindow::stepScaleDown()
{
    stepScale(-0.1);
}

bool OSDWindow::isMoveDragBlocked(QObject* obj) const
{
    if (!obj) return true;
    if (obj == m_progressBar && m_config->osd().progressInteractive && m_canSeek &&
        m_trackLengthUs > 0)
        return true;
    if (obj == m_btnPrev || obj == m_btnPlayPause || obj == m_btnNext) return true;
    if (obj == m_btnPosUp || obj == m_btnPosDown || obj == m_btnPosLeft || obj == m_btnPosRight)
        return true;
    return false;
}

bool OSDWindow::isMoveDragZone(const QPoint& localPos) const
{
    if (!m_positionControlsEnabled || !m_positionDragEnabled || m_previewMode) return false;
    if (localPos.x() < 0 || localPos.y() < 0 || localPos.x() >= osdWidth() ||
        localPos.y() >= osdHeight())
        return false;
    if (resizeEdgesAt(localPos) != EdgeNone) return false;

    if (positionArrowsVisible())
    {
        const int inset = scaled(OSD_POS_INSET);
        const int btnW = scaled(OSD_POS_BTN_W);
        const int btnH = scaled(OSD_POS_BTN_H);
        const int pad = scaled(2);
        const QRect topLeft(inset - pad, inset - pad, btnW + 2 * pad, btnH + 2 * pad);
        const QRect topRight(osdWidth() - inset - btnW - pad, inset - pad, btnW + 2 * pad,
                             btnH + 2 * pad);
        const QRect bottomLeft(inset - pad, osdHeight() - inset - btnH - pad, btnW + 2 * pad,
                               btnH + 2 * pad);
        const QRect bottomRight(osdWidth() - inset - btnW - pad, osdHeight() - inset - btnH - pad,
                                btnW + 2 * pad, btnH + 2 * pad);
        if (topLeft.contains(localPos) || topRight.contains(localPos) ||
            bottomLeft.contains(localPos) || bottomRight.contains(localPos))
            return false;
    }
    return true;
}

bool OSDWindow::handleMoveMouseEvent(QObject* obj, QMouseEvent* event)
{
    if (!m_positionControlsEnabled || !m_positionDragEnabled || m_previewMode) return false;

    if (m_moving)
    {
        if (event->type() == QEvent::MouseMove)
        {
            scheduleMoveUpdate(event->globalPosition().toPoint(), resizeLocalPos(obj, event));
            return true;
        }
        if (event->type() == QEvent::MouseButtonRelease && event->button() == Qt::LeftButton)
        {
            // Wayland button events can retain surface-local coordinates from
            // before the overlay was committed. Motion events carry the last
            // actual pointer position; do not reinterpret a stale release.
            if (!m_dragOverlayActive)
                updateMove(event->globalPosition().toPoint(), resizeLocalPos(obj, event));
            finishMove(true);
            return true;
        }
        return true;
    }

    if (event->type() == QEvent::MouseButtonPress && event->button() == Qt::LeftButton)
    {
        const QPoint local = resizeLocalPos(obj, event);
        if (resizeEdgesAt(local) != EdgeNone) return false;
        if (!isMoveDragZone(local) || isMoveDragBlocked(obj)) return false;
        startMove(event->globalPosition().toPoint(), local);
        return true;
    }
    return false;
}

QPoint OSDWindow::absorbMoveCatchup(QPoint rawDelta, QPoint& uncommitted)
{
    auto absorbAxis = [](int raw, int& unc) -> int
    {
        if (raw == 0 || unc == 0) return raw;
        // Same direction as uncommitted motion: real pointer movement.
        if ((raw > 0) == (unc > 0)) return raw;
        // Opposing motion: absorb as compositor catch-up under the cursor.
        if (qAbs(raw) >= qAbs(unc))
        {
            const int leftover = raw + unc;
            unc = 0;
            return leftover;
        }
        unc += raw;
        return 0;
    };

    const int dx = absorbAxis(rawDelta.x(), uncommitted.rx());
    const int dy = absorbAxis(rawDelta.y(), uncommitted.ry());
    return {dx, dy};
}

void OSDWindow::enterDragOverlay()
{
#ifdef HAVE_LAYER_SHELL_QT
    if (!m_layerShellActive || !m_lsWindow || !m_panel || !m_moveDragScreen) return;
    if (m_dragOverlayActive) return;

    const QRect geo = m_moveDragScreen->geometry();
    m_dragOverlayActive = true;
    m_dragOverlayReady = false;
    m_dragOverlayFrameRequested = false;
    m_dragOverlayFrameCount = 0;
    LayerShellQt::Window::Anchors anchors = LayerShellQt::Window::AnchorTop;
    anchors |= LayerShellQt::Window::AnchorBottom;
    anchors |= LayerShellQt::Window::AnchorLeft;
    anchors |= LayerShellQt::Window::AnchorRight;
    m_lsWindow->setAnchors(anchors);
    m_lsWindow->setMargins(QMargins(0, 0, 0, 0));
    setFixedSize(geo.size());
    m_panel->move(m_currentAbsPos - geo.topLeft());
    // Fullscreen locals equal panel offset + grab; reset so the first move
    // event does not invent a huge surface-relative jump.
    m_moveLastLocal = m_panel->pos() + m_moveGrabLocal;
    grabMouse();
    update();
#endif
}

void OSDWindow::leaveDragOverlay()
{
#ifdef HAVE_LAYER_SHELL_QT
    if (!m_dragOverlayActive || !m_lsWindow || !m_panel) return;

    const QPoint abs = m_currentAbsPos;
    m_dragOverlayActive = false;
    m_dragOverlayReady = false;
    m_dragOverlayFrameRequested = false;
    m_dragOverlayFrameCount = 0;
    m_lsWindow->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop |
                                                         LayerShellQt::Window::AnchorLeft));
    m_panel->move(0, 0);
    setFixedSize(m_panel->size());
    positionWindow(abs.x(), abs.y(), false);
#endif
}

void OSDWindow::startMove(const QPoint& globalPos, const QPoint& localPos)
{
    finishSeeking();
    m_moving = true;
    m_moveLastAppliedPos = QPoint(-1, -1);
    m_moveUncommitted = QPoint(0, 0);
    m_moveGrabLocal = localPos;
    m_hideTimer->stop();
    setCursor(Qt::ClosedHandCursor);
    grabMouse();

    m_moveStartGlobal = globalPos;
#ifdef HAVE_LAYER_SHELL_QT
    m_moveStartAbsPos =
        (m_layerShellActive && m_lsWindow) ? layerShellAbsolutePos() : m_currentAbsPos;
#else
    m_moveStartAbsPos = m_currentAbsPos;
#endif
    m_currentAbsPos = m_moveStartAbsPos;
    m_moveLastLocal = localPos;

    m_moveDragScreen =
        QApplication::screenAt(m_moveStartAbsPos + QPoint(osdWidth() / 2, osdHeight() / 2));
#ifdef HAVE_LAYER_SHELL_QT
    if (!m_moveDragScreen && m_lsScreen) m_moveDragScreen = m_lsScreen;
    if (m_layerShellActive && m_lsWindow) enterDragOverlay();
#endif
}

void OSDWindow::updateMove(const QPoint& eventGlobalPos, const QPoint& localPos)
{
    QPoint target;
#ifdef HAVE_LAYER_SHELL_QT
    if (m_dragOverlayActive && m_panel && m_moveDragScreen)
    {
        if (!m_dragOverlayReady) return;
        // Fullscreen stable surface: pointer locals are screen-relative, so the
        // grab point stays under the cursor without margin catch-up fights.
        const QRect geo = m_moveDragScreen->geometry();
        target = geo.topLeft() + (localPos - m_moveGrabLocal);
        m_moveLastLocal = localPos;
    }
    else if (m_layerShellActive && m_lsWindow)
    {
        // Fallback path if overlay could not be entered.
        const QPoint rawDelta = localPos - m_moveLastLocal;
        m_moveLastLocal = localPos;
        const QPoint correctedDelta = absorbMoveCatchup(rawDelta, m_moveUncommitted);
        if (correctedDelta.isNull()) return;
        target = m_currentAbsPos + correctedDelta;
    }
    else
#endif
    {
#ifndef HAVE_LAYER_SHELL_QT
        Q_UNUSED(localPos);
#endif
        target = m_moveStartAbsPos + (eventGlobalPos - m_moveStartGlobal);
    }

    auto [x, y] = m_moveDragScreen ? clampedPosOnScreen(target.x(), target.y(), m_moveDragScreen)
                                   : clampedPos(target.x(), target.y());
    if (m_moveLastAppliedPos == QPoint(x, y)) return;

#ifdef HAVE_LAYER_SHELL_QT
    if (m_layerShellActive && m_lsWindow && !m_dragOverlayActive)
        m_moveUncommitted += QPoint(x, y) - m_currentAbsPos;
#endif
    m_moveLastAppliedPos = QPoint(x, y);
    m_currentAbsPos = QPoint(x, y);
    positionWindowDuringMove(x, y);
}

void OSDWindow::scheduleMoveUpdate(const QPoint& globalPos, const QPoint& localPos)
{
    updateMove(globalPos, localPos);
}

void OSDWindow::finishMove(bool persist)
{
    if (!m_moving) return;

    m_moving = false;
    if (!persist && m_dragOverlayActive) m_currentAbsPos = m_moveStartAbsPos;
    leaveDragOverlay();
    releaseMouse();
    m_moveDragScreen = nullptr;
    m_moveLastAppliedPos = QPoint(-1, -1);
    m_moveUncommitted = QPoint(0, 0);
    unsetCursor();
    if (persist) persistPosition(m_currentAbsPos);
    restartHideTimerAfterResize();
}

// ─── Public API ───────────────────────────────────────────────────────────────

void OSDWindow::showVolume(const QString& appName, double volume, bool muted)
{
    m_mediaActionMode = false;
    m_previewMode = false;
    m_previewHeld = false;
    m_bar->show();
    m_labelPct->show();
    if (m_progressEnabled && m_progressVisible && m_progressRow) m_progressRow->show();
    if (m_controlsRow) m_controlsRow->setVisible(m_progressVisible && m_mediaControlsEnabled);
    m_currentAppName = appName;
    OsdConfig osd = m_config->osd();
    int pct = qRound(volume * 100);

    refreshAlbumArtVisibility();
    refreshNameLabel();
    m_bar->setValue(pct);
    m_labelPct->setText(muted ? QStringLiteral("%1%  \U0001F507").arg(pct)
                              : QStringLiteral("%1%").arg(pct));

    applySize();
    auto [absX, absY] = absPos();
    positionWindow(absX, absY);
    if (!m_moving) m_hideTimer->start(osd.timeoutMs);
    updateLayoutKeysActive();
    updatePositionButtonsVisibility();
}

void OSDWindow::showMediaAction(const QString& actionLabel)
{
    m_mediaActionMode = true;
    m_previewMode = false;
    m_previewHeld = false;
    m_bar->hide();
    m_labelPct->hide();
    if (m_progressRow) m_progressRow->hide();
    m_labelName->setText(actionLabel);

    setOsdSize(scaled(OSD_W), scaled(OSD_H_BASE));
    auto [absX, absY] = absPos();
    positionWindow(absX, absY);
    OsdConfig osd = m_config->osd();
    if (!m_moving) m_hideTimer->start(osd.timeoutMs);
    updateLayoutKeysActive();
    updatePositionButtonsVisibility();
}

void OSDWindow::showPreview(int screenIdx, int x, int y, int timeoutMs)
{
    if (m_moving) finishMove(false);
    m_mediaActionMode = false;
    m_previewMode = true;
    m_previewHeld = false;
    m_previewTimeoutMs = timeoutMs;
    m_hideTimer->stop();
    m_bar->show();
    m_labelPct->show();
    if (m_progressEnabled && m_progressVisible && m_progressRow) m_progressRow->show();
    if (m_controlsRow) m_controlsRow->setVisible(m_progressVisible && m_mediaControlsEnabled);
    refreshAlbumArtVisibility();

    m_labelName->setText(::tr(QStringLiteral("osd.preview")));
    m_bar->setValue(60);
    m_labelPct->setText(QStringLiteral("60%"));

    applySize();
    QList<QScreen*> screens = QApplication::screens();
    if (screens.isEmpty()) return;
    if (screenIdx >= screens.size()) screenIdx = 0;
    QRect geo = screens[screenIdx]->geometry();
    positionWindow(geo.x() + x, geo.y() + y);
    m_hideTimer->start(timeoutMs);
    updateLayoutKeysActive();
    updatePositionButtonsVisibility();
}

void OSDWindow::hidePreview()
{
    if (m_previewMode)
    {
        m_previewMode = false;
        m_previewHeld = false;
        hide();
    }
}

void OSDWindow::showPreviewHeld(int screenIdx, int x, int y)
{
    showPreview(screenIdx, x, y);
    m_previewHeld = true;
    m_hideTimer->stop();
}

void OSDWindow::releasePreview(int timeoutMs)
{
    m_previewHeld = false;
    m_previewTimeoutMs = timeoutMs;
    if (isVisible() && m_previewMode) m_hideTimer->start(m_previewTimeoutMs);
}

void OSDWindow::applyPreviewColors(const QString& colorBg, const QString& colorText,
                                   const QString& colorBar, int opacity)
{
    applyColorStyles(colorBg, colorText, colorBar, opacity);
}

void OSDWindow::reloadStyles()
{
    m_previewScale = -1.0; // clear any live preview override before applying saved config
    applyStyles();         // font sizes scale via scaled() internally
    rescale();             // re-apply inner widget sizes (bar heights, button sizes, margins)
    const OsdConfig osd = m_config->osd();
    m_mediaControlsEnabled = osd.mediaControlsEnabled;
    setMediaControlsEnabled(m_mediaControlsEnabled);
    setProgressEnabled(osd.progressEnabled);
    setPositionControlsEnabled(osd.positionControlsEnabled);
    refreshAlbumArtVisibility();
    refreshNameLabel();
    if (!osd.progressInteractive) finishSeeking();
    auto [absX, absY] = absPos();
#ifdef HAVE_LAYER_SHELL_QT
    if (m_layerShellActive && m_lsWindow)
    {
        if (isVisible()) positionWindow(absX, absY);
        update();
        return;
    }
#endif
    auto [x, y] = clampedPos(absX, absY);
    m_currentAbsPos = QPoint(x, y);
    move(x, y);
    setGeometry(x, y, width(), height());
    if (isVisible())
    {
        if (QWindow* wh = windowHandle()) wh->setPosition(x, y);
    }
    update();
}
