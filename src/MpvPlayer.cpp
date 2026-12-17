// MpvPlayer.cpp

#include "MpvPlayer.h"
#include <QDebug>
#include <QFile>
#include <QObject>
#include <algorithm>
#include <cmath>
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
  connect(&m_eventTimer, &QTimer::timeout, this, &MpvPlayer::processEvents);
  m_eventTimer.start(10);
}

mpv_handle *MpvPlayer::getHandle() const { return mpv_; }
double MpvPlayer::frameRate() const { return m_fps; }
uint64_t MpvPlayer::frameCount() const { return totalFrames; }
uint64_t MpvPlayer::framePosition() const { return currentFrame; }
int MpvPlayer::videoWidth() const { return m_videoWidth; }
int MpvPlayer::videoHeight() const { return m_videoHeight; }
bool MpvPlayer::hasAudio() const { return m_hasAudio; }

void MpvPlayer::processEvents() {
  if (!mpv_)
    return;

  while (true) {
    mpv_event *event = mpv_wait_event(mpv_, 0);
    if (event->event_id == MPV_EVENT_NONE)
      break;

    if (event->event_id == MPV_EVENT_END_FILE) {
      emit endOfFile();
      continue;
    }

    if (event->event_id != MPV_EVENT_PROPERTY_CHANGE || !event->data)
      continue;

    auto *property = static_cast<mpv_event_property *>(event->data);
    if (qstrcmp(property->name, "time-pos") == 0 &&
        property->format == MPV_FORMAT_DOUBLE && property->data && m_fps > 0) {
      const auto seconds = *static_cast<double *>(property->data);
      const auto frame = static_cast<uint64_t>(
          std::max(0.0, std::round(seconds * m_fps)));
      if (frame != currentFrame) {
        currentFrame = frame;
        emit framePositionChanged(currentFrame);
      }
    }
  }
}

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
  const QByteArray encodedPath = path.toUtf8();
  if (avformat_open_input(&fmt, encodedPath.constData(), nullptr, nullptr) < 0)
    return false;

  if (avformat_find_stream_info(fmt, nullptr) < 0) {
    avformat_close_input(&fmt);
    return false;
  }

  AVStream *videoStream = nullptr;
  m_hasAudio = false;

  for (unsigned i = 0; i < fmt->nb_streams; ++i) {
    if (fmt->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
      videoStream = fmt->streams[i];
    } else if (fmt->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
      m_hasAudio = true;
    }
  }

  if (!videoStream) {
    avformat_close_input(&fmt);
    return false;
  }

  AVRational fps = videoStream->avg_frame_rate.num
                       ? videoStream->avg_frame_rate
                       : videoStream->r_frame_rate;
  m_fps = fps.num && fps.den ? av_q2d(fps) : 0.0;
  m_videoWidth = videoStream->codecpar->width;
  m_videoHeight = videoStream->codecpar->height;
  totalFrames = videoStream->nb_frames > 0
                    ? static_cast<uint64_t>(videoStream->nb_frames)
                    : 0;
  if (!totalFrames && m_fps > 0 && fmt->duration > 0) {
    totalFrames = static_cast<uint64_t>(
        std::ceil((static_cast<double>(fmt->duration) / AV_TIME_BASE) *
                  m_fps));
  }
  avformat_close_input(&fmt);

  if (m_fps <= 0.0 || totalFrames == 0) {
    qWarning() << "Unable to determine video frame rate or frame count for:"
               << path;
    return false;
  }
  currentFrame = 0;
  emit framePositionChanged(currentFrame);
  emit frameCountChanged(totalFrames);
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

bool MpvPlayer::setPaused(bool paused) {
  if (!mpv_)
    return false;
  int value = paused ? 1 : 0;
  const int err = mpv_set_property(mpv_, "pause", MPV_FORMAT_FLAG, &value);
  if (err < 0) {
    qWarning() << "Failed to set pause state:" << mpv_error_string(err);
    return false;
  }
  return true;
}

bool MpvPlayer::isPaused() const {
  if (!mpv_)
    return true;
  int value = 1;
  return mpv_get_property(mpv_, "pause", MPV_FORMAT_FLAG, &value) < 0 ||
         value != 0;
}

bool MpvPlayer::seekToFrame(uint64_t frameNo) {
  if (!mpv_ || m_fps <= 0.0)
    return false;

  if (totalFrames && frameNo >= totalFrames)
    frameNo = totalFrames - 1;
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

MpvPlayer::~MpvPlayer() {
  if (mpv_) {
    mpv_destroy(mpv_);
  }
}
