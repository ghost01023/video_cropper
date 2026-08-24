// mpvplayer.h

#pragma once

#include <QObject>
#include <mpv/client.h>
#include <mpv/render.h>

class MpvPlayer : public QObject {
  Q_OBJECT;
  mpv_handle *mpv_;
  mpv_render_context *renderContext;
  uint64_t m_fps = 0;
  uint64_t totalFrames = 0;

public:
  explicit MpvPlayer(QObject *parent = nullptr);
  mpv_handle *getHandle() const;

  bool loadFile(const QString &path);
  // bool playFile();
  // bool pauseFile();
  bool togglePause();
  bool frameNext();
  bool framePrevious();
  bool seekToFrame(uint64_t frameNo);
  bool keyedFrameNext();
  bool keyedFramePrevious();

  ~MpvPlayer();
};
