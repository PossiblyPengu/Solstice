#include "mainwindow.h"

#include "battery.h"
#include "covers.h"
#include "hotkeys.h"
#include "overlay.h"
#include "steam.h"
#include "streamlog.h"
#include "theme.h"
#include "version.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDate>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPair>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScopeGuard>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QStackedWidget>
#include <QStyle>
#include <QSystemTrayIcon>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <algorithm>
#include <functional>

namespace {

class FlowLayout : public QLayout {
public:
  explicit FlowLayout(QWidget *parent = nullptr, int margin = 0, int hSpacing = -1, int vSpacing = -1)
    : QLayout(parent), hSpace_(hSpacing), vSpace_(vSpacing) { setContentsMargins(margin, margin, margin, margin); }
  ~FlowLayout() override { while (QLayoutItem *item = takeAt(0)) delete item; }
  void addItem(QLayoutItem *item) override { items_.append(item); }
  int horizontalSpacing() const { return hSpace_ >= 0 ? hSpace_ : smartSpacing(QStyle::PM_LayoutHorizontalSpacing); }
  int verticalSpacing() const { return vSpace_ >= 0 ? vSpace_ : smartSpacing(QStyle::PM_LayoutVerticalSpacing); }
  Qt::Orientations expandingDirections() const override { return {}; }
  bool hasHeightForWidth() const override { return true; }
  int heightForWidth(int width) const override { return doLayout(QRect(0, 0, width, 0), true); }
  int count() const override { return items_.size(); }
  QLayoutItem *itemAt(int index) const override { return items_.value(index); }
  QSize minimumSize() const override {
    QSize size;
    for (const QLayoutItem *item : items_) size = size.expandedTo(item->minimumSize());
    return size;
  }
  void setGeometry(const QRect &rect) override { QLayout::setGeometry(rect); doLayout(rect, false); }
  QSize sizeHint() const override { return minimumSize(); }
  QLayoutItem *takeAt(int index) override {
    return index >= 0 && index < items_.size() ? items_.takeAt(index) : nullptr;
  }
private:
  int doLayout(const QRect &rect, bool testOnly) const {
    int left, top, right, bottom;
    getContentsMargins(&left, &top, &right, &bottom);
    const QRect effective = rect.adjusted(left, top, -right, -bottom);
    int x = effective.x();
    int y = effective.y();
    int lineHeight = 0;
    for (QLayoutItem *item : items_) {
      const QSize hint = item->sizeHint();
      int nextX = x + hint.width() + horizontalSpacing();
      if (nextX - horizontalSpacing() > effective.right() && lineHeight > 0) {
        x = effective.x();
        y = y + lineHeight + verticalSpacing();
        nextX = x + hint.width() + horizontalSpacing();
        lineHeight = 0;
      }
      if (!testOnly) item->setGeometry(QRect(QPoint(x, y), hint));
      x = nextX;
      lineHeight = qMax(lineHeight, hint.height());
    }
    return y + lineHeight - rect.y() + bottom;
  }
  int smartSpacing(QStyle::PixelMetric metric) const {
    if (QLayout *layout = qobject_cast<QLayout *>(this->parent())) return layout->spacing();
    if (QWidget *widget = parentWidget()) return widget->style()->pixelMetric(metric, nullptr, widget);
    return 6;
  }
  QList<QLayoutItem *> items_;
  int hSpace_, vSpace_;
};

class BackdropPage : public QWidget {
public:
  explicit BackdropPage(QWidget *parent = nullptr) : QWidget(parent) { setObjectName(QStringLiteral("page")); }
  QPixmap backdrop;
protected:
  void paintEvent(QPaintEvent *) override {
    QPainter painter(this);
    if (!backdrop.isNull()) painter.drawPixmap(rect(), backdrop);
  }
};

// A surface card with even padding; the caller adds rows to the returned layout.
QFrame *makeCard(QWidget *parent, QVBoxLayout **into = nullptr, int hPad = 22, int vPad = 16, int spacing = 0) {
  auto *card = new QFrame(parent);
  card->setObjectName(QStringLiteral("card"));
  auto *layout = new QVBoxLayout(card);
  layout->setContentsMargins(hPad, vPad, hPad, vPad);
  layout->setSpacing(spacing);
  if (into) *into = layout;
  return card;
}

struct WelcomePanel {
  QFrame *card = nullptr;
  QVBoxLayout *text = nullptr;
};

// The welcome screen shared by the empty library and host setup: a sky panel
// beside a heading and a lead, with the caller's own rows and actions below.
WelcomePanel makeWelcome(QWidget *parent, const QString &skyState, const QString &title, const QString &lead) {
  auto *card = new QFrame(parent);
  card->setObjectName(QStringLiteral("welcomeCard"));
  card->setMinimumHeight(360);
  auto *row = new QHBoxLayout(card);
  row->setContentsMargins(34, 30, 34, 30);
  row->setSpacing(40);
  auto *sky = new Theme::Sky(card);
  sky->setFixedSize(300, 300);
  sky->setRadius(24);
  sky->setHorizon(0.68);
  sky->setSunScale(0.32);
  sky->setState(skyState);
  row->addWidget(sky, 0, Qt::AlignVCenter);
  auto *text = new QVBoxLayout();
  text->setSpacing(14);
  auto *heading = Theme::label(title, QStringLiteral("welcome"), card);
  heading->setWordWrap(true);
  text->addWidget(heading);
  auto *leadLabel = Theme::label(lead, QStringLiteral("lead"), card);
  leadLabel->setWordWrap(true);
  text->addWidget(leadLabel);
  row->addLayout(text, 1);
  return {card, text};
}

QString paneIconName(const QString &id) {
  if (id == QLatin1String("quality")) return QStringLiteral("sliders");
  if (id == QLatin1String("controls")) return QStringLiteral("gamepad");
  if (id == QLatin1String("stream")) return QStringLiteral("play");
  if (id == QLatin1String("look")) return QStringLiteral("sun");
  if (id == QLatin1String("backup")) return QStringLiteral("archive");
  if (id == QLatin1String("updates")) return QStringLiteral("download");
  if (id == QLatin1String("diagnostics")) return QStringLiteral("pulse");
  return QStringLiteral("pcs");
}

Theme::Pastel pastelForPane(const QString &id) {
  if (id == QLatin1String("quality")) return Theme::pastelAt(5); // lavender
  if (id == QLatin1String("controls")) return Theme::pastelAt(3); // mint
  if (id == QLatin1String("stream")) return Theme::pastelAt(4); // sky
  if (id == QLatin1String("look")) return Theme::pastelAt(7); // rose
  if (id == QLatin1String("backup")) return Theme::pastelAt(1); // butter
  if (id == QLatin1String("updates")) return Theme::pastelAt(6); // pink
  if (id == QLatin1String("diagnostics")) return Theme::pastelAt(0); // peach
  return Theme::pastelAt(2); // sage
}

QString presetLabel(const QString &mode) {
  if (mode == QLatin1String("handheld")) return QStringLiteral("Handheld");
  if (mode == QLatin1String("docked")) return QStringLiteral("Docked");
  if (mode == QLatin1String("custom")) return QStringLiteral("Custom");
  return QStringLiteral("Automatic");
}

QString clockTime(qint64 ms) {
  return QDateTime::fromMSecsSinceEpoch(ms).toString(QStringLiteral("HH:mm:ss"));
}

QString displayResolution(const QString &raw) {
  const QStringList parts = raw.split(QLatin1Char('x'));
  if (parts.size() == 2) return parts.at(0) + QStringLiteral(" \u00d7 ") + parts.at(1);
  return raw;
}

QString systemKeysLabel(const QString &key) {
  if (key == QLatin1String("always")) return QStringLiteral("Always");
  if (key == QLatin1String("never")) return QStringLiteral("Never");
  return QStringLiteral("In fullscreen");
}

QString systemKeysValue(const QString &label) {
  if (label == QLatin1String("Always")) return QStringLiteral("always");
  if (label == QLatin1String("Never")) return QStringLiteral("never");
  return QStringLiteral("fullscreen");
}

QString gamepadLabel(const QString &key) {
  if (key == QLatin1String("x360")) return QStringLiteral("Xbox 360");
  if (key == QLatin1String("xone")) return QStringLiteral("Xbox One");
  if (key == QLatin1String("xseries")) return QStringLiteral("Xbox Series");
  if (key == QLatin1String("ds4")) return QStringLiteral("DualShock 4");
  if (key == QLatin1String("ds5")) return QStringLiteral("DualSense");
  if (key == QLatin1String("switch")) return QStringLiteral("Switch Pro");
  if (key == QLatin1String("generic")) return QStringLiteral("Generic");
  return QStringLiteral("Automatic");
}

QString encoderLabel(const QString &raw) {
  const QString key = raw.trimmed().toLower();
  if (key == QLatin1String("nvenc")) return QStringLiteral("NVENC");
  if (key == QLatin1String("quicksync")) return QStringLiteral("Quick Sync");
  if (key == QLatin1String("amdvce") || key == QLatin1String("amf")) return QStringLiteral("AMF");
  if (key == QLatin1String("vaapi")) return QStringLiteral("VA-API");
  if (key == QLatin1String("vulkan")) return QStringLiteral("Vulkan Video");
  if (key == QLatin1String("mediafoundation")) return QStringLiteral("Media Foundation");
  if (key == QLatin1String("videotoolbox")) return QStringLiteral("VideoToolbox");
  if (key == QLatin1String("software")) return QStringLiteral("Software");
  return raw.trimmed();
}

bool versionNewer(const QString &candidate, const QString &current) {
  const QStringList a = candidate.trimmed().split(QLatin1Char('.'));
  const QStringList b = current.trimmed().split(QLatin1Char('.'));
  for (int i = 0; i < qMax(a.size(), b.size()); ++i) {
    const int av = i < a.size() ? a.at(i).toInt() : 0;
    const int bv = i < b.size() ? b.at(i).toInt() : 0;
    if (av != bv) return av > bv;
  }
  return false;
}

QList<QWidget *> focusableIn(QWidget *root) {
  QList<QWidget *> result;
  if (!root) return result;
  for (QWidget *widget : root->findChildren<QWidget *>()) {
    if (!widget->isVisible() || !widget->isEnabled()) continue;
    if (widget->focusPolicy() == Qt::NoFocus) continue;
    if (qobject_cast<QScrollBar *>(widget)) continue;
    // A part of the screen that scrolls is not something to land on.
    if (qobject_cast<QAbstractScrollArea *>(widget)) continue;
    result.append(widget);
  }
  return result;
}

QWidget *focusFirst(QWidget *root) {
  const QList<QWidget *> widgets = focusableIn(root);
  if (widgets.isEmpty()) return nullptr;
  QWidget *chosen = widgets.first();
  for (QWidget *widget : widgets) {
    if (widget->property("first").toBool()) { chosen = widget; break; }
  }
  chosen->setFocus(Qt::OtherFocusReason);
  return chosen;
}

bool isTyping(QWidget *widget) {
  return qobject_cast<QLineEdit *>(widget) || qobject_cast<QTextEdit *>(widget);
}

QScrollArea *scrollerOf(QWidget *widget) {
  for (QWidget *parent = widget ? widget->parentWidget() : nullptr; parent; parent = parent->parentWidget()) {
    if (auto *area = qobject_cast<QScrollArea *>(parent)) {
      if (area->isVisible()) return area;
    }
  }
  return nullptr;
}

QRect globalArea(QWidget *widget) {
  return QRect(widget->mapToGlobal(QPoint(0, 0)), widget->size());
}

// Whether the widget can be seen in the part of the screen that scrolls.
bool inSight(QWidget *widget) {
  QScrollArea *area = scrollerOf(widget);
  if (!area) return true;
  QWidget *viewport = area->viewport();
  const QRect around(viewport->mapToGlobal(QPoint(0, 0)), viewport->size());
  const QRect box = globalArea(widget);
  return box.bottom() > around.top() && box.top() < around.bottom();
}

// The nearest thing in a direction: how far away it is that way, and a good
// deal more for being off to the side. Sideways moves stay in their row.
QWidget *nearestIn(QWidget *from, int key, const QList<QWidget *> &candidates) {
  const bool sideways = key == Qt::Key_Left || key == Qt::Key_Right;
  const QRect a = globalArea(from);
  QWidget *best = nullptr;
  double bestScore = 0;
  for (QWidget *widget : candidates) {
    if (widget == from) continue;
    const QRect b = globalArea(widget);
    double along;
    if (key == Qt::Key_Left) along = a.left() - b.right();
    else if (key == Qt::Key_Right) along = b.left() - a.right();
    else if (key == Qt::Key_Up) along = a.top() - b.bottom();
    else along = b.top() - a.bottom();
    const double across = sideways
      ? qMax(0, qMax(b.top() - a.bottom(), a.top() - b.bottom()))
      : qMax(0, qMax(b.left() - a.right(), a.left() - b.right()));
    if (along < -4 || (sideways && across > 0)) continue;
    const double middle = sideways
      ? qAbs((a.top() + a.bottom()) - (b.top() + b.bottom())) / 2.0
      : qAbs((a.left() + a.right()) - (b.left() + b.right())) / 2.0;
    const double score = along + across * 3 + middle * 0.2;
    if (!best || score < bestScore) {
      best = widget;
      bestScore = score;
    }
  }
  return best;
}

} // namespace

// ---- the window ----------------------------------------------------------------------------

MainWindow::MainWindow(Config *config, Engine *engine, HostManager *host, GlobalHotkeys *hotkeys, QWidget *parent)
  : QMainWindow(parent), config_(config), engine_(engine), host_(host), hotkeys_(hotkeys) {
  setWindowTitle(QStringLiteral("Solstice"));
  setWindowIcon(QIcon(QStringLiteral(":/solstice/resources/solstice.png")));
  resize(1280, 800);
  setMinimumSize(960, 600);
  // Arrow keys in the sheets, and the mouse taking the controller's hints away.
  qApp->installEventFilter(this);

  auto *root = new QWidget(this);
  root->setObjectName(QStringLiteral("root"));
  auto *rootLayout = new QVBoxLayout(root);
  rootLayout->setContentsMargins(0, 0, 0, 0);
  rootLayout->setSpacing(0);
  rootLayout->addWidget(buildTopBar());
  stack_ = new QStackedWidget(root);
  stack_->addWidget(buildLibraryPage());
  stack_->addWidget(buildDetailPage());
  stack_->addWidget(buildPcsPage());
  stack_->addWidget(buildSettingsPage());
  stack_->addWidget(buildHostPage());
  rootLayout->addWidget(stack_, 1);
  padBar_ = new QWidget(root);
  padBar_->setObjectName(QStringLiteral("padBar"));
  padBar_->setAttribute(Qt::WA_StyledBackground, true);
  padBarLayout_ = new QHBoxLayout(padBar_);
  padBarLayout_->setContentsMargins(16, 8, 16, 8);
  padBarLayout_->setSpacing(16);
  padBar_->hide();
  setCentralWidget(root);

  toast_ = new QLabel(root);
  toast_->setObjectName(QStringLiteral("toast"));
  toast_->setAlignment(Qt::AlignCenter);
  toast_->setAttribute(Qt::WA_TransparentForMouseEvents, true);
  toast_->hide();
  toastTimer_ = new QTimer(this);
  toastTimer_->setSingleShot(true);
  connect(toastTimer_, &QTimer::timeout, this, [this]() { if (toast_) toast_->hide(); });

  overlay_ = new OverlayWindow();
  statsCard_ = new StatsCard();
  noticeCard_ = new NoticeCard();
  noticeTimer_ = new QTimer(this);
  noticeTimer_->setSingleShot(true);
  connect(noticeTimer_, &QTimer::timeout, this, [this]() { if (noticeCard_) noticeCard_->hide(); });
  connect(overlay_, &OverlayWindow::stopRequested, this, [this]() { stopStream(true); });
  connect(overlay_, &OverlayWindow::quitRequested, this, [this]() { quitGame(true); });
  connect(overlay_, &OverlayWindow::presetRequested, this, [this](const QString &mode) { switchSessionPreset(mode); });
  connect(overlay_, &OverlayWindow::statsRequested, this, [this]() { toggleStats(); });
  connect(overlay_, &OverlayWindow::pasteRequested, this, [this]() { pasteClipboard(); });

  batteryMonitor_ = new BatteryMonitor(this);
  connect(batteryMonitor_, &BatteryMonitor::changed, this, [this](bool present, int percent, bool charging) {
    if (topBattery_) topBattery_->setBattery(present, percent, charging);
    if (overlay_) overlay_->setBattery(present, percent, charging);
  });
  batteryMonitor_->start();

  sessionTimer_ = new QTimer(this);
  sessionTimer_->setInterval(1000);
  connect(sessionTimer_, &QTimer::timeout, this, &MainWindow::tickSession);
  dockTimer_ = new QTimer(this);
  dockTimer_->setInterval(2000);
  lastDocked_ = isDocked();
  connect(dockTimer_, &QTimer::timeout, this, [this]() {
    const bool docked = isDocked();
    if (docked == lastDocked_) return;
    lastDocked_ = docked;
    if (!engine_->streaming()) return;
    const Host *host = config_->selectedHost();
    if (!host) return;
    if (config_->gamePresets.value(host->id).contains(engine_->currentApp())) return;
    if (host->presetMode == QLatin1String("handheld") || host->presetMode == QLatin1String("docked")) {
      switchSessionPreset(docked ? QStringLiteral("docked") : QStringLiteral("handheld"));
    }
  });
  dockTimer_->start();

  connect(engine_, &Engine::engineChanged, this, [this]() {
    refreshTopBar();
    if (stack_ && stack_->currentIndex() == settingsIndex_ && settingsPane_ == QLatin1String("diagnostics")) {
      rebuildSettingsPane();
    } else {
      refreshSettings();
    }
  });
  connect(engine_, &Engine::appsListed, this, [this](const QString &address, bool ok, const QStringList &apps, const QString &message) {
    Host *host = nullptr;
    for (Host &candidate : config_->hosts) if (candidate.address == address) host = &candidate;
    if (!host) return;
    if (ok) {
      config_->games[host->id] = apps;
      config_->save();
      notify(QStringLiteral("Found %1 games on %2.").arg(apps.size()).arg(host->name));
      engine_->listArt(host->address, host->id);
    } else {
      logError(QStringLiteral("Engine"), message);
      notify(message, true);
    }
    rebuildLibrary();
    refreshDiagnostics();
  });
  connect(engine_, &Engine::artListed, this, [this](const QString &, const QString &hostId, const QHash<QString, QString> &art, const QHash<QString, int> &ids) {
    if (config_->hostById(hostId)) {
      config_->art[hostId] = art;
      config_->gameIds[hostId] = ids;
      config_->save();
      rebuildLibrary();
      if (!detailGame_.isEmpty()) rebuildDetail();
    }
  });
  connect(engine_, &Engine::pairingStarted, this, [this](const QString &address, const QString &pin) {
    if (pairSheet_) {
      pairSheet_->close();
      pairSheet_->deleteLater();
      pairSheet_ = nullptr;
    }
    QString hostName = address;
    for (const Host &host : config_->hosts) if (host.address == address) hostName = host.name;
    auto *sheet = new Theme::Sheet(this);
    sheet->setSheetTitle(QStringLiteral("Pair with %1").arg(hostName));
    auto *lead = Theme::label(QStringLiteral("On the PC, open Solstice and type this PIN into the request that appears."), QStringLiteral("muted"), sheet);
    lead->setWordWrap(true);
    sheet->content()->addWidget(lead);
    auto *pinLabel = Theme::label(pin, QStringLiteral("pin"), sheet);
    pinLabel->setAlignment(Qt::AlignCenter);
    sheet->content()->addWidget(pinLabel);
    auto *hint = Theme::label(QStringLiteral("Waiting for the PC. The PIN works for a few minutes."), QStringLiteral("muted"), sheet);
    hint->setWordWrap(true);
    sheet->content()->addWidget(hint);
    auto *cancel = Theme::button(QStringLiteral("Cancel"), QString(), sheet);
    connect(cancel, &QPushButton::clicked, this, [this]() { engine_->cancelPairing(); });
    // Closing it with B or Escape gives up on the pairing too.
    connect(sheet, &QDialog::rejected, this, [this]() { engine_->cancelPairing(); });
    sheet->actions()->addWidget(cancel);
    pairSheet_ = sheet;
    sheet->open();
  });
  connect(engine_, &Engine::pairingFinished, this, [this](bool ok, const QString &message) {
    if (pairSheet_) {
      pairSheet_->close();
      pairSheet_->deleteLater();
      pairSheet_ = nullptr;
    }
    if (ok) {
      notify(message);
      Host *host = config_->hostById(pairingHostId_);
      if (!host) host = config_->selectedHost();
      if (host) engine_->listApps(host->address);
    } else if (message != QLatin1String("Pairing cancelled.")) {
      logError(QStringLiteral("Pairing"), message);
      auto *sheet = new Theme::Sheet(this);
      sheet->setAttribute(Qt::WA_DeleteOnClose);
      sheet->setSheetTitle(QStringLiteral("Pairing did not finish"));
      auto *text = Theme::label(message.isEmpty() ? QStringLiteral("The PC did not accept the PIN.") : message, QStringLiteral("muted"), sheet);
      text->setWordWrap(true);
      sheet->content()->addWidget(text);
      auto *close = Theme::button(QStringLiteral("Close"), QString(), sheet);
      connect(close, &QPushButton::clicked, sheet, &QDialog::reject);
      auto *retry = Theme::button(QStringLiteral("Try again"), QStringLiteral("primary"), sheet);
      const QString hostId = pairingHostId_;
      connect(retry, &QPushButton::clicked, sheet, [this, sheet, hostId]() {
        sheet->accept();
        if (config_->hostById(hostId)) pairHost(hostId);
      });
      sheet->actions()->addWidget(close);
      sheet->actions()->addWidget(retry);
      sheet->open();
    }
    refreshDiagnostics();
  });
  connect(engine_, &Engine::sessionChanged, this, [this]() {
    if (engine_->streaming()) {
      refreshOverlaySession();
      if (engine_->onScreen() && isVisible() && !closing_) hide();
      if (engine_->onScreen() && !failedApp_.isEmpty() && reconnectAttempt_ > 0) {
        reconnectAttempt_ = 0;
        failedApp_.clear();
        failedReason_.clear();
      }
      if (stack_->currentIndex() == detailIndex_) rebuildDetail();
      if (stack_->currentIndex() == libraryIndex_) rebuildLibrary();
    } else if (!isVisible() && !closing_) {
      // A preset switch stops the engine for a moment before starting it
      // again; only bring the window back when the stream is really over.
      QTimer::singleShot(120, this, [this]() {
        if (!engine_->streaming() && !isVisible() && !closing_) {
          showNormal();
          raise();
          activateWindow();
        }
      });
    }
  });
  connect(engine_, &Engine::statsChanged, this, [this](const StatsInfo &stats) {
    statsCard_->setStats(stats);
    if (!engine_->streaming() || reconnectAttempt_ > 0) return;
    static const auto clock = [] { QElapsedTimer timer; timer.start(); return timer; }();
    if (streamWatch_.feed(clock.elapsed(), stats.hasLoss, stats.loss, stats.hasRtt, stats.ms)) {
      showStreamNotice(QStringLiteral("The connection is struggling. Use a wired or 5 GHz connection, or switch to the Handheld preset."));
    }
  });
  connect(engine_, &Engine::pasteFinished, this, [this](const QString &result, bool truncated, int limit) {
    if (result == QLatin1String("sent")) {
      if (truncated) {
        showStreamNotice(QStringLiteral("The clipboard text was long, so only the first %1 characters were pasted.")
          .arg(limit > 0 ? limit : 2000));
      } else {
        showStreamNotice(QStringLiteral("Clipboard pasted to the PC."));
      }
    } else if (result == QLatin1String("empty")) {
      showStreamNotice(QStringLiteral("No text on the clipboard."));
    } else {
      showStreamNotice(QStringLiteral("The clipboard could not be pasted."));
    }
  });
  connect(engine_, &Engine::streamEnded, this, [this](bool failed, const QString &message) {
    sessionTimer_->stop();
    noticeTimer_->stop();
    overlay_->hide();
    statsCard_->hide();
    noticeCard_->hide();
    showingOverlay_ = false;
    const QString app = engine_->currentApp();
    const bool quitByUser = quitRequested_;
    quitRequested_ = false;
    reconnectAttempt_ = 0;
    streamWatch_.reset();
    if (failed && !message.isEmpty()) {
      logError(QStringLiteral("Stream"), message);
      failedHostId_ = config_->hostId;
      failedApp_ = app;
      failedReason_ = message;
      notify(message, true);
    } else {
      failedHostId_.clear();
      failedApp_.clear();
      failedReason_.clear();
      if (!quitByUser && !app.isEmpty()) {
        openApp_ = app;
        openHostId_ = config_->hostId;
      } else if (quitByUser && openApp_ == app) {
        openApp_.clear();
        openHostId_.clear();
      }
    }
    if (isHidden() && !closing_) showNormal();
    raise();
    activateWindow();
    rebuildAll();
  });
  connect(engine_, &Engine::reconnecting, this, [this](int attempt) {
    reconnectAttempt_ = attempt;
    streamWatch_.reset();
    failedHostId_ = config_->hostId;
    failedApp_ = engine_->currentApp();
    failedReason_ = QStringLiteral("Reconnecting… (%1 of 2)").arg(attempt);
    if (!overlay_->isVisible()) toggleOverlay();
    overlay_->setReconnect(attempt);
    if (stack_->currentIndex() == libraryIndex_) rebuildLibrary();
    if (stack_->currentIndex() == detailIndex_) rebuildDetail();
  });
  connect(engine_, &Engine::wakeFinished, this, [this](bool ok, const QString &message) {
    if (ok) {
      if (!wakingHostId_.isEmpty()) {
        answers_[wakingHostId_] = 1;
        answersAt_[wakingHostId_] = QDateTime::currentMSecsSinceEpoch();
      }
      refreshTopBar();
      rebuildLibrary();
      rebuildPcs();
      const QString app = pendingWakeApp_;
      pendingWakeApp_.clear();
      if (ok && !app.isEmpty()) {
        const QString hostId = wakingHostId_;
        if (config_->hostById(hostId)) startStreamNow(hostId, app);
      } else {
        notify(message);
      }
    } else {
      logError(QStringLiteral("Wake"), message);
      notify(message, true);
      pendingWakeApp_.clear();
    }
    wakingHostId_.clear();
  });
  connect(engine_, &Engine::discovered, this, [this](const QString &address, const QString &name, const QString &uid, const QString &mac) {
    for (const FoundHost &found : discovered_) {
      if (found.address == address || (!uid.isEmpty() && found.uid == uid)) return;
    }
    discovered_.push_back({address, name, uid, mac});
    if (stack_->currentIndex() == pcsIndex_) rebuildPcs();
    if (stack_->currentIndex() == libraryIndex_) rebuildLibrary();
  });
  connect(engine_, &Engine::discoveryFinished, this, [this]() {
    discoveryRunning_ = false;
    discoveryDone_ = true;
    if (discovered_.isEmpty()) {
      notify(QStringLiteral("No streaming PC answered on this network."));
    } else {
      int unknown = 0;
      for (const FoundHost &found : discovered_) {
        const bool saved = std::any_of(config_->hosts.begin(), config_->hosts.end(), [&](const Host &entry) {
          return entry.address == found.address || (!found.uid.isEmpty() && entry.uid == found.uid);
        });
        if (!saved) unknown += 1;
      }
      notify(unknown > 0 ? QStringLiteral("Found %1 PC%2 on your network.").arg(unknown).arg(unknown == 1 ? QString() : QStringLiteral("s"))
                         : QStringLiteral("Every PC on this network is already added."));
    }
    if (stack_->currentIndex() == pcsIndex_) rebuildPcs();
    if (stack_->currentIndex() == libraryIndex_) rebuildLibrary();
  });
  connect(engine_, &Engine::errorReported, this, [this](const QString &source, const QString &message) {
    logError(source, message);
    notify(message, true);
  });

  connect(host_, &HostManager::gamesScanned, this, [this]() { showScannedGames(); });
  connect(host_, &HostManager::changed, this, [this]() {
    if (stack_->currentIndex() == hostIndex_) {
      QWidget *focus = QApplication::focusWidget();
      if (!focus || (!qobject_cast<QLineEdit *>(focus) && !qobject_cast<QComboBox *>(focus)
                     && !qobject_cast<QAbstractButton *>(focus))) {
        rebuildHost();
      }
    }
  });
  connect(host_, &HostManager::operationFinished, this, [this](bool ok, const QString &message) {
    if (!ok && !message.isEmpty()) {
      logError(QStringLiteral("Host"), message);
      notify(message, true);
    } else if (ok && !message.isEmpty()) {
      notify(message);
    }
    refreshDiagnostics();
    if (stack_->currentIndex() == hostIndex_) rebuildHost();
  });
  connect(host_, &HostManager::installFinished, this, [this](bool ok, const QString &message) {
    if (!ok) {
      logError(QStringLiteral("Host setup"), message);
      notify(message, true);
    } else {
      notify(message);
    }
    refreshDiagnostics();
    if (stack_->currentIndex() == hostIndex_) rebuildHost();
  });
  hostTimer_ = new QTimer(this);
  hostTimer_->setInterval(4000);
  connect(hostTimer_, &QTimer::timeout, this, [this]() {
    if (!host_->supported() || stack_->currentIndex() != hostIndex_) return;
    host_->autoApproveTrusted();
    QWidget *focus = QApplication::focusWidget();
    if (focus && (qobject_cast<QLineEdit *>(focus) || qobject_cast<QComboBox *>(focus)
                  || qobject_cast<QAbstractButton *>(focus))) return;
    rebuildHost();
  });
  hostTimer_->start();
  liveTimer_ = new QTimer(this);
  liveTimer_->setInterval(1000);
  connect(liveTimer_, &QTimer::timeout, this, [this]() { refreshLiveSession(); });
  liveTimer_->start();
  if (host_->supported()) setupTray();

  network_ = new QNetworkAccessManager(this);
  rebuildAll();
  if (host_->supported() && config_->role != QLatin1String("client")) {
    showHost();
  } else {
    showLibrary();
    QTimer::singleShot(350, this, [this]() {
      if (!config_->selectedHost()) discoverHosts();
    });
  }
  QTimer::singleShot(1500, this, [this]() { checkForUpdates(true); });
}

MainWindow::~MainWindow() {
  delete overlay_;
  delete statsCard_;
  delete noticeCard_;
}

QWidget *MainWindow::buildTopBar() {
  auto *bar = new QWidget(this);
  bar->setObjectName(QStringLiteral("topBar"));
  bar->setAttribute(Qt::WA_StyledBackground, true);
  bar->setFixedHeight(84);
  auto *layout = new QHBoxLayout(bar);
  layout->setContentsMargins(40, 0, 40, 0);
  layout->setSpacing(6);
  auto *brand = Theme::label(QStringLiteral("Solstice<span style=\"color:%1\">.</span>").arg(Theme::Accent.name()),
                             QStringLiteral("brand"), bar);
  brand->setTextFormat(Qt::RichText);
  brandLabel_ = brand;
  layout->addWidget(brand);
  layout->addSpacing(22);
  auto addTab = [&](const QString &text, const QString &iconName, int pastelIndex) {
    auto *tab = Theme::button(text, QStringLiteral("tab"), bar);
    tab->setIcon(Theme::badgeIcon(iconName, Theme::pastelAt(pastelIndex), 28));
    tab->setIconSize(QSize(28, 28));
    layout->addWidget(tab);
    return tab;
  };
  tabGames_ = addTab(QStringLiteral("Games"), QStringLiteral("gamepad"), 2);
  tabPcs_ = addTab(QStringLiteral("PCs"), QStringLiteral("pcs"), 4);
  tabSettings_ = addTab(QStringLiteral("Settings"), QStringLiteral("settings"), 5);
  connect(tabGames_, &QPushButton::clicked, this, &MainWindow::showLibrary);
  connect(tabPcs_, &QPushButton::clicked, this, &MainWindow::showPcs);
  connect(tabSettings_, &QPushButton::clicked, this, [this]() { showSettings(); });
  if (host_->supported()) {
    tabHost_ = addTab(QStringLiteral("This PC"), QStringLiteral("host"), 0);
    connect(tabHost_, &QPushButton::clicked, this, &MainWindow::showHost);
  }
  layout->addStretch();
  topBattery_ = new BatteryIndicator(bar);
  layout->addWidget(topBattery_);
  layout->addSpacing(8);
  pcChip_ = new QPushButton(bar);
  pcChip_->setObjectName(QStringLiteral("chip"));
  pcChip_->setCursor(Qt::PointingHandCursor);
  pcChip_->setFocusPolicy(Qt::StrongFocus);
  auto *chipLayout = new QHBoxLayout(pcChip_);
  chipLayout->setContentsMargins(11, 6, 13, 6);
  chipLayout->setSpacing(8);
  chipMark_ = new Theme::SunMark(pcChip_);
  chipName_ = Theme::label(QString(), QString(), pcChip_);
  QFont chipFont = chipName_->font();
  chipFont.setWeight(QFont::DemiBold);
  chipName_->setFont(chipFont);
  chipLayout->addWidget(chipMark_);
  chipLayout->addWidget(chipName_);
  connect(pcChip_, &QPushButton::clicked, this, &MainWindow::showPcMenu);
  layout->addWidget(pcChip_);
  updateChip_ = Theme::button(QStringLiteral("Update"), QStringLiteral("primary"), bar);
  updateChip_->setCursor(Qt::PointingHandCursor);
  updateChip_->setFocusPolicy(Qt::StrongFocus);
  updateChip_->setToolTip(QStringLiteral("Open Settings to download the new version"));
  updateChip_->hide();
  connect(updateChip_, &QPushButton::clicked, this, [this]() { showSettings(QStringLiteral("updates")); });
  layout->addWidget(updateChip_);
  if (!host_->supported()) {
    auto *quit = Theme::button(QStringLiteral("Quit"), QStringLiteral("plain"), bar);
    connect(quit, &QPushButton::clicked, this, [this]() {
      closing_ = true;
      if (overlay_) overlay_->hide();
      if (statsCard_) statsCard_->hide();
      if (noticeCard_) noticeCard_->hide();
      qApp->quit();
    });
    layout->addWidget(quit);
  }
  return bar;
}

QWidget *MainWindow::buildLibraryPage() {
  auto *page = new QWidget(this);
  page->setObjectName(QStringLiteral("page"));
  auto *layout = new QVBoxLayout(page);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  searchRow_ = new QWidget(page);
  searchRow_->setObjectName(QStringLiteral("transparent"));
  auto *searchLayout = new QHBoxLayout(searchRow_);
  searchLayout->setContentsMargins(40, 8, 40, 8);
  searchLayout->setSpacing(12);
  auto *title = Theme::label(QStringLiteral("Games"), QStringLiteral("pageTitle"), searchRow_);
  searchLayout->addWidget(title, 0, Qt::AlignVCenter);
  searchLayout->addStretch();
  search_ = new QLineEdit(searchRow_);
  search_->setPlaceholderText(QStringLiteral("Search games"));
  search_->setMinimumWidth(260);
  search_->setMaximumWidth(320);
  connect(search_, &QLineEdit::textChanged, this, [this]() {
    if (clearSearch_) clearSearch_->setEnabled(!search_->text().trimmed().isEmpty());
    rebuildLibrary();
  });
  clearSearch_ = Theme::button(QStringLiteral("Clear"), QStringLiteral("small"), searchRow_);
  clearSearch_->setEnabled(false);
  connect(clearSearch_, &QPushButton::clicked, this, [this]() {
    if (search_) {
      search_->clear();
      search_->setFocus();
    }
  });
  searchLayout->addWidget(search_, 0, Qt::AlignVCenter);
  searchLayout->addWidget(clearSearch_, 0, Qt::AlignVCenter);
  layout->addWidget(searchRow_);
  libraryScroll_ = new QScrollArea(page);
  libraryScroll_->setWidgetResizable(true);
  libraryScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  libraryContent_ = new QWidget(libraryScroll_);
  libraryContent_->setObjectName(QStringLiteral("transparent"));
  libraryLayout_ = new QVBoxLayout(libraryContent_);
  libraryLayout_->setContentsMargins(40, 4, 40, 28);
  libraryLayout_->setSpacing(12);
  libraryScroll_->setWidget(libraryContent_);
  layout->addWidget(libraryScroll_, 1);
  return page;
}

QWidget *MainWindow::buildDetailPage() {
  detailPage_ = new BackdropPage(this);
  detailLayout_ = new QVBoxLayout(detailPage_);
  detailLayout_->setContentsMargins(0, 0, 0, 0);
  detailLayout_->setSpacing(0);
  return detailPage_;
}

QWidget *MainWindow::buildPcsPage() {
  pcsPage_ = new QWidget(this);
  pcsPage_->setObjectName(QStringLiteral("page"));
  auto *layout = new QVBoxLayout(pcsPage_);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  auto *scroll = new QScrollArea(pcsPage_);
  scroll->setWidgetResizable(true);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  pcsContent_ = new QWidget(scroll);
  pcsContent_->setObjectName(QStringLiteral("transparent"));
  pcsLayout_ = new QVBoxLayout(pcsContent_);
  pcsLayout_->setContentsMargins(40, 10, 40, 32);
  pcsLayout_->setSpacing(16);
  scroll->setWidget(pcsContent_);
  layout->addWidget(scroll, 1);
  return pcsPage_;
}

QWidget *MainWindow::buildSettingsPage() {
  auto *page = new QWidget(this);
  page->setObjectName(QStringLiteral("page"));
  auto *layout = new QHBoxLayout(page);
  layout->setContentsMargins(40, 18, 40, 0);
  layout->setSpacing(30);
  auto *nav = new QFrame(page);
  nav->setObjectName(QStringLiteral("sideNav"));
  nav->setFixedWidth(264);
  auto *navLayout = new QVBoxLayout(nav);
  navLayout->setContentsMargins(0, 14, 0, 18);
  navLayout->setSpacing(6);
  auto *navTitle = Theme::label(QStringLiteral("Settings"), QStringLiteral("title"), nav);
  navLayout->addWidget(navTitle);
  navLayout->addSpacing(10);
  const QList<QPair<QString, QString>> panes = {
    {QStringLiteral("quality"), QStringLiteral("Stream quality")},
    {QStringLiteral("controls"), QStringLiteral("Controls")},
    {QStringLiteral("stream"), QStringLiteral("While streaming")},
    {QStringLiteral("look"), QStringLiteral("Look and feel")},
    {QStringLiteral("backup"), QStringLiteral("Backup")},
    {QStringLiteral("updates"), QStringLiteral("Updates")},
    {QStringLiteral("diagnostics"), QStringLiteral("Diagnostics")},
  };
  for (const auto &pane : panes) {
    auto *entry = Theme::button(pane.second, QStringLiteral("pane"), nav);
    entry->setCheckable(false);
    entry->setIcon(Theme::badgeIcon(paneIconName(pane.first), pastelForPane(pane.first), 34));
    entry->setIconSize(QSize(34, 34));
    connect(entry, &QPushButton::clicked, this, [this, id = pane.first]() { showSettings(id); });
    paneButtons_.insert(pane.first, entry);
    navLayout->addWidget(entry);
  }
  if (host_->supported()) {
    auto *entry = Theme::button(QStringLiteral("This PC"), QStringLiteral("pane"), nav);
    entry->setIcon(Theme::badgeIcon(QStringLiteral("pcs"), pastelForPane(QStringLiteral("role")), 34));
    entry->setIconSize(QSize(34, 34));
    connect(entry, &QPushButton::clicked, this, [this]() { showSettings(QStringLiteral("role")); });
    paneButtons_.insert(QStringLiteral("role"), entry);
    navLayout->addWidget(entry);
  }
  navLayout->addStretch();
  auto *version = Theme::label(QStringLiteral("Solstice %1").arg(QString::fromLatin1(SOLSTICE_VERSION)),
                               QStringLiteral("caption"), nav);
  navLayout->addWidget(version);
  layout->addWidget(nav);
  auto *scroll = new QScrollArea(page);
  scroll->setWidgetResizable(true);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  settingsBody_ = new QWidget(scroll);
  settingsBody_->setObjectName(QStringLiteral("transparent"));
  settingsBody_->setMaximumWidth(820);
  settingsBodyLayout_ = new QVBoxLayout(settingsBody_);
  settingsBodyLayout_->setContentsMargins(0, 4, 16, 34);
  settingsBodyLayout_->setSpacing(14);
  scroll->setWidget(settingsBody_);
  layout->addWidget(scroll, 1);
  return page;
}

QWidget *MainWindow::buildHostPage() {
  hostPage_ = new QWidget(this);
  hostPage_->setObjectName(QStringLiteral("page"));
  auto *layout = new QVBoxLayout(hostPage_);
  layout->setContentsMargins(0, 0, 0, 0);
  auto *scroll = new QScrollArea(hostPage_);
  scroll->setWidgetResizable(true);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  hostContent_ = new QWidget(scroll);
  hostContent_->setObjectName(QStringLiteral("transparent"));
  hostLayout_ = new QVBoxLayout(hostContent_);
  hostLayout_->setContentsMargins(40, 12, 40, 32);
  hostLayout_->setSpacing(18);
  hostLayout_->setAlignment(Qt::AlignTop);
  scroll->setWidget(hostContent_);
  layout->addWidget(scroll, 1);
  return hostPage_;
}

void MainWindow::clearLayout(QLayout *layout) {
  if (!layout) return;
  while (QLayoutItem *item = layout->takeAt(0)) {
    if (QWidget *widget = item->widget()) {
      // Gone from the window at once, so the controller cannot land on
      // something that is only waiting to be deleted.
      widget->hide();
      widget->deleteLater();
    }
    QLayout *child = item->layout();
    if (!child) {
      delete item;
      continue;
    }
    clearLayout(child);
    delete child;
    // A layout added to another is its own item: deleting it removed the
    // item with it, and deleting the item again would free it twice.
    if (child != item) delete item;
  }
  if (padMode_) QTimer::singleShot(0, this, [this]() { ensurePadFocus(); });
}

// ---- keeping up -------------------------------------------------------------------------------

void MainWindow::setActiveTab(QPushButton *active) {
  for (QPushButton *tab : {tabGames_, tabPcs_, tabSettings_, tabHost_}) {
    if (!tab) continue;
    const bool on = tab == active;
    tab->setProperty("on", on);
    const QString iconName = tab == tabGames_ ? QStringLiteral("gamepad")
      : tab == tabPcs_ ? QStringLiteral("pcs")
      : tab == tabSettings_ ? QStringLiteral("settings")
      : tab == tabHost_ ? QStringLiteral("host") : QString();
    const int pastel = tab == tabGames_ ? 2 : tab == tabPcs_ ? 4 : tab == tabSettings_ ? 5 : 0;
    if (!iconName.isEmpty()) {
      tab->setIcon(Theme::badgeIcon(iconName, Theme::pastelAt(pastel), 28));
      tab->setIconSize(QSize(28, 28));
    }
    tab->style()->unpolish(tab);
    tab->style()->polish(tab);
  }
}

void MainWindow::refreshTopBar() {
  if (!pcChip_) return;
  Host *host = config_->selectedHost();
  if (!host) {
    pcChip_->hide();
    return;
  }
  pcChip_->show();
  const QString name = chipName_->fontMetrics().elidedText(host->name, Qt::ElideRight, 170);
  chipName_->setText(name);
  pcChip_->setToolTip(host->name);
  // The button holds its mark and name in a layout, so it has to be sized to
  // them: a push button's own size hint counts only its text and icon.
  if (QLayout *chipLayout = pcChip_->layout()) {
    chipLayout->activate();
    pcChip_->setFixedWidth(chipLayout->sizeHint().width() + 2);
  }
  const int answer = answers_.value(host->id, 0);
  chipMark_->setState(answer == 1 ? 1 : answer == 2 ? 0 : -1);
  probeHostAnswer(host->id);
}

void MainWindow::probeHostAnswer(const QString &hostId, bool force) {
  const Host *host = config_->hostById(hostId);
  if (!host) return;
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  if (!force && answersAt_.contains(hostId) && now - answersAt_.value(hostId) < 8000) return;
  answersAt_[hostId] = now;
  engine_->probeAsync(host->address, 1200, [this, hostId](bool ok) {
    const int value = ok ? 1 : 2;
    const bool changed = answers_.value(hostId, 0) != value;
    answers_[hostId] = value;
    answersAt_[hostId] = QDateTime::currentMSecsSinceEpoch();
    if (hostId == config_->hostId) refreshTopBar();
    if (!changed) return;
    if (stack_->currentIndex() == pcsIndex_) rebuildPcs();
    if (stack_->currentIndex() == libraryIndex_ && (!search_ || !search_->hasFocus())) rebuildLibrary();
    if (stack_->currentIndex() == detailIndex_) rebuildDetail();
  });
}

void MainWindow::rebuildAll() {
  refreshTopBar();
  rebuildLibrary();
  if (!detailGame_.isEmpty()) rebuildDetail();
  rebuildPcs();
  refreshSettings();
  if (stack_ && stack_->currentIndex() == settingsIndex_) rebuildSettingsPane();
  if (host_->supported() && stack_->currentIndex() == hostIndex_) rebuildHost();
  refreshPadBar();
}

void MainWindow::refreshSettings() {
  if (statsOnStart_) {
    QSignalBlocker blocker(statsOnStart_);
    statsOnStart_->setChecked(config_->statsOnStart);
  }
  if (confirmQuit_) {
    QSignalBlocker blocker(confirmQuit_);
    confirmQuit_->setChecked(config_->confirmQuit);
  }
  refreshDiagnostics();
}

void MainWindow::refreshDiagnostics() {
  if (engineInfo_) {
    engineInfo_->setText(QStringLiteral("%1 · %2").arg(engine_->version().isEmpty()
      ? QStringLiteral("version not reported") : engine_->version(), engine_->path()));
  }
  if (diagnosticsText_) {
    QStringList lines;
    lines << QStringLiteral("Solstice: %1").arg(QString::fromLatin1(SOLSTICE_VERSION));
    lines << QStringLiteral("Engine: %1").arg(engine_->label());
    lines << QStringLiteral("Path: %1").arg(engine_->path().isEmpty() ? QStringLiteral("none") : engine_->path());
    lines << QStringLiteral("Version: %1").arg(engine_->version().isEmpty() ? QStringLiteral("not reported") : engine_->version());
    if (const Host *host = config_->selectedHost()) {
      const int answer = answers_.value(host->id, 0);
      lines << QStringLiteral("PC: %1 (%2), %3").arg(host->name, host->address,
        answer == 1 ? QStringLiteral("answering") : answer == 2 ? QStringLiteral("not answering") : QStringLiteral("checking"));
    } else {
      lines << QStringLiteral("PC: none saved");
    }
    if (host_->supported() && stack_ && stack_->currentIndex() == settingsIndex_ && settingsPane_ == QLatin1String("diagnostics")) {
      const QStringList others = host_->otherSunshine();
      lines << QStringLiteral("Other Sunshine: %1").arg(others.isEmpty() ? QStringLiteral("none running")
                                                                       : others.join(QStringLiteral(", ")));
    }
    lines << QString();
    lines << QStringLiteral("Recent errors:");
    if (errors_.isEmpty()) {
      lines << QStringLiteral("None since the app started.");
    } else {
      for (auto it = errors_.crbegin(); it != errors_.crend(); ++it) {
        lines << QStringLiteral("%1 %2: %3").arg(clockTime(it->at), it->source, it->text);
      }
    }
    diagnosticsText_->setPlainText(lines.join(QLatin1Char('\n')));
  }
}

void MainWindow::refreshLiveSession() {
  if (!host_->supported() || !stack_ || stack_->currentIndex() != hostIndex_
      || hostScreen_ != QLatin1String("overview")) return;
  if (!liveQuiet_ || !liveDetails_) return;
  QList<HostStream> streams;
  if (!host_->activeStreams(&streams)) return;
  if (!liveQuiet_ || !liveDetails_) return;
  const HostStream *live = nullptr;
  for (const HostStream &stream : streams) {
    if (stream.state.isEmpty() || stream.state == QLatin1String("running")) { live = &stream; break; }
  }
  if (!live) {
    liveDetails_->hide();
    liveQuiet_->setText(QStringLiteral("Nothing streaming"));
    liveQuiet_->show();
    return;
  }
  liveQuiet_->hide();
  liveDetails_->show();
  if (liveClient_) liveClient_->setText(live->clientName.isEmpty() ? QStringLiteral("A Deck") : live->clientName);
  if (liveFormat_) {
    const QString resolution = live->width > 0 && live->height > 0
      ? displayResolution(QStringLiteral("%1x%2").arg(live->width).arg(live->height))
      : QStringLiteral("—");
    liveFormat_->setText(live->fps > 0 ? QStringLiteral("%1 · %2 FPS").arg(resolution).arg(live->fps) : resolution);
  }
  if (liveEncoder_) {
    liveEncoder_->setText(live->encoder.isEmpty() ? QStringLiteral("—") : encoderLabel(live->encoder));
  }
  if (liveBitrate_) {
    liveBitrate_->setText(live->bitrate > 0
      ? QStringLiteral("%1 Mbps").arg(qMax(1, qRound(live->bitrate / 1000.0)))
      : QStringLiteral("—"));
  }
}

void MainWindow::refreshOverlaySession() {
  if (!overlay_) return;
  const QString app = engine_->currentApp();
  if (app.isEmpty()) {
    overlay_->clearSession();
    return;
  }
  QString hostName;
  if (const Host *host = config_->selectedHost()) hostName = host->name;
  const QString mode = engine_->currentPresetMode();
  QString detail;
  if (mode == QLatin1String("auto")) {
    detail = QStringLiteral("Streaming with the engine's own settings.");
  } else {
    const Preset preset = config_->preset(mode);
    QString resolution = preset.resolution;
    resolution.replace(QLatin1Char('x'), QStringLiteral(" \u00d7 "));
    detail = QStringLiteral("%1 · %2 FPS · %3 Mbps · %4")
      .arg(resolution).arg(preset.fps).arg(qMax(1, qRound(preset.bitrate / 1000.0))).arg(preset.videoCodec);
    if (isDocked()) detail += QStringLiteral(" · the Deck is docked");
  }
  overlay_->setSession(app, hostName, mode, detail);
  overlay_->setConfirmQuit(config_->confirmQuit);
  QString hint = QStringLiteral("Show or hide this: %1").arg(hotkeys_ ? hotkeys_->shortcut(QStringLiteral("overlay")) : QString());
  if (hotkeys_ && !hotkeys_->bound(QStringLiteral("overlay"))) {
    hint += QStringLiteral(" (not accepted by this system, use the Solstice window)");
  }
  hint += QStringLiteral("\nPaste the clipboard: Select + L1 + R1 + Y");
  overlay_->setShortcutHint(hint);
}

void MainWindow::refreshPadBar() {
  if (!padBar_) return;
  while (QLayoutItem *item = padBarLayout_->takeAt(0)) {
    if (QWidget *widget = item->widget()) {
      widget->hide();
      widget->deleteLater();
    }
    delete item;
  }
  updateSheetHints();
  if (!padMode_) {
    padBar_->hide();
    return;
  }
  if (activeSheet()) {
    // The sheet carries its own hints on its scrim, above the app.
    padBar_->hide();
    return;
  }
  auto addHint = [this](const QStringList &glyphs, const QString &text) {
    auto *box = new QWidget(padBar_);
    box->setObjectName(QStringLiteral("transparent"));
    auto *row = new QHBoxLayout(box);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(7);
    for (const QString &glyph : glyphs) row->addWidget(Theme::padGlyph(glyph, box));
    row->addWidget(Theme::label(text, QStringLiteral("padHint"), box));
    padBarLayout_->addWidget(box);
  };
  const bool inLibrary = stack_->currentIndex() == libraryIndex_;
  const bool inDetail = stack_->currentIndex() == detailIndex_;
  const bool games = inLibrary || inDetail;
  const Host *host = config_->selectedHost();
  const bool hasGames = host && !config_->games.value(host->id).isEmpty();
  const bool overlayFront = overlay_ && overlay_->isVisible() && overlay_->isActiveWindow();
  if (overlayFront) {
    addHint({QStringLiteral("a")}, QStringLiteral("Choose"));
    addHint({QStringLiteral("b")}, QStringLiteral("Close"));
    addHint({QStringLiteral("start")}, QStringLiteral("Hide"));
  } else {
    addHint({QStringLiteral("a")}, inLibrary ? QStringLiteral("Open") : QStringLiteral("Choose"));
    if (games && hasGames) {
      const QString game = currentGame();
      const bool pinned = host && config_->isPinned(host->id, game);
      addHint({QStringLiteral("x")}, pinned ? QStringLiteral("Unpin") : QStringLiteral("Pin"));
      addHint({QStringLiteral("y")}, QStringLiteral("Quality"));
    }
    if (inLibrary && hasGames && config_->games.value(host->id).size() > 21) {
      addHint({QStringLiteral("l2"), QStringLiteral("r2")}, QStringLiteral("Jump letter"));
    }
    if (inDetail && hasGames && config_->games.value(host->id).size() > 1) {
      addHint({QStringLiteral("l2"), QStringLiteral("r2")}, QStringLiteral("Games"));
    }
    if (stack_->currentIndex() == settingsIndex_) {
      addHint({QStringLiteral("l2"), QStringLiteral("r2")}, QStringLiteral("Section"));
    }
    if (stack_->currentIndex() == hostIndex_ && host_->supported() && host_->installed()) {
      addHint({QStringLiteral("l2"), QStringLiteral("r2")}, QStringLiteral("Screen"));
    }
    addHint({QStringLiteral("b")}, inLibrary ? QStringLiteral("To the top") : QStringLiteral("Back"));
    addHint({QStringLiteral("l1"), QStringLiteral("r1")}, QStringLiteral("Screens"));
    if (engine_->streaming()) {
      addHint({QStringLiteral("start")}, QStringLiteral("Menu"));
      addHint({QStringLiteral("select")}, QStringLiteral("Stats"));
    } else {
      addHint({QStringLiteral("start")}, QStringLiteral("Controls"));
    }
  }
  padBar_->adjustSize();
  repositionPadBar();
  padBar_->show();
  padBar_->raise();
}

void MainWindow::repositionPadBar() {
  if (!padBar_ || !centralWidget()) return;
  QSize hint = padBar_->sizeHint();
  padBar_->resize(hint);
  padBar_->move((centralWidget()->width() - hint.width()) / 2,
                qMax(8, centralWidget()->height() - hint.height() - 14));
}

void MainWindow::updateSheetHints() {
  QDialog *current = activeSheet();
  if (!current) {
    for (QWidget *top : QApplication::topLevelWidgets()) {
      if (!top || !top->isVisible()) continue;
      if (dynamic_cast<Theme::Sheet *>(top)) {
        current = qobject_cast<QDialog *>(top);
        break;
      }
    }
  }
  auto *sheet = dynamic_cast<Theme::Sheet *>(current);
  if (!sheet) return;
  bool scrollable = false;
  for (QScrollArea *area : sheet->findChildren<QScrollArea *>()) {
    if (!area || !area->isVisible()) continue;
    if (area->verticalScrollBar() && area->verticalScrollBar()->maximum() > 0) {
      scrollable = true;
      break;
    }
  }
  sheet->setPadHints(padMode_, scrollable ? QStringLiteral("Scroll") : QString());
}

void MainWindow::notify(const QString &text, bool error) {
  if (text.isEmpty()) return;
  if (!toast_) return;
  toast_->setText(text);
  toast_->setProperty("error", error);
  toast_->style()->unpolish(toast_);
  toast_->style()->polish(toast_);
  toast_->adjustSize();
  repositionToast();
  toast_->show();
  toast_->raise();
  toastTimer_->start(error ? 12000 : 5000);
}

void MainWindow::repositionToast() {
  if (!toast_ || !centralWidget()) return;
  const int bar = (padBar_ && padBar_->isVisible()) ? padBar_->height() + 10 : 0;
  const QSize hint = toast_->sizeHint();
  const int available = qMax(200, centralWidget()->width() - 80);
  const int width = qMin(hint.width(), available);
  toast_->setFixedWidth(width);
  toast_->move((centralWidget()->width() - width) / 2,
               qMax(20, centralWidget()->height() - bar - toast_->height() - 26));
}

void MainWindow::logError(const QString &source, const QString &text) {
  if (text.isEmpty()) return;
  errors_.append({QDateTime::currentMSecsSinceEpoch(), source, text});
  while (errors_.size() > 40) errors_.removeFirst();
}

void MainWindow::resizeEvent(QResizeEvent *event) {
  QMainWindow::resizeEvent(event);
  repositionToast();
  repositionPadBar();
  // Only the backdrop is drawn to the page's size; the controls on it do not
  // need to be built again while the window is being dragged.
  if (!detailGame_.isEmpty() && detailPage_) {
    const Host *host = config_->selectedHost();
    if (!host) return;
    QSize pageSize = detailPage_->size();
    if (pageSize.width() < 400 || pageSize.height() < 300) pageSize = QSize(1280, 800);
    detailBackdrop_ = Theme::backdropPixmap(detailGame_, gameArt(host->id, detailGame_), pageSize);
    if (auto *page = static_cast<BackdropPage *>(detailPage_)) {
      page->backdrop = detailBackdrop_;
      page->update();
    }
  }
}

// ---- the library -----------------------------------------------------------------------------

void MainWindow::rebuildLibrary() {
  if (!libraryLayout_) return;
  clearLayout(libraryLayout_);
  hostLineText_ = nullptr;
  Host *host = config_->selectedHost();

  auto addFoundRows = [this](QVBoxLayout *into) {
    bool any = false;
    for (const FoundHost &found : discovered_) {
      const Host *saved = nullptr;
      for (const Host &entry : config_->hosts) {
        if (entry.uid == found.uid && !found.uid.isEmpty()) saved = &entry;
        else if (entry.address == found.address) saved = &entry;
      }
      if (saved && saved->address == found.address) continue;
      any = true;
      auto *row = new QWidget(libraryContent_);
      row->setObjectName(QStringLiteral("transparent"));
      auto *line = new QHBoxLayout(row);
      line->setContentsMargins(0, 4, 0, 4);
      auto *mark = new Theme::SunMark(row);
      mark->setState(1);
      auto *text = new QVBoxLayout();
      auto *name = Theme::label(found.name, QStringLiteral("rowTitle"), row);
      name->setWordWrap(true);
      auto *detail = Theme::label(found.address + (saved ? QStringLiteral(", saved with another address") : QString()),
                                  QStringLiteral("muted"), row);
      detail->setWordWrap(true);
      text->addWidget(name);
      text->addWidget(detail);
      auto *add = Theme::button(saved ? QStringLiteral("Use this address") : QStringLiteral("Add"),
                                QStringLiteral("primary"), row);
      const FoundHost entry = found;
      const QString savedId = saved ? saved->id : QString();
      connect(add, &QPushButton::clicked, this, [this, entry, savedId]() {
        QString error;
        if (!config_->upsertHost(savedId, entry.name, entry.address, entry.mac, entry.uid, &error)) {
          notify(error, true);
          return;
        }
        notify(QStringLiteral("%1 added.").arg(entry.name));
        rebuildAll();
      });
      line->addWidget(mark);
      line->addLayout(text, 1);
      line->addWidget(add);
      into->addWidget(row);
      into->addWidget(Theme::divider(libraryContent_));
    }
    return any;
  };

  if (!host) {
    if (searchRow_) searchRow_->setVisible(false);
    const QString lead = discovered_.isEmpty()
        ? QStringLiteral("Your PC runs the games, this Deck plays them. Install Solstice on the PC, keep it open, and it shows up here, or add its address.")
        : QStringLiteral("Add the PC your games are on.");
    const QString heading = discovered_.isEmpty()
        ? (discoveryRunning_ ? QStringLiteral("Looking for your PC") : QStringLiteral("Add your PC"))
        : QStringLiteral("Found on your network");
    const QString skyState = discoveryRunning_ ? QStringLiteral("rising")
      : discovered_.isEmpty() ? QStringLiteral("down") : QStringLiteral("up");
    WelcomePanel welcome = makeWelcome(libraryContent_, skyState, heading, lead);
    welcome.text->insertStretch(0);
    addFoundRows(welcome.text);
    auto *actions = new QHBoxLayout();
    actions->setSpacing(10);
    auto *search = Theme::button(discoveryRunning_ ? QStringLiteral("Searching…") : QStringLiteral("Search for PCs"),
                                 QStringLiteral("primary"), welcome.card);
    search->setIcon(Theme::icon(QStringLiteral("refresh"), Theme::AccentInk, 16));
    search->setIconSize(QSize(16, 16));
    search->setEnabled(!discoveryRunning_);
    connect(search, &QPushButton::clicked, this, &MainWindow::discoverHosts);
    auto *byAddress = Theme::button(QStringLiteral("Add by address"), QString(), welcome.card);
    byAddress->setIcon(Theme::icon(QStringLiteral("plus"), Theme::Text, 16));
    byAddress->setIconSize(QSize(16, 16));
    connect(byAddress, &QPushButton::clicked, this, [this]() { addHostDialog(); });
    actions->addWidget(search);
    actions->addWidget(byAddress);
    actions->addStretch();
    welcome.text->addSpacing(4);
    welcome.text->addLayout(actions);
    welcome.text->addStretch();
    libraryLayout_->addWidget(welcome.card, 1);
    libraryLayout_->addStretch(1);
    refreshPadBar();
    return;
  }

  QStringList games = config_->games.value(host->id);
  if (games.isEmpty()) {
    if (searchRow_) searchRow_->setVisible(false);
    const QString skyState = answers_.value(host->id, 0) == 2 ? QStringLiteral("down") : QStringLiteral("rising");
    WelcomePanel welcome = makeWelcome(libraryContent_, skyState,
      QStringLiteral("Pair with %1").arg(host->name),
      QStringLiteral("Pairing is done once. This Deck shows a PIN, you type it on the PC, and the games it offers appear here."));
    welcome.text->insertStretch(0);
    auto *line = new QHBoxLayout();
    line->setSpacing(10);
    auto *mark = new Theme::SunMark(welcome.card);
    mark->setState(answers_.value(host->id, 0) == 1 ? 1 : answers_.value(host->id, 0) == 2 ? 0 : -1);
    line->addWidget(mark);
    line->addWidget(Theme::label(QStringLiteral("%1 · %2").arg(host->name, host->address), QStringLiteral("muted"), welcome.card));
    line->addStretch();
    welcome.text->addLayout(line);
    auto *actions = new QHBoxLayout();
    actions->setSpacing(10);
    auto *pair = Theme::button(QStringLiteral("Pair"), QStringLiteral("primary bigPrimary"), welcome.card);
    connect(pair, &QPushButton::clicked, this, [this, id = host->id]() { pairHost(id); });
    auto *refresh = Theme::button(QStringLiteral("Already paired"), QString(), welcome.card);
    connect(refresh, &QPushButton::clicked, this, [this, address = host->address]() {
      notify(QStringLiteral("Asking the PC for its games…"));
      engine_->listApps(address);
    });
    actions->addWidget(pair);
    actions->addWidget(refresh);
    actions->addStretch();
    welcome.text->addSpacing(4);
    welcome.text->addLayout(actions);
    welcome.text->addStretch();
    libraryLayout_->addWidget(welcome.card, 1);
    libraryLayout_->addStretch(1);
    refreshPadBar();
    return;
  }

  const int answer = answers_.value(host->id, 0);

  // What is happening, above the shelves.
  if (engine_->streaming() || (openHostId_ == host->id && !openApp_.isEmpty())) {
    auto *banner = new QFrame(libraryContent_);
    banner->setObjectName(QStringLiteral("liveBanner"));
    auto *line = new QHBoxLayout(banner);
    line->setContentsMargins(18, 12, 18, 12);
    line->setSpacing(12);
    auto *mark = new Theme::SunMark(banner);
    mark->setState(1);
    const QString app = engine_->streaming() ? engine_->currentApp() : openApp_;
    const QString text = engine_->streaming()
      ? QStringLiteral("%1 %2 from %3").arg(engine_->onScreen() ? QStringLiteral("Streaming") : QStringLiteral("Starting"), app, host->name)
      : QStringLiteral("%1 is still open on %2").arg(app, host->name);
    line->addWidget(mark);
    auto *lineText = Theme::label(text, QStringLiteral("rowTitle"), banner);
    lineText->setWordWrap(true);
    line->addWidget(lineText, 1);
    auto *show = Theme::button(QStringLiteral("Show game"), QStringLiteral("small"), banner);
    connect(show, &QPushButton::clicked, this, [this, app]() { openGame(app); });
    line->addWidget(show);
    libraryLayout_->addWidget(banner);
  } else if (!failedApp_.isEmpty() && failedHostId_ == host->id) {
    auto *banner = new QFrame(libraryContent_);
    banner->setObjectName(QStringLiteral("alertCard"));
    auto *line = new QHBoxLayout(banner);
    line->setContentsMargins(18, 12, 18, 12);
    line->setSpacing(12);
    auto *mark = new Theme::SunMark(banner);
    mark->setState(reconnectAttempt_ > 0 ? -1 : 0);
    line->addWidget(mark);
    auto *failedText = Theme::label(reconnectAttempt_ > 0
        ? QStringLiteral("Reconnecting to %1… (%2 of 2)").arg(failedApp_).arg(reconnectAttempt_)
        : QStringLiteral("%1 stopped. %2").arg(failedApp_, failedReason_), QStringLiteral("muted"), banner);
    failedText->setWordWrap(true);
    line->addWidget(failedText, 1);
    if (reconnectAttempt_ == 0) {
      auto *again = Theme::button(QStringLiteral("Reconnect"), QStringLiteral("small"), banner);
      connect(again, &QPushButton::clicked, this, [this, app = failedApp_, id = host->id]() {
        if (config_->hostById(id)) startStreamNow(id, app);
      });
      line->addWidget(again);
    }
    libraryLayout_->addWidget(banner);
  } else {
    auto *banner = new QFrame(libraryContent_);
    banner->setObjectName(QStringLiteral("statusStrip"));
    banner->setProperty("down", answer == 2);
    auto *line = new QHBoxLayout(banner);
    line->setContentsMargins(18, 12, 18, 12);
    line->setSpacing(12);
    auto *mark = new Theme::SunMark(banner);
    mark->setState(answer == 1 ? 1 : answer == 2 ? 0 : -1);
    hostLineText_ = Theme::label(answer == 1 ? QStringLiteral("%1 is ready").arg(host->name)
      : answer == 2 ? QStringLiteral("%1 does not answer").arg(host->name)
                    : QStringLiteral("Checking whether %1 answers").arg(host->name), QStringLiteral("rowTitle"), banner);
    line->addWidget(mark);
    line->addWidget(hostLineText_, 1);
    if (answer == 2) {
      if (!host->mac.isEmpty()) {
        auto *wake = Theme::button(QStringLiteral("Wake it"), QStringLiteral("small"), banner);
        connect(wake, &QPushButton::clicked, this, [this, id = host->id]() { wakeHost(id); });
        line->addWidget(wake);
      }
      auto *test = Theme::button(QStringLiteral("Test connection"), QStringLiteral("small"), banner);
      connect(test, &QPushButton::clicked, this, [this, address = host->address]() { testConnection(address); });
      line->addWidget(test);
      auto *again = Theme::button(QStringLiteral("Check again"), QStringLiteral("small"), banner);
      connect(again, &QPushButton::clicked, this, [this, id = host->id]() {
        answersAt_.remove(id);
        probeHostAnswer(id, true);
        notify(QStringLiteral("Checking whether the PC answers…"));
      });
      line->addWidget(again);
    } else {
      auto *refresh = Theme::button(QStringLiteral("Refresh games"), QStringLiteral("small"), banner);
      connect(refresh, &QPushButton::clicked, this, [this, address = host->address]() {
        notify(QStringLiteral("Asking the PC for its games…"));
        engine_->listApps(address);
      });
      line->addWidget(refresh);
      auto *test = Theme::button(QStringLiteral("Test connection"), QStringLiteral("small"), banner);
      connect(test, &QPushButton::clicked, this, [this, address = host->address]() { testConnection(address); });
      line->addWidget(test);
    }
    libraryLayout_->addWidget(banner);
  }

  // The search field sits above the shelves, kept for the whole library page.
  if (searchRow_) searchRow_->setVisible(true);

  const QString query = search_ ? search_->text().trimmed() : QString();
  auto timeFor = [&](const QString &name) -> qint64 { return config_->recent.value(host->id).value(name, 0); };
  std::sort(games.begin(), games.end(), [&](const QString &a, const QString &b) {
    const qint64 ta = timeFor(a);
    const qint64 tb = timeFor(b);
    if (ta != tb) return ta > tb;
    return QString::localeAwareCompare(a, b) < 0;
  });
  const QStringList pinned = config_->pins.value(host->id);
  QStringList pinnedGames;
  for (const QString &name : pinned) if (games.contains(name)) pinnedGames.push_back(name);
  QStringList played;
  for (const QString &name : games) {
    if (!pinnedGames.contains(name) && timeFor(name) > 0) played.push_back(name);
  }
  QStringList rest;
  const bool matchesAny = query.isEmpty() || std::any_of(games.begin(), games.end(), [&](const QString &name) {
    return name.contains(query, Qt::CaseInsensitive);
  });
  for (const QString &name : games) {
    if (pinnedGames.contains(name) || played.contains(name)) continue;
    if (!query.isEmpty() && !name.contains(query, Qt::CaseInsensitive)) continue;
    rest.push_back(name);
  }

  bool shelfAdded = false;
  auto addShelf = [this, host, &timeFor, &shelfAdded](const QString &title, const QStringList &names) {
    if (names.isEmpty()) return;
    if (shelfAdded) libraryLayout_->addSpacing(8);
    shelfAdded = true;
    auto *header = new QWidget(libraryContent_);
    header->setObjectName(QStringLiteral("transparent"));
    auto *headerLine = new QHBoxLayout(header);
    headerLine->setContentsMargins(0, 0, 0, 0);
    headerLine->setSpacing(10);
    headerLine->addWidget(Theme::label(title, QStringLiteral("subhead"), header));
    headerLine->addWidget(Theme::label(QString::number(names.size()), QStringLiteral("muted"), header));
    headerLine->addStretch();
    libraryLayout_->addWidget(header);
    auto *row = new QWidget(libraryContent_);
    row->setObjectName(QStringLiteral("transparent"));
    auto *flow = new FlowLayout(row, 0, 16, 18);
    for (const QString &name : names) {
      QString tag;
      if (engine_->streaming() && engine_->currentApp() == name) tag = QStringLiteral("Streaming");
      else if (!engine_->streaming() && openHostId_ == host->id && openApp_ == name) tag = QStringLiteral("Open on PC");
      else if (config_->gamePresets.value(host->id).contains(name)) tag = presetLabel(config_->gamePresets.value(host->id).value(name));
      auto *tile = new Theme::CoverTile(name, gameArt(host->id, name), tag,
                                        config_->isPinned(host->id, name), 154, row);
      connect(tile, &QAbstractButton::clicked, this, [this, name]() { openGame(name); });
      flow->addWidget(tile);
      if (name == focusGame_) {
        QPointer<Theme::CoverTile> guard(tile);
        QTimer::singleShot(0, tile, [this, guard]() {
          if (!guard || !guard->isVisible() || !guard->window()->isActiveWindow()) return;
          if (qobject_cast<QLineEdit *>(QApplication::focusWidget())) return;
          if (qobject_cast<QComboBox *>(QApplication::focusWidget())) return;
          guard->setFocus(Qt::OtherFocusReason);
          noteFocus(guard);
          scrollIntoView(guard);
        });
      }
    }
    libraryLayout_->addWidget(row);
  };

  addShelf(QStringLiteral("Pinned"), pinnedGames);
  addShelf(QStringLiteral("Recently played"), played);
  const QString restTitle = (pinnedGames.isEmpty() && played.isEmpty()) ? QStringLiteral("Games") : QStringLiteral("More games");
  addShelf(restTitle, rest);
  if (!matchesAny) {
    libraryLayout_->addWidget(Theme::label(QStringLiteral("No game matches \"%1\".").arg(query), QStringLiteral("muted"), libraryContent_));
  }
  libraryLayout_->addStretch(1);
  refreshPadBar();
}

void MainWindow::openGame(const QString &name) {
  detailGame_ = name;
  focusGame_ = name;
  rebuildDetail();
  stack_->setCurrentIndex(detailIndex_);
  setActiveTab(tabGames_);
  refreshPadBar();
}

QString MainWindow::currentGame() const {
  const Host *host = config_->selectedHost();
  if (!host) return QString();
  const QStringList games = config_->games.value(host->id);
  if (!detailGame_.isEmpty() && games.contains(detailGame_)) return detailGame_;
  if (auto *tile = dynamic_cast<Theme::CoverTile *>(QApplication::focusWidget())) {
    if (games.contains(tile->name())) return tile->name();
  }
  if (!focusGame_.isEmpty() && games.contains(focusGame_)) return focusGame_;
  if (!engine_->currentApp().isEmpty() && games.contains(engine_->currentApp())) return engine_->currentApp();
  if (games.contains(host->app)) return host->app;
  return games.value(0);
}

QString MainWindow::qualityText(const QString &mode) const {
  if (mode == QLatin1String("auto") || mode.isEmpty()) return QStringLiteral("The engine decides");
  const Preset preset = config_->preset(mode);
  return QStringLiteral("%1, %2 FPS, %3 Mbps").arg(displayResolution(preset.resolution)).arg(preset.fps)
    .arg(qMax(1, preset.bitrate / 1000));
}

QString MainWindow::formatLastPlayed(qint64 at) const {
  if (at <= 0) return QStringLiteral("Not streamed to this Deck yet");
  const QDate today = QDate::currentDate();
  const QDate day = QDateTime::fromMSecsSinceEpoch(at).date();
  const qint64 days = day.daysTo(today);
  if (days <= 0) return QStringLiteral("Last streamed today");
  if (days == 1) return QStringLiteral("Last streamed yesterday");
  if (days < 7) return QStringLiteral("Last streamed %1 days ago").arg(days);
  return QStringLiteral("Last streamed on %1").arg(day.toString(QStringLiteral("d MMMM")));
}

QString MainWindow::gameArt(const QString &hostId, const QString &game) const {
  const QString chosen = config_->covers.value(hostId).value(game);
  if (!chosen.isEmpty() && QFileInfo::exists(chosen)) return chosen;
  return config_->art.value(hostId).value(game);
}

// ---- a game's page ----------------------------------------------------------------------------

void MainWindow::rebuildDetail() {
  if (!detailLayout_ || !detailPage_) return;
  clearLayout(detailLayout_);
  Host *host = config_->selectedHost();
  if (!host || detailGame_.isEmpty()) {
    showLibrary();
    return;
  }
  const QString game = detailGame_;
  const QString artPath = gameArt(host->id, game);
  QSize pageSize = detailPage_->size();
  if (pageSize.width() < 400 || pageSize.height() < 300) pageSize = QSize(1280, 800);
  detailBackdrop_ = Theme::backdropPixmap(game, artPath, pageSize);
  if (auto *page = static_cast<BackdropPage *>(detailPage_)) {
    page->backdrop = detailBackdrop_;
    page->update();
  }

  const bool streamingThis = engine_->streaming() && engine_->currentApp() == game;
  const bool streamingOther = engine_->streaming() && engine_->currentApp() != game;
  const bool openHere = !streamingThis && openHostId_ == host->id && openApp_ == game;
  const bool failedHere = !failedApp_.isEmpty() && failedApp_ == game && failedHostId_ == host->id;

  auto *top = new QWidget(detailPage_);
  top->setObjectName(QStringLiteral("transparent"));
  auto *topLayout = new QHBoxLayout(top);
  topLayout->setContentsMargins(32, 14, 32, 0);
  auto *back = Theme::button(QStringLiteral("All games"), QStringLiteral("plain"), top);
  back->setIcon(Theme::icon(QStringLiteral("back"), Theme::Muted, 16));
  back->setIconSize(QSize(16, 16));
  connect(back, &QPushButton::clicked, this, &MainWindow::showLibrary);
  topLayout->addWidget(back, 0, Qt::AlignLeft);
  topLayout->addStretch();
  detailLayout_->addWidget(top);

  auto *body = new QWidget(detailPage_);
  body->setObjectName(QStringLiteral("transparent"));
  auto *bodyLayout = new QHBoxLayout(body);
  bodyLayout->setContentsMargins(40, 8, 40, 28);
  bodyLayout->setSpacing(36);

  auto *mat = new QFrame(body);
  mat->setObjectName(QStringLiteral("coverMat"));
  auto *matLayout = new QVBoxLayout(mat);
  matLayout->setContentsMargins(10, 10, 10, 10);
  matLayout->setSpacing(0);
  auto *art = new QLabel(mat);
  const QSize artSize(260, 390);
  art->setFixedSize(artSize);
  art->setPixmap(Theme::coverPixmap(game, artPath, artSize, false));
  art->setStyleSheet(QStringLiteral("background: transparent;"));
  matLayout->addWidget(art);
  bodyLayout->addWidget(mat, 0, Qt::AlignTop);

  auto *column = new QVBoxLayout();
  column->setSpacing(8);
  column->setAlignment(Qt::AlignTop);

  QString eyebrow;
  if (streamingThis) {
    eyebrow = QStringLiteral("%1 from %2%3").arg(engine_->onScreen() ? QStringLiteral("Streaming") : QStringLiteral("Starting"),
                                                 host->name, isDocked() ? QStringLiteral(", docked") : QString());
  } else if (openHere) {
    eyebrow = QStringLiteral("Still open on %1").arg(host->name);
  } else {
    eyebrow = formatLastPlayed(config_->recent.value(host->id).value(game, 0));
  }
  column->addWidget(Theme::label(eyebrow.toUpper(), QStringLiteral("overline"), body));
  auto *title = Theme::label(game, QStringLiteral("title"), body);
  title->setWordWrap(true);
  column->addWidget(title);
  column->addSpacing(2);
  if (streamingThis) {
    auto *timer = Theme::label(QStringLiteral("Streaming — %1").arg(formatStreamTime(streamElapsed())),
                               QStringLiteral("streamStatus"), body);
    timer->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    column->addWidget(timer, 0, Qt::AlignLeft);
  }

  if (streamingThis) {
    if (failedHere && reconnectAttempt_ == 0) {
      auto *line = new QWidget(body);
      line->setObjectName(QStringLiteral("transparent"));
      auto *row = new QHBoxLayout(line);
      row->setContentsMargins(0, 0, 0, 0);
      row->setSpacing(10);
      auto *mark = new Theme::SunMark(line);
      mark->setState(0);
      row->addWidget(mark);
      row->addWidget(Theme::label(QStringLiteral("%1 stopped. %2").arg(game, failedReason_), QStringLiteral("muted"), line), 1);
      auto *again = Theme::button(QStringLiteral("Reconnect"), QStringLiteral("small"), line);
      connect(again, &QPushButton::clicked, this, [this, game, id = host->id]() { startStreamNow(id, game); });
      row->addWidget(again);
      column->addWidget(line);
    } else if (reconnectAttempt_ > 0) {
      column->addWidget(Theme::label(QStringLiteral("Reconnecting to %1… (%2 of 2)").arg(game).arg(reconnectAttempt_),
                                     QStringLiteral("muted"), body));
    } else {
      const QString mode = engine_->currentPresetMode();
      column->addWidget(Theme::label(QStringLiteral("%1: %2").arg(presetLabel(mode), qualityText(mode)),
                                     QStringLiteral("muted"), body));
    }
  } else if (failedHere && reconnectAttempt_ == 0) {
    auto *reason = Theme::label(failedReason_, QStringLiteral("hintBanner"), body);
    reason->setTextFormat(Qt::PlainText);
    reason->setWordWrap(true);
    column->addWidget(reason);
  } else if (!failedHere && reconnectAttempt_ == 0) {
    const int answer = answers_.value(host->id, 0);
    column->addWidget(Theme::label(streamingOther
        ? QStringLiteral("%1 is being streamed").arg(engine_->currentApp())
        : answer == 2 ? QStringLiteral("%1 does not answer").arg(host->name)
        : answer == 1 ? QStringLiteral("%1 is ready").arg(host->name)
                      : QStringLiteral("Checking whether %1 answers").arg(host->name),
        QStringLiteral("muted"), body));
  } else if (failedHere) {
    column->addWidget(Theme::label(QStringLiteral("%1 stopped. %2").arg(game, failedReason_),
                                   QStringLiteral("muted"), body));
  }

  column->addSpacing(8);
  auto *panel = new QFrame(body);
  panel->setObjectName(QStringLiteral("glassCard"));
  auto *panelLayout = new QVBoxLayout(panel);
  panelLayout->setContentsMargins(20, 18, 20, 18);
  panelLayout->setSpacing(14);

  QPointer<QPushButton> primary;
  auto *actions = new QHBoxLayout();
  actions->setContentsMargins(0, 0, 0, 0);
  actions->setSpacing(12);
  if (streamingThis) {
    primary = Theme::button(QStringLiteral("End stream"), QStringLiteral("bigPrimary"), panel);
    primary->setMinimumWidth(220);
    connect(primary.data(), &QPushButton::clicked, this, [this]() { stopStream(); });
  } else if (streamingOther) {
    primary = Theme::button(QStringLiteral("Go to %1").arg(engine_->currentApp()), QStringLiteral("bigPrimary"), panel);
    primary->setMinimumWidth(220);
    const QString other = engine_->currentApp();
    connect(primary.data(), &QPushButton::clicked, this, [this, other]() { openGame(other); });
  } else if (failedHere) {
    primary = Theme::button(QStringLiteral("Reconnect"), QStringLiteral("bigPrimary"), panel);
    primary->setMinimumWidth(220);
    const QString hostId = host->id;
    connect(primary.data(), &QPushButton::clicked, this, [this, hostId, game]() { startStreamNow(hostId, game); });
  } else {
    primary = Theme::button(openHere ? QStringLiteral("Resume") : QStringLiteral("Stream"), QStringLiteral("bigPrimary"), panel);
    primary->setMinimumWidth(220);
    connect(primary.data(), &QPushButton::clicked, this, [this, game]() { startStream(game); });
  }
  actions->addWidget(primary);
  actions->addStretch();
  panelLayout->addLayout(actions);

  auto *options = new QGridLayout();
  options->setContentsMargins(0, 0, 0, 0);
  options->setHorizontalSpacing(10);
  options->setVerticalSpacing(10);
  int optionIndex = 0;
  auto addOption = [&](const QString &title, const QString &hint, std::function<void()> action,
                       const QString &iconName = QString(), int pastelIndex = -1) {
    auto *button = Theme::optionButton(title, hint, panel, iconName, pastelIndex);
    connect(button, &QPushButton::clicked, this, [action]() { if (action) action(); });
    options->addWidget(button, optionIndex / 2, optionIndex % 2);
    optionIndex += 1;
  };
  if (streamingThis) {
    const QString mode = engine_->currentPresetMode();
    if (mode != QLatin1String("auto")) {
      const QString other = mode == QLatin1String("handheld") ? QStringLiteral("docked") : QStringLiteral("handheld");
      addOption(QStringLiteral("Switch to %1").arg(presetLabel(other)), qualityText(other),
                [this, other]() { switchSessionPreset(other); }, QStringLiteral("sliders"), 4);
    }
    addOption(QStringLiteral("Quit game on PC"), QStringLiteral("Ends the stream too"), [this]() { quitGame(); },
              QStringLiteral("stop"), 7);
  } else {
    const QString hostMode = host->presetMode.isEmpty() ? QStringLiteral("auto") : host->presetMode;
    const QString own = config_->gamePresets.value(host->id).value(game);
    const QString mode = own.isEmpty() ? hostMode : own;
    addOption(QStringLiteral("Quality: %1").arg(own.isEmpty() ? presetLabel(hostMode) : presetLabel(own)),
              qualityText(mode), [this, game]() { showGameQualitySheet(game); },
              QStringLiteral("sliders"), 5);
    const bool pinned = config_->isPinned(host->id, game);
    addOption(pinned ? QStringLiteral("Unpin") : QStringLiteral("Pin"),
              pinned ? QStringLiteral("At the top of your games") : QStringLiteral("Keep it at the top of your games"),
              [this, game]() { togglePin(game); }, QStringLiteral("pin"), 1);
    addOption(QStringLiteral("Add to Steam"), QStringLiteral("Start it from your Steam library"), [this, game]() {
      QString message;
      if (addGameToSteam(config_->hostId, game, &message)) notify(message);
      else notify(message, true);
    }, QStringLiteral("play"), 3);
    addOption(QStringLiteral("Input"), config_->gameInputs.value(host->id).contains(game)
      ? QStringLiteral("This game's own choices") : QStringLiteral("Same as %1's Controls").arg(host->name),
      [this, game]() { showGameInputSheet(game); }, QStringLiteral("gamepad"), 2);
    const QString command = config_->gameCommands.value(host->id).value(game);
    const QString commandHint = command.isEmpty() ? game : command;
    addOption(QStringLiteral("Launch command"),
              commandHint.size() > 32 ? commandHint.left(31) + QStringLiteral("…") : commandHint,
              [this, game]() { showGameCommandSheet(game); }, QStringLiteral("terminal"), 0);
    if (openHere) {
      addOption(QStringLiteral("Quit game on PC"), QStringLiteral("Closes it there"), [this]() { quitGame(); },
                QStringLiteral("stop"), 7);
    }
  }
  const QString chosenCover = config_->covers.value(host->id).value(game);
  const bool ownCover = !chosenCover.isEmpty() && QFileInfo::exists(chosenCover);
  addOption(QStringLiteral("Cover"),
            ownCover ? QStringLiteral("Chosen on this Deck") : QStringLiteral("The picture the PC sends"),
            [this, game]() { showDeckCoverSheet(game); }, QStringLiteral("image"), 6);

  panelLayout->addLayout(options);
  column->addWidget(panel);
  column->addStretch();
  bodyLayout->addLayout(column, 1);
  auto *scroll = new QScrollArea(detailPage_);
  scroll->setObjectName(QStringLiteral("detailScroll"));
  scroll->setWidgetResizable(true);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->viewport()->setAutoFillBackground(false);
  scroll->setWidget(body);
  detailLayout_->addWidget(scroll, 1);

  if (primary) {
    QPointer<QPushButton> guard(primary);
    QTimer::singleShot(0, primary.data(), [guard]() {
      if (guard && guard->isVisible()) guard->setFocus();
    });
  }
  restoreFocusMemory(detailPage_);
  refreshPadBar();
}

// ---- the PCs ---------------------------------------------------------------------------------

void MainWindow::rebuildPcs() {
  if (!pcsLayout_) return;
  clearLayout(pcsLayout_);

  auto *header = new QHBoxLayout();
  header->setSpacing(10);
  auto *heading = new QVBoxLayout();
  heading->setSpacing(2);
  heading->addWidget(Theme::label(QStringLiteral("PCs"), QStringLiteral("pageTitle"), pcsContent_));
  auto *sub = Theme::label(QStringLiteral("The computers that can stream their games to this Deck."), QStringLiteral("muted"), pcsContent_);
  sub->setWordWrap(true);
  heading->addWidget(sub);
  header->addLayout(heading, 1);
  auto *search = Theme::button(discoveryRunning_ ? QStringLiteral("Searching…") : QStringLiteral("Search network"),
                               QStringLiteral("small"), pcsContent_);
  search->setIcon(Theme::icon(QStringLiteral("refresh"), Theme::Muted, 15));
  search->setIconSize(QSize(15, 15));
  search->setEnabled(!discoveryRunning_);
  connect(search, &QPushButton::clicked, this, &MainWindow::discoverHosts);
  auto *byAddress = Theme::button(QStringLiteral("Add by address"), QStringLiteral("primary"), pcsContent_);
  byAddress->setIcon(Theme::icon(QStringLiteral("plus"), Theme::AccentInk, 16));
  byAddress->setIconSize(QSize(16, 16));
  connect(byAddress, &QPushButton::clicked, this, [this]() { addHostDialog(); });
  header->addWidget(search, 0, Qt::AlignVCenter);
  header->addWidget(byAddress, 0, Qt::AlignVCenter);
  pcsLayout_->addLayout(header);

  auto *pcHeader = new QHBoxLayout();
  pcHeader->setSpacing(10);
  pcHeader->addWidget(Theme::label(QStringLiteral("Your PCs"), QStringLiteral("subhead"), pcsContent_));
  pcHeader->addWidget(Theme::label(QString::number(config_->hosts.size()), QStringLiteral("muted"), pcsContent_));
  pcHeader->addStretch();
  pcsLayout_->addLayout(pcHeader);

  if (config_->hosts.isEmpty()) {
    QVBoxLayout *emptyRows = nullptr;
    QFrame *empty = makeCard(pcsContent_, &emptyRows, 22, 18, 6);
    emptyRows->addWidget(Theme::label(QStringLiteral("No PCs yet"), QStringLiteral("rowTitle"), empty));
    auto *hint = Theme::label(QStringLiteral("Add one by address, or search your network for a PC running Solstice."), QStringLiteral("muted"), empty);
    hint->setWordWrap(true);
    emptyRows->addWidget(hint);
    pcsLayout_->addWidget(empty);
  } else {
    auto *grid = new QGridLayout();
    grid->setHorizontalSpacing(16);
    grid->setVerticalSpacing(16);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);
    int index = 0;
    for (const Host &host : config_->hosts) {
      const QString hostId = host.id;
      const bool current = host.id == config_->hostId;
      QVBoxLayout *cardLayout = nullptr;
      QFrame *card = makeCard(pcsContent_, &cardLayout, 20, 16, 10);
      const int answer = answers_.value(host.id, 0);
      auto *head = new QHBoxLayout();
      head->setSpacing(10);
      auto *mark = new Theme::SunMark(card);
      mark->setState(answer == 1 ? 1 : answer == 2 ? 0 : -1);
      head->addWidget(mark, 0, Qt::AlignTop);
      auto *titles = new QVBoxLayout();
      titles->setSpacing(2);
      auto *name = Theme::label(host.name, QStringLiteral("rowTitle"), card);
      name->setStyleSheet(QStringLiteral("font-size: 18px;"));
      name->setWordWrap(true);
      auto *detail = Theme::label(QStringLiteral("%1 · %2%3").arg(host.address,
        answer == 1 ? QStringLiteral("ready") : answer == 2 ? QStringLiteral("does not answer") : QStringLiteral("checking"),
        host.mac.isEmpty() ? QStringLiteral(" · cannot be woken without a MAC address") : QString()),
        QStringLiteral("muted"), card);
      detail->setWordWrap(true);
      titles->addWidget(name);
      titles->addWidget(detail);
      head->addLayout(titles, 1);
      if (current) head->addWidget(Theme::label(QStringLiteral("Current"), QStringLiteral("badge"), card), 0, Qt::AlignTop);
      cardLayout->addLayout(head);
      const QString hostMode = host.presetMode.isEmpty() ? QStringLiteral("auto") : host.presetMode;
      auto *quality = Theme::button(presetLabel(hostMode) + QStringLiteral("  \u203a"), QStringLiteral("pick"), card);
      connect(quality, &QPushButton::clicked, this, [this, hostId, hostName = host.name, hostMode]() {
        chooseValue(QStringLiteral("Stream quality for %1").arg(hostName),
                    {{QStringLiteral("auto"), QStringLiteral("Automatic — the engine decides")},
                     {QStringLiteral("handheld"), QStringLiteral("Handheld — %1").arg(qualityText(QStringLiteral("handheld")))},
                     {QStringLiteral("docked"), QStringLiteral("Docked — %1").arg(qualityText(QStringLiteral("docked")))},
                     {QStringLiteral("custom"), QStringLiteral("Custom — %1").arg(qualityText(QStringLiteral("custom")))}},
                    hostMode, [this, hostId](const QString &value) {
                      Host *target = config_->hostById(hostId);
                      if (!target) return;
                      target->presetMode = value;
                      config_->save();
                      notify(QStringLiteral("Stream quality for %1: %2").arg(target->name, presetLabel(value)));
                      rebuildPcs();
                      if (!detailGame_.isEmpty()) rebuildDetail();
                      refreshPadBar();
                    });
      });
      cardLayout->addWidget(Theme::row(QStringLiteral("Stream quality"),
        QStringLiteral("Used for this PC when a game has no choice of its own."), quality, card));
      cardLayout->addStretch(1);
      auto *actions = new QHBoxLayout();
      actions->setSpacing(8);
      if (current) {
        auto *pair = Theme::button(QStringLiteral("Pair"), QString(), card);
        connect(pair, &QPushButton::clicked, this, [this, hostId]() { pairHost(hostId); });
        actions->addWidget(pair);
        if (!host.mac.isEmpty() && answer == 2) {
          auto *wake = Theme::button(QStringLiteral("Wake it"), QString(), card);
          connect(wake, &QPushButton::clicked, this, [this, hostId]() { wakeHost(hostId); });
          actions->addWidget(wake);
        }
      } else {
        auto *use = Theme::button(QStringLiteral("Switch to this PC"), QStringLiteral("primary"), card);
        connect(use, &QPushButton::clicked, this, [this, hostId]() {
          config_->hostId = hostId;
          config_->save();
          notify(QStringLiteral("Switched to %1.").arg(config_->hostById(hostId) ? config_->hostById(hostId)->name : QString()));
          rebuildAll();
          showLibrary();
        });
        actions->addWidget(use);
      }
      actions->addStretch(1);
      auto *edit = Theme::button(QStringLiteral("Edit"), QStringLiteral("small"), card);
      connect(edit, &QPushButton::clicked, this, [this, hostId]() { editHostDialog(hostId); });
      auto *remove = Theme::button(QStringLiteral("Remove"), QStringLiteral("small"), card);
      connect(remove, &QPushButton::clicked, this, [this, hostId, hostName = host.name]() {
        askConfirm(QStringLiteral("Remove %1").arg(hostName),
                   QStringLiteral("Remove %1 and the games and shortcuts saved for it?").arg(hostName),
                   QStringLiteral("Remove"), true, [this, hostId]() {
          config_->removeHost(hostId);
          removeHostSteamShortcuts(hostId);
          rebuildAll();
        });
      });
      actions->addWidget(edit);
      actions->addWidget(remove);
      cardLayout->addLayout(actions);
      if (config_->hosts.size() == 1) grid->addWidget(card, 0, 0, 1, 2);
      else grid->addWidget(card, index / 2, index % 2);
      index += 1;
      probeHostAnswer(hostId);
    }
    pcsLayout_->addLayout(grid);
  }

  auto *networkHeader = new QHBoxLayout();
  networkHeader->setSpacing(10);
  networkHeader->addWidget(Theme::label(QStringLiteral("On your network"), QStringLiteral("subhead"), pcsContent_));
  networkHeader->addStretch();
  if (!discoveryDone_ && !discoveryRunning_) {
    auto *hint = Theme::label(QStringLiteral("Not searched yet"), QStringLiteral("muted"), pcsContent_);
    networkHeader->addWidget(hint);
  }
  pcsLayout_->addLayout(networkHeader);
  QVBoxLayout *netRows = nullptr;
  QFrame *netCard = makeCard(pcsContent_, &netRows, 20, 10, 2);
  bool foundAny = false;
  for (const FoundHost &found : discovered_) {
    const Host *saved = nullptr;
    for (const Host &entry : config_->hosts) {
      if (!found.uid.isEmpty() && entry.uid == found.uid) saved = &entry;
      else if (entry.address == found.address) saved = &entry;
    }
    if (saved && saved->address == found.address) continue;
    foundAny = true;
    auto *row = new QWidget(netCard);
    row->setObjectName(QStringLiteral("transparent"));
    auto *line = new QHBoxLayout(row);
    line->setContentsMargins(0, 8, 0, 8);
    line->setSpacing(12);
    auto *mark = new Theme::SunMark(row);
    mark->setState(1);
    auto *text = new QVBoxLayout();
    text->setSpacing(2);
    auto *foundName = Theme::label(found.name, QStringLiteral("rowTitle"), row);
    foundName->setWordWrap(true);
    text->addWidget(foundName);
    auto *foundDetail = Theme::label(found.address + (saved ? QStringLiteral(", saved with another address") : QString()),
                                     QStringLiteral("muted"), row);
    foundDetail->setWordWrap(true);
    text->addWidget(foundDetail);
    auto *add = Theme::button(saved ? QStringLiteral("Use this address") : QStringLiteral("Add"),
                              QStringLiteral("primary"), row);
    const FoundHost entry = found;
    const QString savedId = saved ? saved->id : QString();
    connect(add, &QPushButton::clicked, this, [this, entry, savedId]() {
      QString error;
      if (!config_->upsertHost(savedId, entry.name, entry.address, entry.mac, entry.uid, &error)) {
        notify(error, true);
        return;
      }
      notify(QStringLiteral("%1 added.").arg(entry.name));
      rebuildAll();
      showLibrary();
    });
    line->addWidget(mark);
    line->addLayout(text, 1);
    line->addWidget(add);
    netRows->addWidget(row);
    netRows->addWidget(Theme::divider(netCard));
  }
  if (!foundAny) {
    auto *hint = Theme::label(discoveryRunning_ ? QStringLiteral("Looking for PCs…")
      : discoveryDone_ ? (discovered_.isEmpty()
          ? QStringLiteral("No PC found. Check that it is on, that Solstice is hosting on it, and that both are on the same network.")
          : QStringLiteral("Every PC on this network is already added."))
        : QStringLiteral("Search the network for PCs running Solstice."), QStringLiteral("muted"), netCard);
    hint->setWordWrap(true);
    netRows->addWidget(hint);
  }
  pcsLayout_->addWidget(netCard);
  pcsLayout_->addStretch(1);
  restoreFocusMemory(pcsContent_);
  refreshPadBar();
}

void MainWindow::showPcMenu() {
  QMenu menu(this);
  menu.setWindowFlags(menu.windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
  menu.setAttribute(Qt::WA_TranslucentBackground, true);
  if (config_->hosts.isEmpty()) {
    QAction *empty = menu.addAction(QStringLiteral("No PC saved yet."));
    empty->setEnabled(false);
  }
  for (const Host &host : config_->hosts) {
    auto *action = new QWidgetAction(&menu);
    auto *item = Theme::button(QString(), QStringLiteral("pcmenuitem"), &menu);
    item->setMinimumWidth(300);
    auto *row = new QHBoxLayout(item);
    row->setContentsMargins(10, 8, 10, 8);
    row->setSpacing(10);
    auto *mark = new Theme::SunMark(item);
    const int answer = answers_.value(host.id, 0);
    mark->setState(answer == 1 ? 1 : answer == 2 ? 0 : -1);
    auto *name = Theme::label(host.name, QStringLiteral("rowTitle"), item);
    auto *address = Theme::label(host.address, QStringLiteral("muted"), item);
    row->addWidget(mark);
    row->addWidget(name);
    row->addStretch();
    row->addWidget(address);
    if (host.id == config_->hostId) {
      auto *current = Theme::label(QStringLiteral("Current"), QString(), item);
      current->setStyleSheet(QStringLiteral("color: %1; font-weight: 700;").arg(Theme::AccentDeep.name()));
      row->addWidget(current);
    }
    action->setDefaultWidget(item);
    menu.addAction(action);
    const QString hostId = host.id;
    connect(item, &QPushButton::clicked, &menu, [this, &menu, hostId]() {
      menu.close();
      if (config_->hostId == hostId) return;
      config_->hostId = hostId;
      config_->save();
      answersAt_.remove(hostId);
      const Host *switched = config_->hostById(hostId);
      notify(QStringLiteral("Switched to %1.").arg(switched ? switched->name : QString()));
      rebuildAll();
      probeHostAnswer(hostId, true);
    });
  }
  if (!config_->hosts.isEmpty()) {
    menu.addSeparator();
    QAction *manage = menu.addAction(QStringLiteral("Manage PCs…"));
    connect(manage, &QAction::triggered, this, [this]() { showPcs(); });
  }
  pcChip_->setProperty("open", true);
  pcChip_->style()->unpolish(pcChip_);
  pcChip_->style()->polish(pcChip_);
  menu.exec(pcChip_->mapToGlobal(QPoint(0, pcChip_->height() + 6)));
  pcChip_->setProperty("open", false);
  pcChip_->style()->unpolish(pcChip_);
  pcChip_->style()->polish(pcChip_);
}

void MainWindow::addHostDialog() {
  Theme::Sheet sheet(this);
  sheet.setSheetTitle(QStringLiteral("Add a PC by address"));
  auto addField = [&](const QString &title, const QString &placeholder, const QString &value) {
    auto *label = Theme::label(title, QStringLiteral("rowTitle"), &sheet);
    auto *edit = new QLineEdit(&sheet);
    edit->setPlaceholderText(placeholder);
    edit->setText(value);
    sheet.content()->addWidget(label);
    sheet.content()->addWidget(edit);
    return edit;
  };
  auto *address = addField(QStringLiteral("Address"), QStringLiteral("192.168.1.20"), QString());
  auto *name = addField(QStringLiteral("Name"), QStringLiteral("Living room PC"), QString());
  auto *mac = addField(QStringLiteral("MAC address"), QStringLiteral("3C:7C:3F:1A:2B:9D"), QString());
  auto *hint = Theme::label(QStringLiteral("The MAC address is only needed to wake a sleeping PC from here. A PC found on your network comes with it."),
                            QStringLiteral("muted"), &sheet);
  hint->setWordWrap(true);
  sheet.content()->addWidget(hint);
  auto *errorLabel = Theme::label(QString(), QStringLiteral("muted"), &sheet);
  errorLabel->setWordWrap(true);
  errorLabel->hide();
  sheet.content()->addWidget(errorLabel);
  auto *cancel = Theme::button(QStringLiteral("Cancel"), QString(), &sheet);
  auto *save = Theme::button(QStringLiteral("Save"), QStringLiteral("primary"), &sheet);
  connect(cancel, &QPushButton::clicked, &sheet, &QDialog::reject);
  for (QLineEdit *field : {address, name, mac}) connect(field, &QLineEdit::returnPressed, save, &QPushButton::click);
  bool added = false;
  connect(save, &QPushButton::clicked, &sheet, [&]() {
    QString error;
    if (!config_->upsertHost(QString(), name->text(), address->text(), mac->text(), QString(), &error)) {
      errorLabel->setText(error);
      errorLabel->show();
      return;
    }
    added = true;
    sheet.accept();
  });
  sheet.actions()->addWidget(cancel);
  sheet.actions()->addWidget(save);
  sheet.exec();
  if (added) {
    notify(QStringLiteral("PC added."));
    rebuildAll();
    showLibrary();
  }
}

void MainWindow::editHostDialog(const QString &hostId) {
  Host *host = config_->hostById(hostId);
  if (!host) return;
  Theme::Sheet sheet(this);
  sheet.setSheetTitle(QStringLiteral("Edit PC"));
  auto addField = [&](const QString &title, const QString &value) {
    auto *label = Theme::label(title, QStringLiteral("rowTitle"), &sheet);
    auto *edit = new QLineEdit(&sheet);
    edit->setText(value);
    sheet.content()->addWidget(label);
    sheet.content()->addWidget(edit);
    return edit;
  };
  auto *name = addField(QStringLiteral("Name"), host->name);
  auto *address = addField(QStringLiteral("Address"), host->address);
  auto *mac = addField(QStringLiteral("MAC address"), host->mac);
  auto *errorLabel = Theme::label(QString(), QStringLiteral("muted"), &sheet);
  errorLabel->setWordWrap(true);
  errorLabel->hide();
  sheet.content()->addWidget(errorLabel);
  auto *cancel = Theme::button(QStringLiteral("Cancel"), QString(), &sheet);
  auto *save = Theme::button(QStringLiteral("Save"), QStringLiteral("primary"), &sheet);
  connect(cancel, &QPushButton::clicked, &sheet, &QDialog::reject);
  for (QLineEdit *field : {name, address, mac}) connect(field, &QLineEdit::returnPressed, save, &QPushButton::click);
  const QString uid = host->uid;
  bool saved = false;
  connect(save, &QPushButton::clicked, &sheet, [&]() {
    QString error;
    if (!config_->upsertHost(hostId, name->text(), address->text(), mac->text(), uid, &error)) {
      errorLabel->setText(error);
      errorLabel->show();
      return;
    }
    saved = true;
    sheet.accept();
  });
  sheet.actions()->addWidget(cancel);
  sheet.actions()->addWidget(save);
  sheet.exec();
  if (saved) rebuildAll();
}

void MainWindow::discoverHosts() {
  if (discoveryRunning_) return;
  discovered_.clear();
  discoveryRunning_ = true;
  discoveryDone_ = false;
  notify(QStringLiteral("Looking for PCs on your network…"));
  if (stack_->currentIndex() == pcsIndex_) rebuildPcs();
  if (stack_->currentIndex() == libraryIndex_) rebuildLibrary();
  engine_->discover();
}

void MainWindow::pairHost(const QString &hostId) {
  Host *host = config_->hostById(hostId);
  if (!host) return;
  pairingHostId_ = hostId;
  engine_->pair(host->address);
}

void MainWindow::testConnection(const QString &address) {
  notify(QStringLiteral("Testing %1…").arg(address));
  engine_->testConnection(address, [this, address](bool ok, int, const QString &message) {
    notify(message, !ok);
    Host *host = nullptr;
    for (Host &candidate : config_->hosts) if (candidate.address == address) host = &candidate;
    if (host) {
      answers_[host->id] = ok ? 1 : 2;
      answersAt_[host->id] = QDateTime::currentMSecsSinceEpoch();
      refreshTopBar();
      rebuildLibrary();
      rebuildPcs();
    }
  });
}

void MainWindow::wakeHost(const QString &hostId) {
  Host *host = config_->hostById(hostId);
  if (!host) return;
  if (host->mac.trimmed().isEmpty()) {
    notify(QStringLiteral("Save the PC's MAC address first."), true);
    return;
  }
  wakingHostId_ = hostId;
  pendingWakeApp_.clear();
  notify(QStringLiteral("Sending the wake packet to %1…").arg(host->name));
  engine_->wake(host->address, host->mac);
}

// ---- a game's choices, in sheets ---------------------------------------------------------------

void MainWindow::showGameQualitySheet(const QString &name) {
  Host *host = config_->selectedHost();
  if (!host) return;
  auto *sheet = new Theme::Sheet(this);
  sheet->setAttribute(Qt::WA_DeleteOnClose);
  sheet->setSheetTitle(QStringLiteral("Quality for %1").arg(name));
  auto *lead = Theme::label(QStringLiteral("The engine's own settings, or one of the presets kept in Settings. A game's choice wins over this PC's default."),
                            QStringLiteral("muted"), sheet);
  lead->setWordWrap(true);
  sheet->content()->addWidget(lead);
  const QString own = config_->gamePresets.value(host->id).value(name);
  const QString hostId = host->id;
  struct Choice { QString mode; QString title; QString hint; };
  const QList<Choice> choices = {
    {QString(), QStringLiteral("Automatic"), QStringLiteral("Follow this PC's default and dock switching")},
    {QStringLiteral("handheld"), QStringLiteral("Handheld"), qualityText(QStringLiteral("handheld"))},
    {QStringLiteral("docked"), QStringLiteral("Docked"), qualityText(QStringLiteral("docked"))},
    {QStringLiteral("custom"), QStringLiteral("Custom"), qualityText(QStringLiteral("custom"))},
  };
  for (const Choice &choice : choices) {
    const bool chosen = own == choice.mode;
    auto *button = Theme::optionButton(choice.title + (chosen ? QStringLiteral("  \u2713") : QString()), choice.hint, sheet);
    button->setObjectName(QStringLiteral("choice"));
    if (chosen) button->setProperty("on", true);
    connect(button, &QPushButton::clicked, this, [this, sheet, hostId, name, mode = choice.mode]() {
      if (mode.isEmpty()) {
        if (config_->gamePresets.contains(hostId)) config_->gamePresets[hostId].remove(name);
      } else {
        config_->gamePresets[hostId][name] = mode;
      }
      config_->save();
      sheet->accept();
      notify(QStringLiteral("Quality for %1: %2").arg(name, presetLabel(mode)));
      rebuildDetail();
      rebuildLibrary();
    });
    sheet->content()->addWidget(button);
  }
  auto *close = Theme::button(QStringLiteral("Close"), QString(), sheet);
  connect(close, &QPushButton::clicked, sheet, &QDialog::reject);
  sheet->actions()->addWidget(close);
  sheet->open();
}

void MainWindow::showGameInputSheet(const QString &name) {
  Host *host = config_->selectedHost();
  if (!host) return;
  auto *sheet = new Theme::Sheet(this);
  sheet->setAttribute(Qt::WA_DeleteOnClose);
  sheet->setSheetTitle(QStringLiteral("Controls for %1").arg(name));
  auto *lead = Theme::label(QStringLiteral("How the Deck's controls are sent when %1 starts on %2. Saved for this game and PC; without its own choices it keeps using %2's Controls.")
      .arg(name, host->name), QStringLiteral("muted"), sheet);
  lead->setWordWrap(true);
  sheet->content()->addWidget(lead);
  const bool hadOwn = config_->gameInputs.value(host->id).contains(name);
  InputChoice input = hadOwn ? config_->gameInputs.value(host->id).value(name) : config_->hostInput(host->id);
  const QString hostId = host->id;
  auto save = [this, hostId, name](const InputChoice &choice) {
    config_->gameInputs[hostId][name] = choice;
    config_->save();
  };
  auto *swap = new Theme::Switch(sheet);
  swap->setChecked(input.swapButtons);
  sheet->content()->addWidget(Theme::row(QStringLiteral("Swap A and B, X and Y"),
                                          QStringLiteral("For games that show the buttons the other way round."), swap, sheet));
  auto *keys = new QComboBox(sheet);
  keys->addItems({QStringLiteral("In fullscreen"), QStringLiteral("Always"), QStringLiteral("Never")});
  keys->setCurrentText(systemKeysLabel(input.captureSystemKeys));
  sheet->content()->addWidget(Theme::row(QStringLiteral("Send system keys"),
                                          QStringLiteral("Alt + Tab and the like go to the PC."), keys, sheet));
  auto *absolute = new Theme::Switch(sheet);
  absolute->setChecked(input.absoluteMouse);
  sheet->content()->addWidget(Theme::row(QStringLiteral("Absolute mouse"), QStringLiteral("Better for desktops, worse for shooters."),
                                          absolute, sheet));
  connect(swap, &Theme::Switch::toggled, this, [save, swap, keys, absolute](bool) {
    save(InputChoice{swap->isChecked(), systemKeysValue(keys->currentText()), absolute->isChecked()});
  });
  connect(keys, QOverload<int>::of(&QComboBox::activated), this, [save, swap, keys, absolute](int) {
    save(InputChoice{swap->isChecked(), systemKeysValue(keys->currentText()), absolute->isChecked()});
  });
  connect(absolute, &Theme::Switch::toggled, this, [save, swap, keys, absolute](bool) {
    save(InputChoice{swap->isChecked(), systemKeysValue(keys->currentText()), absolute->isChecked()});
  });
  if (hadOwn) {
    auto *reset = Theme::button(QStringLiteral("Use this PC's controls"), QString(), sheet);
    connect(reset, &QPushButton::clicked, this, [this, sheet, hostId, name]() {
      if (config_->gameInputs.contains(hostId)) config_->gameInputs[hostId].remove(name);
      config_->save();
      sheet->accept();
      rebuildDetail();
    });
    sheet->actions()->addWidget(reset);
  }
  auto *done = Theme::button(QStringLiteral("Done"), QStringLiteral("primary"), sheet);
  connect(done, &QPushButton::clicked, sheet, &QDialog::accept);
  sheet->actions()->addWidget(done);
  connect(sheet, &QDialog::finished, this, [this]() {
    if (!detailGame_.isEmpty()) rebuildDetail();
  });
  sheet->open();
}

void MainWindow::showGameCommandSheet(const QString &name) {
  Host *host = config_->selectedHost();
  if (!host) return;
  auto *sheet = new Theme::Sheet(this);
  sheet->setAttribute(Qt::WA_DeleteOnClose);
  sheet->setSheetTitle(QStringLiteral("Launch command for %1").arg(name));
  auto *lead = Theme::label(QStringLiteral("What Solstice sends to the streaming engine when starting %1. Use the name your PC's app list has for this game, or leave it empty to stream under %1.")
      .arg(name), QStringLiteral("muted"), sheet);
  lead->setWordWrap(true);
  sheet->content()->addWidget(lead);
  const QString hostId = host->id;
  const bool hadOwn = config_->gameCommands.value(hostId).contains(name);
  auto *edit = new QLineEdit(sheet);
  edit->setPlaceholderText(name);
  edit->setText(config_->gameCommands.value(hostId).value(name));
  sheet->content()->addWidget(edit);
  if (hadOwn) {
    auto *reset = Theme::button(QStringLiteral("Use the game's name"), QString(), sheet);
    connect(reset, &QPushButton::clicked, this, [this, sheet, hostId, name]() {
      if (config_->gameCommands.contains(hostId)) config_->gameCommands[hostId].remove(name);
      config_->save();
      sheet->accept();
      rebuildDetail();
    });
    sheet->actions()->addWidget(reset);
  }
  auto *cancel = Theme::button(QStringLiteral("Cancel"), QString(), sheet);
  connect(cancel, &QPushButton::clicked, sheet, &QDialog::reject);
  auto *save = Theme::button(QStringLiteral("Save"), QStringLiteral("primary"), sheet);
  connect(save, &QPushButton::clicked, this, [this, sheet, hostId, name, edit]() {
    const QString value = edit->text().trimmed();
    if (value.isEmpty()) {
      if (config_->gameCommands.contains(hostId)) config_->gameCommands[hostId].remove(name);
    } else {
      config_->gameCommands[hostId][name] = value;
    }
    config_->save();
    sheet->accept();
    notify(QStringLiteral("Launch command saved."));
    rebuildDetail();
  });
  sheet->actions()->addWidget(cancel);
  sheet->actions()->addWidget(save);
  connect(edit, &QLineEdit::returnPressed, save, &QPushButton::click);
  sheet->open();
}

void MainWindow::showDeckCoverSheet(const QString &name) {
  Host *host = config_->selectedHost();
  if (!host) return;
  const QString hostId = host->id;
  auto *sheet = new Theme::Sheet(this, true);
  sheet->setAttribute(Qt::WA_DeleteOnClose);
  sheet->setSheetTitle(QStringLiteral("A cover for %1").arg(name));
  auto *searchRow = new QWidget(sheet);
  searchRow->setObjectName(QStringLiteral("transparent"));
  auto *searchLayout = new QHBoxLayout(searchRow);
  searchLayout->setContentsMargins(0, 0, 0, 0);
  searchLayout->setSpacing(8);
  auto *query = new QLineEdit(searchRow);
  query->setText(name);
  query->setPlaceholderText(name);
  auto *search = Theme::button(QStringLiteral("Search"), QStringLiteral("primary"), searchRow);
  searchLayout->addWidget(query, 1);
  searchLayout->addWidget(search);
  sheet->content()->addWidget(searchRow);
  const QString currentCover = config_->covers.value(hostId).value(name);
  const bool ownCover = !currentCover.isEmpty() && QFileInfo::exists(currentCover);
  auto *status = Theme::label(ownCover ? QStringLiteral("Using a cover chosen on this Deck.")
                                       : QStringLiteral("Using the picture the PC sends."),
                              QStringLiteral("muted"), sheet);
  status->setWordWrap(true);
  sheet->content()->addWidget(status);
  auto *scroll = new QScrollArea(sheet);
  scroll->setWidgetResizable(true);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  auto *results = new QWidget(scroll);
  results->setObjectName(QStringLiteral("transparent"));
  new FlowLayout(results, 0, 12, 14);
  scroll->setWidget(results);
  sheet->content()->addWidget(scroll, 1);

  auto busy = std::make_shared<bool>(false);
  auto urls = std::make_shared<QHash<QString, QString>>();
  QPointer<Theme::Sheet> sheetPtr(sheet);
  QPointer<QLabel> statusPtr(status);
  QPointer<QWidget> resultsPtr(results);
  auto applyCover = [this, hostId, name, sheetPtr](const QByteArray &data) {
    QString error;
    const QString saved = Covers::saveCover(hostId, name, data, &error);
    if (saved.isEmpty()) {
      notify(QStringLiteral("The picture could not be used: %1.").arg(error), true);
      return false;
    }
    const QString before = config_->covers.value(hostId).value(name);
    config_->covers[hostId][name] = saved;
    config_->save();
    if (!before.isEmpty() && before != saved) QFile::remove(before);
    notify(QStringLiteral("Cover saved."));
    if (sheetPtr) sheetPtr->accept();
    rebuildDetail();
    rebuildLibrary();
    return true;
  };
  auto perform = [this, applyCover, name, sheetPtr, resultsPtr, statusPtr, busy, urls](const QString &text) {
    if (*busy || !sheetPtr || !resultsPtr || !statusPtr) return;
    *busy = true;
    statusPtr->setText(QStringLiteral("Looking for covers…"));
    QLayout *layout = resultsPtr->layout();
    while (QLayoutItem *item = layout->takeAt(0)) {
      if (QWidget *widget = item->widget()) widget->deleteLater();
      delete item;
    }
    urls->clear();
    QApplication::processEvents();
    const QString typed = text.trimmed().isEmpty() ? name : text.trimmed().left(100);
    const QList<Covers::DbDetail> found = Covers::dbSearch(typed);
    *busy = false;
    if (!sheetPtr || !resultsPtr || !statusPtr) return;
    if (found.isEmpty()) {
      statusPtr->setText(QStringLiteral("No covers were found. Try another name, or choose a picture from this Deck."));
      return;
    }
    statusPtr->setText(QStringLiteral("Pick the cover to use."));
    for (const Covers::DbDetail &choice : found) {
      urls->insert(choice.key, choice.url);
      auto *tile = new QToolButton(resultsPtr);
      tile->setObjectName(QStringLiteral("coverchoice"));
      tile->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
      tile->setIconSize(QSize(112, 168));
      tile->setFixedSize(132, 228);
      tile->setText(choice.name + (choice.year.isEmpty() ? QString() : QStringLiteral("\n%1").arg(choice.year)));
      tile->setToolTip(choice.name);
      tile->setCursor(Qt::PointingHandCursor);
      QPointer<QToolButton> guard(tile);
      QNetworkRequest request{QUrl(choice.thumb)};
      request.setRawHeader("User-Agent", "solstice-native");
      QNetworkReply *reply = network_->get(request);
      connect(reply, &QNetworkReply::finished, this, [reply, guard]() {
        reply->deleteLater();
        if (!guard || reply->error() != QNetworkReply::NoError) return;
        QPixmap pixmap;
        if (pixmap.loadFromData(reply->readAll())) {
          guard->setIcon(QIcon(pixmap.scaled(QSize(112, 168), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation)));
        }
      });
      connect(tile, &QToolButton::clicked, this, [this, urls, key = choice.key, applyCover, statusPtr]() {
        const QString url = urls->value(key);
        if (url.isEmpty()) return;
        if (statusPtr) statusPtr->setText(QStringLiteral("Saving the cover…"));
        QApplication::processEvents();
        const Covers::WebResult picture = Covers::httpGetText(url, 20000, 24 * 1024 * 1024);
        if (!picture.ok) {
          notify(QStringLiteral("The picture could not be used: %1.")
                   .arg(picture.error.isEmpty() ? QStringLiteral("the download failed") : picture.error), true);
          if (statusPtr) statusPtr->setText(QStringLiteral("Pick the cover to use."));
          return;
        }
        applyCover(picture.body);
      });
      layout->addWidget(tile);
    }
  };
  connect(search, &QPushButton::clicked, this, [perform, query]() { perform(query->text()); });
  connect(query, &QLineEdit::returnPressed, this, [perform, query]() { perform(query->text()); });

  auto *chooseFile = Theme::button(QStringLiteral("Choose a file…"), QString(), sheet);
  connect(chooseFile, &QPushButton::clicked, this, [this, sheet, applyCover]() {
    const QString file = QFileDialog::getOpenFileName(sheet, QStringLiteral("Choose a cover"), QString(),
                                                      QStringLiteral("Pictures (*.png *.jpg *.jpeg)"));
    if (file.isEmpty()) return;
    const QString suffix = QFileInfo(file).suffix().toLower();
    if (suffix != QLatin1String("png") && suffix != QLatin1String("jpg") && suffix != QLatin1String("jpeg")) {
      notify(QStringLiteral("Choose a PNG or JPEG picture."), true);
      return;
    }
    QFile picture(file);
    if (!picture.open(QIODevice::ReadOnly)) {
      notify(QStringLiteral("That picture could not be read."), true);
      return;
    }
    applyCover(picture.readAll());
  });
  sheet->actions()->addWidget(chooseFile);
  auto *reset = Theme::button(QStringLiteral("Reset to the PC's picture"), QString(), sheet);
  reset->setEnabled(!config_->covers.value(hostId).value(name).isEmpty());
  reset->setToolTip(reset->isEnabled() ? QStringLiteral("Show the cover the PC sends for this game again.")
                                       : QStringLiteral("Already using the picture the PC sends."));
  connect(reset, &QPushButton::clicked, this, [this, sheetPtr, hostId, name]() {
    const QString previous = config_->covers.value(hostId).value(name);
    if (config_->covers.contains(hostId)) {
      config_->covers[hostId].remove(name);
      if (config_->covers.value(hostId).isEmpty()) config_->covers.remove(hostId);
    }
    config_->save();
    if (!previous.isEmpty()) QFile::remove(previous);
    notify(QStringLiteral("Using the picture the PC sends."));
    if (sheetPtr) sheetPtr->accept();
    rebuildDetail();
    rebuildLibrary();
  });
  sheet->actions()->addWidget(reset);
  auto *close = Theme::button(QStringLiteral("Close"), QString(), sheet);
  connect(close, &QPushButton::clicked, sheet, &QDialog::reject);
  sheet->actions()->addWidget(close);
  sheet->open();
  QTimer::singleShot(0, this, [perform, name]() { perform(name); });
}

void MainWindow::askConfirm(const QString &title, const QString &text, const QString &label, bool danger,
                            std::function<void()> accept) {
  auto *sheet = new Theme::Sheet(this);
  sheet->setAttribute(Qt::WA_DeleteOnClose);
  sheet->setSheetTitle(title);
  auto *body = Theme::label(text, QStringLiteral("muted"), sheet);
  body->setWordWrap(true);
  sheet->content()->addWidget(body);
  auto *cancel = Theme::button(QStringLiteral("Cancel"), QString(), sheet);
  cancel->setProperty("first", true);
  connect(cancel, &QPushButton::clicked, sheet, &QDialog::reject);
  auto *confirm = Theme::button(label, danger ? QStringLiteral("danger") : QStringLiteral("primary"), sheet);
  connect(confirm, &QPushButton::clicked, sheet, [sheet, accept]() {
    sheet->accept();
    if (accept) accept();
  });
  sheet->actions()->addWidget(cancel);
  sheet->actions()->addWidget(confirm);
  sheet->open();
}

// A list of choices in a sheet, the current one marked, and a field where a
// value of one's own makes sense.
void MainWindow::chooseValue(const QString &title, const QList<QPair<QString, QString>> &options, const QString &current,
                             std::function<void(const QString &)> picked, const QString &customHint,
                             std::function<QString(const QString &)> parseCustom) {
  auto *sheet = new Theme::Sheet(this);
  sheet->setAttribute(Qt::WA_DeleteOnClose);
  sheet->setSheetTitle(title);
  QList<QPair<QString, QString>> all;
  bool listed = false;
  for (const auto &option : options) {
    if (option.first == current) listed = true;
  }
  if (!listed && !current.isEmpty()) all.append({current, current});
  all.append(options);
  for (const auto &option : all) {
    const bool chosen = option.first == current;
    auto *button = new QPushButton(sheet);
    button->setObjectName(QStringLiteral("choice"));
    button->setProperty("on", chosen);
    button->setCursor(Qt::PointingHandCursor);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setMinimumHeight(44);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto *row = new QHBoxLayout(button);
    row->setContentsMargins(16, 8, 16, 8);
    auto *text = Theme::label(option.second, chosen ? QStringLiteral("rowTitle") : QString(), button);
    text->setWordWrap(true);
    text->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    row->addWidget(text, 1);
    if (chosen) {
      auto *mark = new QLabel(button);
      mark->setPixmap(Theme::icon(QStringLiteral("check"), Theme::Accent, 18).pixmap(18, 18));
      mark->setAttribute(Qt::WA_TransparentForMouseEvents, true);
      row->addWidget(mark);
    }
    connect(button, &QPushButton::clicked, this, [sheet, option, picked]() {
      sheet->accept();
      if (picked) picked(option.first);
    });
    sheet->content()->addWidget(button);
  }
  if (!customHint.isEmpty() && parseCustom) {
    auto *own = new QWidget(sheet);
    own->setObjectName(QStringLiteral("transparent"));
    auto *line = new QHBoxLayout(own);
    line->setContentsMargins(0, 8, 0, 0);
    line->setSpacing(8);
    auto *edit = new QLineEdit(own);
    edit->setObjectName(QStringLiteral("rowTitle"));
    edit->setPlaceholderText(customHint);
    edit->setAccessibleName(customHint);
    auto *use = Theme::button(QStringLiteral("Use it"), QString(), own);
    connect(edit, &QLineEdit::returnPressed, use, &QPushButton::click);
    connect(use, &QPushButton::clicked, this, [this, sheet, edit, parseCustom, picked]() {
      const QString value = parseCustom(edit->text());
      if (value.isEmpty()) {
        notify(QStringLiteral("That value cannot be used here."), true);
        return;
      }
      sheet->accept();
      if (picked) picked(value);
    });
    line->addWidget(edit, 1);
    line->addWidget(use);
    sheet->content()->addWidget(own);
  }
  auto *close = Theme::button(QStringLiteral("Close"), QString(), sheet);
  connect(close, &QPushButton::clicked, sheet, &QDialog::reject);
  sheet->actions()->addWidget(close);
  sheet->open();
}

void MainWindow::openQualityPicker(const QString &mode, const QString &field) {
  const Preset preset = config_->preset(mode);
  const QString which = presetLabel(mode);
  auto apply = [this, mode, field](const QString &value) {
    Preset changed = config_->preset(mode);
    if (field == QLatin1String("resolution")) changed.resolution = value;
    else if (field == QLatin1String("fps")) changed.fps = value.toInt();
    else if (field == QLatin1String("bitrate")) changed.bitrate = value.toInt();
    else if (field == QLatin1String("videoCodec")) changed.videoCodec = value;
    config_->presets[mode] = changed;
    config_->save();
    rebuildSettingsPane();
    rebuildLibrary();
  };
  if (field == QLatin1String("resolution")) {
    chooseValue(which + QStringLiteral(" resolution"),
                {{QStringLiteral("1280x800"), QStringLiteral("1280 \u00d7 800 — The Deck's own screen")},
                 {QStringLiteral("1920x1080"), QStringLiteral("1920 \u00d7 1080")},
                 {QStringLiteral("1920x1200"), QStringLiteral("1920 \u00d7 1200")},
                 {QStringLiteral("2560x1440"), QStringLiteral("2560 \u00d7 1440")},
                 {QStringLiteral("3840x2160"), QStringLiteral("3840 \u00d7 2160 — 4K")}},
                preset.resolution, apply, QStringLiteral("1600x900"),
                [](const QString &text) {
                  const auto match = QRegularExpression(QStringLiteral("^\\s*(\\d{3,5})\\s*[x\u00d7]\\s*(\\d{3,5})\\s*$"),
                                                        QRegularExpression::CaseInsensitiveOption).match(text);
                  return match.hasMatch() ? match.captured(1) + QStringLiteral("x") + match.captured(2) : QString();
                });
    return;
  }
  if (field == QLatin1String("fps")) {
    QList<QPair<QString, QString>> options;
    for (int rate : {30, 40, 60, 90, 120}) options.append({QString::number(rate), QStringLiteral("%1 FPS").arg(rate)});
    chooseValue(which + QStringLiteral(" frame rate"), options, QString::number(preset.fps), apply, QStringLiteral("75"),
                [](const QString &text) {
                  bool ok = false;
                  const int value = text.trimmed().toInt(&ok);
                  return ok && value > 0 && value <= 480 ? QString::number(value) : QString();
                });
    return;
  }
  if (field == QLatin1String("bitrate")) {
    QList<QPair<QString, QString>> options;
    for (int mbps : {10, 15, 20, 30, 50, 80, 120, 150}) {
      options.append({QString::number(mbps * 1000), QStringLiteral("%1 Mbps").arg(mbps)});
    }
    chooseValue(which + QStringLiteral(" bitrate"), options, QString::number(preset.bitrate), apply,
                QStringLiteral("Mbps, for example 25"), [](const QString &text) {
                  bool ok = false;
                  const double mbps = text.trimmed().toDouble(&ok);
                  const int value = ok ? qRound(mbps * 1000) : 0;
                  return value > 0 ? QString::number(value) : QString();
                });
    return;
  }
  if (field == QLatin1String("videoCodec")) {
    chooseValue(which + QStringLiteral(" video codec"),
                {{QStringLiteral("auto"), QStringLiteral("Automatic")},
                 {QStringLiteral("H.264"), QStringLiteral("H.264")},
                 {QStringLiteral("HEVC"), QStringLiteral("HEVC")},
                 {QStringLiteral("AV1"), QStringLiteral("AV1")}},
                preset.videoCodec, apply);
  }
}

// ---- the settings panes ------------------------------------------------------------------------

void MainWindow::rebuildSettingsPane() {
  if (!settingsBodyLayout_) return;
  if (rebuildingSettings_) {
    settingsRebuildQueued_ = true;
    return;
  }
  rebuildingSettings_ = true;
  auto done = qScopeGuard([this]() {
    rebuildingSettings_ = false;
    if (settingsRebuildQueued_) {
      settingsRebuildQueued_ = false;
      QTimer::singleShot(0, this, [this]() {
        if (settingsBodyLayout_ && stack_ && stack_->currentIndex() == settingsIndex_) rebuildSettingsPane();
      });
      return;
    }
    restoreFocusMemory(settingsBody_);
  });
  settingsBodyLayout_->setAlignment(Qt::AlignTop);
  clearLayout(settingsBodyLayout_);
  statsOnStart_ = nullptr;
  confirmQuit_ = nullptr;
  diagnosticsText_ = nullptr;
  engineInfo_ = nullptr;
  updateStatus_ = nullptr;
  updateDownload_ = nullptr;
  for (auto it = paneButtons_.begin(); it != paneButtons_.end(); ++it) {
    const bool on = it.key() == settingsPane_;
    it.value()->setProperty("on", on);
    it.value()->setIcon(Theme::badgeIcon(paneIconName(it.key()), pastelForPane(it.key()), 34));
    it.value()->setIconSize(QSize(34, 34));
    it.value()->style()->unpolish(it.value());
    it.value()->style()->polish(it.value());
  }
  auto *body = settingsBody_;

  if (settingsPane_ == QLatin1String("quality")) {
    settingsBodyLayout_->addWidget(Theme::label(QStringLiteral("Stream quality"), QStringLiteral("section"), body));
    auto *lead = Theme::label(QStringLiteral("Each saved PC keeps its own default stream quality choice, set from the PCs screen. A game's own choice wins over its PC's default."), QStringLiteral("muted"), body);
    lead->setWordWrap(true);
    settingsBodyLayout_->addWidget(lead);
    auto *quiet = Theme::label(QStringLiteral("Docking or undocking the Deck during a stream switches between Handheld and Docked when that choice is in effect. A game with its own choice keeps it."),
                               QStringLiteral("muted"), body);
    quiet->setWordWrap(true);
    settingsBodyLayout_->addWidget(quiet);

    settingsBodyLayout_->addSpacing(4);
    settingsBodyLayout_->addWidget(Theme::label(QStringLiteral("Presets"), QStringLiteral("subhead"), body));
    for (const QString &mode : {QStringLiteral("handheld"), QStringLiteral("docked"), QStringLiteral("custom")}) {
      const Preset preset = config_->preset(mode);
      QVBoxLayout *rows = nullptr;
      QFrame *card = makeCard(body, &rows, 20, 14, 0);
      rows->addWidget(Theme::label(presetLabel(mode), QStringLiteral("subhead"), card));
      auto addPick = [&](const QString &title, const QString &value, const QString &field) {
        auto *pick = Theme::button(value + QStringLiteral("  \u203a"), QStringLiteral("pick"), card);
        connect(pick, &QPushButton::clicked, this, [this, mode, field]() { openQualityPicker(mode, field); });
        rows->addWidget(Theme::row(title, QString(), pick, card));
      };
      addPick(QStringLiteral("Resolution"), displayResolution(preset.resolution), QStringLiteral("resolution"));
      addPick(QStringLiteral("Frame rate"), QStringLiteral("%1 FPS").arg(preset.fps), QStringLiteral("fps"));
      addPick(QStringLiteral("Bitrate"), QStringLiteral("%1 Mbps").arg(qMax(1, qRound(preset.bitrate / 1000.0))), QStringLiteral("bitrate"));
      addPick(QStringLiteral("Video codec"), preset.videoCodec == QLatin1String("auto") ? QStringLiteral("Automatic") : preset.videoCodec,
              QStringLiteral("videoCodec"));
      auto *hdr = new Theme::Switch(card);
      hdr->setChecked(preset.hdr);
      connect(hdr, &Theme::Switch::toggled, this, [this, mode](bool on) {
        Preset changed = config_->preset(mode);
        changed.hdr = on;
        config_->presets[mode] = changed;
        config_->save();
        rebuildLibrary();
      });
      rows->addWidget(Theme::row(QStringLiteral("HDR"), QString(), hdr, card));
      settingsBodyLayout_->addWidget(card);
    }
    return;
  }

  if (settingsPane_ == QLatin1String("controls")) {
    settingsBodyLayout_->addWidget(Theme::label(QStringLiteral("Controls"), QStringLiteral("section"), body));
    Host *host = config_->selectedHost();
    if (!host) {
      auto *hint = Theme::label(QStringLiteral("These are kept for each PC. Add one first."), QStringLiteral("muted"), body);
      hint->setWordWrap(true);
      settingsBodyLayout_->addWidget(hint);
      return;
    }
    auto *lead = Theme::label(QStringLiteral("How this Deck's controls reach %1. Used from the next stream on.").arg(host->name),
                              QStringLiteral("muted"), body);
    lead->setWordWrap(true);
    settingsBodyLayout_->addWidget(lead);
    QVBoxLayout *rows = nullptr;
    QFrame *card = makeCard(body, &rows, 20, 8, 0);
    const InputChoice input = config_->hostInput(host->id);
    const QString hostId = host->id;
    auto *swap = new Theme::Switch(card);
    swap->setChecked(input.swapButtons);
    connect(swap, &Theme::Switch::toggled, this, [this, hostId](bool on) {
      Host *target = config_->hostById(hostId);
      if (!target) return;
      target->input.swapButtons = on;
      config_->save();
    });
    rows->addWidget(Theme::row(QStringLiteral("Swap A and B, X and Y"),
                               QStringLiteral("For games that show the buttons the other way round."), swap, card));
    auto *keys = Theme::button(systemKeysLabel(input.captureSystemKeys) + QStringLiteral("  \u203a"), QStringLiteral("pick"), card);
    connect(keys, &QPushButton::clicked, this, [this, hostId, current = input.captureSystemKeys]() {
      chooseValue(QStringLiteral("Send system keys"),
                  {{QStringLiteral("fullscreen"), QStringLiteral("In fullscreen")},
                   {QStringLiteral("always"), QStringLiteral("Always")},
                   {QStringLiteral("never"), QStringLiteral("Never")}},
                  current, [this, hostId](const QString &value) {
                    Host *target = config_->hostById(hostId);
                    if (!target) return;
                    target->input.captureSystemKeys = value;
                    config_->save();
                    rebuildSettingsPane();
                  });
    });
    rows->addWidget(Theme::row(QStringLiteral("Send system keys"),
                               QStringLiteral("Alt + Tab and the like go to the PC."), keys, card));
    auto *absolute = new Theme::Switch(card);
    absolute->setChecked(input.absoluteMouse);
    connect(absolute, &Theme::Switch::toggled, this, [this, hostId](bool on) {
      Host *target = config_->hostById(hostId);
      if (!target) return;
      target->input.absoluteMouse = on;
      config_->save();
    });
    rows->addWidget(Theme::row(QStringLiteral("Absolute mouse"),
                               QStringLiteral("Better for desktops, worse for shooters."), absolute, card));
    auto *test = Theme::button(QStringLiteral("Test connection"), QString(), card);
    connect(test, &QPushButton::clicked, this, [this, address = host->address]() { testConnection(address); });
    rows->addWidget(Theme::row(QStringLiteral("Test connection"),
      QStringLiteral("Check whether %1 answers and how long a handshake takes.").arg(host->name), test, card));
    settingsBodyLayout_->addWidget(card);
    auto *quiet = Theme::label(QStringLiteral("Which controller games see is set on the PC, in Solstice's settings there. Each game can also keep its own choices of these, set from its page."),
                               QStringLiteral("muted"), body);
    quiet->setWordWrap(true);
    settingsBodyLayout_->addWidget(quiet);
    return;
  }

  if (settingsPane_ == QLatin1String("stream")) {
    settingsBodyLayout_->addWidget(Theme::label(QStringLiteral("While streaming"), QStringLiteral("section"), body));
    auto *lead = Theme::label(QStringLiteral("What appears during a stream, and how the streaming engine draws it."), QStringLiteral("muted"), body);
    lead->setWordWrap(true);
    settingsBodyLayout_->addWidget(lead);
    QVBoxLayout *streamRows = nullptr;
    QFrame *streamCard = makeCard(body, &streamRows, 20, 8, 0);
    streamRows->addWidget(Theme::row(QStringLiteral("End the stream"),
      QStringLiteral("The game stays open on the PC, to resume or quit from here."),
      Theme::padCombo({QStringLiteral("start"), QStringLiteral("select"), QStringLiteral("l1"), QStringLiteral("r1")}, streamCard), streamCard));
    streamRows->addWidget(Theme::row(QStringLiteral("Detailed stats"),
      QStringLiteral("Frame rate, delays and lost frames, drawn by the engine."),
      Theme::padCombo({QStringLiteral("select"), QStringLiteral("l1"), QStringLiteral("r1"), QStringLiteral("x")}, streamCard), streamCard));
    streamRows->addWidget(Theme::row(QStringLiteral("Paste the clipboard"),
      QStringLiteral("Type the Deck's copied text on the PC, up to 2000 characters."),
      Theme::padCombo({QStringLiteral("select"), QStringLiteral("l1"), QStringLiteral("r1"), QStringLiteral("y")}, streamCard), streamCard));
    streamRows->addWidget(Theme::row(QStringLiteral("Use the stick as a mouse"),
      QStringLiteral("Hold the button for a second, and again to go back."),
      Theme::padCombo({QStringLiteral("start")}, streamCard), streamCard));
    statsOnStart_ = new Theme::Switch(streamCard);
    statsOnStart_->setChecked(config_->statsOnStart);
    connect(statsOnStart_, &Theme::Switch::toggled, this, [this](bool on) { config_->statsOnStart = on; config_->save(); });
    streamRows->addWidget(Theme::row(QStringLiteral("Show stats on every stream"),
      QStringLiteral("Both the engine's and Solstice's own."), statsOnStart_, streamCard));
    confirmQuit_ = new Theme::Switch(streamCard);
    confirmQuit_->setChecked(config_->confirmQuit);
    connect(confirmQuit_, &Theme::Switch::toggled, this, [this](bool on) { config_->confirmQuit = on; config_->save(); });
    streamRows->addWidget(Theme::row(QStringLiteral("Confirm before quitting"),
      QStringLiteral("Ask before ending a stream or quitting the game on the PC, since the game may not have saved."), confirmQuit_, streamCard));
    settingsBodyLayout_->addWidget(streamCard);
    settingsBodyLayout_->addWidget(Theme::label(QStringLiteral("Stream options"), QStringLiteral("subhead"), body));
    QVBoxLayout *optionRows = nullptr;
    QFrame *optionsCard = makeCard(body, &optionRows, 20, 8, 0);
    auto addStreamSwitch = [&](const QString &title, const QString &hint, bool current, std::function<void(bool)> save) {
      auto *sw = new Theme::Switch(optionsCard);
      sw->setChecked(current);
      connect(sw, &Theme::Switch::toggled, this, [this, save](bool on) {
        save(on);
        config_->save();
      });
      optionRows->addWidget(Theme::row(title, hint, sw, optionsCard));
    };
    addStreamSwitch(QStringLiteral("YUV 4:4:4 colour"),
      QStringLiteral("Sharper text and colour. Needs a host and GPU that support it."),
      config_->yuv444, [this](bool on) { config_->yuv444 = on; });
    addStreamSwitch(QStringLiteral("Frame pacing"),
      QStringLiteral("Smooth uneven frame times, at the cost of a little delay."),
      config_->framePacing, [this](bool on) { config_->framePacing = on; });
    addStreamSwitch(QStringLiteral("Keep the screen awake"),
      QStringLiteral("Stop the Deck sleeping while streaming."),
      config_->keepAwake, [this](bool on) { config_->keepAwake = on; });
    addStreamSwitch(QStringLiteral("Reverse scroll direction"),
      QStringLiteral("Invert mouse wheel and touchpad scrolling."),
      config_->reverseScroll, [this](bool on) { config_->reverseScroll = on; });
    addStreamSwitch(QStringLiteral("Touchscreen as a trackpad"),
      QStringLiteral("Drag the cursor instead of tapping where you touch."),
      config_->touchscreenTrackpad, [this](bool on) { config_->touchscreenTrackpad = on; });
    addStreamSwitch(QStringLiteral("Background gamepad input"),
      QStringLiteral("Send the controller to the PC even while the stream is not in front."),
      config_->backgroundGamepad, [this](bool on) { config_->backgroundGamepad = on; });
    addStreamSwitch(QStringLiteral("Mute when not in focus"),
      QStringLiteral("Silence a stream while another window is in front."),
      config_->muteOnFocusLoss, [this](bool on) { config_->muteOnFocusLoss = on; });
    addStreamSwitch(QStringLiteral("Multiple controllers"),
      QStringLiteral("Allow more than one controller in the same stream."),
      config_->multiController, [this](bool on) { config_->multiController = on; });
    const QString audioLabel = config_->audioConfig == QLatin1String("5.1-surround") ? QStringLiteral("5.1 surround")
      : config_->audioConfig == QLatin1String("7.1-surround") ? QStringLiteral("7.1 surround") : QStringLiteral("Stereo");
    auto *audio = Theme::button(audioLabel + QStringLiteral("  \u203a"), QStringLiteral("pick"), optionsCard);
    connect(audio, &QPushButton::clicked, this, [this]() {
      chooseValue(QStringLiteral("Audio layout"),
                  {{QStringLiteral("stereo"), QStringLiteral("Stereo")},
                   {QStringLiteral("5.1-surround"), QStringLiteral("5.1 surround")},
                   {QStringLiteral("7.1-surround"), QStringLiteral("7.1 surround")}},
                  config_->audioConfig, [this](const QString &value) {
                    config_->audioConfig = value;
                    config_->save();
                    rebuildSettingsPane();
                  });
    });
    optionRows->addWidget(Theme::row(QStringLiteral("Audio"),
      QStringLiteral("How many channels the PC sends."), audio, optionsCard));
    const QString decoderLabel = config_->videoDecoder == QLatin1String("hardware") ? QStringLiteral("Hardware only")
      : config_->videoDecoder == QLatin1String("software") ? QStringLiteral("Software only") : QStringLiteral("Automatic");
    auto *decoder = Theme::button(decoderLabel + QStringLiteral("  \u203a"), QStringLiteral("pick"), optionsCard);
    connect(decoder, &QPushButton::clicked, this, [this]() {
      chooseValue(QStringLiteral("Video decoder"),
                  {{QStringLiteral("auto"), QStringLiteral("Automatic")},
                   {QStringLiteral("hardware"), QStringLiteral("Hardware only")},
                   {QStringLiteral("software"), QStringLiteral("Software only")}},
                  config_->videoDecoder, [this](const QString &value) {
                    config_->videoDecoder = value;
                    config_->save();
                    rebuildSettingsPane();
                  });
    });
    optionRows->addWidget(Theme::row(QStringLiteral("Video decoder"),
      QStringLiteral("Hardware is faster; software works on more graphics drivers."), decoder, optionsCard));
    const QString rendererLabel = config_->videoRenderer == QLatin1String("vulkan") ? QStringLiteral("Vulkan")
      : config_->videoRenderer == QLatin1String("opengl") ? QStringLiteral("OpenGL") : QStringLiteral("Automatic");
    auto *renderer = Theme::button(rendererLabel + QStringLiteral("  \u203a"), QStringLiteral("pick"), optionsCard);
    connect(renderer, &QPushButton::clicked, this, [this]() {
      chooseValue(QStringLiteral("Video renderer"),
                  {{QStringLiteral("auto"), QStringLiteral("Automatic — picks the best renderer for this Deck")},
                   {QStringLiteral("vulkan"), QStringLiteral("Vulkan — needed for HDR on Linux")},
                   {QStringLiteral("opengl"), QStringLiteral("OpenGL")}},
                  config_->videoRenderer, [this](const QString &value) {
                    config_->videoRenderer = value;
                    config_->save();
                    rebuildSettingsPane();
                  });
    });
    optionRows->addWidget(Theme::row(QStringLiteral("Video renderer"),
      QStringLiteral("Vulkan is needed for HDR on Linux. Automatic picks the best one for this Deck."), renderer, optionsCard));
    const QString packetLabel = config_->packetSize >= 1024 ? QStringLiteral("%1 bytes").arg(config_->packetSize) : QStringLiteral("Automatic");
    auto *packet = Theme::button(packetLabel + QStringLiteral("  \u203a"), QStringLiteral("pick"), optionsCard);
    connect(packet, &QPushButton::clicked, this, [this]() {
      chooseValue(QStringLiteral("Packet size"),
                  {{QStringLiteral("0"), QStringLiteral("Automatic")},
                   {QStringLiteral("1024"), QStringLiteral("1024 bytes")},
                   {QStringLiteral("1392"), QStringLiteral("1392 bytes")},
                   {QStringLiteral("1472"), QStringLiteral("1472 bytes")}},
                  QString::number(config_->packetSize), [this](const QString &value) {
                    config_->packetSize = value.toInt();
                    config_->save();
                    rebuildSettingsPane();
                  }, QStringLiteral("Bytes, 1024 to 65535"), [](const QString &text) {
                    bool ok = false;
                    const int value = text.trimmed().toInt(&ok);
                    return ok && ((value >= 1024 && value <= 65535) || value == 0) ? QString::number(value) : QString();
                  });
    });
    optionRows->addWidget(Theme::row(QStringLiteral("Packet size"),
      QStringLiteral("Smaller packets can help on a poor network."), packet, optionsCard));
    settingsBodyLayout_->addWidget(optionsCard);
    settingsBodyLayout_->addWidget(Theme::label(QStringLiteral("With a keyboard"), QStringLiteral("subhead"), body));
    QVBoxLayout *keyRows = nullptr;
    QFrame *keyCard = makeCard(body, &keyRows, 20, 8, 0);
    auto addHotkeyRow = [&](const QString &title, const QString &hint, const QString &name) {
      auto *control = new QWidget(keyCard);
      control->setObjectName(QStringLiteral("transparent"));
      auto *line = new QHBoxLayout(control);
      line->setContentsMargins(0, 0, 0, 0);
      line->setSpacing(8);
      line->addWidget(Theme::kbd(hotkeys_->shortcut(name), control));
      if (!hotkeys_->bound(name)) {
        auto *unbound = Theme::label(QStringLiteral("Not accepted by this system"), QStringLiteral("muted"), control);
        unbound->setWordWrap(true);
        line->addWidget(unbound);
      }
      keyRows->addWidget(Theme::row(title, hint, control, keyCard));
    };
    addHotkeyRow(QStringLiteral("Stream menu"),
                 QStringLiteral("End the stream, quit the game or change the quality."), QStringLiteral("overlay"));
    addHotkeyRow(QStringLiteral("Stats card"),
                 QStringLiteral("Bitrate and delay, measured on this Deck."), QStringLiteral("stats"));
    settingsBodyLayout_->addWidget(keyCard);
    settingsBodyLayout_->addWidget(Theme::label(QStringLiteral("Streaming engine"), QStringLiteral("subhead"), body));
    QVBoxLayout *engineRows = nullptr;
    QFrame *engineCard = makeCard(body, &engineRows, 20, 8, 0);
    engineRows->addWidget(Theme::row(engine_->label(), QStringLiteral("Compiled into Solstice; there is nothing else to install."), nullptr, engineCard));
    settingsBodyLayout_->addWidget(engineCard);
    return;
  }

  if (settingsPane_ == QLatin1String("look")) {
    settingsBodyLayout_->addWidget(Theme::label(QStringLiteral("Look and feel"), QStringLiteral("section"), body));
    auto *lead = Theme::label(QStringLiteral("Solstice shares its colours, fonts and shapes with Arcadia and Deckhand. Cloud is the light pastel look; Dusk is the same pastels on a deep violet for playing in the dark."), QStringLiteral("muted"), body);
    lead->setWordWrap(true);
    settingsBodyLayout_->addWidget(lead);
    QVBoxLayout *rows = nullptr;
    QFrame *card = makeCard(body, &rows, 20, 8, 0);
    const bool dusk = config_->look == QLatin1String("dusk");
    auto *colours = Theme::button(dusk ? QStringLiteral("Dusk  \u203a") : QStringLiteral("Cloud  \u203a"), QStringLiteral("pick"), card);
    connect(colours, &QPushButton::clicked, this, [this]() {
      chooseValue(QStringLiteral("Colours"),
                  {{QStringLiteral("cloud"), QStringLiteral("Cloud — light pastels")},
                   {QStringLiteral("dusk"), QStringLiteral("Dusk — pastels in the dark")}},
                  config_->look, [this](const QString &value) {
                    config_->look = value == QLatin1String("dusk") ? QStringLiteral("dusk") : QStringLiteral("cloud");
                    config_->save();
                    applyLook();
                  });
    });
    rows->addWidget(Theme::row(QStringLiteral("Colours"),
      QStringLiteral("Cloud is light pastels; Dusk is the same pastels on a deep violet. The change applies straight away."), colours, card));
    settingsBodyLayout_->addWidget(card);
    auto *note = Theme::label(QStringLiteral("Both schemes are Arcadia's: the same pastel cards, white or dark surfaces and one pink accent, sized for the Deck's screen."),
                              QStringLiteral("muted"), body);
    note->setWordWrap(true);
    settingsBodyLayout_->addWidget(note);
    return;
  }

  if (settingsPane_ == QLatin1String("backup")) {
    settingsBodyLayout_->addWidget(Theme::label(QStringLiteral("Backup"), QStringLiteral("section"), body));
    auto *quiet = Theme::label(QStringLiteral("Save your PCs, quality presets, each game's preset, input choices and launch command, pins and recent games to a JSON file, and load it on another Deck."),
                               QStringLiteral("muted"), body);
    quiet->setWordWrap(true);
    settingsBodyLayout_->addWidget(quiet);
    QVBoxLayout *rows = nullptr;
    QFrame *card = makeCard(body, &rows, 20, 8, 0);
    auto *saveBackup = Theme::button(QStringLiteral("Save backup"), QStringLiteral("primary"), card);
    connect(saveBackup, &QPushButton::clicked, this, [this]() {
      const QString file = QFileDialog::getSaveFileName(this, QStringLiteral("Save Solstice backup"),
                                                        QStringLiteral("solstice-backup.json"), QStringLiteral("Solstice backup (*.json)"));
      if (file.isEmpty()) return;
      if (config_->writeBackup(file)) notify(QStringLiteral("Backup saved."));
      else notify(QStringLiteral("The backup could not be saved."), true);
    });
    rows->addWidget(Theme::row(QStringLiteral("Save backup"),
      QStringLiteral("Write everything Solstice remembers to a file."), saveBackup, card));
    auto *loadBackup = Theme::button(QStringLiteral("Load backup"), QString(), card);
    connect(loadBackup, &QPushButton::clicked, this, [this]() {
      const QString file = QFileDialog::getOpenFileName(this, QStringLiteral("Load Solstice backup"), QString(),
                                                        QStringLiteral("Solstice backup (*.json)"));
      if (file.isEmpty()) return;
      QString error;
      if (!config_->readBackup(file, &error)) {
        notify(error, true);
        return;
      }
      notify(QStringLiteral("Settings restored."));
      applyLook();
    });
    rows->addWidget(Theme::row(QStringLiteral("Load backup"),
      QStringLiteral("Replace these settings with a backup file. Only a valid Solstice backup is accepted."), loadBackup, card));
    settingsBodyLayout_->addWidget(card);
    return;
  }

  if (settingsPane_ == QLatin1String("diagnostics")) {
    auto *header = new QHBoxLayout();
    header->addWidget(Theme::label(QStringLiteral("Diagnostics"), QStringLiteral("section"), body));
    header->addStretch();
    auto *copy = Theme::button(QStringLiteral("Copy report"), QString(), body);
    connect(copy, &QPushButton::clicked, this, [this]() {
      if (!diagnosticsText_) return;
      QApplication::clipboard()->setText(diagnosticsText_->toPlainText());
      notify(QStringLiteral("Report copied."));
    });
    header->addWidget(copy);
    settingsBodyLayout_->addLayout(header);
    QVBoxLayout *rows = nullptr;
    QFrame *card = makeCard(body, &rows, 20, 8, 0);
    Theme::SunMark *mark = new Theme::SunMark(card);
    mark->setState(1);
    auto *engineRow = new QWidget(card);
    engineRow->setObjectName(QStringLiteral("transparent"));
    auto *engineLayout = new QHBoxLayout(engineRow);
    engineLayout->setContentsMargins(0, 10, 0, 10);
    engineLayout->setSpacing(12);
    engineLayout->addWidget(mark, 0, Qt::AlignTop);
    auto *engineText = new QVBoxLayout();
    engineText->setSpacing(2);
    engineText->addWidget(Theme::label(engine_->label(), QStringLiteral("rowTitle"), engineRow));
    engineInfo_ = Theme::label(QString(), QStringLiteral("muted"), engineRow);
    engineInfo_->setWordWrap(true);
    engineText->addWidget(engineInfo_);
    engineLayout->addLayout(engineText, 1);
    rows->addWidget(engineRow);
    rows->addWidget(Theme::divider(card));
    if (const Host *host = config_->selectedHost()) {
      Theme::SunMark *hostMark = new Theme::SunMark(card);
      const int answer = answers_.value(host->id, 0);
      hostMark->setState(answer == 1 ? 1 : answer == 2 ? 0 : -1);
      auto *hostRow = new QWidget(card);
      hostRow->setObjectName(QStringLiteral("transparent"));
      auto *hostLayout = new QHBoxLayout(hostRow);
      hostLayout->setContentsMargins(0, 10, 0, 10);
      hostLayout->setSpacing(12);
      hostLayout->addWidget(hostMark, 0, Qt::AlignTop);
      auto *hostText = new QVBoxLayout();
      hostText->setSpacing(2);
      hostText->addWidget(Theme::label(host->name, QStringLiteral("rowTitle"), hostRow));
      hostText->addWidget(Theme::label(QStringLiteral("%1 · %2").arg(host->address,
        answer == 1 ? QStringLiteral("answers") : answer == 2 ? QStringLiteral("does not answer") : QStringLiteral("checking")),
        QStringLiteral("muted"), hostRow));
      hostLayout->addLayout(hostText, 1);
      rows->addWidget(hostRow);
      rows->addWidget(Theme::divider(card));
    }
    settingsBodyLayout_->addWidget(card);
    settingsBodyLayout_->addWidget(Theme::label(QStringLiteral("Last stream log"), QStringLiteral("subhead"), body));
    const bool logExists = StreamLog::exists();
    QString logReason;
    if (engine_->streaming()) {
      logReason = QStringLiteral("The current stream is still running.");
    } else {
      logReason = StreamLog::endReason();
      if (logReason.isEmpty()) {
        logReason = logExists ? QStringLiteral("The last stream ended before Solstice could record why.")
                              : QStringLiteral("No stream has run yet.");
      }
    }
    QVBoxLayout *logRows = nullptr;
    QFrame *logCard = makeCard(body, &logRows, 20, 8, 0);
    auto *copyLog = Theme::button(QStringLiteral("Copy log"), QStringLiteral("small"), logCard);
    copyLog->setEnabled(logExists);
    connect(copyLog, &QPushButton::clicked, this, [this]() {
      const QString log = StreamLog::read();
      if (log.isEmpty()) {
        notify(QStringLiteral("The stream log is empty."));
        return;
      }
      QApplication::clipboard()->setText(log);
      notify(QStringLiteral("Stream log copied."));
    });
    logRows->addWidget(Theme::row(logReason,
      QStringLiteral("The streaming engine's output from the most recent stream."), copyLog, logCard));
    settingsBodyLayout_->addWidget(logCard);
    settingsBodyLayout_->addWidget(Theme::label(QStringLiteral("Errors since Solstice opened"), QStringLiteral("subhead"), body));
    diagnosticsText_ = new QTextEdit(body);
    diagnosticsText_->setReadOnly(true);
    diagnosticsText_->setMinimumHeight(220);
    diagnosticsText_->setStyleSheet(QStringLiteral("font-family: monospace; font-size: 13px;"));
    settingsBodyLayout_->addWidget(diagnosticsText_);
    refreshDiagnostics();
    return;
  }

  if (settingsPane_ == QLatin1String("updates")) {
    settingsBodyLayout_->addWidget(Theme::label(QStringLiteral("Updates"), QStringLiteral("section"), body));
    QVBoxLayout *layout = nullptr;
    QFrame *card = makeCard(body, &layout, 24, 20, 10);
    layout->addWidget(Theme::label(QStringLiteral("Solstice %1").arg(QString::fromLatin1(SOLSTICE_VERSION)),
                                   QStringLiteral("subhead"), card));
    updateStatus_ = Theme::label(updateStatusText_.isEmpty()
                                   ? QStringLiteral("Solstice looks for a new version each time it opens.")
                                   : updateStatusText_,
                                 QStringLiteral("muted"), card);
    updateStatus_->setWordWrap(true);
    layout->addWidget(updateStatus_);
    auto *buttons = new QHBoxLayout();
    buttons->setSpacing(10);
    auto *check = Theme::button(QStringLiteral("Check now"), QString(), card);
    connect(check, &QPushButton::clicked, this, [this]() { checkForUpdates(false); });
    updateDownload_ = Theme::button(QStringLiteral("Download update"), QStringLiteral("primary"), card);
    updateDownload_->setEnabled(!latestAsset_.isEmpty() && !updateBusy_);
    connect(updateDownload_, &QPushButton::clicked, this, [this]() { downloadUpdate(); });
    auto *openRelease = Theme::button(QStringLiteral("Open releases"), QString(), card);
    connect(openRelease, &QPushButton::clicked, this, []() {
      QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/PossiblyPengu/Solstice/releases")));
    });
    buttons->addWidget(check);
    buttons->addWidget(updateDownload_);
    buttons->addWidget(openRelease);
    buttons->addStretch();
    layout->addLayout(buttons);
    settingsBodyLayout_->addWidget(card);
    if (!releaseNotes_.isEmpty()) {
      QVBoxLayout *notesLayout = nullptr;
      QFrame *notesCard = makeCard(body, &notesLayout, 24, 20, 10);
      const QString heading = releaseNotesVersion_.isEmpty()
          ? QStringLiteral("What's new")
          : QStringLiteral("What's new in %1").arg(releaseNotesVersion_);
      notesLayout->addWidget(Theme::label(heading, QStringLiteral("subhead"), notesCard));
      QFont notesFont(QStringLiteral("Nunito"));
      notesFont.setPixelSize(15);
      notesFont.setWeight(QFont::DemiBold);
      QTextDocument measure;
      measure.setDefaultFont(notesFont);
      measure.setMarkdown(releaseNotes_);
      measure.setTextWidth(680);
      auto *notes = new QTextBrowser(notesCard);
      notes->setObjectName(QStringLiteral("releaseNotes"));
      notes->setFrameShape(QFrame::NoFrame);
      notes->setOpenLinks(false);
      notes->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
      notes->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
      notes->document()->setDefaultFont(notesFont);
      notes->document()->setDefaultStyleSheet(QStringLiteral(
        "body { color: %1; }"
        "h1, h2, h3, h4 { color: %1; }"
        "a { color: %2; }").arg(Theme::Text.name(), Theme::AccentDeep.name()));
      notes->setStyleSheet(QStringLiteral(
        "QTextBrowser { background: %1; border: 2px solid %2; border-radius: 20px; padding: 12px 16px; color: %3; }")
        .arg(Theme::MenuRaised.name(), Theme::Line.name(), Theme::Text.name()));
      notes->setMarkdown(releaseNotes_);
      const int needed = static_cast<int>(measure.size().height()) + 36;
      notes->setFixedHeight(qBound(84, needed, 260));
      notes->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
      notesLayout->addWidget(notes);
      auto *notesButtons = new QHBoxLayout();
      notesButtons->addStretch();
      auto *openThisRelease = Theme::button(QStringLiteral("Open release"), QString(), notesCard);
      const QString url = releaseNotesUrl_.isEmpty()
          ? QStringLiteral("https://github.com/PossiblyPengu/Solstice/releases")
          : releaseNotesUrl_;
      connect(openThisRelease, &QPushButton::clicked, this, [url]() { QDesktopServices::openUrl(QUrl(url)); });
      notesButtons->addWidget(openThisRelease);
      notesLayout->addLayout(notesButtons);
      settingsBodyLayout_->addWidget(notesCard);
    }
    return;
  }

  if (settingsPane_ == QLatin1String("role")) {
    settingsBodyLayout_->addWidget(Theme::label(QStringLiteral("This PC"), QStringLiteral("section"), body));
    if (!host_->supported()) {
      auto *hint = Theme::label(QStringLiteral("Hosting needs Windows. This machine can only receive streams. Install Solstice on the Windows PC that runs your games."),
                                QStringLiteral("muted"), body);
      hint->setWordWrap(true);
      settingsBodyLayout_->addWidget(hint);
      return;
    }
    QVBoxLayout *rows = nullptr;
    QFrame *card = makeCard(body, &rows, 20, 8, 0);
    if (config_->role == QLatin1String("host")) {
      auto *switchRole = Theme::button(QStringLiteral("Switch"), QString(), card);
      connect(switchRole, &QPushButton::clicked, this, [this]() {
        config_->role = QStringLiteral("client");
        config_->save();
        rebuildAll();
        showLibrary();
      });
      rows->addWidget(Theme::row(QStringLiteral("Stream to this PC instead"),
        QStringLiteral("Solstice shows the library a Deck shows."), switchRole, card));
    } else {
      auto *hostRole = Theme::button(QStringLiteral("Host from this PC"), QString(), card);
      connect(hostRole, &QPushButton::clicked, this, [this]() {
        config_->role = QStringLiteral("host");
        config_->save();
        rebuildAll();
        showHost();
      });
      rows->addWidget(Theme::row(QStringLiteral("Let a Deck stream from this PC"),
        QStringLiteral("Solstice becomes the host: this library makes way for the host's screens."), hostRole, card));
    }
    settingsBodyLayout_->addWidget(card);
    return;
  }
}

// ---- showing pages -----------------------------------------------------------------------------

void MainWindow::showLibrary() {
  stack_->setCurrentIndex(libraryIndex_);
  setActiveTab(tabGames_);
  rebuildLibrary();
  Host *host = config_->selectedHost();
  if (host) probeHostAnswer(host->id);
  refreshPadBar();
  if (!search_ || !search_->hasFocus()) {
    if (!focusGame_.isEmpty()) {
      const QList<Theme::CoverTile *> tiles = libraryContent_->findChildren<Theme::CoverTile *>();
      for (Theme::CoverTile *tile : tiles) {
        if (tile->name() == focusGame_) {
          tile->setFocus(Qt::OtherFocusReason);
          noteFocus(tile);
          scrollIntoView(tile);
          break;
        }
      }
    } else if (padMode_) {
      // With a controller in hand the list has to have somewhere to start;
      // with the mouse alone nothing is focused until it is asked for.
      QTimer::singleShot(0, this, [this]() {
        if (stack_->currentIndex() != libraryIndex_ || !libraryContent_ || !padMode_) return;
        focusPageStart();
      });
    }
  }
}

void MainWindow::showPcs() {
  stack_->setCurrentIndex(pcsIndex_);
  setActiveTab(tabPcs_);
  rebuildPcs();
  refreshPadBar();
}

void MainWindow::showSettings(const QString &pane) {
  if (!pane.isEmpty() && pane != settingsPane_) {
    settingsPane_ = pane;
    if (focusMemoryPage_ == settingsBody_) focusMemoryPage_ = nullptr;
  }
  stack_->setCurrentIndex(settingsIndex_);
  setActiveTab(tabSettings_);
  rebuildSettingsPane();
  refreshPadBar();
}

void MainWindow::showHost() {
  if (!host_->supported()) {
    showLibrary();
    return;
  }
  stack_->setCurrentIndex(hostIndex_);
  setActiveTab(tabHost_);
  rebuildHost();
  refreshPadBar();
}

// ---- the host's screens ------------------------------------------------------------------------

void MainWindow::rebuildHost() {
  if (!hostLayout_ || !hostPage_) return;
  if (!host_->supported()) return;
  // What the host page asks the engine for waits with an event loop of its
  // own, so a timer or a click can come back in here while a rebuild is still
  // adding to the page. The first rebuild finishes and the other is taken in
  // afterwards, once, rather than two of them working on the same layout.
  if (rebuildingHost_) {
    hostRebuildQueued_ = true;
    return;
  }
  rebuildingHost_ = true;
  auto done = qScopeGuard([this]() {
    rebuildingHost_ = false;
    if (hostRebuildQueued_) {
      hostRebuildQueued_ = false;
      QTimer::singleShot(0, this, [this]() {
        if (hostLayout_ && hostPage_ && host_->supported() && stack_ && stack_->currentIndex() == hostIndex_) rebuildHost();
      });
      return;
    }
    restoreFocusMemory(hostContent_);
  });
  clearLayout(hostLayout_);
  hostNav_ = nullptr;
  hostScreenButtons_.clear();
  if (!host_->installed()) {
    rebuildHostSetup();
    return;
  }
  if (hostScreen_ != QLatin1String("overview") && hostScreen_ != QLatin1String("games")
      && hostScreen_ != QLatin1String("devices") && hostScreen_ != QLatin1String("settings")) {
    hostScreen_ = QStringLiteral("overview");
  }
  auto *navBar = new QFrame(hostContent_);
  navBar->setObjectName(QStringLiteral("sideNav"));
  hostNav_ = navBar;
  auto *nav = new QHBoxLayout(navBar);
  nav->setContentsMargins(8, 8, 8, 8);
  nav->setSpacing(4);
  const QList<QPair<QString, QString>> screens = {
    {QStringLiteral("overview"), QStringLiteral("Overview")},
    {QStringLiteral("games"), QStringLiteral("Games")},
    {QStringLiteral("devices"), QStringLiteral("Devices")},
    {QStringLiteral("settings"), QStringLiteral("Settings")},
  };
  auto hostScreenIcon = [](const QString &id) {
    if (id == QLatin1String("overview")) return QStringLiteral("sun");
    if (id == QLatin1String("games")) return QStringLiteral("gamepad");
    if (id == QLatin1String("devices")) return QStringLiteral("link");
    return QStringLiteral("sliders");
  };
  for (const auto &entry : screens) {
    const bool on = hostScreen_ == entry.first;
    auto *tab = Theme::button(entry.second, QStringLiteral("subtab"), navBar);
    tab->setProperty("on", on);
    const QString iconName = hostScreenIcon(entry.first);
    const int pastel = entry.first == QLatin1String("games") ? 2
      : entry.first == QLatin1String("devices") ? 4
      : entry.first == QLatin1String("settings") ? 5 : 0;
    tab->setIcon(Theme::badgeIcon(iconName, Theme::pastelAt(pastel), 28));
    tab->setIconSize(QSize(28, 28));
    connect(tab, &QPushButton::clicked, this, [this, id = entry.first]() { showHostScreen(id); });
    hostScreenButtons_.insert(entry.first, tab);
    nav->addWidget(tab);
  }
  nav->addStretch();
  auto *refresh = Theme::button(QStringLiteral("Refresh"), QStringLiteral("small"), navBar);
  refresh->setIcon(Theme::icon(QStringLiteral("refresh"), Theme::Muted, 15));
  refresh->setIconSize(QSize(15, 15));
  connect(refresh, &QPushButton::clicked, this, [this]() { rebuildHost(); });
  nav->addWidget(refresh);
  hostLayout_->addWidget(navBar);
  if (hostScreen_ == QLatin1String("games")) rebuildHostGames();
  else if (hostScreen_ == QLatin1String("devices")) rebuildHostDevices();
  else if (hostScreen_ == QLatin1String("settings")) rebuildHostSettings();
  else rebuildHostOverview();
}

void MainWindow::showHostScreen(const QString &screen) {
  if (screen != hostScreen_) {
    hostScreen_ = screen;
    if (focusMemoryPage_ == hostContent_) focusMemoryPage_ = nullptr;
  }
  rebuildHost();
}

void MainWindow::rebuildHostSetup() {
  const bool upgrade = host_->upgradeAvailable();
  const bool busy = host_->operationBusy();
  WelcomePanel welcome = makeWelcome(hostContent_, busy ? QStringLiteral("rising") : QStringLiteral("down"),
    upgrade ? QStringLiteral("Hosting now runs as administrator") : QStringLiteral("Stream from this PC"),
    upgrade
      ? QStringLiteral("That keeps a stream smooth when a game takes all of the graphics card. Your games and paired Decks stay. Windows asks once for permission, in the name of Windows PowerShell.")
      : QStringLiteral("Solstice sets up everything a Deck needs: the host engine that comes with it, which runs as administrator, and the ports in Windows Firewall. Windows asks once for permission, in the name of Windows PowerShell."));
  welcome.text->insertStretch(0);
  auto *actions = new QHBoxLayout();
  actions->setSpacing(10);
  auto *setup = Theme::button(busy ? QStringLiteral("Setting up…") : (upgrade ? QStringLiteral("Continue") : QStringLiteral("Set up this PC")),
                              QStringLiteral("primary bigPrimary"), welcome.card);
  setup->setEnabled(!busy);
  connect(setup, &QPushButton::clicked, this, [this]() { host_->install(); });
  actions->addWidget(setup);
  actions->addStretch();
  welcome.text->addSpacing(4);
  welcome.text->addLayout(actions);
  welcome.text->addStretch();
  hostLayout_->addWidget(welcome.card, 1);
}

void MainWindow::addPairingRequests(QVBoxLayout *into) {
  QString pendingMessage;
  const QList<HostPending> pending = host_->pendingPairings(&pendingMessage);
  if (!pendingMessage.isEmpty() && !pendingMessage.contains(QStringLiteral("Start hosting"))) {
    into->addWidget(Theme::label(pendingMessage, QStringLiteral("muted"), hostContent_));
  }
  if (pending.isEmpty()) {
    QVBoxLayout *rows = nullptr;
    QFrame *card = makeCard(hostContent_, &rows, 20, 14, 0);
    rows->addWidget(Theme::label(QStringLiteral("No Deck is asking to pair right now."), QStringLiteral("muted"), card));
    into->addWidget(card);
    return;
  }
  for (const HostPending &request : pending) {
    auto *card = new QFrame(hostContent_);
    card->setObjectName(QStringLiteral("request"));
    auto *layout = new QVBoxLayout(card);
    layout->setContentsMargins(22, 16, 22, 16);
    layout->setSpacing(8);
    layout->addWidget(Theme::label(request.address.isEmpty() ? request.name : QStringLiteral("%1 · %2").arg(request.name, request.address),
                                   QStringLiteral("subhead"), card));
    layout->addWidget(Theme::label(request.address.isEmpty() ? QStringLiteral("Type the PIN this Deck is showing.")
      : QStringLiteral("Type the PIN it shows. It is asking from %1.").arg(request.address), QStringLiteral("muted"), card));
    auto *pinRow = new QHBoxLayout();
    pinRow->setSpacing(10);
    auto *pin = new QLineEdit(card);
    pin->setPlaceholderText(QStringLiteral("0000"));
    pin->setMaximumWidth(140);
    pin->setText(request.pin);
    auto *approve = Theme::button(QStringLiteral("Approve"), QStringLiteral("primary"), card);
    connect(pin, &QLineEdit::returnPressed, approve, &QPushButton::click);
    auto *deny = Theme::button(QStringLiteral("Deny"), QString(), card);
    const bool known = !request.address.isEmpty() && host_->isTrusted(request.address);
    auto *trust = new Theme::Switch(card);
    connect(approve, &QPushButton::clicked, this, [this, request, pin, trust, known]() {
      QString message;
      if (!host_->approvePairing(request.id, pin->text().trimmed(), request.name, !known && trust->isChecked(), &message)) {
        notify(message.isEmpty() ? QStringLiteral("The PIN did not match, or the Deck gave up waiting.") : message, true);
      } else {
        notify(QStringLiteral("%1 paired.").arg(request.name));
      }
      rebuildHost();
    });
    connect(deny, &QPushButton::clicked, this, [this, request]() {
      QString message;
      host_->cancelPairing(request.id, &message);
      rebuildHost();
    });
    // In the order a controller meets them: the PIN field, then what is done
    // with it.
    pin->setProperty("first", true);
    pinRow->addWidget(pin);
    pinRow->addWidget(approve);
    pinRow->addWidget(deny);
    pinRow->addStretch();
    layout->addLayout(pinRow);
    if (!known) {
      auto *trustLine = new QHBoxLayout();
      trustLine->setSpacing(8);
      trustLine->addWidget(trust);
      trustLine->addWidget(Theme::label(QStringLiteral("Pair without asking next time"), QString(), card));
      trustLine->addStretch();
      layout->addLayout(trustLine);
    }
    into->addWidget(card);
  }
}

void MainWindow::rebuildHostOverview() {
  const bool running = host_->running();
  const bool busy = host_->operationBusy();
  const bool streaming = running && host_->streaming();
  const QString installedVersion = host_->installedVersion();
  const QString bundledVersion = host_->bundledVersion();
  const QList<HostDevice> clients = host_->pairedClients();
  const QList<HostApp> offers = host_->offers();
  const QList<HostDevice> trusted = host_->trustedDevices();

  auto *header = new QHBoxLayout();
  header->setSpacing(12);
  auto *titles = new QVBoxLayout();
  titles->setSpacing(2);
  titles->addWidget(Theme::label(QStringLiteral("HOST"), QStringLiteral("overline"), hostContent_));
  titles->addWidget(Theme::label(QStringLiteral("This PC is a host"), QStringLiteral("title"), hostContent_));
  auto *engineLine = Theme::label(QStringLiteral("Engine %1%2").arg(installedVersion.isEmpty() ? QStringLiteral("installed") : installedVersion,
      host_->localAddress().isEmpty() ? QString() : QStringLiteral(" · this PC is %1").arg(host_->localAddress())),
      QStringLiteral("muted"), hostContent_);
  engineLine->setWordWrap(true);
  titles->addWidget(engineLine);
  header->addLayout(titles, 1);
  auto *web = Theme::button(QStringLiteral("Web UI"), QString(), hostContent_);
  web->setIcon(Theme::icon(QStringLiteral("link"), Theme::Text, 16));
  web->setIconSize(QSize(16, 16));
  web->setEnabled(!host_->webUiUser().isEmpty());
  connect(web, &QPushButton::clicked, this, [this]() { QDesktopServices::openUrl(QUrl(host_->webUiUrl())); });
  header->addWidget(web, 0, Qt::AlignVCenter);
  auto *startStop = Theme::button(busy ? QStringLiteral("Working…") : (running ? QStringLiteral("Stop hosting") : QStringLiteral("Start hosting")),
    running ? QStringLiteral("danger") : QStringLiteral("primary"), hostContent_);
  startStop->setEnabled(!busy);
  startStop->setProperty("first", true);
  connect(startStop, &QPushButton::clicked, this, [this, running]() {
    if (running) host_->stop();
    else host_->start();
  });
  header->addWidget(startStop, 0, Qt::AlignVCenter);
  hostLayout_->addLayout(header);

  QString stateText;
  QString stateHint;
  QString skyState;
  if (busy) { stateText = QStringLiteral("Getting ready"); stateHint = QStringLiteral("The host engine is starting or stopping."); skyState = QStringLiteral("rising"); }
  else if (streaming) { stateText = QStringLiteral("Streaming now"); stateHint = QStringLiteral("A Deck is playing from this PC."); skyState = QStringLiteral("high"); }
  else if (running) { stateText = QStringLiteral("Waiting for a Deck"); stateHint = QStringLiteral("The host engine is running on this network."); skyState = QStringLiteral("up"); }
  else { stateText = QStringLiteral("Host stopped"); stateHint = QStringLiteral("Start hosting so a Deck on this network can find and pair with this PC."); skyState = QStringLiteral("down"); }

  auto *hero = new Theme::Sky(hostContent_);
  hero->setFixedHeight(188);
  hero->setRadius(22);
  hero->setHorizon(0.68);
  hero->setSunScale(0.34);
  hero->setState(skyState);
  hero->setScrim(1.0);
  auto *heroLayout = new QVBoxLayout(hero);
  heroLayout->setContentsMargins(0, 0, 0, 0);
  heroLayout->setSpacing(0);
  heroLayout->addStretch();
  auto *heroText = new QWidget(hero);
  heroText->setObjectName(QStringLiteral("transparent"));
  auto *heroTextLayout = new QVBoxLayout(heroText);
  heroTextLayout->setContentsMargins(28, 16, 28, 22);
  heroTextLayout->setSpacing(4);
  auto *stateTitle = Theme::label(stateText, QStringLiteral("title"), heroText);
  stateTitle->setStyleSheet(QStringLiteral("font-family: \"Fraunces\"; font-size: 34px; color: #3a3150;"));
  heroTextLayout->addWidget(stateTitle);
  auto *stateSub = Theme::label(stateHint, QStringLiteral("lead"), heroText);
  stateSub->setStyleSheet(QStringLiteral("color: #3a3150; font-weight: 600;"));
  stateSub->setWordWrap(true);
  heroTextLayout->addWidget(stateSub);
  heroLayout->addWidget(heroText);
  hostLayout_->addWidget(hero);

  auto *liveCard = new QFrame(hostContent_);
  liveCard->setObjectName(QStringLiteral("card"));
  auto *liveLayout = new QVBoxLayout(liveCard);
  liveLayout->setContentsMargins(24, 18, 24, 18);
  liveLayout->setSpacing(8);
  auto *liveHead = new QHBoxLayout();
  liveHead->setSpacing(12);
  liveHead->addWidget(Theme::label(QStringLiteral("Live session"), QStringLiteral("subhead"), liveCard));
  liveQuiet_ = Theme::label(QStringLiteral("Nothing streaming"), QStringLiteral("muted"), liveCard);
  liveHead->addWidget(liveQuiet_);
  liveHead->addStretch();
  liveLayout->addLayout(liveHead);
  auto *liveDetails = new QWidget(liveCard);
  liveDetails->setObjectName(QStringLiteral("transparent"));
  auto *liveRows = new QVBoxLayout(liveDetails);
  liveRows->setContentsMargins(0, 0, 0, 0);
  liveRows->setSpacing(0);
  auto addLiveRow = [&](const QString &title, QPointer<QLabel> *target) {
    QLabel *value = Theme::label(QStringLiteral("—"), QStringLiteral("rowTitle"), liveDetails);
    liveRows->addWidget(Theme::row(title, QString(), value, liveDetails));
    *target = value;
  };
  addLiveRow(QStringLiteral("Client"), &liveClient_);
  addLiveRow(QStringLiteral("Stream"), &liveFormat_);
  addLiveRow(QStringLiteral("Encoder"), &liveEncoder_);
  addLiveRow(QStringLiteral("Bitrate"), &liveBitrate_);
  liveDetails_ = liveDetails;
  liveDetails_->hide();
  liveLayout->addWidget(liveDetails);
  hostLayout_->addWidget(liveCard);
  refreshLiveSession();

  auto *facts = new QGridLayout();
  facts->setHorizontalSpacing(16);
  facts->setVerticalSpacing(16);
  for (int column = 0; column < 4; ++column) facts->setColumnStretch(column, 1);
  int factIndex = 0;
  auto addFact = [this, &facts, &factIndex](const QString &caption, const QString &value, const QString &note) {
    auto *card = new QFrame(hostContent_);
    card->setObjectName(QStringLiteral("card"));
    card->setMinimumHeight(104);
    auto *box = new QVBoxLayout(card);
    box->setContentsMargins(20, 16, 20, 16);
    box->setSpacing(4);
    box->addWidget(Theme::label(caption.toUpper(), QStringLiteral("factLabel"), card));
    auto *valueLabel = Theme::label(value, QStringLiteral("factValue"), card);
    valueLabel->setWordWrap(true);
    box->addWidget(valueLabel);
    if (!note.isEmpty()) {
      auto *noteLabel = Theme::label(note, QStringLiteral("muted"), card);
      noteLabel->setWordWrap(true);
      box->addWidget(noteLabel);
    }
    facts->addWidget(card, 0, factIndex);
    factIndex += 1;
  };
  addFact(QStringLiteral("Stream"), streaming ? QStringLiteral("Running") : QStringLiteral("Idle"),
          streaming ? QStringLiteral("A Deck is connected") : QStringLiteral("Nothing streaming"));
  addFact(QStringLiteral("Devices"), QString::number(clients.size()),
          clients.isEmpty() ? QStringLiteral("No Deck paired yet")
            : (trusted.isEmpty() ? QStringLiteral("%1 paired").arg(clients.size())
                                 : QStringLiteral("%1 paired · %2 trusted").arg(clients.size()).arg(trusted.size())));
  addFact(QStringLiteral("Games"), QString::number(offers.size()), QStringLiteral("on offer"));
  addFact(QStringLiteral("Web UI"), QStringLiteral("Ready"), host_->webUiAddress());
  hostLayout_->addLayout(facts);

  QString pendingMessage;
  const QList<HostPending> pending = host_->pendingPairings(&pendingMessage);
  if (!pending.isEmpty()) {
    hostLayout_->addWidget(Theme::label(QStringLiteral("Pairing requests"), QStringLiteral("subhead"), hostContent_));
    addPairingRequests(hostLayout_);
  }

  int addedGames = 0;
  for (const HostApp &app : offers) if (!app.id.isEmpty()) addedGames += 1;
  const bool needsRestartNow = host_->needsRestart() && !busy && !streaming;
  const bool driverMissing = host_->controllerDriver().isEmpty();
  const bool firewallMissing = !host_->firewallOpen();
  const bool updateOffered = host_->updateAvailable() && bundledVersion != installedVersion;
  const bool noGames = addedGames == 0;
  const bool noAccount = host_->webUiUser().isEmpty();
  const int todoCount = (needsRestartNow ? 1 : 0) + (driverMissing ? 1 : 0) + (firewallMissing ? 1 : 0)
    + (updateOffered ? 1 : 0) + (noGames ? 1 : 0) + (noAccount ? 1 : 0) + (clients.isEmpty() ? 1 : 0);
  if (todoCount > 0) {
    QVBoxLayout *todoRows = nullptr;
    QFrame *todoCard = makeCard(hostContent_, &todoRows, 20, 16, 0);
    auto *todoHead = new QHBoxLayout();
    todoHead->setSpacing(10);
    todoHead->addWidget(Theme::label(QStringLiteral("To do"), QStringLiteral("subhead"), todoCard));
    todoHead->addWidget(Theme::label(todoCount == 1 ? QStringLiteral("1 to go") : QStringLiteral("%1 to go").arg(todoCount),
                                      QStringLiteral("muted"), todoCard));
    todoHead->addStretch();
    todoRows->addLayout(todoHead);
    todoRows->addSpacing(2);
    if (needsRestartNow) {
      auto *restart = Theme::button(QStringLiteral("Restart"), QStringLiteral("primary"), todoCard);
      connect(restart, &QPushButton::clicked, this, [this]() { host_->restart(); });
      todoRows->addWidget(Theme::row(QStringLiteral("Restart hosting"),
        QStringLiteral("Settings or drivers changed since it started. This ends the running stream."), restart, todoCard));
    }
    if (driverMissing) {
      auto *driver = Theme::button(QStringLiteral("Get the driver"), QStringLiteral("primary"), todoCard);
      connect(driver, &QPushButton::clicked, this, []() {
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/nefarius/ViGEmBus/releases/latest")));
      });
      todoRows->addWidget(Theme::row(QStringLiteral("Controllers do not work in games yet"),
        QStringLiteral("The Deck's buttons reach Windows games through a virtual controller driver: ViGEmBus (free, Xbox 360 and DualShock 4) or Sunshine's Virtual HID Driver."), driver, todoCard));
    }
    if (firewallMissing) {
      auto *allow = Theme::button(QStringLiteral("Allow"), QStringLiteral("primary"), todoCard);
      allow->setEnabled(!busy);
      connect(allow, &QPushButton::clicked, this, [this]() { host_->openFirewall(); });
      todoRows->addWidget(Theme::row(QStringLiteral("Windows Firewall blocks the Deck"),
        QStringLiteral("Windows asks once for permission to open the ports."), allow, todoCard));
    }
    if (updateOffered) {
      auto *update = Theme::button(QStringLiteral("Update"), QString(), todoCard);
      update->setEnabled(!busy);
      connect(update, &QPushButton::clicked, this, [this]() { host_->install(); });
      todoRows->addWidget(Theme::row(QStringLiteral("A newer host engine came with Solstice"),
        QStringLiteral("Windows asks for permission. Updating stops a running stream."), update, todoCard));
    }
    if (noGames) {
      auto *find = Theme::button(QStringLiteral("Find games"), QStringLiteral("primary"), todoCard);
      connect(find, &QPushButton::clicked, this, [this]() { findGamesOnThisPc(); });
      todoRows->addWidget(Theme::row(QStringLiteral("No games added yet"),
        QStringLiteral("Find the games installed on this PC and offer them to your Deck."), find, todoCard));
    }
    if (noAccount) {
      auto *create = Theme::button(QStringLiteral("Create account"), QStringLiteral("primary"), todoCard);
      create->setEnabled(!busy);
      connect(create, &QPushButton::clicked, this, [this]() { host_->install(); });
      todoRows->addWidget(Theme::row(QStringLiteral("No Web UI account yet"),
        QStringLiteral("The host engine needs an account before its web page can be opened."), create, todoCard));
    }
    if (clients.isEmpty()) {
      todoRows->addWidget(Theme::row(QStringLiteral("No Deck paired yet"),
        QStringLiteral("On the Deck, open Solstice and add this PC. Its request appears here."), nullptr, todoCard));
    }
    hostLayout_->addWidget(todoCard);
  }

  hostLayout_->addWidget(Theme::label(QStringLiteral("This PC"), QStringLiteral("subhead"), hostContent_));
  QVBoxLayout *thisRows = nullptr;
  QFrame *thisCard = makeCard(hostContent_, &thisRows, 20, 8, 0);
  auto *addressValue = Theme::label(host_->localAddress().isEmpty() ? QStringLiteral("No network") : host_->localAddress(),
                                    QStringLiteral("rowTitle"), thisCard);
  thisRows->addWidget(Theme::row(QStringLiteral("Address"),
    QStringLiteral("A Deck on the same network finds this PC by itself."), addressValue, thisCard));
  auto *gamesCount = Theme::button(QString::number(offers.size()), QStringLiteral("small"), thisCard);
  connect(gamesCount, &QPushButton::clicked, this, [this]() { showHostScreen(QStringLiteral("games")); });
  thisRows->addWidget(Theme::row(QStringLiteral("Games on offer"), QString(), gamesCount, thisCard));
  auto *devicesCount = Theme::button(QString::number(clients.size()), QStringLiteral("small"), thisCard);
  connect(devicesCount, &QPushButton::clicked, this, [this]() { showHostScreen(QStringLiteral("devices")); });
  thisRows->addWidget(Theme::row(QStringLiteral("Paired devices"), QString(), devicesCount, thisCard));
  auto *autoStart = new Theme::Switch(thisCard);
  autoStart->setChecked(host_->startAtLogin());
  connect(autoStart, &Theme::Switch::toggled, this, [this](bool on) { host_->setStartAtLogin(on); });
  thisRows->addWidget(Theme::row(QStringLiteral("Start with Windows"),
    QStringLiteral("The PC is ready for a Deck as soon as you log in."), autoStart, thisCard));
  if (!noAccount) {
    auto *creds = Theme::label(QStringLiteral("%1 · %2").arg(host_->webUiUser(), host_->webUiPassword()),
                               QStringLiteral("rowTitle"), thisCard);
    creds->setTextInteractionFlags(Qt::TextSelectableByMouse);
    thisRows->addWidget(Theme::row(QStringLiteral("Web UI account"),
      QStringLiteral("For what Solstice does not cover, such as adding a program by hand."), creds, thisCard));
  } else {
    auto *create = Theme::button(QStringLiteral("Create account"), QStringLiteral("primary"), thisCard);
    connect(create, &QPushButton::clicked, this, [this]() { host_->install(); });
    thisRows->addWidget(Theme::row(QStringLiteral("Web UI account"),
      QStringLiteral("It needs an account before its web page can be opened."), create, thisCard));
  }
  hostLayout_->addWidget(thisCard);
  hostLayout_->addStretch(1);
}

void MainWindow::rebuildHostGames() {
  const QList<HostApp> offers = host_->offers();
  auto *titleRow = new QHBoxLayout();
  auto *titles = new QVBoxLayout();
  titles->addWidget(Theme::label(QStringLiteral("Games on offer"), QStringLiteral("section"), hostContent_));
  auto *sub = Theme::label(offers.isEmpty() ? QStringLiteral("What a paired Deck can start on this PC.")
    : QStringLiteral("What a paired Deck can start on this PC. Pick one to change its cover."), QStringLiteral("muted"), hostContent_);
  sub->setWordWrap(true);
  titles->addWidget(sub);
  titleRow->addLayout(titles, 1);
  auto *buttons = new QHBoxLayout();
  buttons->setSpacing(10);
  auto *addProgram = Theme::button(QStringLiteral("Add a program…"), QString(), hostContent_);
  addProgram->setIcon(Theme::icon(QStringLiteral("plus"), Theme::Text, 16));
  addProgram->setIconSize(QSize(16, 16));
  addProgram->setEnabled(host_->running());
  connect(addProgram, &QPushButton::clicked, this, [this]() {
    const QString file = QFileDialog::getOpenFileName(this, QStringLiteral("Add a program"), QString(), QStringLiteral("Programs (*.exe)"));
    if (file.isEmpty()) return;
    QString message;
    if (!host_->addProgram(file, &message)) {
      notify(message, true);
      rebuildHost();
    } else {
      notify(QStringLiteral("%1 added.").arg(QFileInfo(file).completeBaseName()));
      doFindMissingCovers();
    }
  });
  auto *findGames = Theme::button(host_->scanBusy() ? QStringLiteral("Looking for games…") : QStringLiteral("Find games on this PC"),
                                  QStringLiteral("primary"), hostContent_);
  findGames->setIcon(Theme::icon(QStringLiteral("search"), Theme::AccentInk, 16));
  findGames->setIconSize(QSize(16, 16));
  findGames->setEnabled(!host_->scanBusy());
  findGames->setProperty("first", true);
  connect(findGames, &QPushButton::clicked, this, [this]() { findGamesOnThisPc(); });
  buttons->addWidget(addProgram);
  buttons->addWidget(findGames);
  titleRow->addLayout(buttons);
  hostLayout_->addLayout(titleRow);

  int bare = 0;
  for (const HostApp &app : offers) if (app.art.isEmpty()) bare += 1;
  if (bare > 0) {
    auto *findCovers = Theme::button(QStringLiteral("Find covers"), QString(), hostContent_);
    findCovers->setIcon(Theme::icon(QStringLiteral("search"), Theme::Text, 16));
    findCovers->setIconSize(QSize(16, 16));
    connect(findCovers, &QPushButton::clicked, this, [this]() { doFindMissingCovers(); });
    QVBoxLayout *coverRows = nullptr;
    QFrame *coverCard = makeCard(hostContent_, &coverRows, 20, 8, 0);
    coverRows->addWidget(Theme::row(bare == 1 ? QStringLiteral("One game has no cover") : QStringLiteral("%1 games have no cover").arg(bare),
      QStringLiteral("Solstice can look %1 up by name.").arg(bare == 1 ? QStringLiteral("it") : QStringLiteral("them")), findCovers, coverCard));
    hostLayout_->addWidget(coverCard);
  }
  if (offers.isEmpty()) {
    QVBoxLayout *emptyRows = nullptr;
    QFrame *emptyCard = makeCard(hostContent_, &emptyRows, 24, 22, 8);
    emptyRows->addWidget(Theme::label(QStringLiteral("No games on offer yet"), QStringLiteral("subhead"), emptyCard));
    auto *hint = Theme::label(QStringLiteral("Use Find games on this PC above, or add a program by hand, so a paired Deck has something to start."), QStringLiteral("muted"), emptyCard);
    hint->setWordWrap(true);
    emptyRows->addWidget(hint);
    hostLayout_->addWidget(emptyCard);
  } else {
    QVBoxLayout *gridRows = nullptr;
    QFrame *gridCard = makeCard(hostContent_, &gridRows, 20, 20, 0);
    auto *grid = new QWidget(gridCard);
    grid->setObjectName(QStringLiteral("transparent"));
    auto *flow = new FlowLayout(grid, 0, 16, 18);
    for (const HostApp &app : offers) {
      auto *box = new QWidget(grid);
      box->setObjectName(QStringLiteral("transparent"));
      auto *overlap = new QGridLayout(box);
      overlap->setContentsMargins(0, 0, 0, 0);
      auto *tile = new Theme::CoverTile(app.name, app.art, QString(), false, 154, box);
      connect(tile, &QAbstractButton::clicked, this, [this, app]() { showCoverSheet(app.index, app.name); });
      overlap->addWidget(tile, 0, 0);
      if (!app.id.isEmpty()) {
        auto *remove = Theme::button(QStringLiteral("\u00d7"), QStringLiteral("remove"), box);
        remove->setFixedSize(30, 30);
        remove->setToolTip(QStringLiteral("Stop offering %1").arg(app.name));
        remove->setAccessibleName(QStringLiteral("Stop offering %1").arg(app.name));
        connect(remove, &QPushButton::clicked, this, [this, app]() {
          QString message;
          if (!host_->removeGame(app.id, &message)) notify(message, true);
          else notify(QStringLiteral("%1 removed from the list.").arg(app.name));
          rebuildHost();
        });
        auto *corner = new QWidget(box);
        corner->setObjectName(QStringLiteral("transparent"));
        auto *cornerLayout = new QHBoxLayout(corner);
        cornerLayout->setContentsMargins(0, 12, 14, 0);
        cornerLayout->setSpacing(0);
        cornerLayout->addWidget(remove);
        overlap->addWidget(corner, 0, 0, Qt::AlignTop | Qt::AlignRight);
      }
      flow->addWidget(box);
    }
    gridRows->addWidget(grid);
    hostLayout_->addWidget(gridCard);
  }
  hostLayout_->addStretch(1);
}

void MainWindow::rebuildHostDevices() {
  hostLayout_->addWidget(Theme::label(QStringLiteral("Pairing requests"), QStringLiteral("subhead"), hostContent_));
  addPairingRequests(hostLayout_);
  hostLayout_->addWidget(Theme::label(QStringLiteral("Paired devices"), QStringLiteral("subhead"), hostContent_));
  const QList<HostDevice> clients = host_->pairedClients();
  QVBoxLayout *clientRows = nullptr;
  QFrame *clientCard = makeCard(hostContent_, &clientRows, 20, 8, 0);
  if (clients.isEmpty()) {
    auto *none = Theme::label(QStringLiteral("None yet. On the Deck, open Solstice and add this PC: its request appears here."),
                              QStringLiteral("muted"), clientCard);
    none->setWordWrap(true);
    auto *pad = new QVBoxLayout();
    pad->setContentsMargins(0, 8, 0, 8);
    pad->addWidget(none);
    clientRows->addLayout(pad);
  }
  for (const HostDevice &client : clients) {
    auto *unpair = Theme::button(QStringLiteral("Unpair"), QStringLiteral("small"), clientCard);
    unpair->setEnabled(!client.uuid.isEmpty());
    connect(unpair, &QPushButton::clicked, this, [this, client]() {
      QString message;
      if (!host_->unpairClient(client.uuid, &message)) notify(message, true);
      else notify(QStringLiteral("%1 unpaired.").arg(client.name));
      rebuildHost();
    });
    clientRows->addWidget(Theme::row(client.name, client.enabled
      ? QStringLiteral("Can stream from this PC.")
      : QStringLiteral("Disabled: cannot stream. Unpair it, then pair again."), unpair, clientCard));
  }
  hostLayout_->addWidget(clientCard);
  const QList<HostDevice> trusted = host_->trustedDevices();
  if (!trusted.isEmpty()) {
    hostLayout_->addWidget(Theme::label(QStringLiteral("Paired without asking"), QStringLiteral("subhead"), hostContent_));
    QVBoxLayout *trustedRows = nullptr;
    QFrame *trustedCard = makeCard(hostContent_, &trustedRows, 20, 8, 0);
    for (const HostDevice &entry : trusted) {
      auto *again = Theme::button(QStringLiteral("Ask again"), QStringLiteral("small"), trustedCard);
      connect(again, &QPushButton::clicked, this, [this, address = entry.address]() {
        host_->untrustDevice(address);
        rebuildHost();
      });
      trustedRows->addWidget(Theme::row(entry.name, entry.address, again, trustedCard));
    }
    hostLayout_->addWidget(trustedCard);
  }
  hostLayout_->addStretch(1);
}

void MainWindow::rebuildHostSettings() {
  const bool busy = host_->operationBusy();
  const HostOptions options = host_->options();
  auto *hostingCard = new QFrame(hostContent_);
  hostingCard->setObjectName(QStringLiteral("card"));
  auto *hostingLayout = new QVBoxLayout(hostingCard);
  hostingLayout->setContentsMargins(24, 20, 24, 16);
  hostingLayout->setSpacing(0);
  hostingLayout->addWidget(Theme::label(QStringLiteral("Hosting"), QStringLiteral("subhead"), hostingCard));
  auto *autoStart = new Theme::Switch(hostingCard);
  autoStart->setChecked(host_->startAtLogin());
  connect(autoStart, &Theme::Switch::toggled, this, [this](bool on) { host_->setStartAtLogin(on); });
  hostingLayout->addWidget(Theme::row(QStringLiteral("Start with Windows"),
    QStringLiteral("The PC is ready for a Deck as soon as you log in."), autoStart, hostingCard));
  auto *awake = new Theme::Switch(hostingCard);
  awake->setChecked(host_->keepAwake());
  connect(awake, &Theme::Switch::toggled, this, [this](bool on) { host_->setKeepAwake(on); });
  hostingLayout->addWidget(Theme::row(QStringLiteral("Keep this PC awake"),
    QStringLiteral("Stops this PC sleeping while hosting is running and no Deck is streaming, so a Deck can still connect later. The display may still sleep."),
    awake, hostingCard));
  auto *matchScreen = new Theme::Switch(hostingCard);
  matchScreen->setChecked(options.matchScreen);
  connect(matchScreen, &Theme::Switch::toggled, this, [this, options](bool on) {
    QString message;
    if (!host_->setOptions(on, options.gamepad, options.gamepadDriver, &message)) {
      notify(message.isEmpty() ? QStringLiteral("The host settings could not be saved.") : message, true);
    }
    rebuildHost();
  });
  hostingLayout->addWidget(Theme::row(QStringLiteral("Match the Deck's screen"),
    QStringLiteral("While streaming, this PC's screen takes the size, frame rate and HDR of the stream, and goes back afterwards. A size it cannot show is left alone."),
    matchScreen, hostingCard));
  auto *gamepad = Theme::button(gamepadLabel(options.gamepad) + QStringLiteral("  \u203a"), QStringLiteral("pick"), hostingCard);
  connect(gamepad, &QPushButton::clicked, this, [this, options, match = options.matchScreen]() {
    QList<QPair<QString, QString>> choices;
    for (const QString &key : options.gamepads) choices.append({key, gamepadLabel(key)});
    chooseValue(QStringLiteral("Controller type"), choices, options.gamepad, [this, match, driver = options.gamepadDriver](const QString &value) {
      QString message;
      if (!host_->setOptions(match, value, driver, &message)) {
        notify(message.isEmpty() ? QStringLiteral("The host settings could not be saved.") : message, true);
      }
      rebuildHost();
    });
  });
  hostingLayout->addWidget(Theme::row(QStringLiteral("Controller type"),
    QStringLiteral("What games believe the Deck is."), gamepad, hostingCard));
  const QString driverPolicy = options.gamepadDriver == QLatin1String("virtualhid") ? QStringLiteral("Virtual HID Driver only")
    : options.gamepadDriver == QLatin1String("vigembus") ? QStringLiteral("ViGEmBus only") : QStringLiteral("Automatic");
  auto *driverPick = Theme::button(driverPolicy + QStringLiteral("  \u203a"), QStringLiteral("pick"), hostingCard);
  connect(driverPick, &QPushButton::clicked, this, [this, options]() {
    chooseValue(QStringLiteral("Controller driver"),
                {{QStringLiteral("all"), QStringLiteral("Automatic (Virtual HID Driver when available, else ViGEmBus)")},
                 {QStringLiteral("virtualhid"), QStringLiteral("Virtual HID Driver only")},
                 {QStringLiteral("vigembus"), QStringLiteral("ViGEmBus only")}},
                options.gamepadDriver, [this, options](const QString &value) {
                  QString message;
                  if (!host_->setOptions(options.matchScreen, options.gamepad, value, &message)) {
                    notify(message.isEmpty() ? QStringLiteral("The host settings could not be saved.") : message, true);
                  }
                  rebuildHost();
                });
  });
  hostingLayout->addWidget(Theme::row(QStringLiteral("Controller driver"),
    QStringLiteral("Virtual HID Driver covers every controller type; ViGEmBus handles Xbox 360 and DualShock 4."),
    driverPick, hostingCard));
  const QString driver = host_->controllerDriver();
  auto *vigem = Theme::button(QStringLiteral("Get ViGEmBus"), QStringLiteral("small"), hostingCard);
  connect(vigem, &QPushButton::clicked, this, []() {
    QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/nefarius/ViGEmBus/releases/latest")));
  });
  hostingLayout->addWidget(Theme::row(QStringLiteral("Controllers"),
    driver == QLatin1String("virtualhid")
      ? QStringLiteral("Virtual HID Driver found — every controller type is available.")
      : (driver == QLatin1String("vigembus")
         ? QStringLiteral("ViGEmBus found — Xbox 360 and DualShock 4 work. Virtual HID Driver adds the rest.")
         : QStringLiteral("No controller driver found. ViGEmBus is free and covers Xbox 360 and DualShock 4; Virtual HID Driver covers every type.")),
    vigem, hostingCard));
  auto *switchRole = Theme::button(QStringLiteral("Switch"), QString(), hostingCard);
  connect(switchRole, &QPushButton::clicked, this, [this]() {
    config_->role = QStringLiteral("client");
    config_->save();
    rebuildAll();
    showLibrary();
  });
  hostingLayout->addWidget(Theme::row(QStringLiteral("Stream to this PC instead"),
    QStringLiteral("Solstice shows the library a Deck shows."), switchRole, hostingCard));
  hostLayout_->addWidget(hostingCard);

  auto *engineCard = new QFrame(hostContent_);
  engineCard->setObjectName(QStringLiteral("card"));
  auto *engineLayout = new QVBoxLayout(engineCard);
  engineLayout->setContentsMargins(24, 20, 24, 16);
  engineLayout->setSpacing(0);
  engineLayout->addWidget(Theme::label(QStringLiteral("Engine"), QStringLiteral("subhead"), engineCard));
  auto *reinstall = Theme::button(busy ? QStringLiteral("Setting up…") : QStringLiteral("Set up again"), QString(), engineCard);
  reinstall->setEnabled(!busy);
  connect(reinstall, &QPushButton::clicked, this, [this]() { host_->install(); });
  const QString installedVersion = host_->installedVersion();
  engineLayout->addWidget(Theme::row(QStringLiteral("Host engine %1").arg(installedVersion).trimmed(),
    QStringLiteral("Comes with Solstice and runs as administrator. Games start without those rights. If something is wrong with it, setting it up again keeps your games and paired Decks."),
    reinstall, engineCard));
  const bool hasAccount = !host_->webUiUser().isEmpty();
  auto *webPage = Theme::button(hasAccount ? QStringLiteral("Open") : QStringLiteral("Create account"),
                                hasAccount ? QString() : QStringLiteral("primary"), engineCard);
  webPage->setEnabled(hasAccount || !busy);
  connect(webPage, &QPushButton::clicked, this, [this, hasAccount]() {
    if (hasAccount) QDesktopServices::openUrl(QUrl(host_->webUiUrl()));
    else host_->install();
  });
  engineLayout->addWidget(Theme::row(QStringLiteral("Web page"),
    hasAccount ? QStringLiteral("For what Solstice does not cover, such as adding a program by hand. Log in with this account.")
               : QStringLiteral("It needs an account before it can be opened."), webPage, engineCard));
  if (hasAccount) {
    auto *creds = Theme::label(QStringLiteral("%1 · %2").arg(host_->webUiUser(), host_->webUiPassword()),
                               QStringLiteral("rowTitle"), engineCard);
    creds->setTextInteractionFlags(Qt::TextSelectableByMouse);
    engineLayout->addWidget(Theme::row(QStringLiteral("Account"), QString(), creds, engineCard));
  }
  hostLayout_->addWidget(engineCard);
  hostLayout_->addStretch(1);
}

void MainWindow::findGamesOnThisPc() {
  if (!host_->supported() || host_->scanBusy()) return;
  notify(QStringLiteral("Looking for games on this PC. This can take up to 25 seconds…"));
  host_->scanGames();
  rebuildHost();
}

void MainWindow::showScannedGames() {
  if (host_->scanBusy()) return;
  const QList<HostGame> games = host_->scannedGames();
  const QStringList errors = host_->scanErrors();
  if (games.isEmpty()) {
    QString message = QStringLiteral("No games were found on this PC.");
    if (!errors.isEmpty()) message += QLatin1Char('\n') + errors.join(QLatin1Char('\n'));
    notify(message, true);
    rebuildHost();
    return;
  }
  auto *sheet = new Theme::Sheet(this, true);
  sheet->setAttribute(Qt::WA_DeleteOnClose);
  int fresh = 0;
  int onOffer = 0;
  for (const HostGame &game : games) {
    if (game.added) onOffer += 1;
    else fresh += 1;
  }
  sheet->setSheetTitle(fresh > 0 ? QStringLiteral("Pick the games to offer") : QStringLiteral("Every game is on offer"));
  auto *lead = Theme::label(fresh > 0
    ? QStringLiteral("%1 game%2 on this PC, %3 already on offer. Pick the ones to offer to your Deck.")
        .arg(games.size()).arg(games.size() == 1 ? QString() : QStringLiteral("s")).arg(onOffer)
    : QStringLiteral("No games are left to add. Show Solstice where your games are below."),
    QStringLiteral("muted"), sheet);
  lead->setWordWrap(true);
  sheet->content()->addWidget(lead);
  if (!errors.isEmpty()) {
    auto *warning = Theme::label(errors.join(QStringLiteral("  ")), QString(), sheet);
    warning->setWordWrap(true);
    warning->setStyleSheet(QStringLiteral("color: %1; font-weight: 700;").arg(Theme::WarnDeep.name()));
    sheet->content()->addWidget(warning);
  }
  auto *scroll = new QScrollArea(sheet);
  scroll->setWidgetResizable(true);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  auto *scrollBody = new QWidget(scroll);
  scrollBody->setObjectName(QStringLiteral("transparent"));
  auto *bodyLayout = new QVBoxLayout(scrollBody);
  bodyLayout->setContentsMargins(0, 0, 10, 0);
  bodyLayout->setSpacing(10);
  scroll->setWidget(scrollBody);
  sheet->content()->addWidget(scroll, 1);

  auto picked = std::make_shared<QSet<QString>>();
  auto tiles = std::make_shared<QHash<QString, QPointer<Theme::CoverTile>>>();
  auto updater = std::make_shared<std::function<void()>>([]() {});
  auto addSection = [&](const QString &title, const QString &hint, const QList<HostGame> &list) {
    if (list.isEmpty()) return;
    bool anyFree = false;
    bool allPicked = true;
    for (const HostGame &game : list) {
      if (game.added) continue;
      anyFree = true;
      if (!picked->contains(game.id)) allPicked = false;
    }
    auto *head = new QHBoxLayout();
    auto *texts = new QVBoxLayout();
    if (!title.isEmpty()) texts->addWidget(Theme::label(title, QStringLiteral("subhead"), scrollBody));
    if (!hint.isEmpty()) {
      auto *hintLabel = Theme::label(hint, QStringLiteral("muted"), scrollBody);
      hintLabel->setWordWrap(true);
      texts->addWidget(hintLabel);
    }
    head->addLayout(texts, 1);
    if (anyFree) {
      auto *toggle = Theme::button(allPicked ? QStringLiteral("Clear all") : QStringLiteral("Pick all"),
                                   QStringLiteral("small"), scrollBody);
      connect(toggle, &QPushButton::clicked, this, [picked, tiles, list, allPicked, updater]() {
        for (const HostGame &game : list) {
          if (game.added) continue;
          if (allPicked) picked->remove(game.id);
          else picked->insert(game.id);
          if (auto *tile = tiles->value(game.id).data()) tile->setSelected(picked->contains(game.id));
        }
        (*updater)();
      });
      head->addWidget(toggle);
    }
    bodyLayout->addLayout(head);
    auto *grid = new QWidget(scrollBody);
    grid->setObjectName(QStringLiteral("transparent"));
    auto *flow = new FlowLayout(grid, 0, 12, 14);
    for (const HostGame &game : list) {
      auto *tile = new Theme::CoverTile(game.name, game.cover, QString(), false, 126, grid);
      tile->setHint(game.added ? QStringLiteral("On offer") : game.source);
      if (game.added) {
        tile->setEnabled(false);
      } else {
        connect(tile, &QAbstractButton::clicked, this, [picked, tiles, updater, id = game.id]() {
          if (picked->contains(id)) picked->remove(id);
          else picked->insert(id);
          if (auto *t = tiles->value(id).data()) t->setSelected(picked->contains(id));
          (*updater)();
        });
        tiles->insert(game.id, tile);
      }
      flow->addWidget(tile);
    }
    bodyLayout->addWidget(grid);
  };
  QList<HostGame> mainGames;
  QList<HostGame> maybeGames;
  for (const HostGame &game : games) {
    if (game.maybe) maybeGames << game;
    else mainGames << game;
  }
  addSection(QString(), QString(), mainGames);
  addSection(QStringLiteral("Maybe games"), QStringLiteral("Solstice isn't sure about these. Pick the ones that are."), maybeGames);

  bodyLayout->addWidget(Theme::label(QStringLiteral("Something missing?"), QStringLiteral("subhead"), scrollBody));
  for (const QString &folder : host_->gameFolders()) {
    auto *remove = Theme::button(QStringLiteral("Remove"), QString(), scrollBody);
    connect(remove, &QPushButton::clicked, this, [this, sheet, folder]() {
      host_->setGameFolder(folder, false);
      sheet->accept();
      QTimer::singleShot(0, this, [this]() { showScannedGames(); });
    });
    bodyLayout->addWidget(Theme::row(folder, QStringLiteral("Solstice always looks here."), remove, scrollBody));
  }
  auto *chooseFolder = Theme::button(QStringLiteral("Choose a folder…"), QString(), scrollBody);
  connect(chooseFolder, &QPushButton::clicked, this, [this, sheet]() {
    const QString dir = QFileDialog::getExistingDirectory(sheet, QStringLiteral("Choose a folder to look for games in"));
    if (dir.isEmpty()) return;
    host_->setGameFolder(dir, true);
    sheet->accept();
    QTimer::singleShot(0, this, [this]() { showScannedGames(); });
  });
  bodyLayout->addWidget(Theme::row(QStringLiteral("Look in another folder"), QStringLiteral("For games in an unusual place."),
                                   chooseFolder, scrollBody));
  auto *chooseProgram = Theme::button(QStringLiteral("Choose a program…"), QString(), scrollBody);
  connect(chooseProgram, &QPushButton::clicked, this, [this, sheet]() {
    const QString file = QFileDialog::getOpenFileName(sheet, QStringLiteral("Add a program"), QString(), QStringLiteral("Programs (*.exe)"));
    if (file.isEmpty()) return;
    QString message;
    if (!host_->addProgram(file, &message)) {
      notify(message, true);
      sheet->accept();
      hostScreen_ = QStringLiteral("games");
      rebuildHost();
      return;
    }
    notify(QStringLiteral("%1 added.").arg(QFileInfo(file).completeBaseName()));
    sheet->accept();
    hostScreen_ = QStringLiteral("games");
    rebuildHost();
    QTimer::singleShot(0, this, [this]() { doFindMissingCovers(); });
  });
  bodyLayout->addWidget(Theme::row(QStringLiteral("Add a program yourself"), QStringLiteral("Anything that starts on this PC can be on offer."),
                                   chooseProgram, scrollBody));
  bodyLayout->addStretch(1);

  auto *cancel = Theme::button(fresh > 0 ? QStringLiteral("Cancel") : QStringLiteral("Back"), QString(), sheet);
  connect(cancel, &QPushButton::clicked, sheet, &QDialog::reject);
  auto *offer = Theme::button(QStringLiteral("Offer games"), QStringLiteral("primary bigPrimary"), sheet);
  *updater = [offer, picked]() {
    const int count = picked->size();
    offer->setText(count > 0 ? QStringLiteral("Offer %1 game%2").arg(count).arg(count == 1 ? QString() : QStringLiteral("s"))
                             : QStringLiteral("Offer games"));
    offer->setEnabled(count > 0);
  };
  (*updater)();
  connect(offer, &QPushButton::clicked, this, [this, sheet, picked]() {
    int added = 0;
    QStringList failed;
    const QList<HostGame> all = host_->scannedGames();
    for (const HostGame &game : all) {
      if (!picked->contains(game.id)) continue;
      QString message;
      if (host_->offerGame(game, &message)) added += 1;
      else failed << QStringLiteral("%1: %2").arg(game.name, message);
    }
    if (added > 0) {
      QString coverMessage;
      host_->findMissingCovers(&coverMessage);
    }
    QString summary = added > 0 ? QStringLiteral("Added %1 game%2 to the list on offer.").arg(added).arg(added == 1 ? QString() : QStringLiteral("s"))
                                : QStringLiteral("No games were added.");
    if (!failed.isEmpty()) summary += QLatin1Char('\n') + failed.join(QLatin1Char('\n'));
    notify(summary, added == 0);
    sheet->accept();
    hostScreen_ = QStringLiteral("games");
    rebuildHost();
  });
  sheet->actions()->addWidget(cancel);
  sheet->actions()->addWidget(offer);
  sheet->open();
  rebuildHost();
}

void MainWindow::doFindMissingCovers() {
  notify(QStringLiteral("Looking for covers…"));
  QApplication::setOverrideCursor(Qt::WaitCursor);
  QString message;
  const int found = host_->findMissingCovers(&message);
  QApplication::restoreOverrideCursor();
  if (found < 0) notify(message, true);
  else if (found > 0) notify(QStringLiteral("Found covers for %1 game%2.").arg(found).arg(found == 1 ? QString() : QStringLiteral("s")));
  else notify(QStringLiteral("No covers were found."), true);
  rebuildHost();
}

void MainWindow::showCoverSheet(int index, const QString &name) {
  auto *sheet = new Theme::Sheet(this, true);
  sheet->setAttribute(Qt::WA_DeleteOnClose);
  sheet->setSheetTitle(QStringLiteral("A cover for %1").arg(name));
  auto *searchRow = new QWidget(sheet);
  searchRow->setObjectName(QStringLiteral("transparent"));
  auto *searchLayout = new QHBoxLayout(searchRow);
  searchLayout->setContentsMargins(0, 0, 0, 0);
  searchLayout->setSpacing(8);
  auto *query = new QLineEdit(searchRow);
  query->setText(name);
  query->setPlaceholderText(name);
  auto *search = Theme::button(QStringLiteral("Search"), QStringLiteral("primary"), searchRow);
  searchLayout->addWidget(query, 1);
  searchLayout->addWidget(search);
  sheet->content()->addWidget(searchRow);
  auto *status = Theme::label(QStringLiteral("Search by name, or choose a picture from this PC."), QStringLiteral("muted"), sheet);
  status->setWordWrap(true);
  sheet->content()->addWidget(status);
  auto *scroll = new QScrollArea(sheet);
  scroll->setWidgetResizable(true);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  auto *results = new QWidget(scroll);
  results->setObjectName(QStringLiteral("transparent"));
  auto *flow = new FlowLayout(results, 0, 12, 14);
  scroll->setWidget(results);
  sheet->content()->addWidget(scroll, 1);

  auto busy = std::make_shared<bool>(false);
  QPointer<Theme::Sheet> sheetPtr(sheet);
  QPointer<QLabel> statusPtr(status);
  QPointer<QWidget> resultsPtr(results);
  auto perform = [this, index, sheetPtr, resultsPtr, statusPtr, busy](const QString &text) {
    if (*busy || !sheetPtr || !resultsPtr || !statusPtr) return;
    *busy = true;
    statusPtr->setText(QStringLiteral("Looking for covers…"));
    QLayout *layout = resultsPtr->layout();
    while (QLayoutItem *item = layout->takeAt(0)) {
      if (QWidget *widget = item->widget()) widget->deleteLater();
      delete item;
    }
    QApplication::processEvents();
    QString message;
    const QList<HostManager::CoverChoice> found = host_->searchCovers(index, text, &message);
    *busy = false;
    if (!sheetPtr || !resultsPtr || !statusPtr) return;
    if (found.isEmpty()) {
      statusPtr->setText(message.isEmpty() ? QStringLiteral("No covers were found. Try another name, or choose a picture from this PC.") : message);
      return;
    }
    statusPtr->setText(QStringLiteral("Pick the cover to use."));
    for (const HostManager::CoverChoice &choice : found) {
      auto *tile = new QToolButton(resultsPtr);
      tile->setObjectName(QStringLiteral("coverchoice"));
      tile->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
      tile->setIconSize(QSize(112, 168));
      tile->setFixedSize(132, 228);
      tile->setText(choice.name + (choice.year.isEmpty() ? QString() : QStringLiteral("\n%1").arg(choice.year)));
      tile->setToolTip(choice.name);
      tile->setCursor(Qt::PointingHandCursor);
      QPointer<QToolButton> guard(tile);
      QNetworkRequest request{QUrl(choice.thumb)};
      request.setRawHeader("User-Agent", "solstice-native");
      QNetworkReply *reply = network_->get(request);
      connect(reply, &QNetworkReply::finished, this, [reply, guard]() {
        reply->deleteLater();
        if (!guard || reply->error() != QNetworkReply::NoError) return;
        QPixmap pixmap;
        if (pixmap.loadFromData(reply->readAll())) {
          guard->setIcon(QIcon(pixmap.scaled(QSize(112, 168), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation)));
        }
      });
      connect(tile, &QToolButton::clicked, this, [this, sheetPtr, index, key = choice.key]() {
        QString failure;
        if (host_->useCover(index, key, &failure)) {
          notify(QStringLiteral("Cover saved."));
          if (sheetPtr) sheetPtr->accept();
          rebuildHost();
        } else {
          notify(failure.isEmpty() ? QStringLiteral("The cover could not be used.") : failure, true);
        }
      });
      layout->addWidget(tile);
    }
  };
  connect(search, &QPushButton::clicked, this, [perform, query]() { perform(query->text().trimmed()); });
  connect(query, &QLineEdit::returnPressed, this, [perform, query]() { perform(query->text().trimmed()); });

  auto *chooseFile = Theme::button(QStringLiteral("Choose a file…"), QString(), sheet);
  connect(chooseFile, &QPushButton::clicked, this, [this, sheet, index]() {
    const QString file = QFileDialog::getOpenFileName(sheet, QStringLiteral("Choose a cover"), QString(),
                                                      QStringLiteral("Images (*.png *.jpg *.jpeg *.webp *.bmp)"));
    if (file.isEmpty()) return;
    QString failure;
    if (host_->setCoverFile(index, file, &failure)) {
      notify(QStringLiteral("Cover saved."));
      sheet->accept();
      rebuildHost();
    } else {
      notify(failure.isEmpty() ? QStringLiteral("That picture could not be used.") : failure, true);
    }
  });
  sheet->actions()->addWidget(chooseFile);
  bool hasCover = false;
  for (const HostApp &app : host_->offers()) {
    if (app.index == index && !app.art.isEmpty()) hasCover = true;
  }
  if (hasCover) {
    auto *remove = Theme::button(QStringLiteral("Remove cover"), QString(), sheet);
    QPointer<Theme::Sheet> sheetGuard(sheet);
    connect(remove, &QPushButton::clicked, this, [this, sheetGuard, index]() {
      QString failure;
      if (host_->clearCover(index, &failure)) {
        notify(QStringLiteral("Cover removed."));
        if (sheetGuard) sheetGuard->accept();
        rebuildHost();
      } else {
        notify(failure.isEmpty() ? QStringLiteral("The cover could not be removed.") : failure, true);
      }
    });
    sheet->actions()->addWidget(remove);
  }
  auto *close = Theme::button(QStringLiteral("Close"), QString(), sheet);
  connect(close, &QPushButton::clicked, sheet, &QDialog::reject);
  sheet->actions()->addWidget(close);
  sheet->open();
  QTimer::singleShot(0, this, [perform, name]() { perform(name); });
}

// ---- the tray and closing ----------------------------------------------------------------------

void MainWindow::setupTray() {
  if (!host_->supported() || tray_) return;
  tray_ = new QSystemTrayIcon(windowIcon(), this);
  auto *menu = new QMenu(this);
  auto addAction = [this, menu](const QString &text, std::function<void()> action) {
    QAction *item = menu->addAction(text);
    connect(item, &QAction::triggered, this, [action]() { action(); });
    return item;
  };
  addAction(QStringLiteral("Show Solstice"), [this]() { showNormal(); raise(); activateWindow(); });
  addAction(QStringLiteral("Start hosting"), [this]() { host_->start(); });
  addAction(QStringLiteral("Stop hosting"), [this]() { host_->stop(); });
  addAction(QStringLiteral("Web UI"), [this]() { QDesktopServices::openUrl(QUrl(host_->webUiUrl())); });
  menu->addSeparator();
  addAction(QStringLiteral("Quit"), [this]() { closing_ = true; qApp->quit(); });
  tray_->setContextMenu(menu);
  tray_->setToolTip(QStringLiteral("Solstice"));
  connect(tray_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
    if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
      showNormal();
      raise();
      activateWindow();
    }
  });
  tray_->show();
}

void MainWindow::startHostingOnLaunch() {
  if (!host_->supported()) return;
  if (!host_->installed() || !host_->startAtLogin()) return;
  if (host_->running() || host_->operationBusy()) return;
  host_->start();
}

void MainWindow::closeEvent(QCloseEvent *event) {
  if (!closing_ && host_->supported() && tray_ && tray_->isVisible()) {
    hide();
    event->ignore();
    return;
  }
  closing_ = true;
  if (overlay_) overlay_->hide();
  if (statsCard_) statsCard_->hide();
  if (noticeCard_) noticeCard_->hide();
  event->accept();
}

void MainWindow::handleStartupArgs(const QStringList &args) {
  QString hostId;
  QString app;
  for (const QString &arg : args) {
    if (arg.startsWith(QStringLiteral("--solstice-host="))) hostId = arg.mid(QStringLiteral("--solstice-host=").size());
    if (arg.startsWith(QStringLiteral("--solstice-app="))) {
      const QByteArray raw = QByteArray::fromBase64(arg.mid(QStringLiteral("--solstice-app=").size()).toLatin1(),
                                                    QByteArray::Base64UrlEncoding);
      app = QString::fromUtf8(raw);
    }
  }
  if (!hostId.isEmpty() && config_->hostById(hostId)) {
    config_->hostId = hostId;
    rebuildAll();
  }
  if (!app.isEmpty()) {
    QTimer::singleShot(500, this, [this, app]() {
      openGame(app);
      startStreamNow(config_->hostId, app);
    });
  }
}

// ---- streaming ---------------------------------------------------------------------------------

bool MainWindow::isDocked() const {
  const QList<QScreen *> screens = QGuiApplication::screens();
  if (screens.size() > 1) return true;
  if (screens.isEmpty()) return false;
  const QSize size = screens.first()->geometry().size();
  return size.width() > 1280 || size.height() > 800;
}

void MainWindow::startStream(const QString &name) {
  Host *host = config_->selectedHost();
  if (!host) return;
  if (engine_->streaming()) {
    notify(QStringLiteral("A stream is already running."), true);
    return;
  }
  if (answers_.value(host->id, 0) == 2 && !host->mac.isEmpty()) {
    const QString hostId = host->id;
    auto *sheet = new Theme::Sheet(this);
    sheet->setAttribute(Qt::WA_DeleteOnClose);
    sheet->setSheetTitle(QStringLiteral("%1 does not answer").arg(host->name));
    auto *text = Theme::label(QStringLiteral("If it is asleep, Solstice can wake it and start %1 as soon as it answers. A PC that was shut down can take a minute.").arg(name),
                              QStringLiteral("muted"), sheet);
    text->setWordWrap(true);
    sheet->content()->addWidget(text);
    auto *cancel = Theme::button(QStringLiteral("Cancel"), QString(), sheet);
    connect(cancel, &QPushButton::clicked, sheet, &QDialog::reject);
    auto *wake = Theme::button(QStringLiteral("Wake and stream"), QStringLiteral("primary"), sheet);
    connect(wake, &QPushButton::clicked, this, [this, sheet, hostId, name]() {
      const Host *target = config_->hostById(hostId);
      if (!target) return;
      sheet->accept();
      wakingHostId_ = hostId;
      pendingWakeApp_ = name;
      notify(QStringLiteral("Waking %1…").arg(target->name));
      engine_->wake(target->address, target->mac);
    });
    sheet->actions()->addWidget(cancel);
    sheet->actions()->addWidget(wake);
    sheet->open();
    return;
  }
  startStreamNow(host->id, name);
}

void MainWindow::startStreamNow(const QString &hostId, const QString &name) {
  Host *host = config_->hostById(hostId);
  if (!host) return;
  if (engine_->streaming()) return;
  failedApp_.clear();
  failedReason_.clear();
  failedHostId_.clear();
  reconnectAttempt_ = 0;
  streamWatch_.reset();
  const QString mode = config_->streamingPresetMode(host->id, name, isDocked());
  StreamOptions options;
  options.address = host->address;
  options.appName = name;
  options.presetMode = mode;
  options.hasPreset = mode != QLatin1String("auto");
  if (options.hasPreset) options.preset = config_->preset(mode);
  options.input = config_->streamingInput(host->id, name);
  options.launchName = config_->launchName(host->id, name);
  options.performanceOverlay = config_->statsOnStart;
  options.statusEvents = engine_->supportsStatusEvents();
  options.yuv444 = config_->yuv444;
  options.framePacing = config_->framePacing;
  options.audioConfig = config_->audioConfig;
  options.videoDecoder = config_->videoDecoder;
  options.videoRenderer = config_->videoRenderer;
  options.reverseScroll = config_->reverseScroll;
  options.keepAwake = config_->keepAwake;
  options.multiController = config_->multiController;
  options.muteOnFocusLoss = config_->muteOnFocusLoss;
  options.backgroundGamepad = config_->backgroundGamepad;
  options.touchscreenTrackpad = config_->touchscreenTrackpad;
  options.packetSize = config_->packetSize;
  config_->recordStreamed(host->id, name);
  focusGame_ = name;
  lastDocked_ = isDocked();
  if (openHostId_ == host->id && openApp_ == name) {
    openApp_.clear();
    openHostId_.clear();
  }
  engine_->startStream(options);
  if (!engine_->streaming()) return;
  overlay_->setElapsed(0);
  if (engine_->streaming()) sessionTimer_->start();
  refreshOverlaySession();
  if (config_->statsOnStart) {
    if (!statsCard_->isVisible()) toggleStats();
  }
  notify(QStringLiteral("Starting %1…").arg(name));
  if (!detailGame_.isEmpty()) rebuildDetail();
}

void MainWindow::switchSessionPreset(const QString &mode) {
  if (!engine_->streaming()) return;
  Host *host = config_->selectedHost();
  if (!host) return;
  const QString app = engine_->currentApp();
  StreamOptions options;
  options.address = host->address;
  options.appName = app;
  options.presetMode = mode;
  options.hasPreset = mode != QLatin1String("auto");
  if (options.hasPreset) options.preset = config_->preset(mode);
  options.input = config_->streamingInput(host->id, app);
  options.launchName = config_->launchName(host->id, app);
  options.performanceOverlay = config_->statsOnStart;
  options.statusEvents = engine_->supportsStatusEvents();
  options.yuv444 = config_->yuv444;
  options.framePacing = config_->framePacing;
  options.audioConfig = config_->audioConfig;
  options.videoDecoder = config_->videoDecoder;
  options.videoRenderer = config_->videoRenderer;
  options.reverseScroll = config_->reverseScroll;
  options.keepAwake = config_->keepAwake;
  options.multiController = config_->multiController;
  options.muteOnFocusLoss = config_->muteOnFocusLoss;
  options.backgroundGamepad = config_->backgroundGamepad;
  options.touchscreenTrackpad = config_->touchscreenTrackpad;
  options.packetSize = config_->packetSize;
  streamWatch_.reset();
  engine_->switchStreamPreset(options);
  refreshOverlaySession();
}

void MainWindow::stopStream(bool confirmed) {
  if (!engine_->streaming()) return;
  if (!confirmed && config_->confirmQuit) {
    askConfirm(QStringLiteral("End stream"), QStringLiteral("End the stream? The game stays open on the PC."),
               QStringLiteral("End stream"), false, [this]() { stopStream(true); });
    return;
  }
  engine_->stopStream();
}

void MainWindow::quitGame(bool confirmed) {
  Host *host = config_->selectedHost();
  if (!host) return;
  if (!confirmed && config_->confirmQuit) {
    askConfirm(QStringLiteral("Quit game"), QStringLiteral("Quit the game on the PC? Unsaved progress may be lost."),
               QStringLiteral("Quit game"), true, [this]() { quitGame(true); });
    return;
  }
  quitRequested_ = true;
  if (openHostId_ == host->id) {
    openApp_.clear();
    openHostId_.clear();
  }
  engine_->quitGame(host->address);
}

void MainWindow::toggleOverlay() {
  if (!overlay_) return;
  if (overlay_->isVisible()) {
    overlay_->hide();
    showingOverlay_ = false;
    return;
  }
  updateOverlayGeometry();
  if (engine_->streaming()) {
    refreshOverlaySession();
    overlay_->setElapsed(streamElapsed());
  } else {
    overlay_->clearSession();
  }
  overlay_->show();
  overlay_->raise();
  overlay_->activateWindow();
  if (padMode_) focusFirst(overlay_);
  showingOverlay_ = true;
}

void MainWindow::toggleStats() {
  if (!statsCard_) return;
  if (statsCard_->isVisible()) {
    statsCard_->hide();
    return;
  }
  if (QScreen *screen = QGuiApplication::primaryScreen()) {
    const QRect area = screen->availableGeometry();
    statsCard_->move(area.left() + 24, area.top() + 24);
  }
  statsCard_->setStats(engine_->stats());
  statsCard_->show();
  statsCard_->raise();
}

void MainWindow::pasteClipboard() {
  if (!engine_->streaming()) {
    notify(QStringLiteral("Start a stream before pasting the clipboard."));
    return;
  }
  if (!engine_->pasteClipboard()) {
    showStreamNotice(QStringLiteral("This streaming engine cannot paste the clipboard."));
  }
}

void MainWindow::showStreamNotice(const QString &text) {
  if (!noticeCard_ || text.isEmpty()) return;
  if (!engine_->streaming()) {
    notify(text);
    return;
  }
  noticeCard_->showNotice(text);
  if (QScreen *screen = QGuiApplication::primaryScreen()) {
    const QRect area = screen->availableGeometry();
    noticeCard_->move(area.center().x() - noticeCard_->width() / 2,
                      qMax(area.top() + 24, area.bottom() - noticeCard_->height() - 96));
  }
  noticeCard_->show();
  noticeCard_->raise();
  if (noticeTimer_) noticeTimer_->start(4500);
}

void MainWindow::updateOverlayGeometry() {
  if (!overlay_) return;
  if (QScreen *screen = QGuiApplication::primaryScreen()) {
    const QRect area = screen->availableGeometry();
    overlay_->move(area.center().x() - overlay_->width() / 2, area.top() + 70);
  }
}

qint64 MainWindow::streamElapsed() const {
  if (!engine_->streaming() || engine_->startedAt() <= 0) return 0;
  return qMax<qint64>(0, (QDateTime::currentMSecsSinceEpoch() - engine_->startedAt()) / 1000);
}

void MainWindow::tickSession() {
  if (!engine_->streaming()) {
    sessionTimer_->stop();
    return;
  }
  const qint64 elapsed = streamElapsed();
  overlay_->setElapsed(elapsed);
  if (QLabel *label = detailPage_ ? detailPage_->findChild<QLabel *>(QStringLiteral("streamStatus")) : nullptr) {
    label->setText(QStringLiteral("Streaming — %1").arg(formatStreamTime(elapsed)));
  }
}

// ---- keys and the controller ---------------------------------------------------------------------

QDialog *MainWindow::activeSheet() const {
  QWidget *modal = QApplication::activeModalWidget();
  if (modal) return modal->objectName() == QLatin1String("sheetDialog") ? static_cast<QDialog *>(modal) : nullptr;
  // On a bare X server there may be no window manager to hand a sheet the
  // active-window role; a visible sheet still is the sheet in front.
  for (QWidget *top : QApplication::topLevelWidgets()) {
    if (top && top->isVisible() && dynamic_cast<Theme::Sheet *>(top)) return qobject_cast<QDialog *>(top);
  }
  return nullptr;
}

// What a controller can move about: the sheet in front, the overlay while a
// stream is on, or the page of the window.
QWidget *MainWindow::navScope() const {
  if (QDialog *sheet = activeSheet()) return sheet;
  if (QApplication::activeModalWidget() || QApplication::activePopupWidget()) return nullptr;
  if (overlay_ && overlay_->isVisible() && overlay_->isActiveWindow()) return overlay_;
  if (stack_ && centralWidget()) return centralWidget();
  return nullptr;
}

void MainWindow::noteFocus(QWidget *widget) {
  if (!widget) return;
  rememberFocus(widget);
  if (auto *tile = dynamic_cast<Theme::CoverTile *>(widget)) {
    // A game the list is at is the one X and Y are about.
    if (libraryContent_ && libraryContent_->isAncestorOf(tile) && stack_ && stack_->currentIndex() == libraryIndex_) {
      focusGame_ = tile->name();
      refreshPadBar();
    }
  }
  scrollIntoView(widget);
}

void MainWindow::rememberFocus(QWidget *widget) {
  if (!widget || widget->window() != this || !padMode_) return;
  QWidget *page = nullptr;
  for (QWidget *candidate : {static_cast<QWidget *>(libraryContent_), static_cast<QWidget *>(detailPage_),
                             static_cast<QWidget *>(pcsContent_), static_cast<QWidget *>(settingsBody_),
                             static_cast<QWidget *>(hostContent_)}) {
    if (candidate && candidate->isAncestorOf(widget)) {
      page = candidate;
      break;
    }
  }
  if (!page) return;
  const int slot = focusableIn(page).indexOf(widget);
  if (slot < 0) return;
  focusMemoryPage_ = page;
  focusMemorySlot_ = slot;
}

// A screen that is built again keeps the controller on the same row: the
// layout is put back together in the same order, so the slot still points at
// the switch or button that was just used.
void MainWindow::restoreFocusMemory(QWidget *container) {
  if (!container || container == libraryContent_) return;
  if (!padMode_ || focusMemoryPage_ != container || focusMemorySlot_ < 0) return;
  QPointer<QWidget> page(container);
  const int slot = focusMemorySlot_;
  QTimer::singleShot(0, this, [this, page, slot]() {
    if (!page || !padMode_) return;
    const QList<QWidget *> widgets = focusableIn(page);
    if (slot < 0 || slot >= widgets.size()) return;
    QWidget *target = widgets.at(slot);
    if (!target || !target->isVisible() || !target->isEnabled()) return;
    target->setFocus(Qt::OtherFocusReason);
    noteFocus(target);
  });
}

void MainWindow::scrollIntoView(QWidget *widget) {
  if (!widget) return;
  QScrollArea *area = scrollerOf(widget);
  if (!area) return;
  const QRect box = globalArea(widget);
  QWidget *viewport = area->viewport();
  const QRect shown(viewport->mapToGlobal(QPoint(0, 0)), viewport->size());
  int dock = 0;
  if (padBar_ && padBar_->isVisible() && padBar_->window() == window() && area->window() == window()) {
    const QRect bar = globalArea(padBar_);
    if (bar.intersects(shown)) dock = qMax(0, shown.bottom() - bar.top() + 10);
  }
  const int topLimit = shown.top() + 10;
  const int bottomLimit = shown.bottom() - dock - 10;
  int delta = 0;
  if (box.top() < topLimit) delta = box.top() - topLimit;
  else if (box.bottom() > bottomLimit) delta = box.bottom() - bottomLimit;
  if (delta == 0) return;
  if (QScrollBar *bar = area->verticalScrollBar()) bar->setValue(bar->value() + delta);
}

void MainWindow::scrollSheetPage(int direction) {
  QDialog *sheet = activeSheet();
  if (!sheet) return;
  for (QScrollArea *area : sheet->findChildren<QScrollArea *>()) {
    if (!area || !area->isVisible()) continue;
    QScrollBar *bar = area->verticalScrollBar();
    if (!bar || bar->maximum() <= 0) continue;
    const int step = qMax(80, area->viewport()->height() * 4 / 5);
    bar->setValue(bar->value() + direction * step);
    return;
  }
}

void MainWindow::focusPageStart() {
  QWidget *scope = navScope();
  if (!scope) return;
  QWidget *chosen = nullptr;
  if (scope == centralWidget()) {
    const int pageIndex = stack_ ? stack_->currentIndex() : -1;
    if (pageIndex == libraryIndex_ && libraryContent_) {
      // Onto the game the list is at, or the first one.
      const QList<Theme::CoverTile *> tiles = libraryContent_->findChildren<Theme::CoverTile *>();
      for (Theme::CoverTile *tile : tiles) {
        if (!tile->isVisible()) continue;
        if (tile->name() == focusGame_) { chosen = tile; break; }
        if (!chosen) chosen = tile;
      }
    } else if (pageIndex == detailIndex_ && detailPage_) {
      for (QPushButton *button : detailPage_->findChildren<QPushButton *>()) {
        if (button->isVisible() && button->isEnabled() && button->objectName() == QLatin1String("bigPrimary")) {
          chosen = button;
          break;
        }
      }
    } else if (pageIndex == settingsIndex_) {
      if (QPushButton *pane = paneButtons_.value(settingsPane_)) {
        if (pane->isVisible() && pane->isEnabled()) chosen = pane;
      }
    } else if (pageIndex == hostIndex_ && host_->installed()) {
      if (QPushButton *screen = hostScreenButtons_.value(hostScreen_)) {
        if (screen->isVisible() && screen->isEnabled()) chosen = screen;
      }
    }
    if (!chosen) chosen = focusFirst(stack_ ? stack_->currentWidget() : nullptr);
    if (!chosen) chosen = focusFirst(scope);
  } else {
    chosen = focusFirst(scope);
  }
  if (chosen) noteFocus(chosen);
}

// After choosing a settings section or a host screen with A, the controller
// steps into what that section has to offer.
void MainWindow::focusPageContent() {
  if (!padMode_) return;
  QWidget *target = nullptr;
  if (stack_->currentIndex() == settingsIndex_) {
    target = focusFirst(settingsBody_);
  } else if (stack_->currentIndex() == hostIndex_ && hostContent_) {
    QList<QWidget *> content;
    for (QWidget *widget : focusableIn(hostContent_)) {
      if (hostNav_ && hostNav_->isAncestorOf(widget)) continue;
      content.append(widget);
    }
    for (QWidget *widget : content) {
      if (widget->property("first").toBool()) { target = widget; break; }
    }
    if (!target && !content.isEmpty()) target = content.first();
    if (!target) target = focusFirst(hostContent_);
  }
  if (target) noteFocus(target);
}

void MainWindow::ensurePadFocus() {
  if (!padMode_) return;
  QWidget *scope = navScope();
  if (!scope) return;
  const QList<QWidget *> widgets = focusableIn(scope);
  if (widgets.isEmpty()) return;
  QWidget *focus = QApplication::focusWidget();
  if (focus && widgets.contains(focus) && focus->isVisible()) return;
  // What had the controller is gone, or was rebuilt: go back to the first
  // thing that makes sense.
  focusPageStart();
}

bool MainWindow::moveFocus(int key) {
  QWidget *scope = navScope();
  if (!scope) return false;
  const QList<QWidget *> all = focusableIn(scope);
  if (all.isEmpty()) return false;
  QWidget *current = QApplication::focusWidget();
  if (!current || !current->isVisible() || !scope->isAncestorOf(current) || !all.contains(current)) {
    focusPageStart();
    return true;
  }
  const bool sideways = key == Qt::Key_Left || key == Qt::Key_Right;
  QScrollArea *scroller = scrollerOf(current);
  QList<QWidget *> inside;
  if (scroller) {
    for (QWidget *widget : all) if (scroller->isAncestorOf(widget)) inside.append(widget);
  }
  // Up and down stay in the part of the screen that scrolls until its end:
  // the next row may be out of sight while something else is right there.
  QWidget *best = nullptr;
  if (!sideways && scroller) best = nearestIn(current, key, inside);
  if (!best) {
    QList<QWidget *> sighted;
    for (QWidget *widget : all) {
      if (!sideways && scroller && scroller->isAncestorOf(widget)) continue;
      if (inSight(widget)) sighted.append(widget);
    }
    best = nearestIn(current, key, sighted);
  }
  if (!best) return false;
  best->setFocus(Qt::OtherFocusReason);
  noteFocus(best);
  return true;
}

// One step back: out of the sheet, the overlay or the game's page, then to
// the top of the list, then to the games themselves.
void MainWindow::goBack() {
  if (overlay_ && overlay_->isVisible()) {
    if (overlay_->confirming()) {
      overlay_->cancelConfirm();
      return;
    }
    overlay_->hide();
    showingOverlay_ = false;
    return;
  }
  if (statsCard_ && statsCard_->isVisible()) { statsCard_->hide(); return; }
  if (QDialog *sheet = activeSheet()) {
    sheet->reject();
    return;
  }
  if (stack_->currentIndex() == detailIndex_) { showLibrary(); return; }
  if (stack_->currentIndex() == settingsIndex_) {
    QWidget *focus = QApplication::focusWidget();
    if (settingsBody_ && focus && settingsBody_->isAncestorOf(focus)) {
      if (QPushButton *pane = paneButtons_.value(settingsPane_)) {
        pane->setFocus(Qt::OtherFocusReason);
        noteFocus(pane);
        return;
      }
    }
  }
  if (stack_->currentIndex() == hostIndex_ && hostScreen_ != QLatin1String("overview")) {
    showHostScreen(QStringLiteral("overview"));
    QTimer::singleShot(0, this, [this]() { focusPageStart(); });
    return;
  }
  if (stack_->currentIndex() == libraryIndex_) {
    QScrollBar *bar = libraryScroll_ ? libraryScroll_->verticalScrollBar() : nullptr;
    if (bar) bar->setValue(0);
    Theme::CoverTile *first = nullptr;
    if (libraryContent_) {
      for (Theme::CoverTile *tile : libraryContent_->findChildren<Theme::CoverTile *>()) {
        if (tile->isVisible()) { first = tile; break; }
      }
    }
    if (first) {
      first->setFocus(Qt::OtherFocusReason);
      noteFocus(first);
    }
    return;
  }
  showLibrary();
}

void MainWindow::jumpFirstLetter(int direction) {
  if (!libraryContent_ || stack_->currentIndex() != libraryIndex_) return;
  const QList<Theme::CoverTile *> tiles = libraryContent_->findChildren<Theme::CoverTile *>();
  if (tiles.isEmpty()) return;
  QList<Theme::CoverTile *> ordered;
  for (Theme::CoverTile *tile : tiles) if (tile->isVisible()) ordered.append(tile);
  if (ordered.isEmpty()) return;
  auto letterOf = [](const QString &name) { return name.trimmed().left(1).toUpper(); };
  int at = ordered.indexOf(dynamic_cast<Theme::CoverTile *>(QApplication::focusWidget()));
  if (at < 0) {
    for (int i = 0; i < ordered.size(); ++i) {
      if (ordered.at(i)->name() == focusGame_) { at = i; break; }
    }
  }
  if (at < 0) at = 0;
  const QString currentLetter = letterOf(ordered.at(at)->name());
  int target = 0;
  if (direction > 0) {
    target = -1;
    for (int i = at + 1; i < ordered.size(); ++i) {
      if (letterOf(ordered.at(i)->name()) != currentLetter) { target = i; break; }
    }
    if (target < 0) target = 0;
  } else {
    int start = at;
    while (start > 0 && letterOf(ordered.at(start - 1)->name()) == currentLetter) start -= 1;
    if (start <= 0) {
      target = ordered.size() - 1;
      const QString lastLetter = letterOf(ordered.at(target)->name());
      while (target > 0 && letterOf(ordered.at(target - 1)->name()) == lastLetter) target -= 1;
    } else {
      target = start - 1;
      const QString prevLetter = letterOf(ordered.at(target)->name());
      while (target > 0 && letterOf(ordered.at(target - 1)->name()) == prevLetter) target -= 1;
    }
  }
  ordered.at(target)->setFocus(Qt::OtherFocusReason);
  noteFocus(ordered.at(target));
}

void MainWindow::togglePin(const QString &name) {
  Host *host = config_->selectedHost();
  if (!host || name.isEmpty()) return;
  const bool pinned = config_->isPinned(host->id, name);
  config_->setPinned(host->id, name, !pinned);
  focusGame_ = name;
  notify(pinned ? QStringLiteral("Unpinned %1.").arg(name) : QStringLiteral("Pinned %1.").arg(name));
  if (!detailGame_.isEmpty()) rebuildDetail();
  rebuildLibrary();
  if (stack_->currentIndex() == detailIndex_ && detailGame_ == name) {
    // keep the page open
    stack_->setCurrentIndex(detailIndex_);
  }
}

void MainWindow::cycleGamePreset(const QString &name) {
  Host *host = config_->selectedHost();
  if (!host || name.isEmpty()) return;
  const QString own = config_->gamePresets.value(host->id).value(name);
  QString next;
  if (own.isEmpty()) next = QStringLiteral("handheld");
  else if (own == QLatin1String("handheld")) next = QStringLiteral("docked");
  else if (own == QLatin1String("docked")) next = QStringLiteral("custom");
  else next.clear();
  if (next.isEmpty()) {
    if (config_->gamePresets.contains(host->id)) config_->gamePresets[host->id].remove(name);
  } else {
    config_->gamePresets[host->id][name] = next;
  }
  config_->save();
  focusGame_ = name;
  notify(QStringLiteral("Quality for %1: %2").arg(name, next.isEmpty() ? QStringLiteral("Automatic") : presetLabel(next)));
  if (!detailGame_.isEmpty()) rebuildDetail();
  rebuildLibrary();
}

// The games in the order the shelves show them: pinned first, then recent,
// then the rest. Triggers walk this order on a game's page.
QStringList MainWindow::browseOrder() const {
  const Host *host = config_->selectedHost();
  if (!host) return {};
  QStringList games = config_->games.value(host->id);
  auto timeFor = [&](const QString &name) -> qint64 { return config_->recent.value(host->id).value(name, 0); };
  std::sort(games.begin(), games.end(), [&](const QString &a, const QString &b) {
    const qint64 ta = timeFor(a);
    const qint64 tb = timeFor(b);
    if (ta != tb) return ta > tb;
    return QString::localeAwareCompare(a, b) < 0;
  });
  QStringList ordered;
  const QStringList pinned = config_->pins.value(host->id);
  for (const QString &name : pinned) {
    if (games.contains(name) && !ordered.contains(name)) ordered.append(name);
  }
  for (const QString &name : games) {
    if (!ordered.contains(name) && timeFor(name) > 0) ordered.append(name);
  }
  for (const QString &name : games) {
    if (!ordered.contains(name)) ordered.append(name);
  }
  return ordered;
}

void MainWindow::stepGame(int direction) {
  const QStringList ordered = browseOrder();
  if (ordered.size() < 2) return;
  int at = ordered.indexOf(detailGame_);
  if (at < 0) at = 0;
  const int next = (at + direction + ordered.size()) % ordered.size();
  openGame(ordered.at(next));
}

void MainWindow::cycleSettingsPane(int direction) {
  QStringList order = {QStringLiteral("quality"), QStringLiteral("controls"), QStringLiteral("stream"),
                       QStringLiteral("look"), QStringLiteral("backup"), QStringLiteral("updates"),
                       QStringLiteral("diagnostics")};
  if (host_->supported()) order.append(QStringLiteral("role"));
  int at = order.indexOf(settingsPane_);
  if (at < 0) at = 0;
  const QString next = order.at((at + direction + order.size()) % order.size());
  showSettings(next);
  if (!padMode_) return;
  QTimer::singleShot(0, this, [this]() {
    if (!padMode_) return;
    if (QPushButton *pane = paneButtons_.value(settingsPane_)) {
      if (pane->isVisible()) {
        pane->setFocus(Qt::OtherFocusReason);
        noteFocus(pane);
      }
    }
  });
}

void MainWindow::cycleHostScreen(int direction) {
  if (!host_->supported() || !host_->installed()) return;
  const QStringList order = {QStringLiteral("overview"), QStringLiteral("games"),
                             QStringLiteral("devices"), QStringLiteral("settings")};
  int at = order.indexOf(hostScreen_);
  if (at < 0) at = 0;
  showHostScreen(order.at((at + direction + order.size()) % order.size()));
  if (!padMode_) return;
  QTimer::singleShot(0, this, [this]() {
    if (!padMode_) return;
    if (QPushButton *screen = hostScreenButtons_.value(hostScreen_)) {
      if (screen->isVisible()) {
        screen->setFocus(Qt::OtherFocusReason);
        noteFocus(screen);
      }
    }
  });
}

// Everything the controller can do, in one sheet, opened with Start.
void MainWindow::showControllerGuide() {
  auto *sheet = new Theme::Sheet(this);
  sheet->setAttribute(Qt::WA_DeleteOnClose);
  sheet->setSheetTitle(QStringLiteral("Controller"));
  auto *lead = Theme::label(QStringLiteral("The controller reaches every screen a mouse does. These are the buttons to know."),
                            QStringLiteral("muted"), sheet);
  lead->setWordWrap(true);
  sheet->content()->addWidget(lead);
  auto addRow = [sheet](const QStringList &glyphs, const QString &title, const QString &hint) {
    auto *rowWidget = new QWidget(sheet);
    rowWidget->setObjectName(QStringLiteral("transparent"));
    auto *line = new QHBoxLayout(rowWidget);
    line->setContentsMargins(0, 0, 0, 0);
    line->setSpacing(16);
    auto *keys = new QWidget(rowWidget);
    keys->setObjectName(QStringLiteral("transparent"));
    auto *keyLine = new QHBoxLayout(keys);
    keyLine->setContentsMargins(0, 0, 0, 2);
    keyLine->setSpacing(6);
    for (const QString &glyph : glyphs) keyLine->addWidget(Theme::padGlyph(glyph, keys));
    keyLine->addStretch();
    keys->setFixedWidth(150);
    line->addWidget(keys, 0, Qt::AlignTop);
    auto *texts = new QVBoxLayout();
    texts->setContentsMargins(0, 0, 0, 0);
    texts->setSpacing(1);
    texts->addWidget(Theme::label(title, QStringLiteral("rowTitle"), rowWidget));
    auto *hintLabel = Theme::label(hint, QStringLiteral("muted"), rowWidget);
    hintLabel->setWordWrap(true);
    texts->addWidget(hintLabel);
    line->addLayout(texts, 1);
    sheet->content()->addWidget(rowWidget);
  };
  addRow({QStringLiteral("stick")}, QStringLiteral("Move"),
         QStringLiteral("Move the highlight with the stick or the pad."));
  addRow({QStringLiteral("a")}, QStringLiteral("Choose"),
         QStringLiteral("Open the highlighted game, pick an option, or turn a switch on or off."));
  addRow({QStringLiteral("b")}, QStringLiteral("Back"),
         QStringLiteral("Leave a sheet, go back a screen, or return to the top of the library."));
  addRow({QStringLiteral("l1"), QStringLiteral("r1")}, QStringLiteral("Switch screens"),
         QStringLiteral("Move between Games, PCs, Settings and This PC."));
  addRow({QStringLiteral("l2"), QStringLiteral("r2")}, QStringLiteral("Switch sections"),
         QStringLiteral("Change the settings section or host screen. In the library it jumps by letter; on a game's page it steps between games."));
  addRow({QStringLiteral("x"), QStringLiteral("y")}, QStringLiteral("Pin and quality"),
         QStringLiteral("X pins or unpins a game. Y cycles its stream quality preset."));
  addRow({QStringLiteral("start"), QStringLiteral("select")}, QStringLiteral("Menu and stats"),
         QStringLiteral("Start opens this page, or the stream menu while streaming. Select shows the stream stats."));
  auto *close = Theme::button(QStringLiteral("Close"), QStringLiteral("primary"), sheet);
  close->setProperty("first", true);
  connect(close, &QPushButton::clicked, sheet, &QDialog::reject);
  sheet->actions()->addWidget(close);
  sheet->open();
}

void MainWindow::controllerPress(const QString &press) {
  const bool first = !padMode_;
  if (first) {
    padMode_ = true;
    refreshPadBar();
  }
  if (press == QLatin1String("start")) {
    if (overlay_ && overlay_->isVisible()) {
      toggleOverlay();
      return;
    }
    if (engine_->streaming()) {
      toggleOverlay();
      return;
    }
    if (!activeSheet()) showControllerGuide();
    return;
  }
  if (press == QLatin1String("select")) {
    if (engine_->streaming()) toggleStats();
    return;
  }
  // A menu or an open list of a field takes the arrow keys, a selection and
  // a way out of its own.
  if (QWidget *popup = QApplication::activePopupWidget()) {
    auto *menu = qobject_cast<QMenu *>(popup);
    int key = 0;
    if (press == QLatin1String("up")) key = Qt::Key_Up;
    else if (press == QLatin1String("down")) key = Qt::Key_Down;
    else if (press == QLatin1String("left")) key = Qt::Key_Left;
    else if (press == QLatin1String("right")) key = Qt::Key_Right;
    else if (press == QLatin1String("a")) key = Qt::Key_Return;
    else if (press == QLatin1String("b")) key = Qt::Key_Escape;
    if (menu && press == QLatin1String("a")) {
      // The items of the PC menu are buttons of their own.
      if (auto *action = qobject_cast<QWidgetAction *>(menu->activeAction())) {
        if (auto *button = qobject_cast<QAbstractButton *>(action->defaultWidget())) {
          menu->close();
          if (button->isEnabled()) button->click();
          return;
        }
      }
    }
    if (key) {
      QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
      QCoreApplication::sendEvent(popup, &event);
    }
    return;
  }
  if (press == QLatin1String("up") || press == QLatin1String("left") || press == QLatin1String("down") || press == QLatin1String("right")) {
    int key = Qt::Key_Up;
    if (press == QLatin1String("down")) key = Qt::Key_Down;
    else if (press == QLatin1String("left")) key = Qt::Key_Left;
    else if (press == QLatin1String("right")) key = Qt::Key_Right;
    moveFocus(key);
    return;
  }
  if (press == QLatin1String("a")) {
    if (first && !QApplication::focusWidget()) {
      // The first press only shows where the controller is.
      ensurePadFocus();
      return;
    }
    QWidget *focus = QApplication::focusWidget();
    if (!focus || !focus->isVisible() || !focus->isEnabled()) {
      ensurePadFocus();
      focus = QApplication::focusWidget();
      if (!focus) return;
    }
    if (auto *combo = qobject_cast<QComboBox *>(focus)) {
      combo->showPopup();
      return;
    }
    if (auto *button = qobject_cast<QAbstractButton *>(focus)) {
      if (button->isEnabled()) {
        const QString kind = button->objectName();
        button->click();
        if (kind == QLatin1String("pane") || kind == QLatin1String("subtab")) {
          // A section chosen with the controller opens into its own rows.
          QTimer::singleShot(0, this, [this]() {
            if (padMode_ && !activeSheet()) focusPageContent();
          });
        } else if (kind == QLatin1String("tab")) {
          QTimer::singleShot(0, this, [this]() {
            if (padMode_ && !activeSheet()) focusPageStart();
          });
        }
      }
    } else if (focus) {
      QKeyEvent pressEvent(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
      QCoreApplication::sendEvent(focus, &pressEvent);
    }
    return;
  }
  if (press == QLatin1String("b")) {
    if (overlay_ && overlay_->isVisible()) {
      if (overlay_->confirming()) {
        overlay_->cancelConfirm();
        return;
      }
      overlay_->hide();
      showingOverlay_ = false;
      return;
    }
    if (statsCard_ && statsCard_->isVisible()) { statsCard_->hide(); return; }
    if (QDialog *sheet = activeSheet()) {
      sheet->reject();
      return;
    }
    goBack();
    return;
  }
  if ((press == QLatin1String("l2") || press == QLatin1String("r2")) && activeSheet()) {
    scrollSheetPage(press == QLatin1String("r2") ? 1 : -1);
    return;
  }
  // Everything below belongs to the window's own pages, not to a sheet or the
  // overlay in front of them.
  if (navScope() != centralWidget()) return;
  if (press == QLatin1String("l1") || press == QLatin1String("r1")) {
    QList<QPushButton *> tabs;
    for (QPushButton *tab : {tabGames_, tabPcs_, tabSettings_, tabHost_}) if (tab && tab->isVisible()) tabs.append(tab);
    if (tabs.isEmpty()) return;
    QPushButton *active = nullptr;
    if (stack_->currentIndex() == libraryIndex_ || stack_->currentIndex() == detailIndex_) active = tabGames_;
    else if (stack_->currentIndex() == pcsIndex_) active = tabPcs_;
    else if (stack_->currentIndex() == settingsIndex_) active = tabSettings_;
    else if (stack_->currentIndex() == hostIndex_) active = tabHost_;
    int at = tabs.indexOf(active);
    if (at < 0) at = 0;
    const int next = (at + (press == QLatin1String("l1") ? tabs.size() - 1 : 1)) % tabs.size();
    tabs.at(next)->click();
    focusPageStart();
    return;
  }
  if (press == QLatin1String("l2") || press == QLatin1String("r2")) {
    const int direction = press == QLatin1String("r2") ? 1 : -1;
    if (stack_->currentIndex() == libraryIndex_) jumpFirstLetter(direction);
    else if (stack_->currentIndex() == detailIndex_) stepGame(direction);
    else if (stack_->currentIndex() == settingsIndex_) cycleSettingsPane(direction);
    else if (stack_->currentIndex() == hostIndex_) cycleHostScreen(direction);
    return;
  }
  if (press == QLatin1String("x")) {
    if (stack_->currentIndex() == libraryIndex_ || stack_->currentIndex() == detailIndex_) {
      const QString game = currentGame();
      if (!game.isEmpty() && !(engine_->streaming() && engine_->currentApp() == game)) togglePin(game);
    }
    return;
  }
  if (press == QLatin1String("y")) {
    if (stack_->currentIndex() == libraryIndex_ || stack_->currentIndex() == detailIndex_) {
      const QString game = currentGame();
      if (!game.isEmpty() && !(engine_->streaming() && engine_->currentApp() == game)) cycleGamePreset(game);
    }
    return;
  }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event) {
  if (event->type() == QEvent::KeyPress) {
    auto *widget = qobject_cast<QWidget *>(watched);
    if (widget && widget->window() != this) {
      QWidget *front = widget->window();
      const int key = static_cast<QKeyEvent *>(event)->key();
      const bool arrow = key == Qt::Key_Left || key == Qt::Key_Right || key == Qt::Key_Up || key == Qt::Key_Down;
      if (dynamic_cast<Theme::Sheet *>(front)) {
        // The arrow keys move about a sheet the way they do the pages.
        if (arrow) {
          const bool typing = isTyping(QApplication::focusWidget());
          if (!(typing && (key == Qt::Key_Left || key == Qt::Key_Right))) {
            moveFocus(key);
            return true;
          }
        }
      } else if (overlay_ && front == overlay_) {
        if (arrow) {
          moveFocus(key);
          return true;
        }
        if (key == Qt::Key_Escape) {
          if (overlay_->confirming()) {
            overlay_->cancelConfirm();
          } else {
            overlay_->hide();
            showingOverlay_ = false;
          }
          return true;
        }
      }
    }
  } else if (event->type() == QEvent::FocusIn) {
    if (auto *widget = qobject_cast<QWidget *>(watched)) {
      if (widget->window() == this) rememberFocus(widget);
    }
  } else if (event->type() == QEvent::MouseButtonPress) {
    if (padMode_) {
      // The mouse is in hand again: the controller's hints step aside.
      padMode_ = false;
      refreshPadBar();
    }
  } else if (event->type() == QEvent::Show || event->type() == QEvent::Hide) {
    auto *widget = qobject_cast<QWidget *>(watched);
    if (widget && widget->isWindow() && widget->objectName() == QLatin1String("sheetDialog")) {
      QTimer::singleShot(0, this, [this]() {
        refreshPadBar();
        ensurePadFocus();
      });
    }
  }
  return QMainWindow::eventFilter(watched, event);
}

void MainWindow::keyPressEvent(QKeyEvent *event) {
  QWidget *focus = QApplication::focusWidget();
  const bool typing = isTyping(focus);
  if (event->key() == Qt::Key_Escape) {
    if (overlay_ && overlay_->isVisible()) {
      if (overlay_->confirming()) {
        overlay_->cancelConfirm();
      } else {
        overlay_->hide();
        showingOverlay_ = false;
      }
      return;
    }
    if (statsCard_ && statsCard_->isVisible()) { statsCard_->hide(); return; }
    if (typing && search_ && search_->hasFocus()) { search_->clear(); return; }
    goBack();
    return;
  }
  const bool arrow = event->key() == Qt::Key_Left || event->key() == Qt::Key_Right
                  || event->key() == Qt::Key_Up || event->key() == Qt::Key_Down;
  if (arrow) {
    if (typing && (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right)) {
      QMainWindow::keyPressEvent(event);
      return;
    }
    moveFocus(event->key());
    return;
  }
  if (event->key() == Qt::Key_PageUp || event->key() == Qt::Key_PageDown) {
    if (stack_->currentIndex() == libraryIndex_) {
      jumpFirstLetter(event->key() == Qt::Key_PageDown ? 1 : -1);
      return;
    }
  }
  QMainWindow::keyPressEvent(event);
}

// ---- updates -----------------------------------------------------------------------------------

void MainWindow::setUpdateStatus(const QString &text) {
  updateStatusText_ = text;
  if (updateStatus_) updateStatus_->setText(text);
}

void MainWindow::refreshUpdateChip() {
  if (!updateChip_) return;
  const bool available = !latestVersion_.isEmpty() && !latestAsset_.isEmpty();
  updateChip_->setVisible(available);
  if (available) updateChip_->setText(QStringLiteral("Update %1").arg(latestVersion_));
}

void MainWindow::applyLook() {
  config_->look = config_->look == QLatin1String("dusk") ? QStringLiteral("dusk") : QStringLiteral("cloud");
  Theme::setLook(config_->look);
  Theme::apply(qApp);
  if (brandLabel_) {
    brandLabel_->setText(QStringLiteral("Solstice<span style=\"color:%1\">.</span>").arg(Theme::Accent.name()));
  }
  if (overlay_) overlay_->refreshTheme();
  if (statsCard_) statsCard_->refreshTheme();
  if (noticeCard_) noticeCard_->refreshTheme();
  if (topBattery_) topBattery_->update();
  rebuildAll();
  update();
}

void MainWindow::setReleaseNotes(const QString &version, const QString &url, const QString &body) {
  const QString trimmed = body.trimmed();
  if (trimmed.isEmpty()) {
    releaseNotes_.clear();
    releaseNotesVersion_.clear();
    releaseNotesUrl_.clear();
    return;
  }
  releaseNotes_ = trimmed;
  releaseNotesVersion_ = version;
  releaseNotesUrl_ = url;
}

void MainWindow::checkForUpdates(bool quiet) {
  if (updateBusy_) return;
  updateBusy_ = true;
  setUpdateStatus(QStringLiteral("Looking for a new version…"));
  auto refreshUpdatesPane = [this]() {
    if (stack_ && stack_->currentIndex() == settingsIndex_ && settingsPane_ == QLatin1String("updates")) {
      rebuildSettingsPane();
    }
  };
  auto handleRelease = [this, quiet, refreshUpdatesPane](const QJsonObject &release) {
    const QString body = release.value(QStringLiteral("body")).toString();
    const QString releaseUrl = release.value(QStringLiteral("html_url")).toString();
    QString version = release.value(QStringLiteral("tag_name")).toString();
    if (version.startsWith(QLatin1Char('v'))) version.remove(0, 1);
    const QString installed = QString::fromLatin1(SOLSTICE_VERSION);
    latestAsset_.clear();
    if (versionNewer(version, installed)) {
      latestVersion_ = version;
      for (const QJsonValue &value : release.value(QStringLiteral("assets")).toArray()) {
        const QJsonObject asset = value.toObject();
        const QString name = asset.value(QStringLiteral("name")).toString();
#ifdef Q_OS_WIN
        if (name.startsWith(QStringLiteral("Solstice-Setup-")) && name.endsWith(QStringLiteral(".exe"))) {
#else
        if (name.startsWith(QStringLiteral("Solstice-")) && name.endsWith(QStringLiteral(".AppImage"))) {
#endif
          latestAsset_ = asset.value(QStringLiteral("browser_download_url")).toString();
          break;
        }
      }
      setReleaseNotes(version, releaseUrl, body);
      setUpdateStatus(QStringLiteral("Version %1 is ready to download.").arg(version));
      refreshUpdateChip();
      if (updateDownload_) updateDownload_->setEnabled(!latestAsset_.isEmpty());
      if (!latestAsset_.isEmpty()) {
        notify(QStringLiteral("Solstice %1 is available. Open Settings → Updates to download it.").arg(latestVersion_));
      }
    } else {
      latestVersion_.clear();
      if (!versionNewer(installed, version)) setReleaseNotes(version, releaseUrl, body);
      else setReleaseNotes(QString(), QString(), QString());
      setUpdateStatus(QStringLiteral("This is the newest version."));
      refreshUpdateChip();
      if (updateDownload_) updateDownload_->setEnabled(false);
      if (!quiet) notify(QStringLiteral("Solstice %1 is the newest version.").arg(QString::fromLatin1(SOLSTICE_VERSION)));
    }
    refreshUpdatesPane();
  };
  const QByteArray testRelease = qEnvironmentVariable("SOLSTICE_UPDATE_TEST").toUtf8();
  if (!testRelease.isEmpty()) {
    const QJsonObject release = QJsonDocument::fromJson(testRelease).object();
    QTimer::singleShot(0, this, [this, release, handleRelease]() {
      updateBusy_ = false;
      handleRelease(release);
    });
    return;
  }
  QNetworkRequest request{QUrl(QStringLiteral("https://api.github.com/repos/PossiblyPengu/Solstice/releases/latest"))};
  request.setRawHeader("User-Agent", "solstice-native");
  request.setRawHeader("Accept", "application/vnd.github+json");
  QNetworkReply *reply = network_->get(request);
  connect(reply, &QNetworkReply::finished, this, [this, reply, quiet, refreshUpdatesPane, handleRelease]() {
    reply->deleteLater();
    updateBusy_ = false;
    if (reply->error() != QNetworkReply::NoError) {
      setReleaseNotes(QString(), QString(), QString());
      setUpdateStatus(QStringLiteral("Could not look for a new version."));
      refreshUpdatesPane();
      if (!quiet) notify(QStringLiteral("Could not look for a new version. Check the connection and try again."), true);
      return;
    }
    handleRelease(QJsonDocument::fromJson(reply->readAll()).object());
  });
}

void MainWindow::downloadUpdate() {
  if (latestAsset_.isEmpty() || updateBusy_) return;
  QString target;
#ifdef Q_OS_WIN
  target = QDir(QDir::tempPath()).filePath(QUrl(latestAsset_).fileName());
#else
  const QString appImage = qEnvironmentVariable("APPIMAGE");
  if (appImage.isEmpty()) {
    notify(QStringLiteral("Updates need the AppImage build of Solstice."), true);
    return;
  }
#endif
  updateBusy_ = true;
  if (updateDownload_) updateDownload_->setEnabled(false);
  setUpdateStatus(QStringLiteral("Downloading version %1…").arg(latestVersion_));
  QNetworkRequest request{QUrl(latestAsset_)};
  request.setRawHeader("User-Agent", "solstice-native");
  QNetworkReply *reply = network_->get(request);
  connect(reply, &QNetworkReply::finished, this, [this, reply
#ifdef Q_OS_WIN
          , target
#else
          , appImage
#endif
          ]() {
    reply->deleteLater();
    updateBusy_ = false;
    if (reply->error() != QNetworkReply::NoError) {
      setUpdateStatus(QStringLiteral("The update could not be downloaded."));
      if (updateDownload_) updateDownload_->setEnabled(!latestAsset_.isEmpty());
      return;
    }
#ifdef Q_OS_WIN
    QFile file(target);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
      setUpdateStatus(QStringLiteral("The update could not be saved."));
      if (updateDownload_) updateDownload_->setEnabled(true);
      return;
    }
    file.write(reply->readAll());
    file.close();
    setUpdateStatus(QStringLiteral("Installing the update…"));
    QProcess::startDetached(target, {QStringLiteral("/S"), QStringLiteral("/R")});
    QApplication::quit();
#else
    const QString temporary = appImage + QStringLiteral(".update");
    QFile file(temporary);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
      setUpdateStatus(QStringLiteral("The update could not be saved."));
      if (updateDownload_) updateDownload_->setEnabled(true);
      return;
    }
    file.write(reply->readAll());
    file.close();
    QFile::setPermissions(temporary, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    QFile::remove(appImage + QStringLiteral(".old"));
    QFile::rename(appImage, appImage + QStringLiteral(".old"));
    if (!QFile::rename(temporary, appImage)) {
      QFile::rename(appImage + QStringLiteral(".old"), appImage);
      setUpdateStatus(QStringLiteral("The update could not be installed."));
      if (updateDownload_) updateDownload_->setEnabled(true);
      return;
    }
    setUpdateStatus(QStringLiteral("Restarting…"));
    QProcess::startDetached(appImage, QStringList());
    QApplication::quit();
#endif
  });
}
