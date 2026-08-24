// MpvPlayer.cpp

#include "MpvPlayer.h"
#include <QDebug>
#include <QFile>
#include <QObject>
// #include <ffmpeg4.4/libavformat/avformat.h>
// #include <ffmpeg4.4/libavformat/avformat.h>
extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
}
#include <qtypeinfo.h>
#include <stdexcept>

MpvPlayer::MpvPlayer(QObject *parent) : QObject(parent) {
  mpv_ = mpv_create();

  if (!mpv_) {
    qDebug() << "mpv_ = " << mpv_;
    throw std::runtime_error("Failed to create mpv instance.");
  }

  mpv_set_option_string(mpv_, "vo", "libmpv");

  // Hardware decoding
  mpv_set_option_string(mpv_, "hwdec", "auto-safe");

  // Keep aspect ratio
  mpv_set_option_string(mpv_, "keep-open", "yes");

  // Better seeking for editing
  mpv_set_option_string(mpv_, "hr-seek", "yes");

  // Disable built-in OSC/UI
  mpv_set_option_string(mpv_, "osc", "no");

  // Disable keyboard shortcuts
  mpv_set_option_string(mpv_, "input-default-bindings", "no");

  // Disable config file (~/.config/mpv/mpv.conf)
  mpv_set_option_string(mpv_, "config", "no");

  if (mpv_initialize(mpv_) < 0) {
    mpv_destroy(mpv_);
    mpv_ = nullptr;
    throw std::runtime_error("Failed to initialize mpv.");
  }

  // Observe properties
  mpv_observe_property(mpv_, 0, "time-pos", MPV_FORMAT_DOUBLE);
  mpv_observe_property(mpv_, 1, "duration", MPV_FORMAT_DOUBLE);
  mpv_observe_property(mpv_, 2, "pause", MPV_FORMAT_FLAG);

  // mpv_render_context_create(renderContext, mpv_, nullptr);
}

mpv_handle *MpvPlayer::getHandle() const { return mpv_; }

bool MpvPlayer::loadFile(const QString &path) {
  if (!mpv_)
    return false;

  if (!QFile::exists(path)) {
    qWarning() << "File does not exist:" << path;
    return false;
  }

  const QByteArray utf8 = path.toUtf8();

  const char *cmd[] = {"loadfile", utf8.constData(), nullptr};

  int err = mpv_command(mpv_, cmd);

  if (err < 0) {
    qWarning() << "mpv_command(loadfile) failed:" << mpv_error_string(err);
    return false;
  }

  AVFormatContext *fmt = nullptr;

  if (avformat_open_input(&fmt, path.toUtf8().constData(), nullptr, nullptr) <
      0)
    return false;

  avformat_find_stream_info(fmt, nullptr);

  AVStream *videoStream = nullptr;

  for (unsigned i = 0; i < fmt->nb_streams; ++i) {
    if (fmt->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
      videoStream = fmt->streams[i];
      break;
    }
  }

  if (!videoStream) {
    avformat_close_input(&fmt);
    return false;
  }

  AVRational fps = videoStream->avg_frame_rate;
  totalFrames = videoStream->nb_frames;
  m_fps = av_q2d(fps);
  qDebug() << "FPS: " << m_fps;
  qDebug() << "Total frames" << totalFrames;

  return true;
}

bool MpvPlayer::togglePause() {
  if (!mpv_)
    return false;

  const char *cmd[] = {"cycle", "pause", nullptr};
  qDebug() << "PAUSED|PLAYING";

  int err = mpv_command(mpv_, cmd);

  if (err < 0) {
    qWarning() << "Failed to toggle pause:" << mpv_error_string(err);
    return false;
  }

  return true;
}

bool MpvPlayer::seekToFrame(uint64_t frameNo) {
  if (!mpv_ || m_fps <= 0.0)
    return false;

  double seconds = static_cast<double>(frameNo) / m_fps;

  const QByteArray sec = QByteArray::number(seconds, 'f', 6);

  const char *cmd[] = {"seek", sec.constData(), "absolute", "exact", nullptr};

  int err = mpv_command(mpv_, cmd);

  if (err < 0) {
    qWarning() << "seek failed:" << mpv_error_string(err);
    return false;
  }

  qDebug() << "Seek till" << sec.constData();

  return true;
}

bool MpvPlayer::frameNext() {
  if (!mpv_)
    return false;

  const char *cmd[] = {"frame-step", nullptr};

  int err = mpv_command(mpv_, cmd);

  if (err < 0) {
    qWarning() << "frame-step failed:" << mpv_error_string(err);
    return false;
  }
  return true;
}

bool MpvPlayer::framePrevious() {
  if (!mpv_)
    return false;

  const char *cmd[] = {"frame-back-step", nullptr};

  int err = mpv_command(mpv_, cmd);

  if (err < 0) {
    qWarning() << "frame-back-step failed:" << mpv_error_string(err);
    return false;
  }

  return true;
}

bool MpvPlayer::keyedFrameNext() {}
bool MpvPlayer::keyedFramePrevious() {}

MpvPlayer::~MpvPlayer() {
  if (mpv_) {
    mpv_destroy(mpv_);
  }
}
