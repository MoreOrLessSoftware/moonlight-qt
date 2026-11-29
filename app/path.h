#pragma once

#include <QString>
#include <QFileInfo>

class Path
{
public:
    static QString getLogDir();
    // The log file this process writes, or empty when it doesn't write one
    static QString getLogFile();
    static void setLogFile(const QString& path);
    static QString getBoxArtCacheDir();
    static QString getQmlCacheDir();
    // Images imported as icons for the in-stream menu's custom commands, kept with the settings
    static QString getOverlayMenuIconDir();

    static QByteArray readDataFile(QString fileName);
    static void writeCacheFile(QString fileName, QByteArray data);
    static void deleteCacheFile(QString fileName);
    static QFileInfo getCacheFileInfo(QString fileName);

    // Only safe to use directly for Qt classes
    static QString getDataFilePath(QString fileName);

    static void initialize(bool portable);

private:
    static QString s_CacheDir;
    static QString s_LogDir;
    static QString s_LogFile;
    static QString s_BoxArtCacheDir;
    static QString s_QmlCacheDir;
    static QString s_OverlayMenuIconDir;
};
