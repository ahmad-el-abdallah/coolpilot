#pragma once

#include <QObject>
#include <QString>
#include <QVariantMap>

// The two file jobs of the pages, without a file dialog (that is a module of its own, and on Debian
// a package of its own): read a text file the person named, and save text into their Downloads folder.
class Files : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    // The file's text, or an empty string with `error` set. "~/" is the home folder. Only small text files.
    Q_INVOKABLE QVariantMap read(const QString &path) const;
    // Saves `text` as `name` in Downloads (never over a file already there) and returns {path} or {error}.
    Q_INVOKABLE QVariantMap saveDownload(const QString &name, const QString &text) const;
    // Lays `html` out on A4 pages and saves it as a PDF named `name` in Downloads (never over a file already there).
    // Returns {path} or {error}. Only the HTML that Qt's text engine knows: tables and simple styles.
    Q_INVOKABLE QVariantMap savePdf(const QString &name, const QString &html) const;
    // Puts text on the clipboard.
    Q_INVOKABLE void copy(const QString &text) const;
};
