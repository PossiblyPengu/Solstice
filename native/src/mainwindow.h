#pragma once

#include "config.h"
#include "engine.h"
#include "host.h"

#include <QList>
#include <QMainWindow>
#include <QMap>
#include <QPixmap>
#include <QPointer>

class QComboBox;
class QCheckBox;
class QDialog;
class QLabel;
class QLineEdit;
class QLayout;
class QListWidget;
class QNetworkAccessManager;
class QNetworkReply;
class QTimer;
class QPushButton;
class QScrollArea;
class QSpinBox;
class QStackedWidget;
class QSystemTrayIcon;
class QTabWidget;
class QTextEdit;
class QVBoxLayout;
class QWidget;
class GlobalHotkeys;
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

protected:
  void keyPressEvent(QKeyEvent *event) override;
  void closeEvent(QCloseEvent *event) override;

private:
  QWidget *buildTopBar();
  QWidget *buildLibraryPage();
  QWidget *buildDetailPage();
  QWidget *buildPcsPage();
  QWidget *buildSettingsPage();
  QWidget *buildHostPage();
  QWidget *buildPresetForm(const QString &mode, QMap<QString, QLineEdit *> &resolutions,
                           QMap<QString, QSpinBox *> &fps, QMap<QString, QSpinBox *> &bitrates,
                           QMap<QString, QComboBox *> &codecs, QMap<QString, QCheckBox *> &hdr);
  void clearLayout(QLayout *layout);

  void rebuildAll();
  void rebuildLibrary();
  void rebuildDetail();
  void rebuildPcs();
  void rebuildHost();
  void findGamesOnThisPc();
  void showScannedGames();
  void refreshTopBar();
  void refreshSettings();
  void refreshDiagnostics();
  void openGame(const QString &name);
  void showLibrary();
  void showPcs();
  void showSettings();
  void showHost();
  void setupTray();
  void startStream(const QString &name);
  void switchSessionPreset(const QString &mode);
  void stopStream(bool confirmed = false);
  void quitGame(bool confirmed = false);
  void addHostDialog();
  void editHostDialog(const QString &hostId);
  void discoverHosts();
  void pairHost(const QString &hostId);
  void testConnection(const QString &address);
  void wakeHost(const QString &hostId);
  void savePresetEdits();
  void saveControls();
  void refreshPcStatus();
  void updateOverlayGeometry();
  void tickSession();
  void checkForUpdates(bool quiet);
  void downloadUpdate();
  QPixmap coverFor(const QString &name, const QSize &size) const;
  QString hostIdForName(const QString &name) const;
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
  QPushButton *tabHost_ = nullptr;
  QWidget *hostPage_ = nullptr;
  QWidget *hostContent_ = nullptr;
  QVBoxLayout *hostLayout_ = nullptr;
  QTimer *hostTimer_ = nullptr;
  QSystemTrayIcon *tray_ = nullptr;
  QPushButton *tabGames_ = nullptr;
  QPushButton *tabPcs_ = nullptr;
  QPushButton *tabSettings_ = nullptr;
  QComboBox *hostCombo_ = nullptr;
  QLabel *hostDot_ = nullptr;
  QLabel *statusLabel_ = nullptr;

  QLineEdit *search_ = nullptr;
  QWidget *libraryContent_ = nullptr;
  QVBoxLayout *libraryLayout_ = nullptr;
  QScrollArea *libraryScroll_ = nullptr;

  QWidget *detailPage_ = nullptr;
  QVBoxLayout *detailLayout_ = nullptr;
  QString detailGame_;

  QWidget *pcsContent_ = nullptr;
  QVBoxLayout *pcsLayout_ = nullptr;
  QWidget *pcsPage_ = nullptr;

  QComboBox *presetModeCombo_ = nullptr;
  QComboBox *controlsHostCombo_ = nullptr;
  QCheckBox *controlsSwap_ = nullptr;
  QComboBox *controlsKeys_ = nullptr;
  QCheckBox *controlsAbsolute_ = nullptr;
  QCheckBox *statsOnStart_ = nullptr;
  QCheckBox *confirmQuit_ = nullptr;
  QMap<QString, QLineEdit *> presetResolution_;
  QMap<QString, QSpinBox *> presetFps_;
  QMap<QString, QSpinBox *> presetBitrate_;
  QMap<QString, QComboBox *> presetCodec_;
  QMap<QString, QCheckBox *> presetHdr_;
  QTextEdit *diagnosticsText_ = nullptr;
  QLabel *updateStatus_ = nullptr;
  QPushButton *updateDownload_ = nullptr;
  QPushButton *engineDownload_ = nullptr;
  QLabel *engineInfo_ = nullptr;
  QStringList errors_;

  OverlayWindow *overlay_ = nullptr;
  StatsCard *statsCard_ = nullptr;
  QTimer *sessionTimer_ = nullptr;
  QTimer *dockTimer_ = nullptr;
  bool lastDocked_ = false;
  bool showingOverlay_ = false;
  bool closing_ = false;

  QDialog *pairDialog_ = nullptr;
  QDialog *discoverDialog_ = nullptr;
  QListWidget *discoverList_ = nullptr;
  struct FoundHost { QString address; QString name; QString uid; };
  QList<FoundHost> discovered_;

  QNetworkAccessManager *network_ = nullptr;
  QString latestVersion_;
  QString latestAsset_;
  bool updateBusy_ = false;
};
