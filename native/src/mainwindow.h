#pragma once

#include "config.h"
#include "engine.h"
#include "host.h"
#include "streamwatch.h"
#include "theme.h"

#include <QHash>
#include <QMainWindow>
#include <QMap>
#include <QPixmap>
#include <QPointer>
#include <QStringList>
#include <QVector>
#include <functional>

class QCheckBox;
class QComboBox;
class QDialog;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QLayout;
class QListWidget;
class QNetworkAccessManager;
class QNetworkReply;
class QPushButton;
class QResizeEvent;
class QScrollArea;
class QStackedWidget;
class QSystemTrayIcon;
class QTextEdit;
class QTimer;
class QVBoxLayout;
class QWidget;
class BatteryIndicator;
class BatteryMonitor;
class GlobalHotkeys;
class NoticeCard;
class OverlayWindow;
class StatsCard;

class MainWindow : public QMainWindow {
  Q_OBJECT
public:
  MainWindow(Config *config, Engine *engine, HostManager *host, GlobalHotkeys *hotkeys, QWidget *parent = nullptr);
  ~MainWindow() override;
  void handleStartupArgs(const QStringList &args);
  void toggleOverlay();
  void toggleStats();
  void startHostingOnLaunch();
  // Buttons of a controller, by name: up, down, left, right, a, b, x, y, l1, r1, l2, r2, start, select.
  void controllerPress(const QString &press);

protected:
  void keyPressEvent(QKeyEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;
  void closeEvent(QCloseEvent *event) override;

private:
  struct FoundHost {
    QString address;
    QString name;
    QString uid;
    QString mac;
  };
  struct ErrorEntry {
    qint64 at = 0;
    QString source;
    QString text;
  };

  QWidget *buildTopBar();
  QWidget *buildLibraryPage();
  QWidget *buildDetailPage();
  QWidget *buildPcsPage();
  QWidget *buildSettingsPage();
  QWidget *buildHostPage();
  void clearLayout(QLayout *layout);

  void rebuildAll();
  void rebuildLibrary();
  void rebuildDetail();
  void rebuildPcs();
  void rebuildHost();
  void rebuildHostSetup();
  void rebuildHostOverview();
  void rebuildHostGames();
  void rebuildHostDevices();
  void rebuildHostSettings();
  void addPairingRequests(QVBoxLayout *into);
  void showHostScreen(const QString &screen);
  void rebuildSettingsPane();
  void refreshTopBar();
  void refreshSettings();
  void refreshDiagnostics();
  void refreshLiveSession();
  void refreshPadBar();
  void refreshOverlaySession();
  void setActiveTab(QPushButton *active);
  void openGame(const QString &name);
  void showLibrary();
  void showPcs();
  void showSettings(const QString &pane = QString());
  void showHost();
  void setupTray();
  void startStream(const QString &name);
  void startStreamNow(const QString &hostId, const QString &name);
  void switchSessionPreset(const QString &mode);
  void pasteClipboard();
  void showStreamNotice(const QString &text);
  void stopStream(bool confirmed = false);
  void quitGame(bool confirmed = false);
  void askConfirm(const QString &title, const QString &text, const QString &label, bool danger,
                  std::function<void()> accept);
  void chooseValue(const QString &title, const QList<QPair<QString, QString>> &options, const QString &current,
                   std::function<void(const QString &)> picked, const QString &customHint = QString(),
                   std::function<QString(const QString &)> parseCustom = nullptr);
  void openQualityPicker(const QString &mode, const QString &field);
  void showCoverSheet(int index, const QString &name);
  void showDeckCoverSheet(const QString &name);
  void doFindMissingCovers();
  void addHostDialog();
  void editHostDialog(const QString &hostId);
  void discoverHosts();
  void findGamesOnThisPc();
  void showScannedGames();
  void showPcMenu();
  void pairHost(const QString &hostId);
  void testConnection(const QString &address);
  void wakeHost(const QString &hostId);
  void showGameQualitySheet(const QString &name);
  void showGameInputSheet(const QString &name);
  void showGameCommandSheet(const QString &name);
  void notify(const QString &text, bool error = false);
  void repositionToast();
  void logError(const QString &source, const QString &text);
  void probeHostAnswer(const QString &hostId, bool force = false);
  bool moveFocus(int key);
  void goBack();
  void jumpFirstLetter(int direction);
  void focusPageStart();
  void focusPageContent();
  void ensurePadFocus();
  void noteFocus(QWidget *widget);
  void rememberFocus(QWidget *widget);
  void restoreFocusMemory(QWidget *container);
  void scrollIntoView(QWidget *widget);
  void scrollSheetPage(int direction);
  void updateSheetHints();
  void repositionPadBar();
  void showControllerGuide();
  QStringList browseOrder() const;
  void stepGame(int direction);
  void cycleSettingsPane(int direction);
  void cycleHostScreen(int direction);
  QWidget *navScope() const;
  QDialog *activeSheet() const;
  void cycleGamePreset(const QString &name);
  void togglePin(const QString &name);
  void updateOverlayGeometry();
  qint64 streamElapsed() const;
  void tickSession();
  void checkForUpdates(bool quiet);
  void downloadUpdate();
  void setUpdateStatus(const QString &text);
  void refreshUpdateChip();
  void setReleaseNotes(const QString &version, const QString &url, const QString &body);
  void applyLook();
  QString formatLastPlayed(qint64 at) const;
  QString qualityText(const QString &mode) const;
  QString gameArt(const QString &hostId, const QString &game) const;
  QString currentGame() const;
  bool isDocked() const;

  Config *config_;
  Engine *engine_;
  HostManager *host_;
  GlobalHotkeys *hotkeys_;

  QStackedWidget *stack_ = nullptr;
  int libraryIndex_ = 0;
  int detailIndex_ = 1;
  int pcsIndex_ = 2;
  int settingsIndex_ = 3;
  int hostIndex_ = 4;
  QPushButton *tabGames_ = nullptr;
  QPushButton *tabPcs_ = nullptr;
  QPushButton *tabSettings_ = nullptr;
  QPushButton *tabHost_ = nullptr;
  QPushButton *pcChip_ = nullptr;
  Theme::SunMark *chipMark_ = nullptr;
  QLabel *chipName_ = nullptr;
  QLabel *brandLabel_ = nullptr;
  BatteryIndicator *topBattery_ = nullptr;
  BatteryMonitor *batteryMonitor_ = nullptr;

  QLabel *toast_ = nullptr;
  QTimer *toastTimer_ = nullptr;
  QWidget *padBar_ = nullptr;
  QHBoxLayout *padBarLayout_ = nullptr;
  bool padMode_ = false;

  QLineEdit *search_ = nullptr;
  QPushButton *clearSearch_ = nullptr;
  QWidget *searchRow_ = nullptr;
  QWidget *libraryContent_ = nullptr;
  QVBoxLayout *libraryLayout_ = nullptr;
  QScrollArea *libraryScroll_ = nullptr;

  QWidget *detailPage_ = nullptr;
  QVBoxLayout *detailLayout_ = nullptr;
  QString detailGame_;
  QPixmap detailBackdrop_;
  QLabel *detailBackdropLabel_ = nullptr;

  QWidget *pcsPage_ = nullptr;
  QWidget *pcsContent_ = nullptr;
  QVBoxLayout *pcsLayout_ = nullptr;

  QWidget *settingsBody_ = nullptr;
  QVBoxLayout *settingsBodyLayout_ = nullptr;
  QMap<QString, QPushButton *> paneButtons_;
  QString settingsPane_ = QStringLiteral("quality");
  Theme::Switch *statsOnStart_ = nullptr;
  Theme::Switch *confirmQuit_ = nullptr;
  QTextEdit *diagnosticsText_ = nullptr;
  QLabel *engineInfo_ = nullptr;
  QLabel *updateStatus_ = nullptr;
  QPushButton *updateDownload_ = nullptr;
  QPushButton *updateChip_ = nullptr;
  QString updateStatusText_;
  QLabel *hostLineText_ = nullptr;

  QWidget *hostPage_ = nullptr;
  QWidget *hostContent_ = nullptr;
  QVBoxLayout *hostLayout_ = nullptr;
  QPointer<QWidget> hostNav_;
  QHash<QString, QPointer<QPushButton>> hostScreenButtons_;
  QString hostScreen_ = QStringLiteral("overview");
  QPointer<QWidget> focusMemoryPage_;
  int focusMemorySlot_ = -1;
  QTimer *hostTimer_ = nullptr;
  QTimer *liveTimer_ = nullptr;
  QPointer<QLabel> liveClient_;
  QPointer<QLabel> liveFormat_;
  QPointer<QLabel> liveEncoder_;
  QPointer<QLabel> liveBitrate_;
  QPointer<QLabel> liveQuiet_;
  QPointer<QWidget> liveDetails_;
  bool rebuildingHost_ = false;
  bool hostRebuildQueued_ = false;
  bool rebuildingSettings_ = false;
  bool settingsRebuildQueued_ = false;
  QSystemTrayIcon *tray_ = nullptr;
  QHash<QString, QString> coverUrls_;
  QStringList coverChoices_; // keys of the last cover search, in the order shown

  OverlayWindow *overlay_ = nullptr;
  StatsCard *statsCard_ = nullptr;
  NoticeCard *noticeCard_ = nullptr;
  QTimer *noticeTimer_ = nullptr;
  QTimer *sessionTimer_ = nullptr;
  QTimer *dockTimer_ = nullptr;
  bool lastDocked_ = false;
  bool showingOverlay_ = false;
  bool closing_ = false;

  QDialog *pairSheet_ = nullptr;
  QString pairingHostId_;
  QHash<QString, int> answers_;
  QHash<QString, qint64> answersAt_;
  QList<FoundHost> discovered_;
  bool discoveryRunning_ = false;
  bool discoveryDone_ = false;
  QString pendingWakeApp_;
  QString wakingHostId_;
  QString focusGame_;
  QString openHostId_;
  QString openApp_;
  QString failedHostId_;
  QString failedApp_;
  QString failedReason_;
  int reconnectAttempt_ = 0;
  bool quitRequested_ = false;
  StreamWatch streamWatch_;
  QVector<ErrorEntry> errors_;

  QNetworkAccessManager *network_ = nullptr;
  QString latestVersion_;
  QString latestAsset_;
  QString releaseNotes_;
  QString releaseNotesVersion_;
  QString releaseNotesUrl_;
  bool updateBusy_ = false;
};
