#include "splitprofiles.h"

#include <QSettings>
#include <QUuid>

#define SER_PROFILES "splitscreen/profiles"
#define SER_LAST_PROFILE "splitscreen/lastprofile"

namespace SplitProfiles
{

static int indexOf(const QVariantList& profiles, const QString& id)
{
    for (int i = 0; i < profiles.size(); i++) {
        if (!id.isEmpty() && profiles[i].toMap().value("id").toString() == id) {
            return i;
        }
    }
    return -1;
}

static void store(const QVariantList& profiles)
{
    QSettings().setValue(SER_PROFILES, profiles);
}

QVariantList all()
{
    return QSettings().value(SER_PROFILES).toList();
}

QStringList names()
{
    QStringList list;
    const QVariantList profiles = all();
    for (const QVariant& profile : profiles) {
        list.append(profile.toMap().value("name").toString());
    }
    return list;
}

QVariantMap get(const QString& id)
{
    const QVariantList profiles = all();
    return profiles.value(indexOf(profiles, id)).toMap();
}

QVariantMap find(const QString& name)
{
    const QVariantList profiles = all();
    for (const QVariant& profile : profiles) {
        if (profile.toMap().value("name").toString().compare(cleanName(name), Qt::CaseInsensitive) == 0) {
            return profile.toMap();
        }
    }
    return QVariantMap();
}

QString cleanName(const QString& name)
{
    QString clean = name.simplified();
    clean.remove('"');
    while (clean.startsWith('-') || clean.startsWith(' ')) {
        clean.remove(0, 1);
    }
    while (clean.endsWith('\\') || clean.endsWith(' ')) {
        clean.chop(1);
    }
    return clean;
}

bool isNameTaken(const QString& name, const QString& exceptId)
{
    const QVariantMap profile = find(name);
    return !profile.isEmpty() && profile.value("id").toString() != exceptId;
}

QString freeName(const QString& name, const QString& exceptId)
{
    const QString base = cleanName(name);
    QString free = base;
    for (int i = 2; isNameTaken(free, exceptId); i++) {
        free = QString("%1 (%2)").arg(base).arg(i);
    }
    return free;
}

QString save(QVariantMap profile)
{
    profile["name"] = cleanName(profile.value("name").toString());

    QVariantList profiles = all();
    int index = indexOf(profiles, profile.value("id").toString());
    if (index >= 0) {
        profiles[index] = profile;
    }
    else {
        profile["id"] = QUuid::createUuid().toString(QUuid::WithoutBraces);
        profiles.append(profile);
    }
    store(profiles);
    return profile.value("id").toString();
}

QString duplicate(const QString& id)
{
    QVariantList profiles = all();
    int index = indexOf(profiles, id);
    if (index < 0) {
        return QString();
    }
    QVariantMap copy = profiles[index].toMap();
    copy["id"] = QUuid::createUuid().toString(QUuid::WithoutBraces);
    copy["name"] = freeName(copy.value("name").toString());
    profiles.insert(index + 1, copy);
    store(profiles);
    return copy.value("id").toString();
}

void remove(const QString& id)
{
    QVariantList profiles = all();
    int index = indexOf(profiles, id);
    if (index >= 0) {
        profiles.removeAt(index);
        store(profiles);
    }
}

QString lastId()
{
    return QSettings().value(SER_LAST_PROFILE).toString();
}

void setLastId(const QString& id)
{
    QSettings().setValue(SER_LAST_PROFILE, id);
}

}
