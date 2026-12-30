#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QVector>

// A piece of a file: `length` bytes at `from` on the drive, or zeros when `from` is -1.
struct Run {
    qint64 from = 0;
    qint64 length = 0;
};

// One deleted file that was found.
struct Entry {
    // What is known before it is restored. None of these is a promise.
    //   Good: its space isn't used by another file, and it begins as its type should.
    //   Unknown: its space isn't used, but nothing about its type can be checked.
    //   Damaged: another file uses part of its space, or it doesn't begin as its type should.
    //   Lost: nothing but zeros, or CoolPilot's wipe marks: only the name is left.
    enum class State { Good, Unknown, Damaged, Lost };

    QString name;
    QString folder; // inside its filesystem, "" for the top
    qint64 size = 0;
    qint64 time = 0; // when it was last changed, seconds since 1970; 0 when not known
    State state = State::Unknown;
    bool named = true; // false: the name is made up
    QVector<Run> runs;
    QByteArray inlined;      // the contents of a tiny file, which NTFS keeps in its records
    qint64 volume = 0;       // where its filesystem begins on the drive
    qint64 compressedId = 0; // not 0: NTFS packed it, so The Sleuth Kit has to read it (by this number)

    qint64 place() const; // where it begins on the drive, -1 when it has no place of its own
    QJsonObject toJson() const;
    static Entry fromJson(const QJsonObject &json);
};

QString stateId(Entry::State state);
