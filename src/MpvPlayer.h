// mpvplayer.h

#pragma once

#include <QObject>
#include <QTimer>
#include <mpv/client.h>
#include <mpv/render.h>

class MpvPlayer : public QObject {
  Q_OBJECT;
  mpv_handle *mpv_ = nullptr;
  QTimer m_eventTimer;
  double m_fps = 0.0;
  int m_videoWidth = 0;
  int m_videoHeight = 0;
  bool m_hasAudio = false;
  uint64_t totalFrames = 0;
  uint64_t currentFrame = 0;

public:
  explicit MpvPlayer(QObject *parent = nullptr);
  mpv_handle *getHandle() const;
  double frameRate() const;
  uint64_t frameCount() const;
  uint64_t framePosition() const;
  int videoWidth() const;
  int videoHeight() const;
  bool hasAudio() const;

  bool loadFile(const QString &path);
  // bool playFile();
  // bool pauseFile();
  bool togglePause();
  bool setPaused(bool paused);
  bool isPaused() const;
  bool frameNext();
  bool framePrevious();
  bool seekToFrame(uint64_t frameNo);
  ~MpvPlayer();

signals:
  void framePositionChanged(uint64_t frame);
  void frameCountChanged(uint64_t count);
  void endOfFile();

private:
  void processEvents();
};
