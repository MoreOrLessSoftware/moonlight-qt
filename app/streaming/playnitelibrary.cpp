#include "playnitelibrary.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>
#include <QUuid>
#include <QVariantMap>
#include <QtEndian>

// LiteDB 4's file format: pages of this size, each with a header
#define PAGE_SIZE 4096
#define PAGE_HEADER_SIZE 25
#define DATA_PAGE 4
#define EXTEND_PAGE 5
#define NO_PAGE 0xFFFFFFFF
#define FILE_VERSION_OFFSET 52
#define FILE_VERSION 7

// Deeper documents than Playnite has are corrupt
#define MAX_BSON_DEPTH 16

// Playnite's ID for its Steam library plugin
#define STEAM_PLUGIN_ID "cb91dfc9-b977-43bf-8e70-55f46e410fab"

namespace {

// Reads within the data only: the file can be in the middle of a write, or damaged
class Reader
{
public:
    Reader(const QByteArray& data, qsizetype position, qsizetype end)
        : m_Data(data), m_Position(position), m_End(qMin(end, data.size())), m_Ok(position >= 0 && position <= m_End) {}

    template<typename T> T number()
    {
        if (!has(sizeof(T))) {
            return T();
        }
        T value = qFromLittleEndian<T>(m_Data.constData() + m_Position);
        m_Position += sizeof(T);
        return value;
    }

    QByteArray bytes(qsizetype count)
    {
        if (!has(count)) {
            return QByteArray();
        }
        QByteArray value = m_Data.mid(m_Position, count);
        m_Position += count;
        return value;
    }

    QByteArray zeroTerminated()
    {
        qsizetype end = m_Ok ? m_Data.indexOf('\0', m_Position) : -1;
        if (end < 0 || end >= m_End) {
            m_Ok = false;
            return QByteArray();
        }
        QByteArray value = m_Data.mid(m_Position, end - m_Position);
        m_Position = end + 1;
        return value;
    }

    qsizetype position() const { return m_Position; }
    bool ok() const { return m_Ok; }
    void fail() { m_Ok = false; }

private:
    bool has(qsizetype count)
    {
        m_Ok = m_Ok && count >= 0 && count <= m_End - m_Position;
        return m_Ok;
    }

    const QByteArray& m_Data;
    qsizetype m_Position;
    qsizetype m_End;
    bool m_Ok;
};

struct PageHeader {
    quint8 type;
    quint32 next;
    quint16 itemCount;
};

}

// The document's strings, booleans and GUIDs. Whatever else it has is only skipped.
static QVariantMap readBson(Reader& reader, int depth = 0)
{
    QVariantMap document;
    qsizetype start = reader.position();
    qint32 size = reader.number<qint32>();
    if (size < 5 || depth > MAX_BSON_DEPTH) {
        reader.fail();
        return document;
    }

    while (reader.ok() && reader.position() < start + size - 1) {
        quint8 type = reader.number<quint8>();
        QString key = QString::fromUtf8(reader.zeroTerminated());
        switch (type) {
        case 0x01:  // double
        case 0x09:  // date
        case 0x12:  // 64-bit integer
            reader.bytes(8);
            break;
        case 0x02: {
            QByteArray text = reader.bytes(reader.number<qint32>());
            text.chop(1);
            document[key] = QString::fromUtf8(text);
            break;
        }
        case 0x03:  // document
        case 0x04:  // array
            readBson(reader, depth + 1);
            break;
        case 0x05: {
            qint32 length = reader.number<qint32>();
            quint8 subtype = reader.number<quint8>();
            QByteArray binary = reader.bytes(length);
            if ((subtype == 3 || subtype == 4) && binary.size() == 16) {
                // As .NET lays a GUID out: the first three fields little endian
                auto bytes = (const uchar*)binary.constData();
                QUuid guid(qFromLittleEndian<quint32>(bytes), qFromLittleEndian<quint16>(bytes + 4),
                           qFromLittleEndian<quint16>(bytes + 6), bytes[8], bytes[9], bytes[10], bytes[11],
                           bytes[12], bytes[13], bytes[14], bytes[15]);
                document[key] = guid.toString(QUuid::WithoutBraces);
            }
            break;
        }
        case 0x07:  // object ID
            reader.bytes(12);
            break;
        case 0x08:
            document[key] = reader.number<quint8>() != 0;
            break;
        case 0x0A:  // null
        case 0x7F:  // the largest key
        case 0xFF:  // the smallest key
            break;
        case 0x10:  // 32-bit integer
            reader.bytes(4);
            break;
        case 0x13:  // decimal
            reader.bytes(16);
            break;
        default:
            reader.fail();
            break;
        }
    }
    reader.number<quint8>();    // the document's end
    return document;
}

static PageHeader readPageHeader(const QByteArray& file, qsizetype offset)
{
    Reader reader(file, offset, offset + PAGE_SIZE);
    PageHeader header;
    reader.number<quint32>();   // its number
    header.type = reader.number<quint8>();
    reader.number<quint32>();   // the previous page
    header.next = reader.number<quint32>();
    header.itemCount = reader.number<quint16>();
    if (!reader.ok()) {
        header = { 0, NO_PAGE, 0 };
    }
    return header;
}

static QList<QVariantMap> readDocuments(const QByteArray& file)
{
    QList<QVariantMap> documents;
    const qsizetype pageCount = file.size() / PAGE_SIZE;
    for (qsizetype page = 0; page < pageCount; page++) {
        const qsizetype offset = page * PAGE_SIZE;
        PageHeader header = readPageHeader(file, offset);
        if (header.type != DATA_PAGE) {
            continue;
        }

        Reader blocks(file, offset + PAGE_HEADER_SIZE, offset + PAGE_SIZE);
        for (int i = 0; i < header.itemCount && blocks.ok(); i++) {
            blocks.number<quint16>();   // its index
            quint32 extendPage = blocks.number<quint32>();
            QByteArray data = blocks.bytes(blocks.number<quint16>());

            // A larger document goes on in a chain of pages of its own, whose item count is
            // how many bytes each has
            for (qsizetype read = 0; extendPage != NO_PAGE && read < pageCount; read++) {
                qsizetype extendOffset = (qsizetype)extendPage * PAGE_SIZE;
                PageHeader extend = readPageHeader(file, extendOffset);
                if (extend.type != EXTEND_PAGE) {
                    break;
                }
                data.append(file.mid(extendOffset + PAGE_HEADER_SIZE, qMin<int>(extend.itemCount, PAGE_SIZE - PAGE_HEADER_SIZE)));
                extendPage = extend.next;
            }

            Reader reader(data, 0, data.size());
            QVariantMap document = readBson(reader);
            if (reader.ok()) {
                documents.append(document);
            }
        }
    }
    return documents;
}

QString PlayniteLibrary::executable()
{
#ifdef Q_OS_WIN32
    // The handler of its links: "<executable>" --uridata "%1"
    QString command = QSettings("HKEY_CURRENT_USER\\Software\\Classes\\playnite\\shell\\open\\command",
                                QSettings::NativeFormat).value(".").toString();
    QRegularExpressionMatch match = QRegularExpression("^\"([^\"]+)\"").match(command);
    QString path = match.captured(1);
    return QFile::exists(path) ? path : QString();
#else
    return QString();
#endif
}

QList<PlayniteLibrary::Game> PlayniteLibrary::installedGames()
{
    QList<Game> games;
    QString playnite = executable();
    if (playnite.isEmpty()) {
        return games;
    }

    // A portable install keeps its data beside its executable, and an installed one in the
    // user's profile
    QString programDir = QFileInfo(playnite).absolutePath();
    QString dataDir = programDir;
    if (!QFile::exists(dataDir + "/config.json")) {
        dataDir = QDir::fromNativeSeparators(qEnvironmentVariable("APPDATA")) + "/Playnite";
    }
    QString library = dataDir + "/library";
    QFile config(dataDir + "/config.json");
    if (config.open(QIODevice::ReadOnly)) {
        QString path = QJsonDocument::fromJson(config.readAll()).object().value("DatabasePath").toString();
        if (!path.isEmpty()) {
            path.replace("{PlayniteDir}", programDir, Qt::CaseInsensitive);
            path.replace("%AppData%", qEnvironmentVariable("APPDATA"), Qt::CaseInsensitive);
            library = QDir(dataDir).absoluteFilePath(QDir::fromNativeSeparators(path));
        }
    }

    QFile database(library + "/games.db");
    if (!database.open(QIODevice::ReadOnly)) {
        qWarning() << "Unable to read Playnite's library:" << database.fileName() << database.errorString();
        return games;
    }
    QByteArray file = database.readAll();
    if (file.size() < PAGE_SIZE || !file.left(PAGE_SIZE).contains("** This is a LiteDB file **") ||
            file.at(FILE_VERSION_OFFSET) != FILE_VERSION) {
        qWarning() << "Playnite's library has a format we don't know";
        return games;
    }

    for (const QVariantMap& document : readDocuments(file)) {
        Game game;
        game.id = document.value("_id").toString();
        game.name = document.value("Name").toString();
        game.installDir = document.value("InstallDirectory").toString();
        game.installDir.replace("{PlayniteDir}", programDir, Qt::CaseInsensitive);
        if (document.value("PluginId").toString() == STEAM_PLUGIN_ID) {
            game.steamAppId = document.value("GameId").toString();
        }
        if (document.value("IsInstalled").toBool() && !document.value("Hidden").toBool() &&
                !game.id.isEmpty() && !game.name.isEmpty() && !game.installDir.isEmpty()) {
            games.append(game);
        }
    }
    return games;
}
