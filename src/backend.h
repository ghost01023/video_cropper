// backend.h

#pragma once

#include <QObject>
#include <QUrl>

#include "MpvPlayer.h"
#include <qqmlintegration.h>
#include <qtmetamacros.h>

class Backend : public QObject {
  Q_OBJECT;
  QML_ELEMENT;

  Q_PROPERTY(QString title READ title WRITE setTitle NOTIFY titleChanged);

public:
  explicit Backend(QObject *parent = nullptr);

  QString title() const;
  MpvPlayer m_player;

  void setTitle(const QString &text);
  Q_INVOKABLE void openVideo();
  Q_INVOKABLE void openVideo(const QUrl &url);
  // Q_INVOKABLE void pauseFile();
  Q_INVOKABLE bool togglePause();
  Q_INVOKABLE bool frameNext();
  Q_INVOKABLE bool framePrevious();
  Q_INVOKABLE bool keyedFramePrevious();
  Q_INVOKABLE bool keyedFrameNext();
  Q_INVOKABLE bool seekToFrame(uint64_t frameNo);

signals:
  void titleChanged();

public slots:
  void buttonClicked();
  void buttonHovered();

private:
  QString m_title = "Hello";
};
