#include "hostgamesmodel.h"

#include "backend/nvhttp.h"

#include <QCollator>
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSettings>
#include <QThreadPool>
#include <QTimer>
#include <QtDebug>

#include <algorithm>
#include <tuple>

#define SER_GAME_LIBRARY "splitscreen/gamelibrary"

// The host gives its scripts 15 seconds
#define GAMES_TIMEOUT_MS 20000

// How long the host's scripts usually take, with some to spare
#define ASK_AGAIN_MS 3000

#define MAX_RECENT_GAMES 15

// Categories of our own, and the prefix for the host's
#define CATEGORY_ALL "all"
#define CATEGORY_RECENT "recent"
#define CATEGORY_FAVORITES "favorites"
#define CATEGORY_NONE "none"
#define CATEGORY_PREFIX "category:"

bool HostGame::operator==(const HostGame& other) const
{
    return std::tie(id, name, categories, favorite, lastPlayed) ==
            std::tie(other.id, other.name, other.categories, other.favorite, other.lastPlayed);
}

bool HostGameLibrary::operator==(const HostGameLibrary& other) const
{
    return std::tie(plugin, name, status, games) == std::tie(other.plugin, other.name, other.status, other.games);
}

bool HostGameLibrary::fromJson(const QByteArray& json, QVector<HostGameLibrary>& out)
{
    const QJsonDocument document = QJsonDocument::fromJson(json);
    if (!document.object().value("libraries").isArray()) {
        return false;
    }

    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);

    out.clear();
    const QJsonArray libraries = document.object().value("libraries").toArray();
    for (const QJsonValue& libraryValue : libraries) {
        const QJsonObject object = libraryValue.toObject();

        HostGameLibrary library;
        library.plugin = object.value("plugin").toString();
        library.name = object.value("name").toString(library.plugin);
        library.status = object.value("status").toString("ok");
        library.stale = object.value("stale").toBool();
        if (library.plugin.isEmpty()) {
            continue;
        }

        const QJsonArray games = object.value("games").toArray();
        for (const QJsonValue& gameValue : games) {
            const QJsonObject entry = gameValue.toObject();

            HostGame game;
            game.id = entry.value("id").toString();
            game.name = entry.value("name").toString();
            if (game.id.isEmpty() || game.name.isEmpty()) {
                continue;
            }
            const QJsonArray categories = entry.value("categories").toArray();
            for (const QJsonValue& category : categories) {
                if (!category.toString().isEmpty()) {
                    game.categories.append(category.toString());
                }
            }
            game.favorite = entry.value("favorite").toBool();
            game.lastPlayed = (qint64)entry.value("lastPlayed").toDouble();
            library.games.append(game);
        }
        std::sort(library.games.begin(), library.games.end(), [&collator](const HostGame& a, const HostGame& b) {
            return collator.compare(a.name, b.name) < 0;
        });
        out.append(library);
    }
    return true;
}

HostGamesModel::HostGamesModel(QObject* parent)
    : QAbstractListModel(parent),
      m_ComputerManager(nullptr),
      m_AppId(0),
      m_Token(0),
      m_AskAgain(false),
      m_State("none"),
      m_LibraryIndex(-1),
      m_Category(CATEGORY_ALL)
{
}

void HostGamesModel::load(ComputerManager* computerManager, const QString& computerUuid, int appId, bool refresh)
{
    if (computerUuid != m_ComputerUuid || appId != m_AppId) {
        clear();
    }
    m_ComputerManager = computerManager;
    m_ComputerUuid = computerUuid;
    m_AppId = appId;
    m_AskAgain = true;
    request(refresh);
}

void HostGamesModel::clear()
{
    // Drops the answer to come
    m_Token++;
    m_ComputerUuid.clear();
    m_AppId = 0;
    m_AskAgain = false;
    m_Libraries.clear();
    m_LibraryIndex = -1;
    emit librariesChanged();
    emit libraryIndexChanged();
    fillCategories();
    setState("none");
}

void HostGamesModel::request(bool refresh)
{
    NvComputer* computer = nullptr;
    const QVector<NvComputer*> computers = m_ComputerManager->getComputers();
    for (NvComputer* candidate : computers) {
        QReadLocker lock(&candidate->lock);
        if (candidate->uuid == m_ComputerUuid) {
            computer = candidate;
            break;
        }
    }

    const int token = ++m_Token;
    if (computer == nullptr) {
        setState("failed");
        return;
    }

    // Copied for the worker thread
    NvAddress address;
    uint16_t httpsPort;
    QSslCertificate serverCert;
    bool useTrueUid;
    {
        QReadLocker lock(&computer->lock);
        if (!computer->supportsGames) {
            lock.unlock();
            setState("unsupported");
            return;
        }
        address = computer->activeAddress;
        httpsPort = computer->activeHttpsPort;
        serverCert = computer->serverCert;
        useTrueUid = !computer->isNvidiaServerSoftware;
    }

    // A list we have stays while a new one is on its way, unless it was asked for
    if (refresh || m_State != "ready") {
        setState("loading");
    }

    const QString arguments = QString("appid=%1%2").arg(m_AppId).arg(refresh ? "&refresh=1" : "");
    QPointer<HostGamesModel> model(this);
    QThreadPool::globalInstance()->start([=]() {
        // Made on this thread, which runs its request
        NvHTTP http(address, httpsPort, serverCert, useTrueUid);
        QByteArray body;
        const int status = http.requestHttps("games", arguments, GAMES_TIMEOUT_MS, body);
        QVector<HostGameLibrary> libraries;
        const bool valid = status == 200 && HostGameLibrary::fromJson(body, libraries);

        QMetaObject::invokeMethod(QCoreApplication::instance(), [=]() {
            if (model) {
                model->handleAnswer(token, status, valid, libraries);
            }
        }, Qt::QueuedConnection);
    });
}

void HostGamesModel::handleAnswer(int token, int status, bool valid, const QVector<HostGameLibrary>& libraries)
{
    if (token != m_Token) {
        return;
    }
    if (!valid) {
        qWarning() << "Couldn't get the host's games: status" << status;
        setState("failed");
        return;
    }

    const QString plugin = library() != nullptr ? library()->plugin : QSettings().value(SER_GAME_LIBRARY).toString();
    bool stale = false;
    // The same list again must not move the one being looked through
    const bool changed = !(m_Libraries == libraries);
    m_Libraries = libraries;
    for (const HostGameLibrary& library : libraries) {
        qInfo() << "Host games:" << library.name << library.status << library.games.size() << (library.stale ? "(being updated)" : "");
        stale = stale || library.stale;
    }

    if (changed) {
        m_LibraryIndex = libraries.isEmpty() ? -1 : 0;
        for (int i = 0; i < libraries.size(); i++) {
            if (libraries[i].plugin == plugin) {
                m_LibraryIndex = i;
            }
        }
        emit librariesChanged();
        emit libraryIndexChanged();
        fillCategories();
    }
    setState("ready");

    if (stale && m_AskAgain) {
        m_AskAgain = false;
        QTimer::singleShot(ASK_AGAIN_MS, this, [this, token]() {
            if (token == m_Token) {
                request(false);
            }
        });
    }
}

void HostGamesModel::setState(const QString& state)
{
    if (m_State != state) {
        m_State = state;
        emit stateChanged();
    }
}

const HostGameLibrary* HostGamesModel::library() const
{
    return m_LibraryIndex >= 0 && m_LibraryIndex < m_Libraries.size() ? &m_Libraries[m_LibraryIndex] : nullptr;
}

const HostGameLibrary* HostGamesModel::library(const QString& plugin) const
{
    for (const HostGameLibrary& library : m_Libraries) {
        if (library.plugin == plugin) {
            return &library;
        }
    }
    return nullptr;
}

QVariantList HostGamesModel::libraries() const
{
    QVariantList list;
    for (const HostGameLibrary& library : m_Libraries) {
        list.append(QVariantMap {
            { "plugin", library.plugin },
            { "name", library.name },
            { "status", library.status },
        });
    }
    return list;
}

QVariantMap HostGamesModel::find(const QString& plugin, const QString& game) const
{
    const HostGameLibrary* from = library(plugin);
    if (from == nullptr) {
        return {};
    }

    const HostGame* found = nullptr;
    for (const HostGame& candidate : from->games) {
        if (candidate.id == game) {
            found = &candidate;
            break;
        }
        if (found == nullptr && candidate.name.compare(game, Qt::CaseInsensitive) == 0) {
            found = &candidate;
        }
    }
    if (found == nullptr) {
        return {};
    }
    return {
        { "plugin", plugin },
        { "id", found->id },
        { "name", found->name },
        { "library", from->name },
    };
}

QString HostGamesModel::commandName(const QString& plugin, const QString& gameId) const
{
    const QString name = find(plugin, gameId).value("name").toString();
    if (name.isEmpty()) {
        return gameId;
    }

    // The host looks for an ID first
    int matches = 0;
    for (const HostGame& game : library(plugin)->games) {
        if (game.id.compare(name, Qt::CaseInsensitive) == 0) {
            return gameId;
        }
        if (game.name.compare(name, Qt::CaseInsensitive) == 0) {
            matches++;
        }
    }
    return matches == 1 ? name : gameId;
}

void HostGamesModel::selectLibrary(const QString& plugin)
{
    for (int i = 0; i < m_Libraries.size(); i++) {
        if (m_Libraries[i].plugin == plugin) {
            selectCategory(i, CATEGORY_ALL);
        }
    }
}

void HostGamesModel::rememberLibrary(const QString& plugin) const
{
    QSettings().setValue(SER_GAME_LIBRARY, plugin);
}

int HostGamesModel::rowOf(const QString& plugin, const QString& gameId) const
{
    for (int i = 0; i < m_Rows.size(); i++) {
        if (m_Libraries[m_Rows[i].library].plugin == plugin && game(m_Rows[i]).id == gameId) {
            return i;
        }
    }
    return -1;
}

QVariantMap HostGamesModel::gameAt(int row) const
{
    if (row < 0 || row >= m_Rows.size()) {
        return {};
    }
    return find(m_Libraries[m_Rows[row].library].plugin, game(m_Rows[row]).id);
}

void HostGamesModel::selectCategory(int libraryIndex, const QString& category)
{
    if (libraryIndex < 0 || libraryIndex >= m_Libraries.size() ||
            (libraryIndex == m_LibraryIndex && category == m_Category && m_Search.isEmpty())) {
        return;
    }
    m_LibraryIndex = libraryIndex;
    m_Category = category;
    if (!m_Search.isEmpty()) {
        m_Search.clear();
        emit searchChanged();
    }
    emit libraryIndexChanged();
    emit categoryChanged();
    fillRows();
}

void HostGamesModel::setSearch(const QString& search)
{
    if (search != m_Search) {
        m_Search = search;
        emit searchChanged();
        fillRows();
    }
}

void HostGamesModel::fillCategories()
{
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);

    m_Categories.clear();
    for (int i = 0; i < m_Libraries.size(); i++) {
        const HostGameLibrary& from = m_Libraries[i];
        QMap<QString, int> counts;
        int recent = 0, favorites = 0, without = 0;
        for (const HostGame& game : from.games) {
            for (const QString& category : game.categories) {
                counts[category]++;
            }
            recent += game.lastPlayed > 0;
            favorites += game.favorite;
            without += game.categories.isEmpty();
        }

        auto add = [this, i](const QString& key, const QString& name, int count) {
            m_Categories.append(QVariantMap {
                { "library", i },
                { "top", key == CATEGORY_ALL },
                { "key", key },
                { "name", name },
                { "count", count },
            });
        };
        add(CATEGORY_ALL, from.name, from.games.size());
        if (recent > 0) {
            add(CATEGORY_RECENT, tr("Recent"), qMin(recent, MAX_RECENT_GAMES));
        }
        if (favorites > 0) {
            add(CATEGORY_FAVORITES, tr("Favorites"), favorites);
        }

        QStringList names = counts.keys();
        std::sort(names.begin(), names.end(), collator);
        for (const QString& name : names) {
            add(CATEGORY_PREFIX + name, name, counts[name]);
        }
        if (!names.isEmpty() && without > 0) {
            add(CATEGORY_NONE, tr("Uncategorized"), without);
        }
    }
    emit categoriesChanged();

    // A new list may not have the category
    const bool known = std::any_of(m_Categories.cbegin(), m_Categories.cend(), [this](const QVariant& entry) {
        const QVariantMap category = entry.toMap();
        return category.value("library").toInt() == m_LibraryIndex && category.value("key").toString() == m_Category;
    });
    if (!known && m_Category != CATEGORY_ALL) {
        m_Category = CATEGORY_ALL;
        emit categoryChanged();
    }
    fillRows();
}

void HostGamesModel::fillRows()
{
    beginResetModel();
    m_Rows.clear();
    const QString search = m_Search.trimmed();
    if (!search.isEmpty()) {
        for (int i = 0; i < m_Libraries.size(); i++) {
            for (int j = 0; j < m_Libraries[i].games.size(); j++) {
                if (m_Libraries[i].games[j].name.contains(search, Qt::CaseInsensitive)) {
                    m_Rows.append({ i, j });
                }
            }
        }
        // Stable, so a game in more than one library has them in their order
        QCollator collator;
        collator.setNumericMode(true);
        collator.setCaseSensitivity(Qt::CaseInsensitive);
        std::stable_sort(m_Rows.begin(), m_Rows.end(), [this, &collator](const Row& a, const Row& b) {
            return collator.compare(game(a).name, game(b).name) < 0;
        });
    }
    else if (const HostGameLibrary* from = library()) {
        const QString name = m_Category.startsWith(CATEGORY_PREFIX) ? m_Category.mid(qstrlen(CATEGORY_PREFIX)) : QString();
        for (int i = 0; i < from->games.size(); i++) {
            const HostGame& game = from->games[i];
            if ((m_Category == CATEGORY_RECENT && game.lastPlayed <= 0) ||
                    (m_Category == CATEGORY_FAVORITES && !game.favorite) ||
                    (m_Category == CATEGORY_NONE && !game.categories.isEmpty()) ||
                    (!name.isEmpty() && !game.categories.contains(name))) {
                continue;
            }
            m_Rows.append({ m_LibraryIndex, i });
        }
        if (m_Category == CATEGORY_RECENT) {
            std::stable_sort(m_Rows.begin(), m_Rows.end(), [this](const Row& a, const Row& b) {
                return game(a).lastPlayed > game(b).lastPlayed;
            });
            m_Rows.resize(qMin(m_Rows.size(), MAX_RECENT_GAMES));
        }
    }
    endResetModel();
}

QVariant HostGamesModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= m_Rows.size()) {
        return {};
    }

    const Row& row = m_Rows[index.row()];
    const HostGame& game = this->game(row);
    switch (role) {
    case NameRole:
        return game.name;
    case GameIdRole:
        return game.id;
    case CategoriesRole:
        return game.categories.join(", ");
    case FavoriteRole:
        return game.favorite;
    case PluginRole:
        return m_Libraries[row.library].plugin;
    case LibraryNameRole:
        return m_Libraries[row.library].name;
    default:
        return {};
    }
}

int HostGamesModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : m_Rows.size();
}

QHash<int, QByteArray> HostGamesModel::roleNames() const
{
    return {
        { NameRole, "name" },
        { GameIdRole, "gameId" },
        { CategoriesRole, "categoryNames" },
        { FavoriteRole, "favorite" },
        { PluginRole, "plugin" },
        { LibraryNameRole, "libraryName" },
    };
}
