#include "mainwindow.h"

#include "hotkeys.h"
#include "overlay.h"
#include "steam.h"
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
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QSystemTrayIcon>
#include <QTextEdit>
#include <QTimer>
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
    result.append(widget);
  }
  return result;
}

void focusFirst(QWidget *root) {
  const QList<QWidget *> widgets = focusableIn(root);
  if (!widgets.isEmpty()) widgets.first()->setFocus(Qt::OtherFocusReason);
}

bool isTyping(QWidget *widget) {
  return qobject_cast<QLineEdit *>(widget) || qobject_cast<QTextEdit *>(widget);
}

} // namespace

// ---- the window ----------------------------------------------------------------------------

MainWindow::MainWindow(Config *config, Engine *engine, HostManager *host, GlobalHotkeys *hotkeys, QWidget *parent)
  : QMainWindow(parent), config_(config), engine_(engine), host_(host), hotkeys_(hotkeys) {
  setWindowTitle(QStringLiteral("Solstice"));
  setWindowIcon(QIcon(QStringLiteral(":/solstice/resources/solstice.png")));
  resize(1280, 800);
  setMinimumSize(960, 600);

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
  padBar_->setObjectName(QStringLiteral("transparent"));
  padBarLayout_ = new QHBoxLayout(padBar_);
  padBarLayout_->setContentsMargins(30, 6, 30, 10);
  padBarLayout_->setSpacing(22);
  padBar_->hide();
  rootLayout->addWidget(padBar_);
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
  connect(overlay_, &OverlayWindow::stopRequested, this, [this]() { stopStream(); });
  connect(overlay_, &OverlayWindow::quitRequested, this, [this]() { quitGame(); });
  connect(overlay_, &OverlayWindow::presetRequested, this, [this](const QString &mode) { switchSessionPreset(mode); });
  connect(overlay_, &OverlayWindow::statsRequested, this, [this]() { toggleStats(); });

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
    if (config_->presetMode == QLatin1String("handheld") || config_->presetMode == QLatin1String("docked")) {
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
      const QString app = engine_->currentApp();
      const QString mode = engine_->currentPresetMode();
      overlay_->setSession(app, mode);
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
  connect(engine_, &Engine::statsChanged, this, [this](const StatsInfo &stats) { statsCard_->setStats(stats); });
  connect(engine_, &Engine::streamEnded, this, [this](bool failed, const QString &message) {
    sessionTimer_->stop();
    overlay_->hide();
    statsCard_->hide();
    showingOverlay_ = false;
    const QString app = engine_->currentApp();
    const bool quitByUser = quitRequested_;
    quitRequested_ = false;
    reconnectAttempt_ = 0;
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
  connect(engine_, &Engine::discovered, this, [this](const QString &address, const QString &name, const QString &uid) {
    for (const FoundHost &found : discovered_) {
      if (found.address == address || (!uid.isEmpty() && found.uid == uid)) return;
    }
    discovered_.push_back({address, name, uid});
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
  connect(engine_, &Engine::downloadFinished, this, [this](bool ok, const QString &message) {
    if (ok) {
      notify(message);
    } else {
      logError(QStringLiteral("Engine"), message);
      notify(message, true);
    }
    rebuildAll();
    if (stack_->currentIndex() == settingsIndex_) rebuildSettingsPane();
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
    QWidget *focus = QApplication::focusWidget();
    if (focus && (qobject_cast<QLineEdit *>(focus) || qobject_cast<QComboBox *>(focus)
                  || qobject_cast<QAbstractButton *>(focus))) return;
    rebuildHost();
  });
  hostTimer_->start();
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
}

QWidget *MainWindow::buildTopBar() {
  auto *bar = new QWidget(this);
  bar->setFixedHeight(68);
  auto *layout = new QHBoxLayout(bar);
  layout->setContentsMargins(30, 0, 30, 0);
  layout->setSpacing(6);
  auto *icon = new QLabel(bar);
  icon->setPixmap(QPixmap(QStringLiteral(":/solstice/resources/solstice.png"))
                    .scaled(34, 34, Qt::KeepAspectRatio, Qt::SmoothTransformation));
  auto *brand = Theme::label(QStringLiteral("Solstice"), QStringLiteral("brand"), bar);
  layout->addWidget(icon);
  layout->addWidget(brand);
  layout->addSpacing(22);
  tabGames_ = Theme::button(QStringLiteral("Games"), QStringLiteral("tab"), bar);
  tabPcs_ = Theme::button(QStringLiteral("PCs"), QStringLiteral("tab"), bar);
  tabSettings_ = Theme::button(QStringLiteral("Settings"), QStringLiteral("tab"), bar);
  layout->addWidget(tabGames_);
  layout->addWidget(tabPcs_);
  layout->addWidget(tabSettings_);
  connect(tabGames_, &QPushButton::clicked, this, &MainWindow::showLibrary);
  connect(tabPcs_, &QPushButton::clicked, this, &MainWindow::showPcs);
  connect(tabSettings_, &QPushButton::clicked, this, [this]() { showSettings(); });
  if (host_->supported()) {
    tabHost_ = Theme::button(QStringLiteral("This PC"), QStringLiteral("tab"), bar);
    layout->addWidget(tabHost_);
    connect(tabHost_, &QPushButton::clicked, this, &MainWindow::showHost);
  }
  layout->addStretch();
  pcChip_ = new QPushButton(bar);
  pcChip_->setObjectName(QStringLiteral("chip"));
  pcChip_->setCursor(Qt::PointingHandCursor);
  pcChip_->setFocusPolicy(Qt::StrongFocus);
  auto *chipLayout = new QHBoxLayout(pcChip_);
  chipLayout->setContentsMargins(12, 7, 14, 7);
  chipLayout->setSpacing(8);
  chipMark_ = new Theme::SunMark(pcChip_);
  chipName_ = Theme::label(QString(), QString(), pcChip_);
  chipName_->setStyleSheet(QStringLiteral("font-weight: 600;"));
  chipLayout->addWidget(chipMark_);
  chipLayout->addWidget(chipName_);
  connect(pcChip_, &QPushButton::clicked, this, &MainWindow::showPcMenu);
  layout->addWidget(pcChip_);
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
  searchLayout->setContentsMargins(36, 4, 36, 2);
  searchLayout->setSpacing(10);
  search_ = new QLineEdit(searchRow_);
  search_->setPlaceholderText(QStringLiteral("Search games"));
  search_->setMaximumWidth(380);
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
  searchLayout->addWidget(search_, 1);
  searchLayout->addWidget(clearSearch_);
  searchLayout->addStretch();
  layout->addWidget(searchRow_);
  libraryScroll_ = new QScrollArea(page);
  libraryScroll_->setWidgetResizable(true);
  libraryScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  libraryContent_ = new QWidget(libraryScroll_);
  libraryContent_->setObjectName(QStringLiteral("transparent"));
  libraryLayout_ = new QVBoxLayout(libraryContent_);
  libraryLayout_->setContentsMargins(36, 4, 36, 26);
  libraryLayout_->setSpacing(10);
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
  pcsLayout_->setContentsMargins(36, 6, 36, 28);
  pcsLayout_->setSpacing(14);
  scroll->setWidget(pcsContent_);
  layout->addWidget(scroll, 1);
  return pcsPage_;
}

QWidget *MainWindow::buildSettingsPage() {
  auto *page = new QWidget(this);
  page->setObjectName(QStringLiteral("page"));
  auto *layout = new QHBoxLayout(page);
  layout->setContentsMargins(30, 10, 30, 0);
  layout->setSpacing(34);
  auto *nav = new QWidget(page);
  nav->setFixedWidth(220);
  auto *navLayout = new QVBoxLayout(nav);
  navLayout->setContentsMargins(0, 8, 0, 0);
  navLayout->setSpacing(5);
  const QList<QPair<QString, QString>> panes = {
    {QStringLiteral("quality"), QStringLiteral("Stream quality")},
    {QStringLiteral("controls"), QStringLiteral("Controls")},
    {QStringLiteral("stream"), QStringLiteral("While streaming")},
    {QStringLiteral("backup"), QStringLiteral("Backup")},
    {QStringLiteral("updates"), QStringLiteral("Updates")},
    {QStringLiteral("diagnostics"), QStringLiteral("Diagnostics")},
  };
  for (const auto &pane : panes) {
    auto *entry = Theme::button(pane.second, QStringLiteral("pane"), nav);
    entry->setCheckable(false);
    connect(entry, &QPushButton::clicked, this, [this, id = pane.first]() { showSettings(id); });
    paneButtons_.insert(pane.first, entry);
    navLayout->addWidget(entry);
  }
  navLayout->addStretch();
  layout->addWidget(nav);
  auto *scroll = new QScrollArea(page);
  scroll->setWidgetResizable(true);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  settingsBody_ = new QWidget(scroll);
  settingsBody_->setObjectName(QStringLiteral("transparent"));
  settingsBodyLayout_ = new QVBoxLayout(settingsBody_);
  settingsBodyLayout_->setContentsMargins(0, 6, 14, 30);
  settingsBodyLayout_->setSpacing(10);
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
  hostLayout_->setContentsMargins(36, 8, 36, 30);
  hostLayout_->setSpacing(16);
  hostLayout_->setAlignment(Qt::AlignTop);
  scroll->setWidget(hostContent_);
  layout->addWidget(scroll, 1);
  return hostPage_;
}

void MainWindow::clearLayout(QLayout *layout) {
  if (!layout) return;
  while (QLayoutItem *item = layout->takeAt(0)) {
    if (QWidget *widget = item->widget()) widget->deleteLater();
    if (QLayout *child = item->layout()) {
      clearLayout(child);
      delete child;
    }
    delete item;
  }
}

// ---- keeping up -------------------------------------------------------------------------------

void MainWindow::setActiveTab(QPushButton *active) {
  for (QPushButton *tab : {tabGames_, tabPcs_, tabSettings_, tabHost_}) {
    if (!tab) continue;
    tab->setProperty("on", tab == active);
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
  chipName_->setText(host->name);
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
  if (controlsSwap_ && controlsAbsolute_ && controlsKeys_) {
    const InputChoice input = config_->hostInput(config_->hostId);
    QSignalBlocker a(controlsSwap_);
    QSignalBlocker b(controlsAbsolute_);
    QSignalBlocker c(controlsKeys_);
    controlsSwap_->setChecked(input.swapButtons);
    controlsAbsolute_->setChecked(input.absoluteMouse);
    controlsKeys_->setCurrentText(systemKeysLabel(input.captureSystemKeys));
  }
  refreshDiagnostics();
}

void MainWindow::refreshDiagnostics() {
  if (engineDownload_) engineDownload_->setEnabled(!engine_->available());
  if (engineInfo_) {
    engineInfo_->setText(engine_->available()
      ? QStringLiteral("%1 · %2").arg(engine_->version().isEmpty() ? QStringLiteral("version not reported") : engine_->version(),
                                     engine_->path())
      : QStringLiteral("Nothing installed to stream with."));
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

void MainWindow::refreshPadBar() {
  if (!padBar_) return;
  while (QLayoutItem *item = padBarLayout_->takeAt(0)) {
    if (QWidget *widget = item->widget()) widget->deleteLater();
    delete item;
  }
  if (!padMode_) {
    padBar_->hide();
    return;
  }
  padBarLayout_->addStretch();
  auto addHint = [this](const QString &glyph, const QString &text) {
    auto *box = new QWidget(padBar_);
    box->setObjectName(QStringLiteral("transparent"));
    auto *row = new QHBoxLayout(box);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(8);
    row->addWidget(Theme::kbd(glyph, box));
    row->addWidget(Theme::label(text, QStringLiteral("muted"), box));
    padBarLayout_->addWidget(box);
  };
  const bool games = stack_->currentIndex() == libraryIndex_ || stack_->currentIndex() == detailIndex_;
  const Host *host = config_->selectedHost();
  const bool hasGames = host && !config_->games.value(host->id).isEmpty();
  addHint(QStringLiteral("A"), stack_->currentIndex() == libraryIndex_ ? QStringLiteral("Open") : QStringLiteral("Choose"));
  if (games && hasGames) {
    const QString game = currentGame();
    const bool pinned = host && config_->isPinned(host->id, game);
    addHint(QStringLiteral("X"), pinned ? QStringLiteral("Unpin") : QStringLiteral("Pin"));
    addHint(QStringLiteral("Y"), QStringLiteral("Quality"));
    if (stack_->currentIndex() == libraryIndex_ && config_->games.value(host->id).size() > 21) {
      addHint(QStringLiteral("L2 R2"), QStringLiteral("Next letter"));
    }
  }
  addHint(QStringLiteral("B"), stack_->currentIndex() == detailIndex_ ? QStringLiteral("Back") : QStringLiteral("To the top"));
  addHint(QStringLiteral("L1 R1"), QStringLiteral("Screens"));
  padBar_->show();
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
  const int bar = (padBar_ && padBar_->isVisible()) ? padBar_->height() : 0;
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
  if (!detailGame_.isEmpty() && detailPage_) rebuildDetail();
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
      auto *detail = Theme::label(found.address + (saved ? QStringLiteral(", saved with another address") : QString()),
                                  QStringLiteral("muted"), row);
      text->addWidget(name);
      text->addWidget(detail);
      auto *add = Theme::button(saved ? QStringLiteral("Use this address") : QStringLiteral("Add"),
                                QStringLiteral("primary"), row);
      const FoundHost entry = found;
      const QString savedId = saved ? saved->id : QString();
      connect(add, &QPushButton::clicked, this, [this, entry, savedId]() {
        QString error;
        if (!config_->upsertHost(savedId, entry.name, entry.address, QString(), entry.uid, &error)) {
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
    auto *welcome = new QWidget(libraryContent_);
    welcome->setObjectName(QStringLiteral("transparent"));
    welcome->setMinimumHeight(430);
    auto *row = new QHBoxLayout(welcome);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(44);
    auto *sky = new Theme::Sky(welcome);
    sky->setRadius(20);
    sky->setState(discoveryRunning_ ? QStringLiteral("rising") : discovered_.isEmpty() ? QStringLiteral("down") : QStringLiteral("up"));
    sky->setMinimumWidth(320);
    auto *text = new QVBoxLayout();
    text->setSpacing(14);
    auto *heading = Theme::label(discovered_.isEmpty()
        ? (discoveryRunning_ ? QStringLiteral("Looking for your PC") : QStringLiteral("Add your PC"))
        : QStringLiteral("Found on your network"), QStringLiteral("welcome"), welcome);
    heading->setWordWrap(true);
    auto *lead = Theme::label(discovered_.isEmpty()
        ? QStringLiteral("Your PC runs the games, this Deck plays them. Install Solstice on the PC, keep it open, and it shows up here, or add its address.")
        : QStringLiteral("Add the PC your games are on."), QStringLiteral("muted"), welcome);
    lead->setWordWrap(true);
    lead->setStyleSheet(QStringLiteral("font-size: 17px;"));
    text->addStretch();
    text->addWidget(heading);
    text->addWidget(lead);
    addFoundRows(text);
    auto *actions = new QHBoxLayout();
    auto *search = Theme::button(discoveryRunning_ ? QStringLiteral("Searching…") : QStringLiteral("Search for PCs"),
                                 QStringLiteral("primary"), welcome);
    search->setEnabled(!discoveryRunning_);
    connect(search, &QPushButton::clicked, this, &MainWindow::discoverHosts);
    auto *byAddress = Theme::button(QStringLiteral("Add by address"), QString(), welcome);
    connect(byAddress, &QPushButton::clicked, this, [this]() { addHostDialog(); });
    actions->addWidget(search);
    actions->addWidget(byAddress);
    actions->addStretch();
    text->addLayout(actions);
    text->addStretch();
    row->addWidget(sky, 5);
    row->addLayout(text, 6);
    libraryLayout_->addWidget(welcome, 1);
    libraryLayout_->addStretch(1);
    refreshPadBar();
    return;
  }

  QStringList games = config_->games.value(host->id);
  if (games.isEmpty()) {
    if (searchRow_) searchRow_->setVisible(false);
    auto *welcome = new QWidget(libraryContent_);
    welcome->setObjectName(QStringLiteral("transparent"));
    welcome->setMinimumHeight(430);
    auto *row = new QHBoxLayout(welcome);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(44);
    auto *sky = new Theme::Sky(welcome);
    sky->setRadius(20);
    sky->setState(answers_.value(host->id, 0) == 2 ? QStringLiteral("down") : QStringLiteral("rising"));
    sky->setMinimumWidth(320);
    auto *text = new QVBoxLayout();
    text->setSpacing(14);
    auto *heading = Theme::label(QStringLiteral("Pair with %1").arg(host->name), QStringLiteral("welcome"), welcome);
    heading->setWordWrap(true);
    auto *lead = Theme::label(QStringLiteral("Pairing is done once. This Deck shows a PIN, you type it on the PC, and the games it offers appear here."),
                              QStringLiteral("muted"), welcome);
    lead->setWordWrap(true);
    lead->setStyleSheet(QStringLiteral("font-size: 17px;"));
    text->addStretch();
    text->addWidget(heading);
    text->addWidget(lead);
    auto *line = new QHBoxLayout();
    auto *mark = new Theme::SunMark(welcome);
    mark->setState(answers_.value(host->id, 0) == 1 ? 1 : answers_.value(host->id, 0) == 2 ? 0 : -1);
    line->addWidget(mark);
    line->addWidget(Theme::label(QStringLiteral("%1 · %2").arg(host->name, host->address), QStringLiteral("muted"), welcome));
    line->addStretch();
    text->addLayout(line);
    auto *actions = new QHBoxLayout();
    auto *pair = Theme::button(QStringLiteral("Pair"), QStringLiteral("primary bigPrimary"), welcome);
    connect(pair, &QPushButton::clicked, this, [this, id = host->id]() { pairHost(id); });
    auto *refresh = Theme::button(QStringLiteral("Already paired"), QString(), welcome);
    connect(refresh, &QPushButton::clicked, this, [this, address = host->address]() {
      notify(QStringLiteral("Asking the PC for its games…"));
      engine_->listApps(address);
    });
    actions->addWidget(pair);
    actions->addWidget(refresh);
    actions->addStretch();
    text->addLayout(actions);
    text->addStretch();
    row->addWidget(sky, 5);
    row->addLayout(text, 6);
    libraryLayout_->addWidget(welcome, 1);
    libraryLayout_->addStretch(1);
    refreshPadBar();
    return;
  }

  const int answer = answers_.value(host->id, 0);

  // What is happening, above the shelves.
  if (engine_->streaming() || (openHostId_ == host->id && !openApp_.isEmpty())) {
    auto *lineWidget = new QWidget(libraryContent_);
    lineWidget->setObjectName(QStringLiteral("transparent"));
    auto *line = new QHBoxLayout(lineWidget);
    line->setContentsMargins(0, 0, 0, 4);
    line->setSpacing(10);
    auto *mark = new Theme::SunMark(lineWidget);
    mark->setState(1);
    const QString app = engine_->streaming() ? engine_->currentApp() : openApp_;
    const QString text = engine_->streaming()
      ? QStringLiteral("%1 %2 from %3").arg(engine_->onScreen() ? QStringLiteral("Streaming") : QStringLiteral("Starting"), app, host->name)
      : QStringLiteral("%1 is still open on %2").arg(app, host->name);
    line->addWidget(mark);
    line->addWidget(Theme::label(text, QString(), lineWidget), 1);
    auto *show = Theme::button(QStringLiteral("Show game"), QStringLiteral("small"), lineWidget);
    connect(show, &QPushButton::clicked, this, [this, app]() { openGame(app); });
    line->addWidget(show);
    libraryLayout_->addWidget(lineWidget);
  } else if (!failedApp_.isEmpty() && failedHostId_ == host->id) {
    auto *lineWidget = new QWidget(libraryContent_);
    lineWidget->setObjectName(QStringLiteral("transparent"));
    auto *line = new QHBoxLayout(lineWidget);
    line->setContentsMargins(0, 0, 0, 4);
    line->setSpacing(10);
    auto *mark = new Theme::SunMark(lineWidget);
    mark->setState(reconnectAttempt_ > 0 ? -1 : 0);
    line->addWidget(mark);
    line->addWidget(Theme::label(reconnectAttempt_ > 0
        ? QStringLiteral("Reconnecting to %1… (%2 of 2)").arg(failedApp_).arg(reconnectAttempt_)
        : QStringLiteral("%1 stopped. %2").arg(failedApp_, failedReason_), QStringLiteral("muted"), lineWidget), 1);
    if (reconnectAttempt_ == 0) {
      auto *again = Theme::button(QStringLiteral("Reconnect"), QStringLiteral("small"), lineWidget);
      connect(again, &QPushButton::clicked, this, [this, app = failedApp_, id = host->id]() {
        if (config_->hostById(id)) startStreamNow(id, app);
      });
      line->addWidget(again);
    }
    libraryLayout_->addWidget(lineWidget);
  } else {
    auto *lineWidget = new QWidget(libraryContent_);
    lineWidget->setObjectName(QStringLiteral("transparent"));
    auto *line = new QHBoxLayout(lineWidget);
    line->setContentsMargins(0, 0, 0, 4);
    line->setSpacing(10);
    auto *mark = new Theme::SunMark(lineWidget);
    mark->setState(answer == 1 ? 1 : answer == 2 ? 0 : -1);
    hostLineText_ = Theme::label(answer == 1 ? QStringLiteral("%1 is ready").arg(host->name)
      : answer == 2 ? QStringLiteral("%1 does not answer").arg(host->name)
                    : QStringLiteral("Checking whether %1 answers").arg(host->name), QString(), lineWidget);
    line->addWidget(mark);
    line->addWidget(hostLineText_, 1);
    if (answer == 2) {
      if (!host->mac.isEmpty()) {
        auto *wake = Theme::button(QStringLiteral("Wake it"), QStringLiteral("small"), lineWidget);
        connect(wake, &QPushButton::clicked, this, [this, id = host->id]() { wakeHost(id); });
        line->addWidget(wake);
      }
      auto *test = Theme::button(QStringLiteral("Test connection"), QStringLiteral("small"), lineWidget);
      connect(test, &QPushButton::clicked, this, [this, address = host->address]() { testConnection(address); });
      line->addWidget(test);
      auto *again = Theme::button(QStringLiteral("Check again"), QStringLiteral("small"), lineWidget);
      connect(again, &QPushButton::clicked, this, [this, id = host->id]() {
        answersAt_.remove(id);
        probeHostAnswer(id, true);
        notify(QStringLiteral("Checking whether the PC answers…"));
      });
      line->addWidget(again);
    } else {
      auto *refresh = Theme::button(QStringLiteral("Refresh games"), QStringLiteral("small"), lineWidget);
      connect(refresh, &QPushButton::clicked, this, [this, address = host->address]() {
        notify(QStringLiteral("Asking the PC for its games…"));
        engine_->listApps(address);
      });
      line->addWidget(refresh);
      auto *test = Theme::button(QStringLiteral("Test connection"), QStringLiteral("small"), lineWidget);
      connect(test, &QPushButton::clicked, this, [this, address = host->address]() { testConnection(address); });
      line->addWidget(test);
    }
    libraryLayout_->addWidget(lineWidget);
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

  auto addShelf = [this, host, &timeFor](const QString &title, const QStringList &names) {
    if (names.isEmpty()) return;
    libraryLayout_->addWidget(Theme::label(title, QStringLiteral("subhead"), libraryContent_));
    auto *row = new QWidget(libraryContent_);
    row->setObjectName(QStringLiteral("transparent"));
    auto *flow = new FlowLayout(row, 0, 14, 16);
    for (const QString &name : names) {
      QString tag;
      if (engine_->streaming() && engine_->currentApp() == name) tag = QStringLiteral("Streaming");
      else if (!engine_->streaming() && openHostId_ == host->id && openApp_ == name) tag = QStringLiteral("Open on PC");
      else if (config_->gamePresets.value(host->id).contains(name)) tag = presetLabel(config_->gamePresets.value(host->id).value(name));
      auto *tile = new Theme::CoverTile(name, config_->art.value(host->id).value(name), tag,
                                        config_->isPinned(host->id, name), 154, row);
      connect(tile, &QAbstractButton::clicked, this, [this, name]() { openGame(name); });
      flow->addWidget(tile);
      if (name == focusGame_) {
        QPointer<Theme::CoverTile> guard(tile);
        QTimer::singleShot(0, tile, [guard]() {
          if (!guard || !guard->isVisible() || !guard->window()->isActiveWindow()) return;
          if (qobject_cast<QLineEdit *>(QApplication::focusWidget())) return;
          if (qobject_cast<QComboBox *>(QApplication::focusWidget())) return;
          guard->setFocus();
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
  const QString artPath = config_->art.value(host->id).value(game);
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
  topLayout->setContentsMargins(30, 16, 30, 0);
  auto *back = Theme::button(QStringLiteral("\u2039  All games"), QStringLiteral("plain"), top);
  connect(back, &QPushButton::clicked, this, &MainWindow::showLibrary);
  topLayout->addWidget(back, 0, Qt::AlignLeft);
  topLayout->addStretch();
  detailLayout_->addWidget(top);

  auto *body = new QWidget(detailPage_);
  body->setObjectName(QStringLiteral("transparent"));
  auto *bodyLayout = new QHBoxLayout(body);
  bodyLayout->setContentsMargins(56, 12, 56, 20);
  bodyLayout->setSpacing(48);

  auto *art = new QLabel(body);
  const QSize artSize(300, 450);
  art->setFixedSize(artSize);
  art->setPixmap(Theme::coverPixmap(game, artPath, artSize));
  art->setStyleSheet(QStringLiteral("background: transparent;"));
  bodyLayout->addWidget(art, 0, Qt::AlignTop);

  auto *column = new QVBoxLayout();
  column->setSpacing(7);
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
  column->addWidget(Theme::label(eyebrow, QStringLiteral("eyebrow"), body));
  auto *title = Theme::label(game, QStringLiteral("big"), body);
  title->setWordWrap(true);
  column->addWidget(title);
  if (streamingThis) {
    const qint64 elapsed = qMax<qint64>(0, (QDateTime::currentMSecsSinceEpoch() - engine_->startedAt()) / 1000);
    auto *timer = Theme::label(QStringLiteral("Streaming — %1:%2").arg(elapsed / 60).arg(elapsed % 60, 2, 10, QLatin1Char('0')),
                               QStringLiteral("rowTitle"), body);
    timer->setObjectName(QStringLiteral("streamStatus"));
    timer->setStyleSheet(QStringLiteral("color: #ffb938; font-weight: 600;"));
    column->addWidget(timer);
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

  QPointer<QPushButton> primary;
  auto *actions = new QHBoxLayout();
  actions->setContentsMargins(0, 12, 0, 4);
  actions->setSpacing(12);
  if (streamingThis) {
    primary = Theme::button(QStringLiteral("End stream"), QStringLiteral("bigPrimary"), body);
    primary->setMinimumWidth(230);
    connect(primary, &QPushButton::clicked, this, [this]() { stopStream(); });
  } else if (streamingOther) {
    primary = Theme::button(QStringLiteral("Go to %1").arg(engine_->currentApp()), QStringLiteral("bigPrimary"), body);
    primary->setMinimumWidth(230);
    const QString other = engine_->currentApp();
    connect(primary, &QPushButton::clicked, this, [this, other]() { openGame(other); });
  } else if (failedHere) {
    primary = Theme::button(QStringLiteral("Reconnect"), QStringLiteral("bigPrimary"), body);
    primary->setMinimumWidth(230);
    const QString hostId = host->id;
    connect(primary, &QPushButton::clicked, this, [this, hostId, game]() { startStreamNow(hostId, game); });
  } else {
    primary = Theme::button(openHere ? QStringLiteral("Resume") : QStringLiteral("Stream"), QStringLiteral("bigPrimary"), body);
    primary->setMinimumWidth(230);
    connect(primary, &QPushButton::clicked, this, [this, game]() { startStream(game); });
  }
  actions->addWidget(primary);
  actions->addStretch();
  column->addLayout(actions);

  auto *options = new QGridLayout();
  options->setContentsMargins(0, 8, 0, 0);
  options->setHorizontalSpacing(12);
  options->setVerticalSpacing(12);
  int optionIndex = 0;
  auto addOption = [&](const QString &title, const QString &hint, std::function<void()> action) {
    auto *button = Theme::optionButton(title, hint, body);
    connect(button, &QPushButton::clicked, this, [action]() { if (action) action(); });
    options->addWidget(button, optionIndex / 2, optionIndex % 2);
    optionIndex += 1;
  };
  if (streamingThis) {
    const QString mode = engine_->currentPresetMode();
    if (mode != QLatin1String("auto")) {
      const QString other = mode == QLatin1String("handheld") ? QStringLiteral("docked") : QStringLiteral("handheld");
      addOption(QStringLiteral("Switch to %1").arg(presetLabel(other)), qualityText(other),
                [this, other]() { switchSessionPreset(other); });
    }
    addOption(QStringLiteral("Quit game on PC"), QStringLiteral("Ends the stream too"), [this]() { quitGame(); });
  } else {
    const QString own = config_->gamePresets.value(host->id).value(game);
    const QString mode = own.isEmpty() ? config_->presetMode : own;
    addOption(QStringLiteral("Quality: %1").arg(own.isEmpty() ? presetLabel(config_->presetMode) : presetLabel(own)),
              qualityText(mode), [this, game]() { showGameQualitySheet(game); });
    const bool pinned = config_->isPinned(host->id, game);
    addOption(pinned ? QStringLiteral("Unpin") : QStringLiteral("Pin"),
              pinned ? QStringLiteral("At the top of your games") : QStringLiteral("Keep it at the top of your games"),
              [this, game]() { togglePin(game); });
    addOption(QStringLiteral("Add to Steam"), QStringLiteral("Start it from your Steam library"), [this, game]() {
      QString message;
      if (addGameToSteam(config_->hostId, game, &message)) notify(message);
      else notify(message, true);
    });
    addOption(QStringLiteral("Input"), config_->gameInputs.value(host->id).contains(game)
      ? QStringLiteral("This game's own choices") : QStringLiteral("Same as %1's Controls").arg(host->name),
      [this, game]() { showGameInputSheet(game); });
    const QString command = config_->gameCommands.value(host->id).value(game);
    addOption(QStringLiteral("Launch command"), command.isEmpty() ? game : command,
              [this, game]() { showGameCommandSheet(game); });
    if (openHere) {
      addOption(QStringLiteral("Quit game on PC"), QStringLiteral("Closes it there"), [this]() { quitGame(); });
    }
  }

  column->addLayout(options);
  column->addStretch();
  bodyLayout->addLayout(column, 1);
  detailLayout_->addWidget(body, 1);

  if (primary) {
    QTimer::singleShot(0, primary, [primary]() {
      if (primary && primary->isVisible()) primary->setFocus();
    });
  }
  refreshPadBar();
}

// ---- the PCs ---------------------------------------------------------------------------------

void MainWindow::rebuildPcs() {
  if (!pcsLayout_) return;
  clearLayout(pcsLayout_);
  auto *columns = new QHBoxLayout();
  columns->setSpacing(44);
  auto *left = new QVBoxLayout();
  left->setSpacing(12);
  auto *right = new QVBoxLayout();
  right->setSpacing(10);

  left->addWidget(Theme::label(QStringLiteral("Your PCs"), QStringLiteral("subhead"), pcsContent_));
  if (config_->hosts.isEmpty()) {
    auto *hint = Theme::label(QStringLiteral("No PCs yet. Add one by address, or search your network."), QStringLiteral("muted"), pcsContent_);
    hint->setWordWrap(true);
    left->addWidget(hint);
  }
  for (const Host &host : config_->hosts) {
    const QString hostId = host.id;
    const bool current = host.id == config_->hostId;
    auto *card = new QFrame(pcsContent_);
    card->setObjectName(QStringLiteral("card"));
    auto *cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(18, 14, 18, 14);
    cardLayout->setSpacing(6);
    auto *head = new QHBoxLayout();
    head->setSpacing(10);
    auto *mark = new Theme::SunMark(card);
    const int answer = answers_.value(host.id, 0);
    mark->setState(answer == 1 ? 1 : answer == 2 ? 0 : -1);
    head->addWidget(mark);
    auto *titles = new QVBoxLayout();
    titles->setSpacing(1);
    auto *name = Theme::label(host.name, QStringLiteral("rowTitle"), card);
    name->setStyleSheet(QStringLiteral("font-size: 18px;"));
    auto *detail = Theme::label(QStringLiteral("%1 · %2%3").arg(host.address,
      answer == 1 ? QStringLiteral("ready") : answer == 2 ? QStringLiteral("does not answer") : QStringLiteral("checking"),
      host.mac.isEmpty() ? QStringLiteral(" · cannot be woken without a MAC address") : QString()),
      QStringLiteral("muted"), card);
    detail->setWordWrap(true);
    titles->addWidget(name);
    titles->addWidget(detail);
    head->addLayout(titles, 1);
    if (current) {
      auto *tag = Theme::label(QStringLiteral("Current"), QStringLiteral("eyebrow"), card);
      tag->setStyleSheet(QStringLiteral("color: #ffb938; font-weight: 600;"));
      head->addWidget(tag, 0, Qt::AlignTop);
    }
    cardLayout->addLayout(head);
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
    auto *edit = Theme::button(QStringLiteral("Edit"), QString(), card);
    connect(edit, &QPushButton::clicked, this, [this, hostId]() { editHostDialog(hostId); });
    auto *remove = Theme::button(QStringLiteral("Remove"), QString(), card);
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
    actions->addStretch();
    cardLayout->addLayout(actions);
    left->addWidget(card);
    probeHostAnswer(hostId);
  }
  left->addStretch();

  auto *networkHeader = new QHBoxLayout();
  networkHeader->addWidget(Theme::label(QStringLiteral("On your network"), QStringLiteral("subhead"), pcsContent_));
  networkHeader->addStretch();
  auto *search = Theme::button(discoveryRunning_ ? QStringLiteral("Searching…") : QStringLiteral("Search again"),
                               QStringLiteral("small"), pcsContent_);
  search->setEnabled(!discoveryRunning_);
  connect(search, &QPushButton::clicked, this, &MainWindow::discoverHosts);
  networkHeader->addWidget(search);
  right->addLayout(networkHeader);
  bool foundAny = false;
  for (const FoundHost &found : discovered_) {
    const Host *saved = nullptr;
    for (const Host &entry : config_->hosts) {
      if (!found.uid.isEmpty() && entry.uid == found.uid) saved = &entry;
      else if (entry.address == found.address) saved = &entry;
    }
    if (saved && saved->address == found.address) continue;
    foundAny = true;
    auto *row = new QWidget(pcsContent_);
    row->setObjectName(QStringLiteral("transparent"));
    auto *line = new QHBoxLayout(row);
    line->setContentsMargins(0, 4, 0, 4);
    auto *mark = new Theme::SunMark(row);
    mark->setState(1);
    auto *text = new QVBoxLayout();
    text->addWidget(Theme::label(found.name, QStringLiteral("rowTitle"), row));
    text->addWidget(Theme::label(found.address + (saved ? QStringLiteral(", saved with another address") : QString()),
                                 QStringLiteral("muted"), row));
    auto *add = Theme::button(saved ? QStringLiteral("Use this address") : QStringLiteral("Add"),
                              QStringLiteral("primary"), row);
    const FoundHost entry = found;
    const QString savedId = saved ? saved->id : QString();
    connect(add, &QPushButton::clicked, this, [this, entry, savedId]() {
      QString error;
      if (!config_->upsertHost(savedId, entry.name, entry.address, QString(), entry.uid, &error)) {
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
    right->addWidget(row);
    right->addWidget(Theme::divider(pcsContent_));
  }
  if (!foundAny) {
    auto *hint = Theme::label(discoveryRunning_ ? QStringLiteral("Looking for PCs…")
      : discoveryDone_ ? (discovered_.isEmpty()
          ? QStringLiteral("No PC found. Check that it is on, that Solstice is hosting on it, and that both are on the same network.")
          : QStringLiteral("Every PC on this network is already added."))
        : QStringLiteral("Search the network for PCs running Solstice."), QStringLiteral("muted"), pcsContent_);
    hint->setWordWrap(true);
    right->addWidget(hint);
  }
  auto *byAddress = Theme::button(QStringLiteral("Add by address"), QString(), pcsContent_);
  connect(byAddress, &QPushButton::clicked, this, [this]() { addHostDialog(); });
  right->addWidget(byAddress, 0, Qt::AlignLeft);
  right->addStretch();

  columns->addLayout(left, 1);
  columns->addLayout(right, 1);
  columns->addStretch(1);
  pcsLayout_->addLayout(columns);
  pcsLayout_->addStretch(1);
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
      current->setStyleSheet(QStringLiteral("color: #ffb938; font-weight: 600;"));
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
  auto *cancel = Theme::button(QStringLiteral("Cancel"), QString(), &sheet);
  auto *save = Theme::button(QStringLiteral("Save"), QStringLiteral("primary"), &sheet);
  connect(cancel, &QPushButton::clicked, &sheet, &QDialog::reject);
  bool added = false;
  connect(save, &QPushButton::clicked, &sheet, [&]() {
    QString error;
    if (!config_->upsertHost(QString(), name->text(), address->text(), mac->text(), QString(), &error)) {
      sheet.content()->addWidget(Theme::label(error, QStringLiteral("muted"), &sheet));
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
  auto *cancel = Theme::button(QStringLiteral("Cancel"), QString(), &sheet);
  auto *save = Theme::button(QStringLiteral("Save"), QStringLiteral("primary"), &sheet);
  connect(cancel, &QPushButton::clicked, &sheet, &QDialog::reject);
  const QString uid = host->uid;
  bool saved = false;
  connect(save, &QPushButton::clicked, &sheet, [&]() {
    QString error;
    if (!config_->upsertHost(hostId, name->text(), address->text(), mac->text(), uid, &error)) {
      sheet.content()->addWidget(Theme::label(error, QStringLiteral("muted"), &sheet));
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

void MainWindow::saveControls() {
  Host *host = config_->selectedHost();
  if (!host || !controlsSwap_ || !controlsAbsolute_ || !controlsKeys_) return;
  host->input.swapButtons = controlsSwap_->isChecked();
  host->input.absoluteMouse = controlsAbsolute_->isChecked();
  host->input.captureSystemKeys = systemKeysValue(controlsKeys_->currentText());
  config_->save();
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
  sheet->open();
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

// ---- the settings panes ------------------------------------------------------------------------

void MainWindow::rebuildSettingsPane() {
  if (!settingsBodyLayout_) return;
  settingsBodyLayout_->setAlignment(Qt::AlignTop);
  clearLayout(settingsBodyLayout_);
  presetResolution_.clear();
  presetFps_.clear();
  presetBitrate_.clear();
  presetCodec_.clear();
  presetHdr_.clear();
  controlsSwap_ = nullptr;
  controlsKeys_ = nullptr;
  controlsAbsolute_ = nullptr;
  statsOnStart_ = nullptr;
  confirmQuit_ = nullptr;
  diagnosticsText_ = nullptr;
  engineInfo_ = nullptr;
  engineDownload_ = nullptr;
  updateStatus_ = nullptr;
  updateDownload_ = nullptr;
  for (auto it = paneButtons_.begin(); it != paneButtons_.end(); ++it) {
    it.value()->setProperty("on", it.key() == settingsPane_);
    it.value()->style()->unpolish(it.value());
    it.value()->style()->polish(it.value());
  }
  auto *body = settingsBody_;

  if (settingsPane_ == QLatin1String("quality")) {
    settingsBodyLayout_->addWidget(Theme::label(QStringLiteral("Stream quality"), QStringLiteral("section"), body));
    auto *modes = new QHBoxLayout();
    modes->setSpacing(10);
    struct ModeInfo { const char *id; const char *title; const char *hint; };
    const ModeInfo modeList[] = {
      {"auto", "Automatic", "The engine picks the settings."},
      {"handheld", "Handheld", "For the Deck's own screen."},
      {"docked", "Docked", "For a TV or monitor."},
      {"custom", "Custom", "Your own settings."},
    };
    for (const ModeInfo &info : modeList) {
      const QString id = QString::fromLatin1(info.id);
      auto *modeButton = Theme::optionButton(QString::fromLatin1(info.title), QString::fromLatin1(info.hint), body);
      modeButton->setObjectName(QStringLiteral("mode"));
      modeButton->setProperty("on", config_->presetMode == id);
      connect(modeButton, &QPushButton::clicked, this, [this, id]() {
        config_->presetMode = id;
        config_->save();
        rebuildSettingsPane();
        rebuildLibrary();
      });
      modes->addWidget(modeButton, 1);
    }
    settingsBodyLayout_->addLayout(modes);
    auto *quiet = Theme::label(QStringLiteral("Docking or undocking the Deck during a stream switches between Handheld and Docked. A game can have its own choice, set from its page."),
                               QStringLiteral("muted"), body);
    quiet->setWordWrap(true);
    settingsBodyLayout_->addWidget(quiet);

    auto savePreset = [this](const QString &mode) {
      Preset preset = config_->preset(mode);
      if (QComboBox *resolution = presetResolution_.value(mode)) {
        QString value = resolution->isEditable() ? resolution->currentText().trimmed().toLower()
                                                  : resolution->currentData().toString();
        value.remove(QLatin1Char(' '));
        value.replace(QStringLiteral("\u00d7"), QStringLiteral("x"));
        if (!QRegularExpression(QStringLiteral("^\\d+x\\d+$")).match(value).hasMatch()) {
          notify(QStringLiteral("The resolution must look like 1920x1080."), true);
          rebuildSettingsPane();
          return;
        }
        preset.resolution = value;
      }
      if (QComboBox *fps = presetFps_.value(mode)) {
        bool ok = false;
        int value = 0;
        if (fps->isEditable()) {
          QString text = fps->currentText().trimmed();
          text.remove(QStringLiteral(" FPS"));
          value = text.toInt(&ok);
        } else {
          value = fps->currentData().toInt(&ok);
        }
        if (!ok || value < 1 || value > 240) {
          notify(QStringLiteral("The frame rate must be between 1 and 240."), true);
          rebuildSettingsPane();
          return;
        }
        preset.fps = value;
      }
      if (QComboBox *bitrate = presetBitrate_.value(mode)) {
        bool ok = false;
        int value = 0;
        if (bitrate->isEditable()) {
          QString text = bitrate->currentText().trimmed();
          text.remove(QStringLiteral(" kbps"));
          value = qRound(text.toDouble(&ok));
        } else {
          value = bitrate->currentData().toInt(&ok);
        }
        if (!ok || value < 100 || value > 500000) {
          notify(QStringLiteral("The bitrate is in kbps, between 100 and 500000 — 15000 is 15 Mbps."), true);
          rebuildSettingsPane();
          return;
        }
        preset.bitrate = value;
      }
      if (QComboBox *codec = presetCodec_.value(mode)) preset.videoCodec = codec->currentData().toString();
      if (Theme::Switch *hdr = presetHdr_.value(mode)) preset.hdr = hdr->isChecked();
      config_->presets[mode] = preset;
      config_->save();
      rebuildLibrary();
    };

    auto *grid = new QHBoxLayout();
    grid->setSpacing(28);
    for (const QString &mode : {QStringLiteral("handheld"), QStringLiteral("docked"), QStringLiteral("custom")}) {
      const bool custom = mode == QLatin1String("custom");
      const Preset preset = config_->preset(mode);
      auto *section = new QVBoxLayout();
      section->setSpacing(0);
      section->addWidget(Theme::label(presetLabel(mode), QStringLiteral("subhead"), body));
      auto *container = new QWidget(body);
      container->setObjectName(QStringLiteral("transparent"));
      auto *rows = new QVBoxLayout(container);
      rows->setContentsMargins(0, 0, 0, 0);
      rows->setSpacing(0);

      auto *resolution = new QComboBox(container);
      const QStringList resolutions = {QStringLiteral("1280x800"), QStringLiteral("1920x1080"), QStringLiteral("1920x1200"),
                                       QStringLiteral("2560x1440"), QStringLiteral("3840x2160")};
      if (custom) {
        resolution->setEditable(true);
        resolution->addItems(resolutions);
        resolution->setCurrentText(preset.resolution);
      } else {
        for (const QString &entry : resolutions) resolution->addItem(displayResolution(entry), entry);
        int index = resolution->findData(preset.resolution);
        if (index < 0) {
          resolution->addItem(displayResolution(preset.resolution), preset.resolution);
          index = resolution->count() - 1;
        }
        resolution->setCurrentIndex(index);
      }
      presetResolution_.insert(mode, resolution);
      rows->addWidget(Theme::row(QStringLiteral("Resolution"), custom ? QStringLiteral("Like 1920x1080") : QString(), resolution, container));

      auto *fps = new QComboBox(container);
      const QList<int> rates = {30, 40, 60, 90, 120};
      if (custom) {
        fps->setEditable(true);
        for (int rate : rates) fps->addItem(QString::number(rate));
        fps->setCurrentText(QString::number(preset.fps));
      } else {
        for (int rate : rates) fps->addItem(QStringLiteral("%1 FPS").arg(rate), rate);
        int index = fps->findData(preset.fps);
        if (index < 0) {
          fps->addItem(QStringLiteral("%1 FPS").arg(preset.fps), preset.fps);
          index = fps->count() - 1;
        }
        fps->setCurrentIndex(index);
      }
      presetFps_.insert(mode, fps);
      rows->addWidget(Theme::row(QStringLiteral("Frame rate"), QString(), fps, container));

      auto *bitrate = new QComboBox(container);
      const QList<int> bitratesMbps = {10, 15, 20, 30, 50, 80, 120, 150};
      if (custom) {
        bitrate->setEditable(true);
        for (int mbps : bitratesMbps) bitrate->addItem(QString::number(mbps * 1000));
        bitrate->setCurrentText(QString::number(preset.bitrate));
      } else {
        for (int mbps : bitratesMbps) bitrate->addItem(QStringLiteral("%1 Mbps").arg(mbps), mbps * 1000);
        int index = bitrate->findData(preset.bitrate);
        if (index < 0) {
          bitrate->addItem(QStringLiteral("%1 Mbps").arg(qMax(1, preset.bitrate / 1000)), preset.bitrate);
          index = bitrate->count() - 1;
        }
        bitrate->setCurrentIndex(index);
      }
      presetBitrate_.insert(mode, bitrate);
      rows->addWidget(Theme::row(QStringLiteral("Bitrate"), custom ? QStringLiteral("In kbps — 15000 is 15 Mbps") : QString(), bitrate, container));

      auto *codec = new QComboBox(container);
      codec->addItem(QStringLiteral("Automatic"), QStringLiteral("auto"));
      codec->addItem(QStringLiteral("H.264"), QStringLiteral("H.264"));
      codec->addItem(QStringLiteral("HEVC"), QStringLiteral("HEVC"));
      codec->addItem(QStringLiteral("AV1"), QStringLiteral("AV1"));
      const int codecIndex = codec->findData(preset.videoCodec);
      codec->setCurrentIndex(codecIndex >= 0 ? codecIndex : 0);
      presetCodec_.insert(mode, codec);
      rows->addWidget(Theme::row(QStringLiteral("Video codec"), QString(), codec, container));

      auto *hdr = new Theme::Switch(container);
      hdr->setChecked(preset.hdr);
      presetHdr_.insert(mode, hdr);
      rows->addWidget(Theme::row(QStringLiteral("HDR"), QString(), hdr, container));

      connect(resolution, QOverload<int>::of(&QComboBox::activated), this, [savePreset, mode](int) { savePreset(mode); });
      connect(fps, QOverload<int>::of(&QComboBox::activated), this, [savePreset, mode](int) { savePreset(mode); });
      connect(bitrate, QOverload<int>::of(&QComboBox::activated), this, [savePreset, mode](int) { savePreset(mode); });
      connect(codec, QOverload<int>::of(&QComboBox::activated), this, [savePreset, mode](int) { savePreset(mode); });
      connect(hdr, &Theme::Switch::toggled, this, [savePreset, mode](bool) { savePreset(mode); });
      if (custom) {
        for (QComboBox *editable : {resolution, fps, bitrate}) {
          if (editable->lineEdit()) {
            connect(editable->lineEdit(), &QLineEdit::editingFinished, this, [savePreset, mode]() { savePreset(mode); });
          }
        }
      }
      section->addWidget(container);
      grid->addLayout(section, 1);
    }
    settingsBodyLayout_->addLayout(grid);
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
    const InputChoice input = config_->hostInput(host->id);
    controlsSwap_ = new Theme::Switch(body);
    controlsSwap_->setChecked(input.swapButtons);
    connect(controlsSwap_, &Theme::Switch::toggled, this, [this](bool) { saveControls(); });
    settingsBodyLayout_->addWidget(Theme::row(QStringLiteral("Swap A and B, X and Y"),
                                               QStringLiteral("For games that show the buttons the other way round."), controlsSwap_, body));
    controlsKeys_ = new QComboBox(body);
    controlsKeys_->addItems({QStringLiteral("In fullscreen"), QStringLiteral("Always"), QStringLiteral("Never")});
    controlsKeys_->setCurrentText(systemKeysLabel(input.captureSystemKeys));
    connect(controlsKeys_, QOverload<int>::of(&QComboBox::activated), this, [this](int) { saveControls(); });
    settingsBodyLayout_->addWidget(Theme::row(QStringLiteral("Send system keys"),
                                               QStringLiteral("Alt + Tab and the like go to the PC."), controlsKeys_, body));
    controlsAbsolute_ = new Theme::Switch(body);
    controlsAbsolute_->setChecked(input.absoluteMouse);
    connect(controlsAbsolute_, &Theme::Switch::toggled, this, [this](bool) { saveControls(); });
    settingsBodyLayout_->addWidget(Theme::row(QStringLiteral("Absolute mouse"),
                                               QStringLiteral("Better for desktops, worse for shooters."), controlsAbsolute_, body));
    auto *test = Theme::button(QStringLiteral("Test connection"), QString(), body);
    connect(test, &QPushButton::clicked, this, [this, address = host->address]() { testConnection(address); });
    settingsBodyLayout_->addWidget(Theme::row(QStringLiteral("Test connection"),
      QStringLiteral("Check whether %1 answers and how long a handshake takes.").arg(host->name), test, body));
    auto *quiet = Theme::label(QStringLiteral("Which controller games see is set on the PC, in Solstice's settings there. Each game can also keep its own choices of these, set from its page."),
                               QStringLiteral("muted"), body);
    quiet->setWordWrap(true);
    settingsBodyLayout_->addWidget(quiet);
    return;
  }

  if (settingsPane_ == QLatin1String("stream")) {
    settingsBodyLayout_->addWidget(Theme::label(QStringLiteral("While streaming"), QStringLiteral("section"), body));
    settingsBodyLayout_->addWidget(Theme::row(QStringLiteral("End the stream"),
      QStringLiteral("The game stays open on the PC, to resume or quit from here."), Theme::kbd(QStringLiteral("Start + Select + L1 + R1"), body), body));
    settingsBodyLayout_->addWidget(Theme::row(QStringLiteral("Detailed stats"),
      QStringLiteral("Frame rate, delays and lost frames, drawn by the engine."), Theme::kbd(QStringLiteral("Select + L1 + R1 + X"), body), body));
    statsOnStart_ = new Theme::Switch(body);
    statsOnStart_->setChecked(config_->statsOnStart);
    connect(statsOnStart_, &Theme::Switch::toggled, this, [this](bool on) { config_->statsOnStart = on; config_->save(); });
    settingsBodyLayout_->addWidget(Theme::row(QStringLiteral("Show stats on every stream"),
      QStringLiteral("Both the engine's and Solstice's own."), statsOnStart_, body));
    confirmQuit_ = new Theme::Switch(body);
    confirmQuit_->setChecked(config_->confirmQuit);
    connect(confirmQuit_, &Theme::Switch::toggled, this, [this](bool on) { config_->confirmQuit = on; config_->save(); });
    settingsBodyLayout_->addWidget(Theme::row(QStringLiteral("Confirm before quitting"),
      QStringLiteral("Ask before ending a stream or quitting the game on the PC, since the game may not have saved."), confirmQuit_, body));
    settingsBodyLayout_->addWidget(Theme::label(QStringLiteral("With a keyboard"), QStringLiteral("subhead"), body));
    settingsBodyLayout_->addWidget(Theme::row(QStringLiteral("Stream menu"),
      QStringLiteral("End the stream, quit the game or change the quality."), Theme::kbd(QStringLiteral("Ctrl+Shift+S"), body), body));
    settingsBodyLayout_->addWidget(Theme::row(QStringLiteral("Stats card"),
      QStringLiteral("Bitrate and delay, measured on this Deck."), Theme::kbd(QStringLiteral("Ctrl+Shift+P"), body), body));
    settingsBodyLayout_->addWidget(Theme::label(QStringLiteral("Streaming engine"), QStringLiteral("subhead"), body));
    if (engine_->available()) {
      settingsBodyLayout_->addWidget(Theme::row(engine_->label(), QStringLiteral("Solstice runs it for you."), nullptr, body));
    } else {
      engineDownload_ = Theme::button(QStringLiteral("Download"), QStringLiteral("primary"), body);
      connect(engineDownload_, &QPushButton::clicked, this, [this]() {
        notify(QStringLiteral("Downloading the streaming engine…"));
        if (engineDownload_) engineDownload_->setEnabled(false);
        engine_->downloadEngine();
      });
      settingsBodyLayout_->addWidget(Theme::row(QStringLiteral("Not installed"),
        QStringLiteral("This build has no bundled Moonlight; it can fetch the official build."), engineDownload_, body));
    }
    return;
  }

  if (settingsPane_ == QLatin1String("backup")) {
    settingsBodyLayout_->addWidget(Theme::label(QStringLiteral("Backup"), QStringLiteral("section"), body));
    auto *quiet = Theme::label(QStringLiteral("Save your PCs, quality presets, each game's preset, input choices and launch command, pins and recent games to a JSON file, and load it on another Deck."),
                               QStringLiteral("muted"), body);
    quiet->setWordWrap(true);
    settingsBodyLayout_->addWidget(quiet);
    auto *saveBackup = Theme::button(QStringLiteral("Save backup"), QStringLiteral("primary"), body);
    connect(saveBackup, &QPushButton::clicked, this, [this]() {
      const QString file = QFileDialog::getSaveFileName(this, QStringLiteral("Save Solstice backup"),
                                                        QStringLiteral("solstice-backup.json"), QStringLiteral("Solstice backup (*.json)"));
      if (file.isEmpty()) return;
      if (config_->writeBackup(file)) notify(QStringLiteral("Backup saved."));
      else notify(QStringLiteral("The backup could not be saved."), true);
    });
    settingsBodyLayout_->addWidget(Theme::row(QStringLiteral("Save backup"),
      QStringLiteral("Write everything Solstice remembers to a file."), saveBackup, body));
    auto *loadBackup = Theme::button(QStringLiteral("Load backup"), QString(), body);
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
      rebuildAll();
      rebuildSettingsPane();
    });
    settingsBodyLayout_->addWidget(Theme::row(QStringLiteral("Load backup"),
      QStringLiteral("Replace these settings with a backup file. Only a valid Solstice backup is accepted."), loadBackup, body));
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
    Theme::SunMark *mark = new Theme::SunMark(body);
    mark->setState(engine_->available() ? 1 : 0);
    auto *engineRow = new QWidget(body);
    engineRow->setObjectName(QStringLiteral("transparent"));
    auto *engineLayout = new QHBoxLayout(engineRow);
    engineLayout->setContentsMargins(0, 10, 0, 10);
    engineLayout->setSpacing(12);
    engineLayout->addWidget(mark, 0, Qt::AlignTop);
    auto *engineText = new QVBoxLayout();
    engineText->setSpacing(2);
    engineText->addWidget(Theme::label(engine_->available() ? engine_->label() : QStringLiteral("No streaming engine"),
                                       QStringLiteral("rowTitle"), engineRow));
    engineInfo_ = Theme::label(QString(), QStringLiteral("muted"), engineRow);
    engineInfo_->setWordWrap(true);
    engineText->addWidget(engineInfo_);
    engineLayout->addLayout(engineText, 1);
    engineDownload_ = Theme::button(QStringLiteral("Download engine"), QStringLiteral("small"), engineRow);
    connect(engineDownload_, &QPushButton::clicked, this, [this]() {
      notify(QStringLiteral("Downloading the streaming engine…"));
      if (engineDownload_) engineDownload_->setEnabled(false);
      engine_->downloadEngine();
    });
    engineLayout->addWidget(engineDownload_, 0, Qt::AlignTop);
    settingsBodyLayout_->addWidget(engineRow);
    settingsBodyLayout_->addWidget(Theme::divider(body));
    if (const Host *host = config_->selectedHost()) {
      Theme::SunMark *hostMark = new Theme::SunMark(body);
      const int answer = answers_.value(host->id, 0);
      hostMark->setState(answer == 1 ? 1 : answer == 2 ? 0 : -1);
      auto *hostRow = new QWidget(body);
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
      settingsBodyLayout_->addWidget(hostRow);
      settingsBodyLayout_->addWidget(Theme::divider(body));
    }
    settingsBodyLayout_->addWidget(Theme::label(QStringLiteral("Errors since Solstice opened"), QStringLiteral("subhead"), body));
    diagnosticsText_ = new QTextEdit(body);
    diagnosticsText_->setReadOnly(true);
    diagnosticsText_->setMinimumHeight(200);
    diagnosticsText_->setStyleSheet(QStringLiteral("font-family: monospace; font-size: 13px;"));
    settingsBodyLayout_->addWidget(diagnosticsText_);
    refreshDiagnostics();
    return;
  }

  if (settingsPane_ == QLatin1String("updates")) {
    settingsBodyLayout_->addWidget(Theme::label(QStringLiteral("Updates"), QStringLiteral("section"), body));
    auto *card = new QFrame(body);
    card->setObjectName(QStringLiteral("card"));
    auto *layout = new QVBoxLayout(card);
    layout->setContentsMargins(20, 16, 20, 16);
    layout->setSpacing(6);
    layout->addWidget(Theme::label(QStringLiteral("Solstice %1").arg(QString::fromLatin1(SOLSTICE_VERSION)),
                                   QStringLiteral("subhead"), card));
    updateStatus_ = Theme::label(QStringLiteral("Solstice looks for a new version each time it opens."),
                                 QStringLiteral("muted"), card);
    updateStatus_->setWordWrap(true);
    layout->addWidget(updateStatus_);
    auto *buttons = new QHBoxLayout();
    buttons->setSpacing(10);
    auto *check = Theme::button(QStringLiteral("Check now"), QString(), card);
    connect(check, &QPushButton::clicked, this, [this]() { checkForUpdates(false); });
    updateDownload_ = Theme::button(QStringLiteral("Download update"), QStringLiteral("primary"), card);
    updateDownload_->setEnabled(false);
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
          tile->setFocus();
          libraryScroll_->ensureWidgetVisible(tile, 0, 120);
          break;
        }
      }
    } else {
      QTimer::singleShot(0, this, [this]() {
        if (stack_->currentIndex() != libraryIndex_) return;
        const QList<Theme::CoverTile *> tiles = libraryContent_ ? libraryContent_->findChildren<Theme::CoverTile *>()
                                                                 : QList<Theme::CoverTile *>();
        if (!tiles.isEmpty() && (!search_ || !search_->hasFocus())) tiles.first()->setFocus();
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
  if (!pane.isEmpty()) settingsPane_ = pane;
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

// ---- the host's overview -----------------------------------------------------------------------

void MainWindow::rebuildHost() {
  if (!hostLayout_ || !hostPage_) return;
  if (!host_->supported()) return;
  clearLayout(hostLayout_);
  const bool installed = host_->installed();
  const bool running = host_->running();
  const bool busy = host_->operationBusy();
  const bool streaming = running && host_->streaming();
  const QString installedVersion = host_->installedVersion();
  const QString bundledVersion = host_->bundledVersion();

  auto *header = new QHBoxLayout();
  header->setSpacing(14);
  auto *mark = new Theme::Sky(hostContent_);
  mark->setFixedSize(46, 46);
  mark->setRadius(23);
  mark->setHorizon(0.62);
  mark->setSunScale(0.5);
  mark->setState(busy ? QStringLiteral("rising") : streaming ? QStringLiteral("high")
                    : running ? QStringLiteral("up") : QStringLiteral("down"));
  header->addWidget(mark);
  auto *titles = new QVBoxLayout();
  titles->setSpacing(1);
  titles->addWidget(Theme::label(QStringLiteral("This PC is a host"), QStringLiteral("title"), hostContent_));
  titles->addWidget(Theme::label(installed
      ? QStringLiteral("Solstice Host %1 · %2").arg(installedVersion,
          host_->localAddress().isEmpty() ? QStringLiteral("no address") : host_->localAddress())
      : (host_->upgradeAvailable() ? QStringLiteral("Old hosting files found") : QStringLiteral("Not set up yet")),
      QStringLiteral("muted"), hostContent_));
  header->addLayout(titles);
  header->addStretch();
  if (installed) {
    auto *startStop = Theme::button(busy ? QStringLiteral("Working…") : (running ? QStringLiteral("Stop hosting") : QStringLiteral("Start hosting")),
      running ? QStringLiteral("danger") : QStringLiteral("primary"), hostContent_);
    startStop->setEnabled(!busy);
    connect(startStop, &QPushButton::clicked, this, [this, running]() {
      if (running) host_->stop();
      else host_->start();
    });
    header->addWidget(startStop);
    auto *web = Theme::button(QStringLiteral("Web UI"), QString(), hostContent_);
    connect(web, &QPushButton::clicked, this, [this]() { QDesktopServices::openUrl(QUrl(host_->webUiUrl())); });
    header->addWidget(web);
    if (host_->needsRestart() && !streaming) {
      auto *restart = Theme::button(QStringLiteral("Restart engine"), QString(), hostContent_);
      connect(restart, &QPushButton::clicked, this, [this]() { host_->restart(); });
      header->addWidget(restart);
    }
  } else {
    auto *setup = Theme::button(busy ? QStringLiteral("Setting up…") : QStringLiteral("Set up this PC"), QStringLiteral("primary"), hostContent_);
    setup->setEnabled(!busy);
    connect(setup, &QPushButton::clicked, this, [this]() { host_->install(); });
    header->addWidget(setup);
  }
  auto *refresh = Theme::button(QStringLiteral("Refresh"), QString(), hostContent_);
  connect(refresh, &QPushButton::clicked, this, [this]() { rebuildHost(); });
  header->addWidget(refresh);
  hostLayout_->addLayout(header);

  QString stateText;
  QString stateHint;
  QString skyState;
  if (busy) { stateText = QStringLiteral("Getting ready"); stateHint = QStringLiteral("The host engine is starting or stopping."); skyState = QStringLiteral("rising"); }
  else if (streaming) { stateText = QStringLiteral("Streaming now"); stateHint = QStringLiteral("A Deck is playing from this PC."); skyState = QStringLiteral("high"); }
  else if (running) { stateText = QStringLiteral("Waiting for a Deck"); stateHint = QStringLiteral("The host engine is running on this network."); skyState = QStringLiteral("up"); }
  else if (installed) { stateText = QStringLiteral("Host stopped"); stateHint = QStringLiteral("Start hosting when a Deck is ready to connect."); skyState = QStringLiteral("down"); }
  else { stateText = QStringLiteral("Not set up"); stateHint = QStringLiteral("Set up this PC to install the bundled Sunshine host engine."); skyState = QStringLiteral("down"); }

  auto *hero = new Theme::Sky(hostContent_);
  hero->setFixedHeight(196);
  hero->setRadius(20);
  hero->setHorizon(0.68);
  hero->setSunScale(0.34);
  hero->setState(skyState);
  auto *heroLayout = new QVBoxLayout(hero);
  heroLayout->setContentsMargins(0, 0, 0, 0);
  heroLayout->setSpacing(0);
  heroLayout->addStretch();
  auto *heroText = new QWidget(hero);
  heroText->setObjectName(QStringLiteral("transparent"));
  heroText->setAttribute(Qt::WA_StyledBackground, true);
  heroText->setStyleSheet(QStringLiteral("background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 rgba(14, 18, 32, 0), stop:0.5 rgba(14, 18, 32, 225), stop:1 rgba(14, 18, 32, 240));"));
  auto *heroTextLayout = new QVBoxLayout(heroText);
  heroTextLayout->setContentsMargins(26, 14, 26, 18);
  heroTextLayout->setSpacing(3);
  auto *stateTitle = Theme::label(stateText, QStringLiteral("title"), heroText);
  stateTitle->setStyleSheet(QStringLiteral("font-size: 32px;"));
  heroTextLayout->addWidget(stateTitle);
  auto *stateSub = Theme::label(stateHint, QStringLiteral("eyebrow"), heroText);
  stateSub->setWordWrap(true);
  heroTextLayout->addWidget(stateSub);
  heroLayout->addWidget(heroText);
  hostLayout_->addWidget(hero);

  auto *facts = new QHBoxLayout();
  facts->setSpacing(12);
  const QList<HostDevice> clients = installed ? host_->pairedClients() : QList<HostDevice>{};
  const QList<HostApp> offers = installed ? host_->offers() : QList<HostApp>{};
  auto addFact = [this, &facts](const QString &caption, const QString &value, const QString &note) {
    auto *card = new QFrame(hostContent_);
    card->setObjectName(QStringLiteral("card"));
    auto *box = new QVBoxLayout(card);
    box->setContentsMargins(18, 13, 18, 13);
    box->setSpacing(3);
    box->addWidget(Theme::label(caption.toUpper(), QStringLiteral("factLabel"), card));
    box->addWidget(Theme::label(value, QStringLiteral("factValue"), card));
    if (!note.isEmpty()) box->addWidget(Theme::label(note, QStringLiteral("muted"), card));
    facts->addWidget(card, 1);
  };
  addFact(QStringLiteral("Stream"), streaming ? QStringLiteral("Streaming") : (running ? QStringLiteral("Ready") : QStringLiteral("Stopped")),
          streaming ? QStringLiteral("A Deck is playing") : (running ? QStringLiteral("Waiting for a Deck") : QStringLiteral("Start hosting to connect")));
  addFact(QStringLiteral("Devices"), QString::number(clients.size()),
          QStringLiteral("%1 trusted").arg(host_->trustedDevices().size()));
  addFact(QStringLiteral("Games"), QString::number(offers.size()), QStringLiteral("On offer"));
  addFact(QStringLiteral("Web UI"), host_->webUiAddress().isEmpty() ? QStringLiteral("—") : host_->webUiAddress(),
          QStringLiteral("Address"));
  hostLayout_->addLayout(facts);

  if (installed) {
    if (host_->updateAvailable() && bundledVersion != installedVersion) {
      auto *updateCard = new QFrame(hostContent_);
      updateCard->setObjectName(QStringLiteral("card"));
      auto *row = new QHBoxLayout(updateCard);
      row->setContentsMargins(20, 12, 20, 12);
      row->addWidget(Theme::label(QStringLiteral("Bundled host engine %1 is newer than %2.").arg(bundledVersion, installedVersion), QString(), updateCard), 1);
      auto *update = Theme::button(QStringLiteral("Update engine"), QStringLiteral("primary"), updateCard);
      connect(update, &QPushButton::clicked, this, [this]() { host_->install(); });
      row->addWidget(update);
      hostLayout_->addWidget(updateCard);
    }
    if (!host_->firewallOpen() || !host_->startAtLogin()) {
      auto *warnCard = new QFrame(hostContent_);
      warnCard->setObjectName(QStringLiteral("card"));
      auto *row = new QHBoxLayout(warnCard);
      row->setContentsMargins(20, 12, 20, 12);
      row->setSpacing(10);
      if (!host_->firewallOpen()) {
        row->addWidget(Theme::label(QStringLiteral("The firewall rules for the Deck are not in place."), QString(), warnCard), 1);
        auto *open = Theme::button(QStringLiteral("Open firewall"), QString(), warnCard);
        connect(open, &QPushButton::clicked, this, [this]() { host_->openFirewall(); });
        row->addWidget(open);
      }
      if (!host_->startAtLogin()) {
        auto *autoStart = Theme::button(QStringLiteral("Start with Windows"), QString(), warnCard);
        connect(autoStart, &QPushButton::clicked, this, [this]() { host_->setStartAtLogin(true); });
        row->addWidget(autoStart);
      }
      hostLayout_->addWidget(warnCard);
    }

    hostLayout_->addWidget(Theme::label(QStringLiteral("Pairing requests"), QStringLiteral("subhead"), hostContent_));
    QString pendingMessage;
    const QList<HostPending> pending = host_->pendingPairings(&pendingMessage);
    if (!pendingMessage.isEmpty() && !pendingMessage.contains(QStringLiteral("Start hosting"))) {
      hostLayout_->addWidget(Theme::label(pendingMessage, QStringLiteral("muted"), hostContent_));
    }
    if (pending.isEmpty()) {
      hostLayout_->addWidget(Theme::label(QStringLiteral("No Deck is asking to pair right now."), QStringLiteral("muted"), hostContent_));
    }
    for (const HostPending &request : pending) {
      auto *card = new QFrame(hostContent_);
      card->setObjectName(QStringLiteral("request"));
      auto *layout = new QVBoxLayout(card);
      layout->setContentsMargins(22, 16, 22, 16);
      layout->setSpacing(8);
      layout->addWidget(Theme::label(request.address.isEmpty() ? request.name : QStringLiteral("%1 · %2").arg(request.name, request.address),
                                     QStringLiteral("subhead"), card));
      layout->addWidget(Theme::label(QStringLiteral("Type the PIN this Deck is showing."), QStringLiteral("muted"), card));
      auto *pinRow = new QHBoxLayout();
      pinRow->setSpacing(10);
      auto *pin = new QLineEdit(card);
      pin->setPlaceholderText(QStringLiteral("PIN"));
      pin->setMaximumWidth(140);
      pin->setText(request.pin);
      auto *trustLabel = Theme::label(QStringLiteral("Trust this Deck"), QString(), card);
      auto *trust = new Theme::Switch(card);
      auto *approve = Theme::button(QStringLiteral("Approve"), QStringLiteral("primary"), card);
      auto *deny = Theme::button(QStringLiteral("Deny"), QString(), card);
      connect(approve, &QPushButton::clicked, this, [this, request, pin, trust]() {
        QString message;
        if (!host_->approvePairing(request.id, pin->text().trimmed(), request.name, trust->isChecked(), &message)) {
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
      pinRow->addWidget(pin);
      pinRow->addWidget(trustLabel);
      pinRow->addWidget(trust);
      pinRow->addStretch();
      pinRow->addWidget(deny);
      pinRow->addWidget(approve);
      layout->addLayout(pinRow);
      hostLayout_->addWidget(card);
    }

    hostLayout_->addWidget(Theme::label(QStringLiteral("Paired Decks"), QStringLiteral("subhead"), hostContent_));
    if (clients.isEmpty()) {
      hostLayout_->addWidget(Theme::label(QStringLiteral("No Deck is paired yet."), QStringLiteral("muted"), hostContent_));
    }
    for (const HostDevice &client : clients) {
      auto *row = new QWidget(hostContent_);
      row->setObjectName(QStringLiteral("transparent"));
      auto *line = new QHBoxLayout(row);
      line->setContentsMargins(0, 8, 0, 8);
      line->addWidget(Theme::label(client.name, QStringLiteral("rowTitle"), row), 1);
      auto *unpair = Theme::button(QStringLiteral("Unpair"), QStringLiteral("small"), row);
      unpair->setEnabled(!client.uuid.isEmpty());
      connect(unpair, &QPushButton::clicked, this, [this, client]() {
        QString message;
        if (!host_->unpairClient(client.uuid, &message)) notify(message, true);
        else notify(QStringLiteral("%1 unpaired.").arg(client.name));
        rebuildHost();
      });
      line->addWidget(unpair);
      hostLayout_->addWidget(row);
      hostLayout_->addWidget(Theme::divider(hostContent_));
    }

    auto *gamesHeader = new QHBoxLayout();
    gamesHeader->addWidget(Theme::label(QStringLiteral("Games on offer"), QStringLiteral("subhead"), hostContent_));
    gamesHeader->addStretch();
    auto *findGames = Theme::button(host_->scanBusy() ? QStringLiteral("Looking for games…") : QStringLiteral("Find games on this PC"),
                                    QStringLiteral("primary"), hostContent_);
    findGames->setEnabled(!host_->scanBusy());
    connect(findGames, &QPushButton::clicked, this, [this]() { findGamesOnThisPc(); });
    auto *addProgram = Theme::button(QStringLiteral("Add program…"), QString(), hostContent_);
    addProgram->setEnabled(running);
    connect(addProgram, &QPushButton::clicked, this, [this]() {
      const QString file = QFileDialog::getOpenFileName(this, QStringLiteral("Add a program"), QString(), QStringLiteral("Programs (*.exe)"));
      if (file.isEmpty()) return;
      QString message;
      if (!host_->addProgram(file, &message)) notify(message, true);
      else notify(QStringLiteral("%1 added.").arg(QFileInfo(file).completeBaseName()));
      rebuildHost();
    });
    gamesHeader->addWidget(findGames);
    gamesHeader->addWidget(addProgram);
    hostLayout_->addLayout(gamesHeader);
    if (offers.isEmpty()) {
      auto *none = Theme::label(QStringLiteral("No games on offer yet. Add a program here or add games in the Web UI."), QStringLiteral("muted"), hostContent_);
      none->setWordWrap(true);
      hostLayout_->addWidget(none);
    } else {
      auto *grid = new QWidget(hostContent_);
      grid->setObjectName(QStringLiteral("transparent"));
      auto *flow = new FlowLayout(grid, 0, 12, 12);
      for (const HostApp &app : offers) {
        auto *box = new QWidget(grid);
        box->setObjectName(QStringLiteral("transparent"));
        auto *boxLayout = new QVBoxLayout(box);
        boxLayout->setContentsMargins(0, 0, 0, 0);
        boxLayout->setSpacing(4);
        auto *tile = new Theme::CoverTile(app.name, app.art, QString(), false, 126, box);
        tile->setFocusPolicy(Qt::NoFocus);
        boxLayout->addWidget(tile);
        if (!app.id.isEmpty()) {
          auto *remove = Theme::button(QStringLiteral("Remove"), QStringLiteral("small"), box);
          connect(remove, &QPushButton::clicked, this, [this, app]() {
            QString message;
            if (!host_->removeGame(app.id, &message)) notify(message, true);
            else notify(QStringLiteral("%1 removed from the list.").arg(app.name));
            rebuildHost();
          });
          boxLayout->addWidget(remove);
        }
        flow->addWidget(box);
      }
      hostLayout_->addWidget(grid);
    }

    HostOptions hostOptions = host_->options();
    auto *optionsCard = new QFrame(hostContent_);
    optionsCard->setObjectName(QStringLiteral("card"));
    auto *optionsLayout = new QVBoxLayout(optionsCard);
    optionsLayout->setContentsMargins(22, 16, 22, 16);
    optionsLayout->setSpacing(0);
    optionsLayout->addWidget(Theme::label(QStringLiteral("Host settings"), QStringLiteral("subhead"), optionsCard));
    auto *matchScreen = new Theme::Switch(optionsCard);
    matchScreen->setChecked(hostOptions.matchScreen);
    auto *gamepad = new QComboBox(optionsCard);
    gamepad->addItems(hostOptions.gamepads);
    gamepad->setCurrentText(hostOptions.gamepad);
    auto applyOptions = [this, matchScreen, gamepad]() {
      QString message;
      if (!host_->setOptions(matchScreen->isChecked(), gamepad->currentText(), &message)) {
        notify(message.isEmpty() ? QStringLiteral("The host settings could not be saved.") : message, true);
      }
    };
    connect(matchScreen, &Theme::Switch::toggled, this, [applyOptions](bool) { applyOptions(); });
    connect(gamepad, QOverload<int>::of(&QComboBox::activated), this, [applyOptions](int) { applyOptions(); });
    optionsLayout->addWidget(Theme::row(QStringLiteral("Match the Deck's screen while streaming"),
      QStringLiteral("The PC's screen takes the stream's resolution, frame rate and HDR while streaming and goes back afterwards."),
      matchScreen, optionsCard));
    optionsLayout->addWidget(Theme::row(QStringLiteral("Controller type"),
      QStringLiteral("Which controller games on this PC see."), gamepad, optionsCard));
    const QString driver = host_->controllerDriver();
    auto *vigem = Theme::button(QStringLiteral("Open ViGEmBus"), QStringLiteral("small"), optionsCard);
    connect(vigem, &QPushButton::clicked, this, []() {
      QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/nefarius/ViGEmBus/releases/latest")));
    });
    optionsLayout->addWidget(Theme::row(QStringLiteral("Controllers"),
      driver == QLatin1String("virtualhid")
        ? QStringLiteral("Virtual HID Driver found — every controller type is available.")
        : (driver == QLatin1String("vigembus")
           ? QStringLiteral("ViGEmBus found — Xbox 360 and DualShock 4 controllers are available.")
           : QStringLiteral("No controller driver found. Install ViGEmBus for Xbox 360 and DualShock 4 controllers.")),
      vigem, optionsCard));
    auto *autoStart = new Theme::Switch(optionsCard);
    autoStart->setChecked(host_->startAtLogin());
    connect(autoStart, &Theme::Switch::toggled, this, [this](bool on) { host_->setStartAtLogin(on); });
    optionsLayout->addWidget(Theme::row(QStringLiteral("Start hosting with Windows"),
      QStringLiteral("Brings the host up at login, so a Deck finds the PC without opening a window."), autoStart, optionsCard));
    hostLayout_->addWidget(optionsCard);
  }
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
  sheet->setSheetTitle(QStringLiteral("Games on this PC"));
  auto *intro = Theme::label(QStringLiteral("Pick the games to offer to your Deck."), QStringLiteral("muted"), sheet);
  intro->setWordWrap(true);
  sheet->content()->addWidget(intro);
  if (!errors.isEmpty()) {
    auto *warning = Theme::label(errors.join(QStringLiteral("  ")), QString(), sheet);
    warning->setWordWrap(true);
    warning->setStyleSheet(QStringLiteral("color: #ffbe7a;"));
    sheet->content()->addWidget(warning);
  }
  auto *list = new QListWidget(sheet);
  for (const HostGame &game : games) {
    auto *item = new QListWidgetItem(QStringLiteral("%1  ·  %2").arg(game.name, game.source), list);
    item->setData(Qt::UserRole, game.id);
    item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
    if (game.added) {
      item->setCheckState(Qt::Unchecked);
      item->setFlags(item->flags() & ~Qt::ItemIsEnabled);
      item->setText(game.name + QStringLiteral("  ·  ") + game.source + QStringLiteral("  ·  On offer"));
    } else {
      item->setCheckState(game.maybe ? Qt::Unchecked : Qt::Checked);
    }
  }
  sheet->content()->addWidget(list, 1);
  auto *count = Theme::label(QStringLiteral("%1 found").arg(games.size()), QStringLiteral("muted"), sheet);
  auto *close = Theme::button(QStringLiteral("Close"), QString(), sheet);
  connect(close, &QPushButton::clicked, sheet, &QDialog::reject);
  auto *offer = Theme::button(QStringLiteral("Offer selected"), QStringLiteral("primary"), sheet);
  connect(offer, &QPushButton::clicked, this, [this, sheet, list]() {
    int added = 0;
    QStringList failed;
    for (int i = 0; i < list->count(); ++i) {
      const QListWidgetItem *item = list->item(i);
      if (!(item->flags() & Qt::ItemIsEnabled) || item->checkState() != Qt::Checked) continue;
      const QString id = item->data(Qt::UserRole).toString();
      for (const HostGame &game : host_->scannedGames()) {
        if (game.id != id) continue;
        QString message;
        if (host_->offerGame(game, &message)) added += 1;
        else failed << QStringLiteral("%1: %2").arg(game.name, message);
        break;
      }
    }
    QString summary = added > 0 ? QStringLiteral("Added %1 game%2 to the list on offer.").arg(added).arg(added == 1 ? QString() : QStringLiteral("s"))
                                : QStringLiteral("No games were added.");
    if (!failed.isEmpty()) summary += QLatin1Char('\n') + failed.join(QLatin1Char('\n'));
    notify(summary, added == 0);
    sheet->accept();
  });
  sheet->actions()->insertWidget(0, count);
  sheet->actions()->addWidget(close);
  sheet->actions()->addWidget(offer);
  sheet->open();
  rebuildHost();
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
  config_->recordStreamed(host->id, name);
  focusGame_ = name;
  lastDocked_ = isDocked();
  if (openHostId_ == host->id && openApp_ == name) {
    openApp_.clear();
    openHostId_.clear();
  }
  engine_->startStream(options);
  sessionTimer_->start();
  overlay_->setSession(name, mode);
  overlay_->setElapsed(0);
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
  engine_->switchStreamPreset(options);
  overlay_->setSession(app, mode);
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
    overlay_->setSession(engine_->currentApp(), engine_->currentPresetMode());
    const qint64 elapsed = qMax<qint64>(0, (QDateTime::currentMSecsSinceEpoch() - engine_->startedAt()) / 1000);
    overlay_->setElapsed(elapsed);
  }
  overlay_->show();
  overlay_->raise();
  overlay_->activateWindow();
  showingOverlay_ = true;
}

void MainWindow::toggleStats() {
  if (!statsCard_) return;
  if (statsCard_->isVisible()) {
    statsCard_->hide();
    return;
  }
  const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
  statsCard_->move(area.left() + 24, area.top() + 24);
  statsCard_->setStats(engine_->stats());
  statsCard_->show();
  statsCard_->raise();
}

void MainWindow::updateOverlayGeometry() {
  if (!overlay_) return;
  const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
  overlay_->move(area.center().x() - overlay_->width() / 2, area.top() + 70);
}

void MainWindow::tickSession() {
  if (!engine_->streaming()) {
    sessionTimer_->stop();
    return;
  }
  const qint64 elapsed = qMax<qint64>(0, (QDateTime::currentMSecsSinceEpoch() - engine_->startedAt()) / 1000);
  overlay_->setElapsed(elapsed);
  if (QLabel *label = detailPage_ ? detailPage_->findChild<QLabel *>(QStringLiteral("streamStatus")) : nullptr) {
    label->setText(QStringLiteral("Streaming — %1:%2").arg(elapsed / 60).arg(elapsed % 60, 2, 10, QLatin1Char('0')));
  }
}

// ---- keys and the controller ---------------------------------------------------------------------

bool MainWindow::moveFocus(int key) {
  QWidget *page = stack_ ? stack_->currentWidget() : nullptr;
  if (!page) return false;
  const QList<QWidget *> candidates = focusableIn(page);
  if (candidates.isEmpty()) return false;
  QWidget *current = QApplication::focusWidget();
  if (!current || !current->isVisible() || !page->isAncestorOf(current)) {
    candidates.first()->setFocus(Qt::OtherFocusReason);
    if (auto *tile = dynamic_cast<Theme::CoverTile *>(candidates.first())) {
      if (libraryScroll_) libraryScroll_->ensureWidgetVisible(tile, 0, 120);
    }
    return true;
  }
  const QPoint origin = current->mapToGlobal(current->rect().center());
  QWidget *best = nullptr;
  double bestScore = 1e18;
  for (QWidget *widget : candidates) {
    if (widget == current) continue;
    const QPoint point = widget->mapToGlobal(widget->rect().center());
    const int dx = point.x() - origin.x();
    const int dy = point.y() - origin.y();
    if (key == Qt::Key_Left && dx >= 0) continue;
    if (key == Qt::Key_Right && dx <= 0) continue;
    if (key == Qt::Key_Up && dy >= 0) continue;
    if (key == Qt::Key_Down && dy <= 0) continue;
    double score;
    if (key == Qt::Key_Left || key == Qt::Key_Right) score = qAbs(dx) + qAbs(dy) * 4.0;
    else score = qAbs(dy) + qAbs(dx) * 4.0;
    if (score < bestScore) { bestScore = score; best = widget; }
  }
  if (best) {
    best->setFocus(Qt::OtherFocusReason);
    if (auto *tile = dynamic_cast<Theme::CoverTile *>(best)) {
      if (libraryScroll_) libraryScroll_->ensureWidgetVisible(tile, 0, 120);
    }
    return true;
  }
  return false;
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
  if (at < 0) at = 0;
  const QString currentLetter = letterOf(ordered.at(at)->name());
  int target = 0;  if (direction > 0) {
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
  if (libraryScroll_) libraryScroll_->ensureWidgetVisible(ordered.at(target), 0, 120);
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

void MainWindow::controllerPress(const QString &press) {
  if (!padMode_) {
    padMode_ = true;
    refreshPadBar();
  }
  if (press == QLatin1String("start")) {
    if (engine_->streaming()) toggleOverlay();
    return;
  }
  if (press == QLatin1String("select")) {
    if (engine_->streaming()) toggleStats();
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
    QWidget *focus = QApplication::focusWidget();
    if (auto *button = qobject_cast<QAbstractButton *>(focus)) {
      if (button->isEnabled()) button->click();
    } else if (focus) {
      QKeyEvent pressEvent(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
      QCoreApplication::sendEvent(focus, &pressEvent);
    }
    return;
  }
  if (press == QLatin1String("b")) {
    if (overlay_ && overlay_->isVisible()) { overlay_->hide(); showingOverlay_ = false; return; }
    if (statsCard_ && statsCard_->isVisible()) { statsCard_->hide(); return; }
    if (stack_->currentIndex() == detailIndex_) { showLibrary(); return; }
    if (stack_->currentIndex() == libraryIndex_) {
      if (libraryScroll_ && libraryScroll_->verticalScrollBar()) {
        libraryScroll_->verticalScrollBar()->setValue(0);
      }
      focusFirst(libraryContent_);
    }
    return;
  }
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
    focusFirst(stack_->currentWidget());
    return;
  }
  if (press == QLatin1String("l2") || press == QLatin1String("r2")) {
    if (stack_->currentIndex() == libraryIndex_) jumpFirstLetter(press == QLatin1String("r2") ? 1 : -1);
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

void MainWindow::keyPressEvent(QKeyEvent *event) {
  QWidget *focus = QApplication::focusWidget();
  const bool typing = isTyping(focus);
  if (event->key() == Qt::Key_Escape) {
    if (overlay_ && overlay_->isVisible()) { overlay_->hide(); showingOverlay_ = false; return; }
    if (statsCard_ && statsCard_->isVisible()) { statsCard_->hide(); return; }
    if (stack_->currentIndex() == detailIndex_) { showLibrary(); return; }
    if (typing && search_ && search_->hasFocus()) { search_->clear(); return; }
    QMainWindow::keyPressEvent(event);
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

void MainWindow::checkForUpdates(bool quiet) {
  if (updateBusy_) return;
  updateBusy_ = true;
  if (updateStatus_) updateStatus_->setText(QStringLiteral("Looking for a new version…"));
  QNetworkRequest request{QUrl(QStringLiteral("https://api.github.com/repos/PossiblyPengu/Solstice/releases/latest"))};
  request.setRawHeader("User-Agent", "solstice-native");
  request.setRawHeader("Accept", "application/vnd.github+json");
  QNetworkReply *reply = network_->get(request);
  connect(reply, &QNetworkReply::finished, this, [this, reply, quiet]() {
    reply->deleteLater();
    updateBusy_ = false;
    if (reply->error() != QNetworkReply::NoError) {
      if (updateStatus_) updateStatus_->setText(QStringLiteral("Could not look for a new version."));
      if (!quiet) notify(QStringLiteral("Could not look for a new version. Check the connection and try again."), true);
      return;
    }
    const QJsonObject release = QJsonDocument::fromJson(reply->readAll()).object();
    QString version = release.value(QStringLiteral("tag_name")).toString();
    if (version.startsWith(QLatin1Char('v'))) version.remove(0, 1);
    latestAsset_.clear();
    if (versionNewer(version, QString::fromLatin1(SOLSTICE_VERSION))) {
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
      if (updateStatus_) updateStatus_->setText(QStringLiteral("Version %1 is ready to download.").arg(version));
      if (updateDownload_) updateDownload_->setEnabled(!latestAsset_.isEmpty());
    } else {
      if (updateStatus_) updateStatus_->setText(QStringLiteral("This is the newest version."));
      if (updateDownload_) updateDownload_->setEnabled(false);
      if (!quiet) notify(QStringLiteral("Solstice %1 is the newest version.").arg(QString::fromLatin1(SOLSTICE_VERSION)));
    }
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
  if (updateStatus_) updateStatus_->setText(QStringLiteral("Downloading version %1…").arg(latestVersion_));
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
      if (updateStatus_) updateStatus_->setText(QStringLiteral("The update could not be downloaded."));
      return;
    }
#ifdef Q_OS_WIN
    QFile file(target);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
      if (updateStatus_) updateStatus_->setText(QStringLiteral("The update could not be saved."));
      return;
    }
    file.write(reply->readAll());
    file.close();
    if (updateStatus_) updateStatus_->setText(QStringLiteral("Installing the update…"));
    QProcess::startDetached(target, {QStringLiteral("/S")});
    QApplication::quit();
#else
    const QString temporary = appImage + QStringLiteral(".update");
    QFile file(temporary);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
      if (updateStatus_) updateStatus_->setText(QStringLiteral("The update could not be saved."));
      return;
    }
    file.write(reply->readAll());
    file.close();
    QFile::setPermissions(temporary, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    QFile::remove(appImage + QStringLiteral(".old"));
    QFile::rename(appImage, appImage + QStringLiteral(".old"));
    if (!QFile::rename(temporary, appImage)) {
      QFile::rename(appImage + QStringLiteral(".old"), appImage);
      if (updateStatus_) updateStatus_->setText(QStringLiteral("The update could not be installed."));
      return;
    }
    if (updateStatus_) updateStatus_->setText(QStringLiteral("Restarting…"));
    QProcess::startDetached(appImage, QStringList());
    QApplication::quit();
#endif
  });
}
