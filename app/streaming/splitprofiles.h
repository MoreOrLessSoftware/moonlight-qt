#pragma once

#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

// The saved split screens, which the GUI lists and "split <name>" starts. Each is a map with:
//   id, name
//   args     the split command's arguments after "split"
//   split    the setup page's own values, for editing it
//   sides    for the list: each side's uuid ("local" for this PC), host and title
namespace SplitProfiles
{
    // In the order they were added
    QVariantList all();
    QStringList names();

    // Empty if there's none
    QVariantMap get(const QString& id);
    QVariantMap find(const QString& name);      // in any case

    // Without what can't be typed as an argument
    QString cleanName(const QString& name);
    bool isNameTaken(const QString& name, const QString& exceptId = QString());

    // This name, with a number if it's taken
    QString freeName(const QString& name, const QString& exceptId = QString());

    // Adds it, or replaces the one with its id. Returns the id.
    QString save(QVariantMap profile);

    // Adds a copy after it, returning the copy's id
    QString duplicate(const QString& id);
    void remove(const QString& id);

    // The one the list has selected: the last one started, saved or copied
    QString lastId();
    void setLastId(const QString& id);
}
