#include "startstream.h"
#include "backend/computermanager.h"
#include "backend/computerseeker.h"
#include "streaming/session.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include <atomic>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#define COMPUTER_SEEK_TIMEOUT 30000
#define APP_SEEK_TIMEOUT 10000

namespace CliStartStream
{

namespace {

struct ControlState {
    std::mutex mutex;
    QJsonObject pending;
    bool restartPending { false };
    bool pastePending { false };
};

}

enum State {
    StateInit,
    StateSeekComputer,
    StateSeekApp,
    StateStartSession,
    StateFailure,
};

class Event
{
public:
    enum Type {
        AppQuitCompleted,
        AppQuitRequested,
        ComputerFound,
        ComputerUpdated,
        Executed,
        Timedout,
    };

    Event(Type type)
        : type(type), computerManager(nullptr), computer(nullptr) {}

    Type type;
    ComputerManager *computerManager;
    NvComputer *computer;
    QString errorMessage;
};

class LauncherPrivate
{
    Q_DECLARE_PUBLIC(Launcher)

public:
    LauncherPrivate(Launcher *q)
        : q_ptr(q), m_ComputerManager(nullptr), m_ComputerSeeker(nullptr), m_Computer(nullptr),
          m_TimeoutTimer(nullptr) {}

    void startControlThread()
    {
        auto state = m_Control;
        QObject *owner = q_ptr;
        std::thread([this, state, owner]() {
            std::string line;
            while (std::getline(std::cin, line)) {
                if (line.empty()) {
                    continue;
                }
                const QJsonDocument document = QJsonDocument::fromJson(QByteArray::fromStdString(line));
                if (!document.isObject()) {
                    continue;
                }
                const QJsonObject command = document.object();
                if (command.isEmpty()) {
                    continue;
                }
                {
                    std::lock_guard<std::mutex> lock(state->mutex);
                    if (command.contains(QStringLiteral("paste"))) {
                        if (!command.value(QStringLiteral("paste")).toBool(true)) {
                            continue;
                        }
                        state->pastePending = true;
                    } else {
                        for (auto it = command.begin(); it != command.end(); ++it) {
                            state->pending.insert(it.key(), it.value());
                        }
                        state->restartPending = true;
                    }
                }
                // Session and preference changes belong on the object's own
                // thread, where the session pointer cannot go stale under us.
                QMetaObject::invokeMethod(owner, [this]() { handleControl(); }, Qt::QueuedConnection);
            }
        }).detach();
    }

    void handleControl()
    {
        if (!m_Control) {
            return;
        }
        bool paste = false;
        bool restart = false;
        {
            std::lock_guard<std::mutex> lock(m_Control->mutex);
            paste = m_Control->pastePending;
            m_Control->pastePending = false;
            restart = m_Control->restartPending;
        }
        if (paste && m_Session) {
            QMetaObject::invokeMethod(m_Session.data(), "pasteClipboard", Qt::QueuedConnection);
        }
        if (restart && m_Session && !m_RestartRequested) {
            m_RestartRequested = true;
            m_Session->requestStop();
        }
    }

    bool takePendingSettings(QJsonObject *settings)
    {
        if (!m_Control) {
            return false;
        }
        std::lock_guard<std::mutex> lock(m_Control->mutex);
        if (!m_Control->restartPending) {
            return false;
        }
        *settings = m_Control->pending;
        m_Control->restartPending = false;
        return true;
    }

    bool restartPending() const
    {
        if (!m_Control) {
            return false;
        }
        std::lock_guard<std::mutex> lock(m_Control->mutex);
        return m_Control->restartPending;
    }

    void applyControlSettings(const QJsonObject &settings)
    {
        if (!m_Preferences) {
            return;
        }
        if (settings.contains(QStringLiteral("width"))) {
            m_Preferences->width = qBound(320, settings.value(QStringLiteral("width")).toInt(m_Preferences->width), 7680);
        }
        if (settings.contains(QStringLiteral("height"))) {
            m_Preferences->height = qBound(200, settings.value(QStringLiteral("height")).toInt(m_Preferences->height), 4320);
        }
        if (settings.contains(QStringLiteral("fps"))) {
            m_Preferences->fps = qBound(10, settings.value(QStringLiteral("fps")).toInt(m_Preferences->fps), 480);
        }
        if (settings.contains(QStringLiteral("bitrate"))) {
            m_Preferences->bitrateKbps = qBound(500, settings.value(QStringLiteral("bitrate")).toInt(m_Preferences->bitrateKbps), 500000);
        }
        if (settings.contains(QStringLiteral("hdr"))) {
            m_Preferences->enableHdr = settings.value(QStringLiteral("hdr")).toBool(m_Preferences->enableHdr);
        }
        if (settings.contains(QStringLiteral("codec"))) {
            const QString codec = settings.value(QStringLiteral("codec")).toString().toLower();
            if (codec == QLatin1String("h.264") || codec == QLatin1String("h264")) {
                m_Preferences->videoCodecConfig = StreamingPreferences::VCC_FORCE_H264;
            } else if (codec == QLatin1String("hevc") || codec == QLatin1String("h265")) {
                m_Preferences->videoCodecConfig = StreamingPreferences::VCC_FORCE_HEVC;
            } else if (codec == QLatin1String("av1")) {
                m_Preferences->videoCodecConfig = StreamingPreferences::VCC_FORCE_AV1;
            } else {
                m_Preferences->videoCodecConfig = StreamingPreferences::VCC_AUTO;
            }
        }
    }

    void startSession(QObject *owner)
    {
        Q_Q(Launcher);
        QJsonObject pending;
        if (takePendingSettings(&pending)) {
            applyControlSettings(pending);
        }
        m_RestartRequested = false;
        m_AppQuitRequested = false;
        Session *session = new Session(m_Computer, m_App, m_Preferences, m_StatusJson);
        m_Session = session;
        QObject::connect(session, &Session::readyForDeletion, owner, [owner, this]() {
            onSessionReadyForDeletion(owner);
        }, Qt::QueuedConnection);
        emit q->sessionCreated(m_App.name, session);
    }

    void onSessionReadyForDeletion(QObject *owner)
    {
        Q_Q(Launcher);
        m_Session = nullptr;
        QJsonObject pending;
        const bool restart = takePendingSettings(&pending);
        emit q->restartingChanged();
        if (!restart) {
            return;
        }
        applyControlSettings(pending);
        m_RestartRequested = false;
        QTimer::singleShot(700, owner, [owner, this]() {
            if (m_Computer) {
                startSession(owner);
            }
        });
    }

    void handleEvent(Event event)
    {
        Q_Q(Launcher);

        switch (event.type) {
        // Occurs when CliStartStreamSegue becomes visible and the UI calls launcher's execute()
        case Event::Executed:
            if (m_State == StateInit) {
                m_State = StateSeekComputer;
                m_ComputerManager = event.computerManager;

                m_ComputerSeeker = new ComputerSeeker(m_ComputerManager, m_ComputerName, q);
                q->connect(m_ComputerSeeker, &ComputerSeeker::computerFound,
                           q, &Launcher::onComputerFound);
                q->connect(m_ComputerSeeker, &ComputerSeeker::errorTimeout,
                           q, &Launcher::onTimeout);
                m_ComputerSeeker->start(COMPUTER_SEEK_TIMEOUT);

                q->connect(m_ComputerManager, &ComputerManager::computerStateChanged,
                           q, &Launcher::onComputerUpdated);
                q->connect(m_ComputerManager, &ComputerManager::quitAppCompleted,
                           q, &Launcher::onQuitAppCompleted);

                emit q->searchingComputer();
            }
            break;
        // Occurs when searched computer is found
        case Event::ComputerFound:
            if (m_State == StateSeekComputer) {
                if (event.computer->pairState == NvComputer::PS_PAIRED) {
                    m_State = StateSeekApp;
                    m_Computer = event.computer;
                    m_TimeoutTimer->start(APP_SEEK_TIMEOUT);
                    emit q->searchingApp();
                } else {
                    m_State = StateFailure;
                    QString msg = QObject::tr("Computer %1 has not been paired. "
                                              "Pair with it in Solstice before streaming.")
                            .arg(event.computer->name);
                    emit q->failed(msg);
                }
            }
            break;
        // Occurs when a computer is updated
        case Event::ComputerUpdated:
            if (m_State == StateSeekApp) {
                int index = getAppIndex();
                if (-1 != index) {
                    NvApp app = m_Computer->appList[index];
                    m_TimeoutTimer->stop();
                    if (isNotStreaming() || isStreamingApp(app)) {
                        m_State = StateStartSession;
                        m_App = app;
                        startSession(q);
                    } else if (!m_AppQuitRequested) {
                        m_AppQuitRequested = true;
                        emit q->appQuitRequired(getCurrentAppName());
                    }
                }
            }
            break;
        // Occurs when there was another app running on computer and user accepted quit
        // confirmation dialog
        case Event::AppQuitRequested:
            if (m_State == StateSeekApp) {
                m_ComputerManager->quitRunningApp(m_Computer);
            }
            break;
        // Occurs when the previous app quit has been completed, handles quitting errors if any
        // happened. ComputerUpdated event's handler handles session start when previous app has
        // quit.
        case Event::AppQuitCompleted:
            if (m_State == StateSeekApp && !event.errorMessage.isEmpty()) {
                m_State = StateFailure;
                emit q->failed(QObject::tr("Quitting app failed, reason: %1").arg(event.errorMessage));
            }
            break;
        // Occurs when computer or app search timed out
        case Event::Timedout:
            if (m_State == StateSeekComputer) {
                m_State = StateFailure;
                emit q->failed(QObject::tr("Failed to connect to %1").arg(m_ComputerName));
            }
            if (m_State == StateSeekApp) {
                m_State = StateFailure;
                emit q->failed(QObject::tr("Failed to find application %1").arg(m_AppName));
            }
            break;
        }
    }

    int getAppIndex() const
    {
        for (int i = 0; i < m_Computer->appList.length(); i++) {
            if (m_Computer->appList[i].name.toLower() == m_AppName.toLower()) {
                return i;
            }
        }
        return -1;
    }

    bool isNotStreaming() const
    {
        return m_Computer->currentGameId == 0;
    }

    bool isStreamingApp(NvApp app) const
    {
        return m_Computer->currentGameId == app.id;
    }

    QString getCurrentAppName() const
    {
        for (const NvApp& app : std::as_const(m_Computer->appList)) {
            if (m_Computer->currentGameId == app.id) {
                return app.name;
            }
        }
        return "<UNKNOWN>";
    }

    Launcher *q_ptr;
    QString m_ComputerName;
    QString m_AppName;
    StreamingPreferences *m_Preferences;
    bool m_StatusJson;
    NvApp m_App;
    std::shared_ptr<ControlState> m_Control;
    QPointer<Session> m_Session;
    bool m_RestartRequested { false };
    bool m_AppQuitRequested { false };
    ComputerManager *m_ComputerManager;
    ComputerSeeker *m_ComputerSeeker;
    NvComputer *m_Computer;
    State m_State;
    QTimer *m_TimeoutTimer;
};

Launcher::Launcher(QString computer, QString app,
                   StreamingPreferences* preferences, bool statusJson, bool controlStdin, QObject *parent)
    : QObject(parent),
      m_DPtr(new LauncherPrivate(this))
{
    Q_D(Launcher);
    d->m_ComputerName = computer;
    d->m_AppName = app;
    d->m_Preferences = preferences;
    d->m_StatusJson = statusJson;
    d->m_State = StateInit;
    if (controlStdin) {
        d->m_Control = std::make_shared<ControlState>();
        d->startControlThread();
    }
    d->m_TimeoutTimer = new QTimer(this);
    d->m_TimeoutTimer->setSingleShot(true);
    connect(d->m_TimeoutTimer, &QTimer::timeout,
            this, &Launcher::onTimeout);
}

Launcher::~Launcher()
{
}

void Launcher::execute(ComputerManager *manager)
{
    Q_D(Launcher);
    Event event(Event::Executed);
    event.computerManager = manager;
    d->handleEvent(event);
}

void Launcher::quitRunningApp()
{
    Q_D(Launcher);
    Event event(Event::AppQuitRequested);
    d->handleEvent(event);
}

bool Launcher::isExecuted() const
{
    Q_D(const Launcher);
    return d->m_State != StateInit;
}

bool Launcher::isRestarting() const
{
    Q_D(const Launcher);
    return d->restartPending();
}

void Launcher::onComputerFound(NvComputer *computer)
{
    Q_D(Launcher);
    Event event(Event::ComputerFound);
    event.computer = computer;
    d->handleEvent(event);
}

void Launcher::onComputerUpdated(NvComputer *computer)
{
    Q_D(Launcher);
    Event event(Event::ComputerUpdated);
    event.computer = computer;
    d->handleEvent(event);
}

void Launcher::onTimeout()
{
    Q_D(Launcher);
    Event event(Event::Timedout);
    d->handleEvent(event);
}

void Launcher::onQuitAppCompleted(QVariant error)
{
    Q_D(Launcher);
    Event event(Event::AppQuitCompleted);
    event.errorMessage = error.toString();
    d->handleEvent(event);
}

}
