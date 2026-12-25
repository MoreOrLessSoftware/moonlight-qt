#pragma once

#include <QList>
#include <QString>

// The games in Playnite's library (https://playnite.link), read from its database file: a
// LiteDB 4 database, which holds each game as a BSON document. Playnite doesn't have to run.
// Windows only.
namespace PlayniteLibrary
{
    struct Game {
        QString id;             // Playnite's own (a GUID)
        QString name;
        QString installDir;
        QString steamAppId;     // for a game from its Steam library
    };

    // The installed ones that aren't hidden, or none without Playnite
    QList<Game> installedGames();

    // Playnite's executable, which handles playnite:// links, or empty
    QString executable();
}
