#pragma once

#include <QObject>
#include <QUrl>

// Open and save dialogs for OPML files. The app uses the XDG desktop portal
// (PortalFilePicker); tests inject a fake.
class FilePicker : public QObject {
    Q_OBJECT

public:
    explicit FilePicker(QObject *parent = nullptr) : QObject(parent) {}
    virtual ~FilePicker() = default;

    virtual void openOpml() = 0;
    virtual void saveOpml(const QUrl &suggestedUrl) = 0;

signals:
    void openSelected(const QUrl &url);
    void saveSelected(const QUrl &url);
    void failed(const QString &message);
};
