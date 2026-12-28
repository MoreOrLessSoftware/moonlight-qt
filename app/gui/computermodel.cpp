#include "computermodel.h"

#include <QSettings>
#include <QThreadPool>
#include <QUrl>

#define SER_LASTPCUUID "lastpcuuid"

ComputerModel::ComputerModel(QObject* object)
    : QAbstractListModel(object) {}

void ComputerModel::initialize(ComputerManager* computerManager)
{
    m_ComputerManager = computerManager;
    connect(m_ComputerManager, &ComputerManager::computerStateChanged,
            this, &ComputerModel::handleComputerStateChanged);
    connect(m_ComputerManager, &ComputerManager::pairingCompleted,
            this, &ComputerModel::handlePairingCompleted);

    m_Computers = m_ComputerManager->getComputers();
}

QVariant ComputerModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid()) {
        return QVariant();
    }

    Q_ASSERT(index.row() < m_Computers.count());

    NvComputer* computer = m_Computers[index.row()];
    QReadLocker lock(&computer->lock);

    switch (role) {
    case NameRole:
        return computer->name;
    case OnlineRole:
        return computer->state == NvComputer::CS_ONLINE;
    case PairedRole:
        return computer->pairState == NvComputer::PS_PAIRED;
    case BusyRole:
        return computer->currentGameId != 0;
    case WakeableRole:
        return !computer->macAddress.isEmpty();
    case StatusUnknownRole:
        return computer->state == NvComputer::CS_UNKNOWN;
    case ServerSupportedRole:
        return computer->isSupportedServerVersion;
    case DetailsRole: {
        QString state, pairState;

        switch (computer->state) {
        case NvComputer::CS_ONLINE:
            state = tr("Online");
            break;
        case NvComputer::CS_OFFLINE:
            state = tr("Offline");
            break;
        default:
            state = tr("Unknown");
            break;
        }

        switch (computer->pairState) {
        case NvComputer::PS_PAIRED:
            pairState = tr("Paired");
            break;
        case NvComputer::PS_NOT_PAIRED:
            pairState = tr("Unpaired");
            break;
        default:
            pairState = tr("Unknown");
            break;
        }

        return tr("Name: %1").arg(computer->name) + '\n' +
               tr("Status: %1").arg(state) + '\n' +
               tr("Host Software: %1").arg(computer->hostSoftware.isEmpty() ? tr("Unknown") : computer->hostSoftware) + '\n' +
               tr("Active Address: %1").arg(computer->activeAddress.toString()) + '\n' +
               tr("UUID: %1").arg(computer->uuid) + '\n' +
               tr("Local Address: %1").arg(computer->localAddress.toString()) + '\n' +
               tr("Remote Address: %1").arg(computer->remoteAddress.toString()) + '\n' +
               tr("IPv6 Address: %1").arg(computer->ipv6Address.toString()) + '\n' +
               tr("Manual Address: %1").arg(computer->manualAddress.toString()) + '\n' +
               tr("MAC Address: %1").arg(computer->macAddress.isEmpty() ? tr("Unknown") : QString(computer->macAddress.toHex(':'))) + '\n' +
               tr("Pair State: %1").arg(pairState) + '\n' +
               tr("Running Game ID: %1").arg(computer->state == NvComputer::CS_ONLINE ? QString::number(computer->currentGameId) : tr("Unknown")) + '\n' +
               tr("HTTPS Port: %1").arg(computer->state == NvComputer::CS_ONLINE ? QString::number(computer->activeHttpsPort) : tr("Unknown"));
    }
    case InfoRole: {
        // The line under the name: what it runs, where it is, and the codecs it streams with
        QStringList info;
        if (!computer->hostSoftware.isEmpty()) {
            info.append(computer->hostSoftware);
        }

        for (const NvAddress& address : { computer->activeAddress, computer->localAddress, computer->manualAddress,
                                          computer->remoteAddress, computer->ipv6Address }) {
            if (!address.isNull()) {
                info.append(address.address());
                break;
            }
        }

        // Only known once it has answered
        if (computer->serverCodecModeSupport != 0) {
            QStringList codecs;
            if (computer->serverCodecModeSupport & SCM_MASK_H264) {
                codecs.append("H.264");
            }
            if (computer->serverCodecModeSupport & SCM_MASK_HEVC) {
                codecs.append("HEVC");
            }
            if (computer->serverCodecModeSupport & SCM_MASK_AV1) {
                codecs.append("AV1");
            }
            if (computer->serverCodecModeSupport & SCM_MASK_PYROWAVE) {
                codecs.append("PyroWave");
            }
            info.append(codecs.join(", "));
        }
        return info.join("   |   ");
    }
    case RunningAppRole:
        if (computer->state != NvComputer::CS_ONLINE || computer->currentGameId == 0) {
            return QString();
        }
        for (const NvApp& app : computer->appList) {
            if (app.id == computer->currentGameId) {
                return app.name;
            }
        }
        return tr("an app");
    case DirectLaunchAppRole:
    case DirectLaunchRunningRole:
        // The app that starts when the PC is opened (see AppModel::getDirectLaunchAppIndex())
        for (const NvApp& app : computer->appList) {
            if (app.directLaunch && !app.hidden) {
                return role == DirectLaunchAppRole ? QVariant(app.name) : QVariant(app.id == computer->currentGameId);
            }
        }
        return role == DirectLaunchAppRole ? QVariant(QString()) : QVariant(false);
    case WebConsoleUrlRole: {
        // Sunshine and the hosts based on it have it one port above the one for HTTP.
        // GeForce Experience has none.
        if (computer->state != NvComputer::CS_ONLINE || computer->isNvidiaServerSoftware || computer->activeAddress.isNull()) {
            return QString();
        }
        QUrl url;
        url.setScheme("https");
        url.setHost(computer->activeAddress.address());
        url.setPort(computer->activeAddress.port() + 1);
        return url.toString();
    }
    default:
        return QVariant();
    }
}

int ComputerModel::rowCount(const QModelIndex& parent) const
{
    // We should not return a count for valid index values,
    // only the parent (which will not have a "valid" index).
    if (parent.isValid()) {
        return 0;
    }

    return m_Computers.count();
}

QHash<int, QByteArray> ComputerModel::roleNames() const
{
    QHash<int, QByteArray> names;

    names[NameRole] = "name";
    names[OnlineRole] = "online";
    names[PairedRole] = "paired";
    names[BusyRole] = "busy";
    names[WakeableRole] = "wakeable";
    names[StatusUnknownRole] = "statusUnknown";
    names[ServerSupportedRole] = "serverSupported";
    names[DetailsRole] = "details";
    names[InfoRole] = "info";
    names[RunningAppRole] = "runningApp";
    names[DirectLaunchAppRole] = "directLaunchApp";
    names[DirectLaunchRunningRole] = "directLaunchRunning";
    names[WebConsoleUrlRole] = "webConsoleUrl";

    return names;
}

Session* ComputerModel::createSessionForCurrentGame(int computerIndex)
{
    Q_ASSERT(computerIndex < m_Computers.count());

    NvComputer* computer = m_Computers[computerIndex];

    // We must currently be streaming a game to use this function
    Q_ASSERT(computer->currentGameId != 0);

    for (NvApp& app : computer->appList) {
        if (app.id == computer->currentGameId) {
            return new Session(computer, app);
        }
    }

    // We have a current running app but it's not in our app list
    Q_ASSERT(false);
    return nullptr;
}

void ComputerModel::deleteComputer(int computerIndex)
{
    Q_ASSERT(computerIndex < m_Computers.count());

    beginRemoveRows(QModelIndex(), computerIndex, computerIndex);

    // m_Computer[computerIndex] will be deleted by this call
    m_ComputerManager->deleteHost(m_Computers[computerIndex]);

    // Remove the now invalid item
    m_Computers.removeAt(computerIndex);

    endRemoveRows();
}

class DeferredWakeHostTask : public QRunnable
{
public:
    DeferredWakeHostTask(NvComputer* computer)
        : m_Computer(computer) {}

    void run()
    {
        m_Computer->wake();
    }

private:
    NvComputer* m_Computer;
};

void ComputerModel::wakeComputer(int computerIndex)
{
    Q_ASSERT(computerIndex < m_Computers.count());

    DeferredWakeHostTask* wakeTask = new DeferredWakeHostTask(m_Computers[computerIndex]);
    QThreadPool::globalInstance()->start(wakeTask);
}

void ComputerModel::renameComputer(int computerIndex, QString name)
{
    Q_ASSERT(computerIndex < m_Computers.count());

    m_ComputerManager->renameHost(m_Computers[computerIndex], name);
}

QString ComputerModel::generatePinString()
{
    return m_ComputerManager->generatePinString();
}

class DeferredTestConnectionTask : public QObject, public QRunnable
{
    Q_OBJECT
public:
    void run()
    {
        unsigned int portTestResult = LiTestClientConnectivity("qt.conntest.moonlight-stream.org", 443, ML_PORT_FLAG_ALL);
        if (portTestResult == ML_TEST_RESULT_INCONCLUSIVE) {
            emit connectionTestCompleted(-1, QString());
        }
        else {
            char blockedPorts[512];
            LiStringifyPortFlags(portTestResult, "\n", blockedPorts, sizeof(blockedPorts));
            emit connectionTestCompleted(portTestResult, QString(blockedPorts));
        }
    }

signals:
    void connectionTestCompleted(int result, QString blockedPorts);
};

void ComputerModel::testConnectionForComputer(int)
{
    DeferredTestConnectionTask* testConnectionTask = new DeferredTestConnectionTask();
    QObject::connect(testConnectionTask, &DeferredTestConnectionTask::connectionTestCompleted,
                     this, &ComputerModel::connectionTestCompleted);
    QThreadPool::globalInstance()->start(testConnectionTask);
}

void ComputerModel::pairComputer(int computerIndex, QString pin)
{
    Q_ASSERT(computerIndex < m_Computers.count());

    m_ComputerManager->pairHost(m_Computers[computerIndex], pin);
}

void ComputerModel::handlePairingCompleted(NvComputer*, QString error)
{
    emit pairingCompleted(error.isEmpty() ? QVariant() : error);
}

void ComputerModel::handleComputerStateChanged(NvComputer* computer)
{
    QVector<NvComputer*> newComputerList = m_ComputerManager->getComputers();

    // Reset the model if the structural layout of the list has changed
    if (m_Computers != newComputerList) {
        beginResetModel();
        m_Computers = newComputerList;
        endResetModel();
    }
    else {
        // Let the view know that this specific computer changed
        int index = m_Computers.indexOf(computer);
        emit dataChanged(createIndex(index, 0), createIndex(index, 0));
    }
}

void ComputerModel::setLastComputerUuid(const QString& uuid)
{
    QSettings settings;
    if (settings.value(SER_LASTPCUUID).toString() != uuid) {
        settings.setValue(SER_LASTPCUUID, uuid);
    }
}

int ComputerModel::getLastComputerIndex()
{
    QString uuid = QSettings().value(SER_LASTPCUUID).toString();
    if (uuid.isEmpty()) {
        return -1;
    }

    for (int i = 0; i < m_Computers.count(); i++) {
        NvComputer* computer = m_Computers[i];
        QReadLocker lock(&computer->lock);

        if (computer->uuid == uuid) {
            if (computer->state == NvComputer::CS_OFFLINE ||
                    computer->pairState == NvComputer::PS_NOT_PAIRED ||
                    !computer->isSupportedServerVersion) {
                return -1;
            }

            return i;
        }
    }

    return -1;
}

QString ComputerModel::getComputerName(int computerIndex)
{
    Q_ASSERT(computerIndex < m_Computers.count());

    NvComputer* computer = m_Computers[computerIndex];
    QReadLocker lock(&computer->lock);
    return computer->name;
}

QString ComputerModel::getComputerUuid(int computerIndex)
{
    if (computerIndex < 0 || computerIndex >= m_Computers.count()) {
        return QString();
    }

    NvComputer* computer = m_Computers[computerIndex];
    QReadLocker lock(&computer->lock);
    return computer->uuid;
}

#include "computermodel.moc"
