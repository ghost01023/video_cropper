// mpvplayer.h

#pragma once

#include <QObject>
#include <QTimer>
#include <atomic>
#include <cstdint>
#include <mpv/client.h>

class MpvPlayer : public QObject {
  Q_OBJECT

public:
  explicit MpvPlayer(QObject *parent = nullptr);
  ~MpvPlayer() override;

  mpv_handle *getHandle() const;
  double frameRate() const;
  uint64_t frameCount() const;
  uint64_t framePosition() const;
  int videoWidth() const;
  int videoHeight() const;
  bool hasAudio() const;

  bool loadFile(const QString &path);
  bool togglePause();
  bool setPaused(bool paused);
  bool isPaused() const;
  bool refreshVideo();
  bool frameNext();
  bool framePrevious();
  bool seekToFrame(uint64_t frameNo, bool exact = true);

signals:
  void framePositionChanged(uint64_t frame);
  void frameCountChanged(uint64_t count);
  void endOfFile();

private slots:
  void processEvents();
  void onSeekFallbackTimeout();

private:
  static void onMpvWakeup(void *ctx);
  void dispatchSeek(uint64_t frameNo, bool exact);

  mpv_handle *mpv_ = nullptr;
  std::atomic<bool> m_wakeupQueued{false};
  QTimer m_seekFallbackTimer;

  double m_fps = 0.0;
  int m_videoWidth = 0;
  int m_videoHeight = 0;
  bool m_hasAudio = false;
  uint64_t totalFrames = 0;
  uint64_t currentFrame = 0;

  bool m_seekInFlight = false;
  bool m_hasPendingSeek = false;
  uint64_t m_pendingSeekFrame = 0;
  bool m_pendingSeekExact = true;
  uint64_t m_seekRequestId = 0;
  uint64_t m_inFlightSeekId = 0;
};
