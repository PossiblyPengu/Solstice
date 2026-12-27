#include "mainwindow.h"

#include "hotkeys.h"
#include "overlay.h"
#include "steam.h"
#include "version.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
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
#include <QMessageBox>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStyle>
#include <QSystemTrayIcon>
#include <QMenu>
#include <QTabWidget>
#include <QTextEdit>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>

namespace {

const char *kStyle = R"(
QWidget { background: #0b1020; color: #eef2ff; font-family: "Outfit", "Noto Sans", sans-serif; font-size: 14px; }
QMainWindow, QWidget#root { background: #0b1020; }
QDialog { background: #0f172b; }
QLabel { background: transparent; }
QLabel#muted { color: #98a4c3; }
QLabel#title { font-size: 28px; font-weight: 700; }
QLabel#section { font-size: 18px; font-weight: 700; margin-top: 10px; }
QPushButton { background: #18233e; color: #eef2ff; border: 1px solid #2b3a61; border-radius: 10px; padding: 8px 14px; font-weight: 600; }
QPushButton:hover, QPushButton:focus { background: #213154; border-color: #ffb938; }
QPushButton:pressed { background: #2b3f6d; }
QPushButton:disabled { color: #66718e; background: #121a2d; }
QPushButton#primary { background: #ffb938; color: #22170a; border-color: #ffb938; }
QPushButton#primary:hover, QPushButton#primary:focus { background: #ffd166; }
QPushButton#danger { background: #3a1f2a; border-color: #7b354a; }
QPushButton#danger:hover, QPushButton#danger:focus { background: #512a39; border-color: #ff7d91; }
QPushButton#tab { background: transparent; border: none; border-bottom: 3px solid transparent; border-radius: 0; color: #98a4c3; padding: 10px 16px; }
QPushButton#tab[on="true"] { color: #eef2ff; border-bottom-color: #ffb938; }
QLineEdit, QComboBox, QSpinBox, QTextEdit, QListWidget { background: #111a2f; color: #eef2ff; border: 1px solid #2b3a61; border-radius: 8px; padding: 7px 10px; }
QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QTextEdit:focus { border-color: #ffb938; }
QComboBox QAbstractItemView { background: #111a2f; color: #eef2ff; selection-background-color: #2a3960; }
QFrame#card { background: #141d34; border: 1px solid #233152; border-radius: 14px; }
QFrame#gameCard { background: #141d34; border: 1px solid #233152; border-radius: 14px; }
QFrame#gameCard:hover, QFrame#gameCard:focus { border-color: #ffb938; background: #1a2744; }
QScrollArea { border: none; background: transparent; }
QScrollArea > QWidget > QWidget { background: transparent; }
QTabWidget::pane { border: 1px solid #233152; border-radius: 12px; background: #101729; }
QTabBar::tab { background: #101729; color: #98a4c3; padding: 10px 18px; border-top-left-radius: 8px; border-top-right-radius: 8px; }
QTabBar::tab:selected { color: #eef2ff; background: #1b2846; }
QGroupBox { border: 1px solid #233152; border-radius: 12px; margin-top: 12px; padding: 12px; font-weight: 600; }
QGroupBox::title { subcontrol-origin: margin; left: 12px; padding: 0 5px; color: #b7c3e0; }
QCheckBox { spacing: 8px; }
)";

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

class GameCard : public QFrame {
public:
  GameCard(const QString &name, const QString &badge, const QPixmap &cover, QWidget *parent)
    : QFrame(parent), name_(name) {
    setObjectName(QStringLiteral("gameCard"));
    setFixedSize(184, 286);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(6);
    auto *image = new QLabel(this);
    image->setFixedSize(164, 214);
    image->setPixmap(cover);
    image->setAlignment(Qt::AlignCenter);
    image->setStyleSheet(QStringLiteral("border-radius: 9px; background: #0b1020;"));
    auto *nameLabel = new QLabel(this);
    nameLabel->setWordWrap(true);
    nameLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    nameLabel->setMaximumHeight(38);
    nameLabel->setText(name);
    nameLabel->setStyleSheet(QStringLiteral("font-weight: 600;"));
    layout->addWidget(image);
    layout->addWidget(nameLabel);
    if (!badge.isEmpty()) {
      auto *badgeLabel = new QLabel(badge, this);
      badgeLabel->setStyleSheet(QStringLiteral("color: #ffb938; font-size: 12px; font-weight: 600;"));
      layout->addWidget(badgeLabel);
    }
    layout->addStretch();
  }
  std::function<void()> onClick;
protected:
  void mouseReleaseEvent(QMouseEvent *event) override {
    if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()) && onClick) onClick();
    QFrame::mouseReleaseEvent(event);
  }
  void keyPressEvent(QKeyEvent *event) override {
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter || event->key() == Qt::Key_Space) && onClick) {
      onClick();
      return;
    }
    QFrame::keyPressEvent(event);
  }
private:
  QString name_;
};

QString formatTime(qint64 ms) {
  if (ms <= 0) return QStringLiteral("Never streamed");
  return QDateTime::fromMSecsSinceEpoch(ms).toString(QStringLiteral("MMM d, yyyy HH:mm"));
}

QString presetLabel(const QString &mode) {
  if (mode == QLatin1String("handheld")) return QStringLiteral("Handheld");
  if (mode == QLatin1String("docked")) return QStringLiteral("Docked");
  if (mode == QLatin1String("custom")) return QStringLiteral("Custom");
  return QStringLiteral("Automatic");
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
} // namespace

MainWindow::MainWindow(Config *config, Engine *engine, HostManager *host, GlobalHotkeys *hotkeys, QWidget *parent)
  : QMainWindow(parent), config_(config), engine_(engine), host_(host), hotkeys_(hotkeys) {
  qApp->setStyleSheet(QString::fromLatin1(kStyle));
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
  setCentralWidget(root);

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
    refreshDiagnostics();
    refreshSettings();
  });
  connect(engine_, &Engine::appsListed, this, [this](const QString &address, bool ok, const QStringList &apps, const QString &message) {
    Host *host = nullptr;
    for (Host &candidate : config_->hosts) if (candidate.address == address) host = &candidate;
    if (!host) return;
    if (ok) {
      config_->games[host->id] = apps;
      config_->save();
      statusLabel_->setText(QStringLiteral("Found %1 games on %2.").arg(apps.size()).arg(host->name));
      engine_->listArt(host->address, host->id);
    } else {
      errors_.append(QStringLiteral("Engine: %1").arg(message));
      statusLabel_->setText(message);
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
    }
  });
  connect(engine_, &Engine::pairingStarted, this, [this](const QString &address, const QString &pin) {
    if (pairDialog_) pairDialog_->deleteLater();
    pairDialog_ = new QDialog(this);
    pairDialog_->setWindowTitle(QStringLiteral("Pair PC"));
    auto *layout = new QVBoxLayout(pairDialog_);
    auto *title = new QLabel(QStringLiteral("Enter this PIN on %1").arg(address), pairDialog_);
    title->setAlignment(Qt::AlignCenter);
    auto *pinLabel = new QLabel(pin, pairDialog_);
    pinLabel->setAlignment(Qt::AlignCenter);
    pinLabel->setStyleSheet(QStringLiteral("font-size: 42px; font-weight: 700; color: #ffb938; letter-spacing: 6px;"));
    auto *hint = new QLabel(QStringLiteral("Approve the request in Sunshine's Web UI on the PC."), pairDialog_);
    hint->setObjectName(QStringLiteral("muted"));
    hint->setAlignment(Qt::AlignCenter);
    auto *cancel = new QPushButton(QStringLiteral("Cancel"), pairDialog_);
    connect(cancel, &QPushButton::clicked, this, [this]() { engine_->cancelPairing(); });
    layout->addWidget(title);
    layout->addWidget(pinLabel);
    layout->addWidget(hint);
    layout->addWidget(cancel);
    pairDialog_->show();
  });
  connect(engine_, &Engine::pairingFinished, this, [this](bool ok, const QString &message) {
    if (pairDialog_) {
      pairDialog_->accept();
      pairDialog_->deleteLater();
      pairDialog_ = nullptr;
    }
    if (!ok) errors_.append(QStringLiteral("Pairing: %1").arg(message));
    QMessageBox::information(this, QStringLiteral("Pair PC"), message);
    if (ok) {
      const Host *host = config_->selectedHost();
      if (host) {
        statusLabel_->setText(QStringLiteral("Paired. Looking for games…"));
        engine_->listApps(host->address);
      }
    }
    refreshDiagnostics();
  });
  connect(engine_, &Engine::sessionChanged, this, [this]() {
    if (engine_->streaming()) {
      const QString mode = engine_->currentPresetMode();
      overlay_->setSession(engine_->currentApp(), mode);
      if (engine_->onScreen() && isVisible() && !closing_) {
        hide();
      }
      if (stack_->currentIndex() == detailIndex_) rebuildDetail();
    } else if (!isVisible() && !closing_) {
      showNormal();
      raise();
      activateWindow();
    }
  });
  connect(engine_, &Engine::statsChanged, this, [this](const StatsInfo &stats) { statsCard_->setStats(stats); });
  connect(engine_, &Engine::streamEnded, this, [this](bool failed, const QString &message) {
    sessionTimer_->stop();
    overlay_->hide();
    statsCard_->hide();
    showingOverlay_ = false;
    statusLabel_->clear();
    if (failed && !message.isEmpty()) {
      errors_.append(QStringLiteral("Stream: %1").arg(message));
      if (!isVisible()) showNormal();
      QMessageBox::warning(this, QStringLiteral("Stream ended"), message);
    }
    if (isHidden() && !closing_) {
      showNormal();
    }
    raise();
    activateWindow();
    rebuildAll();
  });
  connect(engine_, &Engine::reconnecting, this, [this](int attempt) {
    overlay_->setReconnect(attempt);
    if (!overlay_->isVisible()) toggleOverlay();
  });
  connect(engine_, &Engine::wakeFinished, this, [this](bool ok, const QString &message) {
    statusLabel_->setText(message);
    QMessageBox::information(this, QStringLiteral("Wake PC"), message);
  });
  connect(engine_, &Engine::discovered, this, [this](const QString &address, const QString &name, const QString &uid) {
    bool known = false;
    for (const FoundHost &host : discovered_) if (host.address == address || host.uid == uid) known = true;
    if (!known) discovered_.push_back({address, name, uid});
  });
  connect(engine_, &Engine::discoveryFinished, this, [this]() {
    if (discoverDialog_) {
      discoverDialog_->deleteLater();
      discoverDialog_ = nullptr;
    }
    if (discovered_.isEmpty()) {
      QMessageBox::information(this, QStringLiteral("Find PCs"), QStringLiteral("No streaming PCs answered on this network."));
      return;
    }
    discoverDialog_ = new QDialog(this);
    discoverDialog_->setWindowTitle(QStringLiteral("Find PCs"));
    auto *layout = new QVBoxLayout(discoverDialog_);
    discoverList_ = new QListWidget(discoverDialog_);
    for (const FoundHost &host : discovered_) {
      const bool saved = std::any_of(config_->hosts.begin(), config_->hosts.end(), [&](const Host &entry) {
        return entry.address == host.address || (!host.uid.isEmpty() && entry.uid == host.uid);
      });
      auto *item = new QListWidgetItem(QStringLiteral("%1  ·  %2%3").arg(host.name, host.address, saved ? QStringLiteral("  (added)") : QString()));
      item->setData(Qt::UserRole, host.address);
      item->setData(Qt::UserRole + 1, host.name);
      item->setData(Qt::UserRole + 2, host.uid);
      discoverList_->addItem(item);
    }
    auto *actions = new QHBoxLayout();
    auto *add = new QPushButton(QStringLiteral("Add selected"), discoverDialog_);
    add->setObjectName(QStringLiteral("primary"));
    auto *close = new QPushButton(QStringLiteral("Close"), discoverDialog_);
    actions->addStretch();
    actions->addWidget(add);
    actions->addWidget(close);
    layout->addWidget(discoverList_);
    layout->addLayout(actions);
    connect(add, &QPushButton::clicked, this, [this]() {
      if (!discoverList_ || !discoverList_->currentItem()) return;
      auto *item = discoverList_->currentItem();
      QString error;
      if (!config_->upsertHost(QString(), item->data(Qt::UserRole + 1).toString(), item->data(Qt::UserRole).toString(),
                               QString(), item->data(Qt::UserRole + 2).toString(), &error)) {
        QMessageBox::warning(this, QStringLiteral("Add PC"), error);
        return;
      }
      rebuildAll();
      discoverDialog_->accept();
    });
    connect(close, &QPushButton::clicked, discoverDialog_, &QDialog::accept);
    discoverDialog_->show();
  });
  connect(engine_, &Engine::downloadFinished, this, [this](bool ok, const QString &message) {
    errors_.append(QStringLiteral("Engine: %1").arg(message));
    QMessageBox::information(this, QStringLiteral("Streaming engine"), message);
    rebuildAll();
  });

  connect(host_, &HostManager::gamesScanned, this, [this]() { showScannedGames(); });
  connect(host_, &HostManager::changed, this, [this]() {
    if (stack_->currentIndex() == hostIndex_) {
      QWidget *focus = QApplication::focusWidget();
      if (!focus || (!qobject_cast<QLineEdit *>(focus) && !qobject_cast<QComboBox *>(focus)
                     && !qobject_cast<QSpinBox *>(focus) && !qobject_cast<QCheckBox *>(focus))) {
        rebuildHost();
      }
    }
  });
  connect(host_, &HostManager::operationFinished, this, [this](bool ok, const QString &message) {
    if (!ok && !message.isEmpty()) {
      errors_.append(QStringLiteral("Host: %1").arg(message));
      QMessageBox::warning(this, QStringLiteral("Solstice Host"), message);
    }
    refreshDiagnostics();
    if (stack_->currentIndex() == hostIndex_) rebuildHost();
  });
  connect(host_, &HostManager::installFinished, this, [this](bool ok, const QString &message) {
    if (!ok) errors_.append(QStringLiteral("Host setup: %1").arg(message));
    QMessageBox::information(this, QStringLiteral("Solstice Host"), message);
    refreshDiagnostics();
    if (stack_->currentIndex() == hostIndex_) rebuildHost();
  });
  hostTimer_ = new QTimer(this);
  hostTimer_->setInterval(4000);
  connect(hostTimer_, &QTimer::timeout, this, [this]() {
    if (!host_->supported() || stack_->currentIndex() != hostIndex_) return;
    QWidget *focus = QApplication::focusWidget();
    if (focus && (qobject_cast<QLineEdit *>(focus) || qobject_cast<QComboBox *>(focus)
                  || qobject_cast<QSpinBox *>(focus) || qobject_cast<QCheckBox *>(focus))) return;
    rebuildHost();
  });
  hostTimer_->start();
  if (host_->supported()) setupTray();

  network_ = new QNetworkAccessManager(this);
  rebuildAll();
  if (host_->supported() && config_->role != QLatin1String("client")) showHost();
  else showLibrary();
  QTimer::singleShot(1500, this, [this]() { checkForUpdates(true); });
}

MainWindow::~MainWindow() {
  delete overlay_;
  delete statsCard_;
}

QWidget *MainWindow::buildTopBar() {
  auto *bar = new QWidget(this);
  bar->setFixedHeight(70);
  auto *layout = new QHBoxLayout(bar);
  layout->setContentsMargins(22, 0, 22, 0);
  layout->setSpacing(8);
  auto *icon = new QLabel(bar);
  icon->setPixmap(QPixmap(QStringLiteral(":/solstice/resources/solstice.png")).scaled(38, 38, Qt::KeepAspectRatio, Qt::SmoothTransformation));
  auto *brand = new QLabel(QStringLiteral("Solstice"), bar);
  brand->setStyleSheet(QStringLiteral("font-size: 22px; font-weight: 700;"));
  layout->addWidget(icon);
  layout->addWidget(brand);
  layout->addSpacing(18);
  tabGames_ = new QPushButton(QStringLiteral("Games"), bar);
  tabPcs_ = new QPushButton(QStringLiteral("PCs"), bar);
  tabSettings_ = new QPushButton(QStringLiteral("Settings"), bar);
  for (QPushButton *tab : {tabGames_, tabPcs_, tabSettings_}) {
    tab->setObjectName(QStringLiteral("tab"));
    tab->setCursor(Qt::PointingHandCursor);
    layout->addWidget(tab);
  }
  if (host_->supported()) {
    tabHost_ = new QPushButton(QStringLiteral("This PC"), bar);
    tabHost_->setObjectName(QStringLiteral("tab"));
    tabHost_->setCursor(Qt::PointingHandCursor);
    layout->addWidget(tabHost_);
    connect(tabHost_, &QPushButton::clicked, this, &MainWindow::showHost);
  }
  connect(tabGames_, &QPushButton::clicked, this, &MainWindow::showLibrary);
  connect(tabPcs_, &QPushButton::clicked, this, &MainWindow::showPcs);
  connect(tabSettings_, &QPushButton::clicked, this, &MainWindow::showSettings);
  layout->addStretch();
  statusLabel_ = new QLabel(bar);
  statusLabel_->setObjectName(QStringLiteral("muted"));
  layout->addWidget(statusLabel_);
  hostDot_ = new QLabel(QStringLiteral("●"), bar);
  hostDot_->setStyleSheet(QStringLiteral("color: #66718e; font-size: 16px;"));
  layout->addWidget(hostDot_);
  hostCombo_ = new QComboBox(bar);
  hostCombo_->setMinimumWidth(180);
  layout->addWidget(hostCombo_);
  connect(hostCombo_, QOverload<int>::of(&QComboBox::activated), this, [this](int index) {
    if (index < 0) return;
    config_->hostId = hostCombo_->itemData(index).toString();
    config_->save();
    rebuildAll();
  });
  auto *refresh = new QPushButton(QStringLiteral("Refresh"), bar);
  layout->addWidget(refresh);
  connect(refresh, &QPushButton::clicked, this, [this]() {
    Host *host = config_->selectedHost();
    if (!host) {
      addHostDialog();
      return;
    }
    statusLabel_->setText(QStringLiteral("Looking for games…"));
    engine_->listApps(host->address);
  });
  return bar;
}

QWidget *MainWindow::buildLibraryPage() {
  auto *page = new QWidget(this);
  auto *layout = new QVBoxLayout(page);
  layout->setContentsMargins(26, 8, 26, 18);
  layout->setSpacing(8);
  auto *searchRow = new QHBoxLayout();
  search_ = new QLineEdit(page);
  search_->setPlaceholderText(QStringLiteral("Search games"));
  search_->setClearButtonEnabled(true);
  connect(search_, &QLineEdit::textChanged, this, [this]() { rebuildLibrary(); });
  searchRow->addWidget(search_, 1);
  layout->addLayout(searchRow);
  libraryScroll_ = new QScrollArea(page);
  libraryScroll_->setWidgetResizable(true);
  libraryContent_ = new QWidget(libraryScroll_);
  libraryLayout_ = new QVBoxLayout(libraryContent_);
  libraryLayout_->setContentsMargins(0, 6, 0, 6);
  libraryLayout_->setSpacing(8);
  libraryLayout_->setAlignment(Qt::AlignTop);
  libraryScroll_->setWidget(libraryContent_);
  layout->addWidget(libraryScroll_, 1);
  return page;
}

QWidget *MainWindow::buildDetailPage() {
  auto *scroll = new QScrollArea(this);
  scroll->setWidgetResizable(true);
  detailPage_ = new QWidget(scroll);
  detailLayout_ = new QVBoxLayout(detailPage_);
  detailLayout_->setContentsMargins(26, 10, 26, 22);
  detailLayout_->setSpacing(12);
  detailLayout_->setAlignment(Qt::AlignTop);
  scroll->setWidget(detailPage_);
  return scroll;
}

QWidget *MainWindow::buildPcsPage() {
  pcsPage_ = new QWidget(this);
  auto *layout = new QVBoxLayout(pcsPage_);
  layout->setContentsMargins(26, 10, 26, 22);
  layout->setSpacing(12);
  auto *actions = new QHBoxLayout();
  auto *title = new QLabel(QStringLiteral("PCs"), pcsPage_);
  title->setObjectName(QStringLiteral("title"));
  auto *add = new QPushButton(QStringLiteral("Add PC"), pcsPage_);
  add->setObjectName(QStringLiteral("primary"));
  auto *find = new QPushButton(QStringLiteral("Find PCs"), pcsPage_);
  connect(add, &QPushButton::clicked, this, [this]() { addHostDialog(); });
  connect(find, &QPushButton::clicked, this, [this]() { discoverHosts(); });
  actions->addWidget(title);
  actions->addStretch();
  actions->addWidget(find);
  actions->addWidget(add);
  layout->addLayout(actions);
  auto *scroll = new QScrollArea(pcsPage_);
  scroll->setWidgetResizable(true);
  pcsContent_ = new QWidget(scroll);
  pcsLayout_ = new QVBoxLayout(pcsContent_);
  pcsLayout_->setContentsMargins(0, 0, 0, 0);
  pcsLayout_->setSpacing(12);
  pcsLayout_->setAlignment(Qt::AlignTop);
  scroll->setWidget(pcsContent_);
  layout->addWidget(scroll, 1);
  return pcsPage_;
}

QWidget *MainWindow::buildPresetForm(const QString &, QMap<QString, QLineEdit *> &, QMap<QString, QSpinBox *> &,
                                     QMap<QString, QSpinBox *> &, QMap<QString, QComboBox *> &, QMap<QString, QCheckBox *> &) {
  return nullptr;
}

QWidget *MainWindow::buildSettingsPage() {
  auto *page = new QWidget(this);
  auto *layout = new QVBoxLayout(page);
  layout->setContentsMargins(26, 10, 26, 22);
  auto *tabs = new QTabWidget(page);
  layout->addWidget(tabs);

  // Stream quality
  auto *quality = new QWidget(tabs);
  auto *qualityLayout = new QVBoxLayout(quality);
  auto *modeRow = new QHBoxLayout();
  auto *modeLabel = new QLabel(QStringLiteral("Default choice"), quality);
  presetModeCombo_ = new QComboBox(quality);
  presetModeCombo_->addItem(QStringLiteral("Automatic"), QStringLiteral("auto"));
  presetModeCombo_->addItem(QStringLiteral("Handheld"), QStringLiteral("handheld"));
  presetModeCombo_->addItem(QStringLiteral("Docked"), QStringLiteral("docked"));
  presetModeCombo_->addItem(QStringLiteral("Custom"), QStringLiteral("custom"));
  connect(presetModeCombo_, QOverload<int>::of(&QComboBox::activated), this, [this]() {
    config_->presetMode = presetModeCombo_->currentData().toString();
    config_->save();
    rebuildLibrary();
  });
  modeRow->addWidget(modeLabel);
  modeRow->addWidget(presetModeCombo_);
  modeRow->addStretch();
  qualityLayout->addLayout(modeRow);
  auto *hint = new QLabel(QStringLiteral("Handheld and Docked switch with the Deck's display while streaming. A game's own choice wins."), quality);
  hint->setObjectName(QStringLiteral("muted"));
  hint->setWordWrap(true);
  qualityLayout->addWidget(hint);
  auto *presetsRow = new QHBoxLayout();
  for (const QString &mode : {QStringLiteral("handheld"), QStringLiteral("docked"), QStringLiteral("custom")}) {
    auto *box = new QGroupBox(presetLabel(mode), quality);
    auto *form = new QFormLayout(box);
    auto *resolution = new QLineEdit(box);
    auto *fps = new QSpinBox(box);
    fps->setRange(1, 240);
    auto *bitrate = new QSpinBox(box);
    bitrate->setRange(100, 500000);
    bitrate->setSingleStep(500);
    bitrate->setSuffix(QStringLiteral(" kbps"));
    auto *codec = new QComboBox(box);
    codec->addItems({QStringLiteral("auto"), QStringLiteral("H.264"), QStringLiteral("HEVC"), QStringLiteral("AV1")});
    auto *hdr = new QCheckBox(QStringLiteral("HDR"), box);
    form->addRow(QStringLiteral("Resolution"), resolution);
    form->addRow(QStringLiteral("FPS"), fps);
    form->addRow(QStringLiteral("Bitrate"), bitrate);
    form->addRow(QStringLiteral("Codec"), codec);
    form->addRow(QString(), hdr);
    presetResolution_.insert(mode, resolution);
    presetFps_.insert(mode, fps);
    presetBitrate_.insert(mode, bitrate);
    presetCodec_.insert(mode, codec);
    presetHdr_.insert(mode, hdr);
    presetsRow->addWidget(box);
  }
  qualityLayout->addLayout(presetsRow);
  auto *savePresets = new QPushButton(QStringLiteral("Save changes"), quality);
  savePresets->setObjectName(QStringLiteral("primary"));
  connect(savePresets, &QPushButton::clicked, this, [this]() { savePresetEdits(); });
  qualityLayout->addWidget(savePresets, 0, Qt::AlignLeft);
  qualityLayout->addStretch();
  tabs->addTab(quality, QStringLiteral("Stream quality"));

  // Controls
  auto *controls = new QWidget(tabs);
  auto *controlsLayout = new QVBoxLayout(controls);
  auto *controlHostRow = new QHBoxLayout();
  controlHostRow->addWidget(new QLabel(QStringLiteral("PC"), controls));
  controlsHostCombo_ = new QComboBox(controls);
  controlsHostCombo_->setMinimumWidth(220);
  controlHostRow->addWidget(controlsHostCombo_);
  controlHostRow->addStretch();
  controlsLayout->addLayout(controlHostRow);
  controlsSwap_ = new QCheckBox(QStringLiteral("Swap A/B and X/Y"), controls);
  controlsKeys_ = new QComboBox(controls);
  controlsKeys_->addItems({QStringLiteral("never"), QStringLiteral("fullscreen"), QStringLiteral("always")});
  controlsAbsolute_ = new QCheckBox(QStringLiteral("Absolute mouse"), controls);
  controlsLayout->addWidget(controlsSwap_);
  auto *keysRow = new QHBoxLayout();
  keysRow->addWidget(new QLabel(QStringLiteral("Send system keys"), controls));
  keysRow->addWidget(controlsKeys_);
  keysRow->addStretch();
  controlsLayout->addLayout(keysRow);
  controlsLayout->addWidget(controlsAbsolute_);
  auto *controlsHint = new QLabel(QStringLiteral("These flags are sent on every stream for this PC. Each game can keep its own choices on its page."), controls);
  controlsHint->setObjectName(QStringLiteral("muted"));
  controlsHint->setWordWrap(true);
  controlsLayout->addWidget(controlsHint);
  controlsLayout->addStretch();
  connect(controlsHostCombo_, QOverload<int>::of(&QComboBox::activated), this, [this]() { refreshSettings(); });
  connect(controlsSwap_, &QCheckBox::toggled, this, [this]() { saveControls(); });
  connect(controlsAbsolute_, &QCheckBox::toggled, this, [this]() { saveControls(); });
  connect(controlsKeys_, QOverload<int>::of(&QComboBox::activated), this, [this]() { saveControls(); });
  tabs->addTab(controls, QStringLiteral("Controls"));

  // While streaming
  auto *streaming = new QWidget(tabs);
  auto *streamingLayout = new QVBoxLayout(streaming);
  statsOnStart_ = new QCheckBox(QStringLiteral("Show stats on every stream"), streaming);
  confirmQuit_ = new QCheckBox(QStringLiteral("Confirm before ending a stream or quitting the game"), streaming);
  connect(statsOnStart_, &QCheckBox::toggled, this, [this](bool on) { config_->statsOnStart = on; config_->save(); });
  connect(confirmQuit_, &QCheckBox::toggled, this, [this](bool on) { config_->confirmQuit = on; config_->save(); });
  streamingLayout->addWidget(statsOnStart_);
  streamingLayout->addWidget(confirmQuit_);
  auto *shortcutHint = new QLabel(QStringLiteral("Stream menu: Ctrl+Shift+S  ·  Stats card: Ctrl+Shift+P"), streaming);
  shortcutHint->setObjectName(QStringLiteral("muted"));
  streamingLayout->addWidget(shortcutHint);
  streamingLayout->addStretch();
  tabs->addTab(streaming, QStringLiteral("While streaming"));

  // Backup
  auto *backup = new QWidget(tabs);
  auto *backupLayout = new QVBoxLayout(backup);
  auto *saveBackup = new QPushButton(QStringLiteral("Save backup"), backup);
  auto *loadBackup = new QPushButton(QStringLiteral("Load backup"), backup);
  connect(saveBackup, &QPushButton::clicked, this, [this]() {
    const QString file = QFileDialog::getSaveFileName(this, QStringLiteral("Save Solstice backup"), QStringLiteral("solstice-backup.json"), QStringLiteral("Solstice backup (*.json)"));
    if (file.isEmpty()) return;
    if (config_->writeBackup(file)) QMessageBox::information(this, QStringLiteral("Backup"), QStringLiteral("Backup saved."));
    else QMessageBox::warning(this, QStringLiteral("Backup"), QStringLiteral("The backup could not be saved."));
  });
  connect(loadBackup, &QPushButton::clicked, this, [this]() {
    const QString file = QFileDialog::getOpenFileName(this, QStringLiteral("Load Solstice backup"), QString(), QStringLiteral("Solstice backup (*.json)"));
    if (file.isEmpty()) return;
    QString error;
    if (!config_->readBackup(file, &error)) {
      QMessageBox::warning(this, QStringLiteral("Load backup"), error);
      return;
    }
    QMessageBox::information(this, QStringLiteral("Load backup"), QStringLiteral("Settings restored."));
    rebuildAll();
  });
  backupLayout->addWidget(saveBackup);
  backupLayout->addWidget(loadBackup);
  backupLayout->addStretch();
  tabs->addTab(backup, QStringLiteral("Backup"));

  // Diagnostics
  auto *diagnostics = new QWidget(tabs);
  auto *diagnosticsLayout = new QVBoxLayout(diagnostics);
  engineInfo_ = new QLabel(diagnostics);
  engineInfo_->setWordWrap(true);
  diagnosticsText_ = new QTextEdit(diagnostics);
  diagnosticsText_->setReadOnly(true);
  auto *copyReport = new QPushButton(QStringLiteral("Copy report"), diagnostics);
  engineDownload_ = new QPushButton(QStringLiteral("Download engine"), diagnostics);
  connect(copyReport, &QPushButton::clicked, this, [this]() {
    QApplication::clipboard()->setText(diagnosticsText_->toPlainText());
    QMessageBox::information(this, QStringLiteral("Diagnostics"), QStringLiteral("Report copied."));
  });
  connect(engineDownload_, &QPushButton::clicked, this, [this]() {
    statusLabel_->setText(QStringLiteral("Downloading the streaming engine…"));
    engineDownload_->setEnabled(false);
    engine_->downloadEngine();
  });
  diagnosticsLayout->addWidget(engineInfo_);
  diagnosticsLayout->addWidget(diagnosticsText_, 1);
  auto *diagnosticsButtons = new QHBoxLayout();
  diagnosticsButtons->addWidget(engineDownload_);
  diagnosticsButtons->addStretch();
  diagnosticsButtons->addWidget(copyReport);
  diagnosticsLayout->addLayout(diagnosticsButtons);
  tabs->addTab(diagnostics, QStringLiteral("Diagnostics"));

  // Updates
  auto *updates = new QWidget(tabs);
  auto *updatesLayout = new QVBoxLayout(updates);
  auto *current = new QLabel(QStringLiteral("Solstice %1").arg(QString::fromLatin1(SOLSTICE_VERSION)), updates);
  current->setStyleSheet(QStringLiteral("font-size: 18px; font-weight: 600;"));
  updateStatus_ = new QLabel(QStringLiteral("Solstice looks for a new version when it opens."), updates);
  updateStatus_->setObjectName(QStringLiteral("muted"));
  updateStatus_->setWordWrap(true);
  auto *updateRow = new QHBoxLayout();
  auto *check = new QPushButton(QStringLiteral("Check now"), updates);
  updateDownload_ = new QPushButton(QStringLiteral("Download update"), updates);
  updateDownload_->setObjectName(QStringLiteral("primary"));
  updateDownload_->setEnabled(false);
  auto *openRelease = new QPushButton(QStringLiteral("Open releases"), updates);
  connect(check, &QPushButton::clicked, this, [this]() { checkForUpdates(false); });
  connect(updateDownload_, &QPushButton::clicked, this, [this]() { downloadUpdate(); });
  connect(openRelease, &QPushButton::clicked, this, []() {
    QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/PossiblyPengu/Solstice/releases")));
  });
  updateRow->addWidget(check);
  updateRow->addWidget(updateDownload_);
  updateRow->addWidget(openRelease);
  updateRow->addStretch();
  updatesLayout->addWidget(current);
  updatesLayout->addWidget(updateStatus_);
  updatesLayout->addLayout(updateRow);
  updatesLayout->addStretch();
  tabs->addTab(updates, QStringLiteral("Updates"));

  return page;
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

void MainWindow::refreshTopBar() {
  if (!hostCombo_) return;
  QSignalBlocker blocker(hostCombo_);
  hostCombo_->clear();
  const Host *selected = config_->selectedHost();
  for (const Host &host : config_->hosts) {
    hostCombo_->addItem(host.name, host.id);
  }
  if (selected) {
    const int index = hostCombo_->findData(selected->id);
    if (index >= 0) hostCombo_->setCurrentIndex(index);
    QPointer<QLabel> dot = hostDot_;
    engine_->probeAsync(selected->address, 1200, [dot](bool ok) {
      if (!dot) return;
      dot->setStyleSheet(ok ? QStringLiteral("color: #6ee7a8; font-size: 16px;") : QStringLiteral("color: #ff8a9a; font-size: 16px;"));
    });
  } else if (hostDot_) {
    hostDot_->setStyleSheet(QStringLiteral("color: #66718e; font-size: 16px;"));
  }
}

void MainWindow::rebuildAll() {
  refreshTopBar();
  rebuildLibrary();
  if (!detailGame_.isEmpty()) rebuildDetail();
  rebuildPcs();
  refreshSettings();
  refreshDiagnostics();
}

void MainWindow::refreshSettings() {
  if (!presetModeCombo_) return;
  {
    QSignalBlocker comboBlocker(presetModeCombo_);
    const int index = presetModeCombo_->findData(config_->presetMode);
    presetModeCombo_->setCurrentIndex(index >= 0 ? index : 0);
  }
  for (const QString &mode : {QStringLiteral("handheld"), QStringLiteral("docked"), QStringLiteral("custom")}) {
    const Preset preset = config_->preset(mode);
    if (QLineEdit *field = presetResolution_.value(mode)) field->setText(preset.resolution);
    if (QSpinBox *field = presetFps_.value(mode)) field->setValue(preset.fps);
    if (QSpinBox *field = presetBitrate_.value(mode)) field->setValue(preset.bitrate);
    if (QComboBox *field = presetCodec_.value(mode)) {
      const int index = field->findText(preset.videoCodec);
      field->setCurrentIndex(index >= 0 ? index : 0);
    }
    if (QCheckBox *field = presetHdr_.value(mode)) field->setChecked(preset.hdr);
  }
  {
    QSignalBlocker blocker(controlsHostCombo_);
    const QString current = controlsHostCombo_->currentData().toString();
    controlsHostCombo_->clear();
    for (const Host &host : config_->hosts) controlsHostCombo_->addItem(host.name, host.id);
    int index = controlsHostCombo_->findData(config_->hostId);
    if (index < 0 && controlsHostCombo_->count() > 0) index = 0;
    controlsHostCombo_->setCurrentIndex(index);
    const InputChoice input = config_->hostInput(controlsHostCombo_->currentData().toString());
    QSignalBlocker s1(controlsSwap_), s2(controlsKeys_), s3(controlsAbsolute_);
    controlsSwap_->setChecked(input.swapButtons);
    controlsKeys_->setCurrentText(input.captureSystemKeys);
    controlsAbsolute_->setChecked(input.absoluteMouse);
  }
  {
    QSignalBlocker blocker(statsOnStart_);
    statsOnStart_->setChecked(config_->statsOnStart);
    QSignalBlocker blocker2(confirmQuit_);
    confirmQuit_->setChecked(config_->confirmQuit);
  }
  refreshDiagnostics();
}

void MainWindow::refreshDiagnostics() {
  if (engineInfo_) {
    engineInfo_->setText(QStringLiteral("Streaming engine: %1\nPath: %2\nVersion: %3")
      .arg(engine_->label(), engine_->path().isEmpty() ? QStringLiteral("none") : engine_->path(),
           engine_->version().isEmpty() ? QStringLiteral("not reported") : engine_->version()));
  }
  if (engineDownload_) {
    engineDownload_->setEnabled(!engine_->available());
  }
  if (diagnosticsText_) {
    QStringList lines;
    lines << QStringLiteral("Solstice: %1").arg(QString::fromLatin1(SOLSTICE_VERSION));
    lines << QStringLiteral("Engine: %1").arg(engine_->label());
    lines << QStringLiteral("Path: %1").arg(engine_->path().isEmpty() ? QStringLiteral("none") : engine_->path());
    lines << QStringLiteral("Version: %1").arg(engine_->version().isEmpty() ? QStringLiteral("not reported") : engine_->version());
    if (const Host *host = config_->selectedHost()) {
      lines << QStringLiteral("PC: %1 (%2)").arg(host->name, host->address);
    } else {
      lines << QStringLiteral("PC: none saved");
    }
    lines << QString();
    lines << QStringLiteral("Errors since Solstice opened");
    if (errors_.isEmpty()) lines << QStringLiteral("Nothing went wrong.");
    else for (const QString &error : errors_) lines << error;
    diagnosticsText_->setPlainText(lines.join(QLatin1Char('\n')));
  }
}

void MainWindow::rebuildLibrary() {
  if (!libraryLayout_) return;
  clearLayout(libraryLayout_);
  Host *host = config_->selectedHost();
  if (!host) {
    auto *title = new QLabel(QStringLiteral("Add your PC to get started"), libraryContent_);
    title->setObjectName(QStringLiteral("title"));
    auto *hint = new QLabel(QStringLiteral("Solstice finds PCs on your network or takes their address. You only need to pair once."), libraryContent_);
    hint->setObjectName(QStringLiteral("muted"));
    auto *add = new QPushButton(QStringLiteral("Add PC"), libraryContent_);
    add->setObjectName(QStringLiteral("primary"));
    connect(add, &QPushButton::clicked, this, [this]() { addHostDialog(); });
    libraryLayout_->addWidget(title);
    libraryLayout_->addWidget(hint);
    libraryLayout_->addWidget(add, 0, Qt::AlignLeft);
    return;
  }
  QStringList games = config_->games.value(host->id);
  const QString search = search_ ? search_->text().trimmed() : QString();
  if (games.isEmpty()) {
    auto *empty = new QLabel(QStringLiteral("No games yet"), libraryContent_);
    empty->setObjectName(QStringLiteral("title"));
    auto *hint = new QLabel(QStringLiteral("Make sure %1 is paired and its host engine is running, then refresh.").arg(host->name), libraryContent_);
    hint->setObjectName(QStringLiteral("muted"));
    hint->setWordWrap(true);
    auto *buttons = new QHBoxLayout();
    auto *refresh = new QPushButton(QStringLiteral("Refresh games"), libraryContent_);
    refresh->setObjectName(QStringLiteral("primary"));
    auto *pair = new QPushButton(QStringLiteral("Pair PC"), libraryContent_);
    connect(refresh, &QPushButton::clicked, this, [this, host]() {
      statusLabel_->setText(QStringLiteral("Looking for games…"));
      engine_->listApps(host->address);
    });
    connect(pair, &QPushButton::clicked, this, [this, host]() { pairHost(host->id); });
    buttons->addWidget(refresh);
    buttons->addWidget(pair);
    buttons->addStretch();
    libraryLayout_->addWidget(empty);
    libraryLayout_->addWidget(hint);
    libraryLayout_->addLayout(buttons);
    return;
  }
  auto timeFor = [&](const QString &name) -> qint64 { return config_->recent.value(host->id).value(name, 0); };
  std::sort(games.begin(), games.end(), [&](const QString &a, const QString &b) { return timeFor(a) > timeFor(b); });
  const QStringList pinned = config_->pins.value(host->id);
  QStringList pinnedGames;
  for (const QString &name : pinned) if (games.contains(name)) pinnedGames.push_back(name);
  QStringList recent;
  for (const QString &name : games) {
    if (timeFor(name) > 0 && !pinnedGames.contains(name) && recent.size() < 7) recent.push_back(name);
  }
  QStringList remaining;
  for (const QString &name : games) {
    if (pinnedGames.contains(name) || recent.contains(name)) continue;
    if (!search.isEmpty() && !name.contains(search, Qt::CaseInsensitive)) continue;
    remaining.push_back(name);
  }
  const bool anyMatch = search.isEmpty() || std::any_of(games.begin(), games.end(), [&](const QString &name) {
    return name.contains(search, Qt::CaseInsensitive);
  });
  if (!anyMatch) {
    auto *none = new QLabel(QStringLiteral("No game matches the search."), libraryContent_);
    none->setObjectName(QStringLiteral("muted"));
    libraryLayout_->addWidget(none);
  }
  auto addCards = [this, host, &timeFor](const QString &title, const QStringList &names) {
    if (names.isEmpty()) return;
    auto *header = new QLabel(title, libraryContent_);
    header->setObjectName(QStringLiteral("section"));
    libraryLayout_->addWidget(header);
    auto *row = new QWidget(libraryContent_);
    auto *flow = new FlowLayout(row, 0, 10, 10);
    for (const QString &name : names) {
      QString mode = config_->gamePresets.value(host->id).value(name);
      QString badge = mode.isEmpty() ? presetLabel(config_->presetMode) : presetLabel(mode) + QStringLiteral(" • per game");
      if (!mode.isEmpty()) badge = presetLabel(mode);
      else if (config_->presetMode == QLatin1String("auto")) badge = QStringLiteral("Automatic");
      if (config_->isPinned(host->id, name)) badge += QStringLiteral("  ★");
      auto *card = new GameCard(name, badge.trimmed(), coverFor(name, QSize(164, 214)), row);
      card->onClick = [this, name]() { openGame(name); };
      flow->addWidget(card);
    }
    libraryLayout_->addWidget(row);
  };
  addCards(QStringLiteral("Pinned"), pinnedGames);
  addCards(QStringLiteral("Recently played"), recent);
  if (!remaining.isEmpty()) {
    addCards(search.isEmpty() ? QStringLiteral("All games") : QStringLiteral("Results"), remaining);
  } else if (search.isEmpty() && pinnedGames.isEmpty() && recent.isEmpty()) {
    addCards(QStringLiteral("All games"), games);
  }
  if (search.isEmpty() && !pinnedGames.isEmpty() && !recent.isEmpty() && remaining.isEmpty()) {
    // all games were already shown in the special rows
  }
}

void MainWindow::openGame(const QString &name) {
  detailGame_ = name;
  rebuildDetail();
  stack_->setCurrentIndex(detailIndex_);
  if (tabGames_) {
    tabGames_->setProperty("on", true);
    tabPcs_->setProperty("on", false);
    tabSettings_->setProperty("on", false);
    if (tabHost_) tabHost_->setProperty("on", false);
    for (QPushButton *tab : {tabGames_, tabPcs_, tabSettings_, tabHost_}) {
      if (!tab) continue;
      style()->unpolish(tab); style()->polish(tab);
    }
  }
}

void MainWindow::rebuildDetail() {
  if (!detailLayout_) return;
  clearLayout(detailLayout_);
  Host *host = config_->selectedHost();
  if (!host || detailGame_.isEmpty()) {
    showLibrary();
    return;
  }
  const QString game = detailGame_;
  auto *top = new QHBoxLayout();
  auto *back = new QPushButton(QStringLiteral("← Back"), detailPage_);
  back->setCursor(Qt::PointingHandCursor);
  connect(back, &QPushButton::clicked, this, &MainWindow::showLibrary);
  auto *title = new QLabel(game, detailPage_);
  title->setObjectName(QStringLiteral("title"));
  top->addWidget(back);
  top->addWidget(title, 1);
  detailLayout_->addLayout(top);
  auto *content = new QHBoxLayout();
  content->setSpacing(24);
  auto *art = new QLabel(detailPage_);
  art->setFixedSize(320, 430);
  art->setPixmap(coverFor(game, QSize(320, 430)));
  art->setAlignment(Qt::AlignCenter);
  art->setStyleSheet(QStringLiteral("border-radius: 14px; background: #111a2f;"));
  content->addWidget(art, 0, Qt::AlignTop);
  auto *side = new QVBoxLayout();
  side->setSpacing(12);
  const qint64 playedAt = config_->recent.value(host->id).value(game, 0);
  auto *played = new QLabel(QStringLiteral("Last played: %1").arg(formatTime(playedAt)), detailPage_);
  played->setObjectName(QStringLiteral("muted"));
  side->addWidget(played);
  if (engine_->streaming() && engine_->currentApp() == game) {
    const qint64 elapsed = qMax<qint64>(0, (QDateTime::currentMSecsSinceEpoch() - engine_->startedAt()) / 1000);
    auto *streamLabel = new QLabel(QStringLiteral("Streaming — %1:%2").arg(elapsed / 60).arg(elapsed % 60, 2, 10, QLatin1Char('0')), detailPage_);
    streamLabel->setObjectName(QStringLiteral("streamStatus"));
    streamLabel->setStyleSheet(QStringLiteral("color: #ffb938; font-weight: 600;"));
    side->addWidget(streamLabel);
  }
  auto *quality = new QGroupBox(QStringLiteral("Stream quality"), detailPage_);
  auto *qualityForm = new QFormLayout(quality);
  auto *qualityCombo = new QComboBox(quality);
  qualityCombo->addItem(QStringLiteral("Automatic"), QStringLiteral("auto"));
  qualityCombo->addItem(QStringLiteral("Handheld"), QStringLiteral("handheld"));
  qualityCombo->addItem(QStringLiteral("Docked"), QStringLiteral("docked"));
  qualityCombo->addItem(QStringLiteral("Custom"), QStringLiteral("custom"));
  const QString ownMode = config_->gamePresets.value(host->id).value(game);
  const int qualityIndex = qualityCombo->findData(ownMode.isEmpty() ? QStringLiteral("auto") : ownMode);
  qualityCombo->setCurrentIndex(qualityIndex >= 0 ? qualityIndex : 0);
  connect(qualityCombo, QOverload<int>::of(&QComboBox::activated), this, [this, host, game, qualityCombo](int index) {
    const QString mode = qualityCombo->itemData(index).toString();
    if (mode == QLatin1String("auto")) {
      if (config_->gamePresets.contains(host->id)) config_->gamePresets[host->id].remove(game);
    } else {
      config_->gamePresets[host->id][game] = mode;
    }
    config_->save();
    rebuildLibrary();
  });
  qualityForm->addRow(QStringLiteral("Use"), qualityCombo);
  side->addWidget(quality);

  auto *inputBox = new QGroupBox(QStringLiteral("Input for this game"), detailPage_);
  auto *inputLayout = new QVBoxLayout(inputBox);
  const bool hasOwnInput = config_->gameInputs.value(host->id).contains(game);
  InputChoice input = hasOwnInput ? config_->gameInputs.value(host->id).value(game) : config_->hostInput(host->id);
  auto *swap = new QCheckBox(QStringLiteral("Swap A/B and X/Y"), inputBox);
  auto *keys = new QComboBox(inputBox);
  keys->addItems({QStringLiteral("never"), QStringLiteral("fullscreen"), QStringLiteral("always")});
  auto *absolute = new QCheckBox(QStringLiteral("Absolute mouse"), inputBox);
  swap->setChecked(input.swapButtons);
  keys->setCurrentText(input.captureSystemKeys);
  absolute->setChecked(input.absoluteMouse);
  auto saveInput = [this, host, game, swap, keys, absolute]() {
    InputChoice choice;
    choice.swapButtons = swap->isChecked();
    choice.captureSystemKeys = keys->currentText();
    choice.absoluteMouse = absolute->isChecked();
    config_->gameInputs[host->id][game] = choice;
    config_->save();
  };
  connect(swap, &QCheckBox::toggled, this, [saveInput](bool) { saveInput(); });
  connect(keys, QOverload<int>::of(&QComboBox::activated), this, [saveInput](int) { saveInput(); });
  connect(absolute, &QCheckBox::toggled, this, [saveInput](bool) { saveInput(); });
  inputLayout->addWidget(swap);
  auto *keysRow = new QHBoxLayout();
  keysRow->addWidget(new QLabel(QStringLiteral("Send system keys"), inputBox));
  keysRow->addWidget(keys);
  keysRow->addStretch();
  inputLayout->addLayout(keysRow);
  inputLayout->addWidget(absolute);
  auto *inputButtons = new QHBoxLayout();
  auto *resetInput = new QPushButton(QStringLiteral("Use PC settings"), inputBox);
  resetInput->setEnabled(hasOwnInput);
  connect(resetInput, &QPushButton::clicked, this, [this, host, game]() {
    if (config_->gameInputs.contains(host->id)) config_->gameInputs[host->id].remove(game);
    config_->save();
    rebuildDetail();
  });
  inputButtons->addWidget(resetInput);
  inputButtons->addStretch();
  inputLayout->addLayout(inputButtons);
  side->addWidget(inputBox);

  auto *commandBox = new QGroupBox(QStringLiteral("Launch command"), detailPage_);
  auto *commandLayout = new QHBoxLayout(commandBox);
  auto *commandEdit = new QLineEdit(commandBox);
  commandEdit->setPlaceholderText(game);
  commandEdit->setText(config_->gameCommands.value(host->id).value(game));
  auto *saveCommand = new QPushButton(QStringLiteral("Save"), commandBox);
  connect(saveCommand, &QPushButton::clicked, this, [this, host, game, commandEdit]() {
    const QString value = commandEdit->text().trimmed();
    if (value.isEmpty()) {
      if (config_->gameCommands.contains(host->id)) config_->gameCommands[host->id].remove(game);
    } else {
      config_->gameCommands[host->id][game] = value;
    }
    config_->save();
    statusLabel_->setText(QStringLiteral("Launch command saved."));
  });
  commandLayout->addWidget(commandEdit, 1);
  commandLayout->addWidget(saveCommand);
  side->addWidget(commandBox);
  side->addStretch();

  auto *buttons = new QHBoxLayout();
  auto *stream = new QPushButton(QStringLiteral("Stream"), detailPage_);
  stream->setObjectName(QStringLiteral("primary"));
  stream->setMinimumHeight(46);
  connect(stream, &QPushButton::clicked, this, [this, game]() { startStream(game); });
  const bool pinned = config_->isPinned(host->id, game);
  auto *pin = new QPushButton(pinned ? QStringLiteral("Unpin") : QStringLiteral("Pin"), detailPage_);
  connect(pin, &QPushButton::clicked, this, [this, host, game, pinned]() {
    config_->setPinned(host->id, game, !pinned);
    rebuildDetail();
    rebuildLibrary();
  });
  auto *steam = new QPushButton(QStringLiteral("Add to Steam"), detailPage_);
  connect(steam, &QPushButton::clicked, this, [this, host, game]() {
    QString message;
    if (addGameToSteam(host->id, game, &message)) QMessageBox::information(this, QStringLiteral("Add to Steam"), message);
    else QMessageBox::warning(this, QStringLiteral("Add to Steam"), message);
  });
  buttons->addWidget(stream, 2);
  buttons->addWidget(pin);
  buttons->addWidget(steam);
  side->addLayout(buttons);
  content->addLayout(side, 1);
  detailLayout_->addLayout(content);
}

void MainWindow::rebuildPcs() {
  if (!pcsLayout_) return;
  clearLayout(pcsLayout_);
  if (config_->hosts.isEmpty()) {
    auto *hint = new QLabel(QStringLiteral("No PCs yet. Add one by address or find a streaming PC on this network."), pcsContent_);
    hint->setObjectName(QStringLiteral("muted"));
    pcsLayout_->addWidget(hint);
    return;
  }
  for (const Host &host : config_->hosts) {
    const QString hostId = host.id;
    auto *card = new QFrame(pcsContent_);
    card->setObjectName(QStringLiteral("card"));
    auto *layout = new QVBoxLayout(card);
    layout->setContentsMargins(18, 14, 18, 14);
    layout->setSpacing(8);
    auto *head = new QHBoxLayout();
    auto *name = new QLabel(host.name, card);
    name->setStyleSheet(QStringLiteral("font-size: 18px; font-weight: 700;"));
    auto *address = new QLabel(host.address, card);
    address->setObjectName(QStringLiteral("muted"));
    auto *dot = new QLabel(QStringLiteral("●"), card);
    dot->setStyleSheet(QStringLiteral("color: #66718e;"));
    head->addWidget(dot);
    head->addWidget(name);
    head->addWidget(address);
    head->addStretch();
    if (host.id == config_->hostId) {
      auto *current = new QLabel(QStringLiteral("Current PC"), card);
      current->setStyleSheet(QStringLiteral("color: #ffb938; font-weight: 600;"));
      head->addWidget(current);
    }
    layout->addLayout(head);
    QPointer<QLabel> dotPtr(dot);
    engine_->probeAsync(host.address, 1200, [dotPtr](bool ok) {
      if (dotPtr) dotPtr->setStyleSheet(ok ? QStringLiteral("color: #6ee7a8;") : QStringLiteral("color: #ff8a9a;"));
    });
    auto *actions = new QHBoxLayout();
    auto *use = new QPushButton(QStringLiteral("Use"), card);
    auto *pair = new QPushButton(QStringLiteral("Pair"), card);
    auto *test = new QPushButton(QStringLiteral("Test connection"), card);
    auto *wake = new QPushButton(QStringLiteral("Wake"), card);
    wake->setEnabled(!host.mac.isEmpty());
    auto *edit = new QPushButton(QStringLiteral("Edit"), card);
    auto *remove = new QPushButton(QStringLiteral("Remove"), card);
    connect(use, &QPushButton::clicked, this, [this, hostId]() {
      config_->hostId = hostId;
      config_->save();
      rebuildAll();
    });
    connect(pair, &QPushButton::clicked, this, [this, hostId]() { pairHost(hostId); });
    connect(test, &QPushButton::clicked, this, [this, host]() { testConnection(host.address); });
    connect(wake, &QPushButton::clicked, this, [this, hostId]() { wakeHost(hostId); });
    connect(edit, &QPushButton::clicked, this, [this, hostId]() { editHostDialog(hostId); });
    connect(remove, &QPushButton::clicked, this, [this, hostId, name = host.name]() {
      if (QMessageBox::question(this, QStringLiteral("Remove PC"), QStringLiteral("Remove %1 and its saved games?").arg(name)) != QMessageBox::Yes) return;
      config_->removeHost(hostId);
      removeHostSteamShortcuts(hostId);
      rebuildAll();
    });
    actions->addWidget(use);
    actions->addWidget(pair);
    actions->addWidget(test);
    actions->addWidget(wake);
    actions->addWidget(edit);
    actions->addStretch();
    actions->addWidget(remove);
    layout->addLayout(actions);
    auto *inputRow = new QHBoxLayout();
    auto *swap = new QCheckBox(QStringLiteral("Swap buttons"), card);
    auto *keys = new QComboBox(card);
    keys->addItems({QStringLiteral("never"), QStringLiteral("fullscreen"), QStringLiteral("always")});
    auto *absolute = new QCheckBox(QStringLiteral("Absolute mouse"), card);
    swap->setChecked(host.input.swapButtons);
    keys->setCurrentText(host.input.captureSystemKeys);
    absolute->setChecked(host.input.absoluteMouse);
    auto saveInput = [this, hostId, swap, keys, absolute]() {
      Host *target = config_->hostById(hostId);
      if (!target) return;
      target->input.swapButtons = swap->isChecked();
      target->input.captureSystemKeys = keys->currentText();
      target->input.absoluteMouse = absolute->isChecked();
      config_->save();
    };
    connect(swap, &QCheckBox::toggled, this, [saveInput](bool) { saveInput(); });
    connect(keys, QOverload<int>::of(&QComboBox::activated), this, [saveInput](int) { saveInput(); });
    connect(absolute, &QCheckBox::toggled, this, [saveInput](bool) { saveInput(); });
    inputRow->addWidget(swap);
    inputRow->addWidget(new QLabel(QStringLiteral("System keys"), card));
    inputRow->addWidget(keys);
    inputRow->addWidget(absolute);
    inputRow->addStretch();
    layout->addLayout(inputRow);
    pcsLayout_->addWidget(card);
  }
}

void MainWindow::addHostDialog() {
  QDialog dialog(this);
  dialog.setWindowTitle(QStringLiteral("Add PC"));
  auto *form = new QFormLayout(&dialog);
  auto *name = new QLineEdit(&dialog);
  auto *address = new QLineEdit(&dialog);
  auto *mac = new QLineEdit(&dialog);
  mac->setPlaceholderText(QStringLiteral("Optional, for Wake-on-LAN"));
  form->addRow(QStringLiteral("Name"), name);
  form->addRow(QStringLiteral("Address"), address);
  form->addRow(QStringLiteral("MAC address"), mac);
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  form->addRow(buttons);
  if (dialog.exec() != QDialog::Accepted) return;
  QString error;
  if (!config_->upsertHost(QString(), name->text(), address->text(), mac->text(), QString(), &error)) {
    QMessageBox::warning(this, QStringLiteral("Add PC"), error);
    return;
  }
  rebuildAll();
  statusLabel_->setText(QStringLiteral("PC added."));
}

void MainWindow::editHostDialog(const QString &hostId) {
  Host *host = config_->hostById(hostId);
  if (!host) return;
  QDialog dialog(this);
  dialog.setWindowTitle(QStringLiteral("Edit PC"));
  auto *form = new QFormLayout(&dialog);
  auto *name = new QLineEdit(host->name, &dialog);
  auto *address = new QLineEdit(host->address, &dialog);
  auto *mac = new QLineEdit(host->mac, &dialog);
  form->addRow(QStringLiteral("Name"), name);
  form->addRow(QStringLiteral("Address"), address);
  form->addRow(QStringLiteral("MAC address"), mac);
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  form->addRow(buttons);
  if (dialog.exec() != QDialog::Accepted) return;
  QString error;
  if (!config_->upsertHost(hostId, name->text(), address->text(), mac->text(), host->uid, &error)) {
    QMessageBox::warning(this, QStringLiteral("Edit PC"), error);
    return;
  }
  rebuildAll();
}

void MainWindow::discoverHosts() {
  discovered_.clear();
  statusLabel_->setText(QStringLiteral("Searching the network…"));
  engine_->discover();
}

void MainWindow::pairHost(const QString &hostId) {
  Host *host = config_->hostById(hostId);
  if (!host) return;
  engine_->pair(host->address);
}

void MainWindow::testConnection(const QString &address) {
  statusLabel_->setText(QStringLiteral("Testing %1…").arg(address));
  engine_->testConnection(address, [this](bool ok, int, const QString &message) {
    statusLabel_->setText(ok ? QStringLiteral("Connection OK") : QStringLiteral("Connection failed"));
    QMessageBox::information(this, QStringLiteral("Test connection"), message);
  });
}

void MainWindow::wakeHost(const QString &hostId) {
  Host *host = config_->hostById(hostId);
  if (!host) return;
  if (host->mac.trimmed().isEmpty()) {
    QMessageBox::information(this, QStringLiteral("Wake PC"), QStringLiteral("Save the PC's MAC address first."));
    return;
  }
  statusLabel_->setText(QStringLiteral("Sending wake packet…"));
  engine_->wake(host->address, host->mac);
}

void MainWindow::savePresetEdits() {
  const QRegularExpression resolutionCheck(QStringLiteral("^(\\d+)x(\\d+)$"));
  for (const QString &mode : {QStringLiteral("handheld"), QStringLiteral("docked"), QStringLiteral("custom")}) {
    Preset preset = config_->preset(mode);
    const QString resolution = presetResolution_.value(mode)->text().trimmed().toLower();
    if (!resolutionCheck.match(resolution).hasMatch()) {
      QMessageBox::warning(this, QStringLiteral("Stream quality"), QStringLiteral("The resolution must look like 1280x800."));
      return;
    }
    preset.resolution = resolution;
    preset.fps = presetFps_.value(mode)->value();
    preset.bitrate = presetBitrate_.value(mode)->value();
    preset.videoCodec = presetCodec_.value(mode)->currentText();
    preset.hdr = presetHdr_.value(mode)->isChecked();
    config_->presets[mode] = preset;
  }
  config_->presetMode = presetModeCombo_->currentData().toString();
  config_->save();
  statusLabel_->setText(QStringLiteral("Settings saved."));
  rebuildLibrary();
}

void MainWindow::saveControls() {
  Host *host = config_->hostById(controlsHostCombo_->currentData().toString());
  if (!host) return;
  host->input.swapButtons = controlsSwap_->isChecked();
  host->input.captureSystemKeys = controlsKeys_->currentText();
  host->input.absoluteMouse = controlsAbsolute_->isChecked();
  config_->save();
  rebuildPcs();
}

void MainWindow::showLibrary() {
  stack_->setCurrentIndex(libraryIndex_);
  if (tabGames_) {
    tabGames_->setProperty("on", true);
    tabPcs_->setProperty("on", false);
    tabSettings_->setProperty("on", false);
    if (tabHost_) tabHost_->setProperty("on", false);
    for (QPushButton *tab : {tabGames_, tabPcs_, tabSettings_, tabHost_}) {
      if (!tab) continue;
      style()->unpolish(tab); style()->polish(tab);
    }
  }
  rebuildLibrary();
}

void MainWindow::showPcs() {
  stack_->setCurrentIndex(pcsIndex_);
  if (tabPcs_) {
    tabGames_->setProperty("on", false);
    tabPcs_->setProperty("on", true);
    tabSettings_->setProperty("on", false);
    if (tabHost_) tabHost_->setProperty("on", false);
    for (QPushButton *tab : {tabGames_, tabPcs_, tabSettings_, tabHost_}) {
      if (!tab) continue;
      style()->unpolish(tab); style()->polish(tab);
    }
  }
  rebuildPcs();
}

void MainWindow::showSettings() {
  stack_->setCurrentIndex(settingsIndex_);
  if (tabSettings_) {
    tabGames_->setProperty("on", false);
    tabPcs_->setProperty("on", false);
    tabSettings_->setProperty("on", true);
    if (tabHost_) tabHost_->setProperty("on", false);
    for (QPushButton *tab : {tabGames_, tabPcs_, tabSettings_, tabHost_}) {
      if (!tab) continue;
      style()->unpolish(tab); style()->polish(tab);
    }
  }
  refreshSettings();
}

void MainWindow::showHost() {
  if (!host_->supported()) {
    showLibrary();
    return;
  }
  stack_->setCurrentIndex(hostIndex_);
  if (tabHost_) {
    tabGames_->setProperty("on", false);
    tabPcs_->setProperty("on", false);
    tabSettings_->setProperty("on", false);
    tabHost_->setProperty("on", true);
    for (QPushButton *tab : {tabGames_, tabPcs_, tabSettings_, tabHost_}) {
      if (!tab) continue;
      style()->unpolish(tab); style()->polish(tab);
    }
  }
  rebuildHost();
}

QPixmap MainWindow::coverFor(const QString &name, const QSize &size) const {
  QPixmap result(size);
  result.fill(Qt::transparent);
  QPainter painter(&result);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setRenderHint(QPainter::SmoothPixmapTransform);
  QLinearGradient gradient(0, 0, size.width(), size.height());
  gradient.setColorAt(0, QColor(QStringLiteral("#1a2450")));
  gradient.setColorAt(1, QColor(QStringLiteral("#422c6b")));
  painter.fillRect(result.rect(), gradient);
  const QString path = config_->art.value(config_->hostId).value(name);
  QPixmap cover;
  if (!path.isEmpty()) cover.load(path);
  if (!cover.isNull()) {
    const QPixmap scaled = cover.scaled(size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    painter.drawPixmap((size.width() - scaled.width()) / 2, (size.height() - scaled.height()) / 2, scaled);
  } else {
    QFont font = painter.font();
    font.setPixelSize(qBound(18, size.height() / 4, 110));
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(QColor(QStringLiteral("#ffb938")));
    const QString initials = name.trimmed().isEmpty() ? QStringLiteral("?") : name.trimmed().left(1).toUpper();
    painter.drawText(result.rect(), Qt::AlignCenter, initials);
  }
  return result;
}

QString MainWindow::hostIdForName(const QString &name) const {
  for (const Host &host : config_->hosts) if (host.name == name) return host.id;
  return QString();
}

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
    statusLabel_->setText(QStringLiteral("A stream is already running."));
    return;
  }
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
  lastDocked_ = isDocked();
  engine_->startStream(options);
  sessionTimer_->start();
  overlay_->setSession(name, mode);
  overlay_->setElapsed(0);
  if (config_->statsOnStart) {
    toggleStats();
    if (!statsCard_->isVisible()) statsCard_->show();
  }
  statusLabel_->setText(QStringLiteral("Starting %1…").arg(name));
  rebuildDetail();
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
    if (QMessageBox::question(this, QStringLiteral("End stream"), QStringLiteral("End the stream? The game stays open on the PC.")) != QMessageBox::Yes) return;
  }
  engine_->stopStream();
}

void MainWindow::quitGame(bool confirmed) {
  Host *host = config_->selectedHost();
  if (!host) return;
  if (!confirmed && config_->confirmQuit) {
    if (QMessageBox::question(this, QStringLiteral("Quit game"), QStringLiteral("Quit the game on the PC? Unsaved progress may be lost.")) != QMessageBox::Yes) return;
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
  if (QLabel *label = detailPage_->findChild<QLabel *>(QStringLiteral("streamStatus"))) {
    label->setText(QStringLiteral("Streaming — %1:%2").arg(elapsed / 60).arg(elapsed % 60, 2, 10, QLatin1Char('0')));
  }
}

void MainWindow::keyPressEvent(QKeyEvent *event) {
  if (event->key() == Qt::Key_Escape) {
    if (overlay_ && overlay_->isVisible()) {
      overlay_->hide();
      showingOverlay_ = false;
      return;
    }
    if (statsCard_ && statsCard_->isVisible()) {
      statsCard_->hide();
      return;
    }
    if (stack_->currentIndex() == detailIndex_) {
      showLibrary();
      return;
    }
  }
  if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right
      || event->key() == Qt::Key_Up || event->key() == Qt::Key_Down) {
    QWidget *page = stack_->currentWidget();
    if (!page) return;
    const QList<QWidget *> candidates = page->findChildren<QWidget *>();
    QWidget *current = QApplication::focusWidget();
    if (!current) {
      for (QWidget *widget : candidates) {
        if (widget->isVisible() && widget->isEnabled() && widget->focusPolicy() != Qt::NoFocus) {
          widget->setFocus();
          return;
        }
      }
      return;
    }
    const QPoint origin = current->mapToGlobal(current->rect().center());
    QWidget *best = nullptr;
    double bestScore = 1e18;
    for (QWidget *widget : candidates) {
      if (!widget->isVisible() || !widget->isEnabled() || widget->focusPolicy() == Qt::NoFocus || widget == current) continue;
      const QPoint point = widget->mapToGlobal(widget->rect().center());
      const int dx = point.x() - origin.x();
      const int dy = point.y() - origin.y();
      if (event->key() == Qt::Key_Left && dx >= 0) continue;
      if (event->key() == Qt::Key_Right && dx <= 0) continue;
      if (event->key() == Qt::Key_Up && dy >= 0) continue;
      if (event->key() == Qt::Key_Down && dy <= 0) continue;
      double score;
      if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right) score = qAbs(dx) + qAbs(dy) * 4.0;
      else score = qAbs(dy) + qAbs(dx) * 4.0;
      if (score < bestScore) { bestScore = score; best = widget; }
    }
    if (best) best->setFocus();
    return;
  }
  QMainWindow::keyPressEvent(event);
}

QWidget *MainWindow::buildHostPage() {
  hostPage_ = new QWidget(this);
  auto *layout = new QVBoxLayout(hostPage_);
  layout->setContentsMargins(26, 10, 26, 22);
  auto *scroll = new QScrollArea(hostPage_);
  scroll->setWidgetResizable(true);
  hostContent_ = new QWidget(scroll);
  hostLayout_ = new QVBoxLayout(hostContent_);
  hostLayout_->setContentsMargins(0, 0, 0, 0);
  hostLayout_->setSpacing(14);
  hostLayout_->setAlignment(Qt::AlignTop);
  scroll->setWidget(hostContent_);
  layout->addWidget(scroll, 1);
  return hostPage_;
}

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
  auto *title = new QLabel(QStringLiteral("This PC is a host"), hostContent_);
  title->setObjectName(QStringLiteral("title"));
  auto *subtitle = new QLabel(installed
      ? QStringLiteral("Solstice Host %1").arg(installedVersion)
      : (host_->upgradeAvailable() ? QStringLiteral("Old hosting files found") : QStringLiteral("Not set up yet")), hostContent_);
  subtitle->setObjectName(QStringLiteral("muted"));
  header->addWidget(title);
  header->addWidget(subtitle);
  header->addStretch();
  if (installed) {
    auto *startStop = new QPushButton(busy ? QStringLiteral("Working…")
      : (running ? QStringLiteral("Stop hosting") : QStringLiteral("Start hosting")), hostContent_);
    startStop->setObjectName(running ? QStringLiteral("danger") : QStringLiteral("primary"));
    startStop->setEnabled(!busy);
    connect(startStop, &QPushButton::clicked, this, [this, running]() {
      if (running) host_->stop();
      else host_->start();
    });
    header->addWidget(startStop);
    auto *web = new QPushButton(QStringLiteral("Web UI"), hostContent_);
    connect(web, &QPushButton::clicked, this, [this]() { QDesktopServices::openUrl(QUrl(host_->webUiUrl())); });
    header->addWidget(web);
    if (host_->needsRestart() && !streaming) {
      auto *restart = new QPushButton(QStringLiteral("Restart engine"), hostContent_);
      connect(restart, &QPushButton::clicked, this, [this]() { host_->restart(); });
      header->addWidget(restart);
    }
  } else {
    auto *setup = new QPushButton(busy ? QStringLiteral("Setting up…") : QStringLiteral("Set up this PC"), hostContent_);
    setup->setObjectName(QStringLiteral("primary"));
    setup->setEnabled(!busy);
    connect(setup, &QPushButton::clicked, this, [this]() { host_->install(); });
    header->addWidget(setup);
  }
  auto *refresh = new QPushButton(QStringLiteral("Refresh"), hostContent_);
  connect(refresh, &QPushButton::clicked, this, [this]() { rebuildHost(); });
  header->addWidget(refresh);
  hostLayout_->addLayout(header);

  auto *hero = new QFrame(hostContent_);
  hero->setObjectName(QStringLiteral("card"));
  auto *heroLayout = new QVBoxLayout(hero);
  heroLayout->setContentsMargins(22, 18, 22, 18);
  QString stateText;
  QString stateHint;
  if (busy) { stateText = QStringLiteral("Getting ready"); stateHint = QStringLiteral("The host engine is starting or stopping."); }
  else if (streaming) { stateText = QStringLiteral("Streaming now"); stateHint = QStringLiteral("A Deck is playing from this PC."); }
  else if (running) { stateText = QStringLiteral("Waiting for a Deck"); stateHint = QStringLiteral("The host engine is running on this network."); }
  else if (installed) { stateText = QStringLiteral("Host stopped"); stateHint = QStringLiteral("Start hosting when a Deck is ready to connect."); }
  else { stateText = QStringLiteral("Not set up"); stateHint = QStringLiteral("Set up this PC to install the bundled Sunshine host engine."); }
  auto *stateLabel = new QLabel(stateText, hero);
  stateLabel->setStyleSheet(QStringLiteral("font-size: 26px; font-weight: 700;"));
  auto *stateSub = new QLabel(stateHint, hero);
  stateSub->setObjectName(QStringLiteral("muted"));
  heroLayout->addWidget(stateLabel);
  heroLayout->addWidget(stateSub);
  hostLayout_->addWidget(hero);

  auto *facts = new QHBoxLayout();
  auto addFact = [this, &facts](const QString &label, const QString &value) {
    auto *card = new QFrame(hostContent_);
    card->setObjectName(QStringLiteral("card"));
    auto *box = new QVBoxLayout(card);
    box->setContentsMargins(18, 14, 18, 14);
    auto *caption = new QLabel(label, card);
    caption->setObjectName(QStringLiteral("muted"));
    auto *text = new QLabel(value, card);
    text->setStyleSheet(QStringLiteral("font-size: 18px; font-weight: 700;"));
    box->addWidget(caption);
    box->addWidget(text);
    facts->addWidget(card, 1);
  };
  addFact(QStringLiteral("Stream"), streaming ? QStringLiteral("Streaming") : (running ? QStringLiteral("Ready") : QStringLiteral("Stopped")));
  addFact(QStringLiteral("Paired Decks"), QString::number(host_->pairedClients().size()));
  addFact(QStringLiteral("Games on offer"), QString::number(host_->offers().size()));
  addFact(QStringLiteral("Address"), host_->localAddress().isEmpty() ? QStringLiteral("—") : host_->localAddress());
  hostLayout_->addLayout(facts);

  if (installed) {
    if (host_->updateAvailable() && bundledVersion != installedVersion) {
      auto *updateCard = new QFrame(hostContent_);
      updateCard->setObjectName(QStringLiteral("card"));
      auto *row = new QHBoxLayout(updateCard);
      row->setContentsMargins(18, 12, 18, 12);
      row->addWidget(new QLabel(QStringLiteral("Bundled host engine %1 is newer than %2.").arg(bundledVersion, installedVersion), updateCard), 1);
      auto *update = new QPushButton(QStringLiteral("Update engine"), updateCard);
      update->setObjectName(QStringLiteral("primary"));
      connect(update, &QPushButton::clicked, this, [this]() { host_->install(); });
      row->addWidget(update);
      hostLayout_->addWidget(updateCard);
    }
    if (!host_->firewallOpen() || !host_->startAtLogin()) {
      auto *warnCard = new QFrame(hostContent_);
      warnCard->setObjectName(QStringLiteral("card"));
      auto *row = new QHBoxLayout(warnCard);
      row->setContentsMargins(18, 12, 18, 12);
      if (!host_->firewallOpen()) {
        row->addWidget(new QLabel(QStringLiteral("The firewall rules for the Deck are not in place."), warnCard), 1);
        auto *open = new QPushButton(QStringLiteral("Open firewall"), warnCard);
        connect(open, &QPushButton::clicked, this, [this]() { host_->openFirewall(); });
        row->addWidget(open);
      }
      if (!host_->startAtLogin()) {
        auto *autoStart = new QPushButton(QStringLiteral("Start with Windows"), warnCard);
        connect(autoStart, &QPushButton::clicked, this, [this]() { host_->setStartAtLogin(true); });
        row->addWidget(autoStart);
      }
      hostLayout_->addWidget(warnCard);
    }

    // Pairing requests
    auto *pairHeader = new QLabel(QStringLiteral("Pairing requests"), hostContent_);
    pairHeader->setObjectName(QStringLiteral("section"));
    hostLayout_->addWidget(pairHeader);
    QString pendingMessage;
    const QList<HostPending> pending = host_->pendingPairings(&pendingMessage);
    if (!pendingMessage.isEmpty() && !pendingMessage.contains(QStringLiteral("Start hosting"))) {
      auto *message = new QLabel(pendingMessage, hostContent_);
      message->setObjectName(QStringLiteral("muted"));
      hostLayout_->addWidget(message);
    }
    if (pending.isEmpty()) {
      auto *none = new QLabel(QStringLiteral("No Deck is asking to pair right now."), hostContent_);
      none->setObjectName(QStringLiteral("muted"));
      hostLayout_->addWidget(none);
    }
    for (const HostPending &request : pending) {
      auto *card = new QFrame(hostContent_);
      card->setObjectName(QStringLiteral("card"));
      auto *row = new QHBoxLayout(card);
      row->setContentsMargins(16, 10, 16, 10);
      auto *who = new QLabel(request.address.isEmpty() ? request.name : QStringLiteral("%1  ·  %2").arg(request.name, request.address), card);
      who->setStyleSheet(QStringLiteral("font-weight: 600;"));
      auto *pin = new QLineEdit(card);
      pin->setPlaceholderText(QStringLiteral("PIN"));
      pin->setMaximumWidth(90);
      pin->setText(request.pin);
      auto *trust = new QCheckBox(QStringLiteral("Trust"), card);
      auto *approve = new QPushButton(QStringLiteral("Approve"), card);
      approve->setObjectName(QStringLiteral("primary"));
      auto *deny = new QPushButton(QStringLiteral("Deny"), card);
      connect(approve, &QPushButton::clicked, this, [this, request, pin, trust]() {
        QString message;
        if (!host_->approvePairing(request.id, pin->text().trimmed(), request.name, trust->isChecked(), &message)) {
          if (message.isEmpty()) message = QStringLiteral("The PIN did not match, or the Deck gave up waiting.");
          QMessageBox::warning(this, QStringLiteral("Pairing"), message);
        }
        rebuildHost();
      });
      connect(deny, &QPushButton::clicked, this, [this, request]() {
        QString message;
        host_->cancelPairing(request.id, &message);
        rebuildHost();
      });
      row->addWidget(who, 1);
      row->addWidget(pin);
      row->addWidget(trust);
      row->addWidget(approve);
      row->addWidget(deny);
      hostLayout_->addWidget(card);
    }

    // Paired devices
    auto *devicesHeader = new QLabel(QStringLiteral("Paired Decks"), hostContent_);
    devicesHeader->setObjectName(QStringLiteral("section"));
    hostLayout_->addWidget(devicesHeader);
    const QList<HostDevice> clients = host_->pairedClients();
    if (clients.isEmpty()) {
      auto *none = new QLabel(QStringLiteral("No Deck is paired yet."), hostContent_);
      none->setObjectName(QStringLiteral("muted"));
      hostLayout_->addWidget(none);
    }
    for (const HostDevice &client : clients) {
      auto *card = new QFrame(hostContent_);
      card->setObjectName(QStringLiteral("card"));
      auto *row = new QHBoxLayout(card);
      row->setContentsMargins(16, 10, 16, 10);
      row->addWidget(new QLabel(client.name, card), 1);
      auto *unpair = new QPushButton(QStringLiteral("Unpair"), card);
      unpair->setEnabled(!client.uuid.isEmpty());
      connect(unpair, &QPushButton::clicked, this, [this, client]() {
        QString message;
        if (!host_->unpairClient(client.uuid, &message)) QMessageBox::warning(this, QStringLiteral("Unpair"), message);
        rebuildHost();
      });
      row->addWidget(unpair);
      hostLayout_->addWidget(card);
    }

    // Games on offer
    auto *gamesHeader = new QHBoxLayout();
    auto *gamesTitle = new QLabel(QStringLiteral("Games on offer"), hostContent_);
    gamesTitle->setObjectName(QStringLiteral("section"));
    auto *findGames = new QPushButton(host_->scanBusy() ? QStringLiteral("Looking for games…") : QStringLiteral("Find games on this PC"), hostContent_);
    findGames->setObjectName(QStringLiteral("primary"));
    findGames->setEnabled(!host_->scanBusy());
    connect(findGames, &QPushButton::clicked, this, [this]() { findGamesOnThisPc(); });
    auto *addProgram = new QPushButton(QStringLiteral("Add program…"), hostContent_);
    addProgram->setEnabled(running);
    connect(addProgram, &QPushButton::clicked, this, [this]() {
      const QString file = QFileDialog::getOpenFileName(this, QStringLiteral("Add a program"), QString(), QStringLiteral("Programs (*.exe)"));
      if (file.isEmpty()) return;
      QString message;
      if (!host_->addProgram(file, &message)) QMessageBox::warning(this, QStringLiteral("Add program"), message);
      rebuildHost();
    });
    gamesHeader->addWidget(gamesTitle);
    gamesHeader->addStretch();
    gamesHeader->addWidget(findGames);
    gamesHeader->addWidget(addProgram);
    hostLayout_->addLayout(gamesHeader);
    const QList<HostApp> offers = host_->offers();
    if (offers.isEmpty()) {
      auto *none = new QLabel(QStringLiteral("No games on offer yet. Add a program here or add games in the Web UI."), hostContent_);
      none->setObjectName(QStringLiteral("muted"));
      none->setWordWrap(true);
      hostLayout_->addWidget(none);
    }
    for (const HostApp &app : offers) {
      auto *card = new QFrame(hostContent_);
      card->setObjectName(QStringLiteral("card"));
      auto *row = new QHBoxLayout(card);
      row->setContentsMargins(16, 8, 16, 8);
      if (!app.art.isEmpty()) {
        const QPixmap picture(app.art);
        if (!picture.isNull()) {
          auto *art = new QLabel(card);
          art->setFixedSize(36, 48);
          art->setPixmap(picture.scaled(QSize(36, 48), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation));
          row->addWidget(art);
        }
      }
      row->addWidget(new QLabel(app.name, card), 1);
      if (!app.id.isEmpty()) {
        auto *remove = new QPushButton(QStringLiteral("Remove"), card);
        connect(remove, &QPushButton::clicked, this, [this, app]() {
          QString message;
          if (!host_->removeGame(app.id, &message)) QMessageBox::warning(this, QStringLiteral("Remove game"), message);
          rebuildHost();
        });
        row->addWidget(remove);
      }
      hostLayout_->addWidget(card);
    }

    // Host settings
    HostOptions hostOptions = host_->options();
    auto *optionsCard = new QFrame(hostContent_);
    optionsCard->setObjectName(QStringLiteral("card"));
    auto *optionsLayout = new QVBoxLayout(optionsCard);
    optionsLayout->setContentsMargins(18, 14, 18, 14);
    auto *optionsTitle = new QLabel(QStringLiteral("Host settings"), optionsCard);
    optionsTitle->setObjectName(QStringLiteral("section"));
    optionsLayout->addWidget(optionsTitle);
    auto *matchScreen = new QCheckBox(QStringLiteral("Match the Deck’s screen while streaming"), optionsCard);
    matchScreen->setChecked(hostOptions.matchScreen);
    optionsLayout->addWidget(matchScreen);
    auto *gamepadRow = new QHBoxLayout();
    gamepadRow->addWidget(new QLabel(QStringLiteral("Controller type"), optionsCard));
    auto *gamepad = new QComboBox(optionsCard);
    gamepad->addItems(hostOptions.gamepads);
    gamepad->setCurrentText(hostOptions.gamepad);
    gamepadRow->addWidget(gamepad);
    gamepadRow->addStretch();
    optionsLayout->addLayout(gamepadRow);
    auto *saveOptions = new QPushButton(QStringLiteral("Save host settings"), optionsCard);
    connect(saveOptions, &QPushButton::clicked, this, [this, matchScreen, gamepad]() {
      QString message;
      if (!host_->setOptions(matchScreen->isChecked(), gamepad->currentText(), &message)) {
        QMessageBox::warning(this, QStringLiteral("Host settings"), message.isEmpty() ? QStringLiteral("The host settings could not be saved.") : message);
      }
      rebuildHost();
    });
    optionsLayout->addWidget(saveOptions, 0, Qt::AlignLeft);
    const QString driver = host_->controllerDriver();
    auto *driverRow = new QHBoxLayout();
    auto *driverLabel = new QLabel(driver == QLatin1String("virtualhid")
        ? QStringLiteral("Virtual HID Driver found — every controller type is available.")
        : (driver == QLatin1String("vigembus")
           ? QStringLiteral("ViGEmBus found — Xbox 360 and DualShock 4 controllers are available.")
           : QStringLiteral("No controller driver found. Install ViGEmBus for Xbox 360 and DualShock 4 controllers.")), optionsCard);
    driverLabel->setObjectName(QStringLiteral("muted"));
    driverLabel->setWordWrap(true);
    auto *driverButton = new QPushButton(QStringLiteral("Open ViGEmBus"), optionsCard);
    connect(driverButton, &QPushButton::clicked, this, []() {
      QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/nefarius/ViGEmBus/releases/latest")));
    });
    driverRow->addWidget(driverLabel, 1);
    driverRow->addWidget(driverButton);
    optionsLayout->addLayout(driverRow);
    auto *autoStart = new QCheckBox(QStringLiteral("Start hosting with Windows"), optionsCard);
    autoStart->setChecked(host_->startAtLogin());
    connect(autoStart, &QCheckBox::toggled, this, [this](bool on) { host_->setStartAtLogin(on); });
    optionsLayout->addWidget(autoStart);
    hostLayout_->addWidget(optionsCard);
  }
}

void MainWindow::findGamesOnThisPc() {
  if (!host_->supported() || host_->scanBusy()) return;
  statusLabel_->setText(QStringLiteral("Looking for games on this PC…"));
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
    QMessageBox::information(this, QStringLiteral("Games on this PC"), message);
    rebuildHost();
    return;
  }
  QDialog dialog(this);
  dialog.setWindowTitle(QStringLiteral("Games on this PC"));
  dialog.resize(620, 560);
  auto *layout = new QVBoxLayout(&dialog);
  auto *intro = new QLabel(QStringLiteral("Pick the games to offer to your Deck."), &dialog);
  intro->setWordWrap(true);
  intro->setObjectName(QStringLiteral("muted"));
  layout->addWidget(intro);
  if (!errors.isEmpty()) {
    auto *warning = new QLabel(errors.join(QStringLiteral("  ")), &dialog);
    warning->setWordWrap(true);
    warning->setStyleSheet(QStringLiteral("color: #ffbe7a;"));
    layout->addWidget(warning);
  }
  auto *list = new QListWidget(&dialog);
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
  layout->addWidget(list, 1);
  auto *buttons = new QHBoxLayout();
  auto *count = new QLabel(QStringLiteral("%1 found").arg(games.size()), &dialog);
  count->setObjectName(QStringLiteral("muted"));
  auto *close = new QPushButton(QStringLiteral("Close"), &dialog);
  auto *offer = new QPushButton(QStringLiteral("Offer selected"), &dialog);
  offer->setObjectName(QStringLiteral("primary"));
  connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
  connect(offer, &QPushButton::clicked, &dialog, [this, &dialog, list]() {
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
    QMessageBox::information(this, QStringLiteral("Games on this PC"), summary);
    dialog.accept();
  });
  buttons->addWidget(count);
  buttons->addStretch();
  buttons->addWidget(close);
  buttons->addWidget(offer);
  layout->addLayout(buttons);
  dialog.exec();
  rebuildHost();
}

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
      startStream(app);
    });
  }
}

void MainWindow::checkForUpdates(bool quiet) {
  if (updateBusy_) return;
  updateBusy_ = true;
  if (updateStatus_) updateStatus_->setText(QStringLiteral("Checking for a new version…"));
  QNetworkRequest request{QUrl(QStringLiteral("https://api.github.com/repos/PossiblyPengu/Solstice/releases/latest"))};
  request.setRawHeader("User-Agent", "solstice-native");
  request.setRawHeader("Accept", "application/vnd.github+json");
  QNetworkReply *reply = network_->get(request);
  connect(reply, &QNetworkReply::finished, this, [this, reply, quiet]() {
    reply->deleteLater();
    updateBusy_ = false;
    if (reply->error() != QNetworkReply::NoError) {
      if (updateStatus_) updateStatus_->setText(QStringLiteral("Could not look for a new version."));
      if (!quiet) QMessageBox::warning(this, QStringLiteral("Updates"), QStringLiteral("Could not look for a new version. Check the connection and try again."));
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
    QMessageBox::information(this, QStringLiteral("Updates"), QStringLiteral("Updates need the AppImage build of Solstice."));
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
