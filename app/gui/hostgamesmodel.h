#pragma once

#include "backend/computermanager.h"

#include <QAbstractListModel>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

// A game the host can start in place of an app
struct HostGame
{
    QString id;
    QString name;
    QStringList categories;
    bool favorite = false;
    // In seconds since 1970, or 0 if it isn't known
    qint64 lastPlayed = 0;

    bool operator==(const HostGame& other) const;
};

// The games one of the host's plugins lists
struct HostGameLibrary
{
    // The plugin's ID, which its launch arguments go to
    QString plugin;
    QString name;
    // "ok", "failed" (its script) or "no_user" (nobody is signed in on the host)
    QString status;
    // The host is making a new list, so asking again soon gets it
    bool stale = false;
    QVector<HostGame> games;

    // Whether it would look the same, so whatever stale is
    bool operator==(const HostGameLibrary& other) const;

    // Reads the host's /games answer, returning false if it isn't one
    static bool fromJson(const QByteArray& json, QVector<HostGameLibrary>& out);
};

// The games a host's plugins can start in place of an app (Sunshine's /games), for the game
// chooser: the ones of one library, in one category, or the ones of every library that match
// a search
class HostGamesModel : public QAbstractListModel
{
    Q_OBJECT

    // "none", "loading", "ready", "unsupported" (the host is too old) or "failed"
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)

    // Maps with the plugin, name and status of each
    Q_PROPERTY(QVariantList libraries READ libraries NOTIFY librariesChanged)
    Q_PROPERTY(int libraryIndex READ libraryIndex NOTIFY libraryIndexChanged)

    // The libraries, each followed by its categories: maps with the library's index, whether
    // it's the library itself (all its games), and the key, name and count
    Q_PROPERTY(QVariantList categories READ categories NOTIFY categoriesChanged)
    Q_PROPERTY(QString category READ category NOTIFY categoryChanged)
    Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY searchChanged)

    enum Roles
    {
        NameRole = Qt::UserRole,
        GameIdRole,
        CategoriesRole,
        FavoriteRole,
        PluginRole,
        LibraryNameRole,
    };

public:
    explicit HostGamesModel(QObject* parent = nullptr);

    // Asks the host for the games for an app. refresh waits for new lists.
    Q_INVOKABLE void load(ComputerManager* computerManager, const QString& computerUuid, int appId, bool refresh);

    Q_INVOKABLE void clear();

    // A map with the plugin, id, name and library of a game by its ID or name, or an empty one
    Q_INVOKABLE QVariantMap find(const QString& plugin, const QString& game) const;

    // What to call a game on the command line: its name if no other has it, or its ID
    Q_INVOKABLE QString commandName(const QString& plugin, const QString& gameId) const;

    // The library whose game was chosen last, on any host, is the one to start with
    Q_INVOKABLE void selectLibrary(const QString& plugin);
    // Also ends the search, which is of every library
    Q_INVOKABLE void selectCategory(int libraryIndex, const QString& category);
    Q_INVOKABLE void rememberLibrary(const QString& plugin) const;

    Q_INVOKABLE int rowOf(const QString& plugin, const QString& gameId) const;

    // The game shown in a row, as find() gives it
    Q_INVOKABLE QVariantMap gameAt(int row) const;

    QString state() const { return m_State; }
    QVariantList libraries() const;
    int libraryIndex() const { return m_LibraryIndex; }
    QVariantList categories() const { return m_Categories; }
    QString category() const { return m_Category; }
    QString search() const { return m_Search; }
    void setSearch(const QString& search);

    QVariant data(const QModelIndex& index, int role) const override;
    int rowCount(const QModelIndex& parent) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void stateChanged();
    void librariesChanged();
    void libraryIndexChanged();
    void categoriesChanged();
    void categoryChanged();
    void searchChanged();

private:
    void request(bool refresh);
    void handleAnswer(int token, int status, bool valid, const QVector<HostGameLibrary>& libraries);
    void setState(const QString& state);
    void fillCategories();
    void fillRows();
    const HostGameLibrary* library() const;
    const HostGameLibrary* library(const QString& plugin) const;

    ComputerManager* m_ComputerManager;
    QString m_ComputerUuid;
    int m_AppId;
    // The last request's, as the answers to earlier ones are dropped
    int m_Token;
    // Whether to ask again when a list is being made again
    bool m_AskAgain;
    QString m_State;
    QVector<HostGameLibrary> m_Libraries;
    int m_LibraryIndex;
    QVariantList m_Categories;
    QString m_Category;
    QString m_Search;
    // The games shown, as the indexes of their library and in its games
    struct Row { int library; int game; };
    const HostGame& game(const Row& row) const { return m_Libraries[row.library].games[row.game]; }
    QVector<Row> m_Rows;
};
