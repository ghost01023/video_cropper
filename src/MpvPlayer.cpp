// MpvPlayer.cpp

#include "MpvPlayer.h"

#include <QDebug>
#include <QFile>
#include <QMetaObject>
#include <algorithm>
#include <cmath>
#include <stdexcept>

extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
}

MpvPlayer::MpvPlayer(QObject *parent) : QObject(parent) {
  mpv_ = mpv_create();
  if (!mpv_) {
    throw std::runtime_error("Failed to create mpv instance.");
  }

  mpv_set_option_string(mpv_, "vo", "libmpv");
  mpv_set_option_string(mpv_, "hwdec", "auto-safe");
  mpv_set_option_string(mpv_, "keep-open", "yes");
  mpv_set_option_string(mpv_, "pause", "yes");
  mpv_set_option_string(mpv_, "hr-seek", "yes");
  mpv_set_option_string(mpv_, "hr-seek-framedrop", "yes");
  mpv_set_option_string(mpv_, "cache", "yes");
  mpv_set_option_string(mpv_, "demuxer-max-bytes", "268435456");
  mpv_set_option_string(mpv_, "demuxer-max-back-bytes", "134217728");
  mpv_set_option_string(mpv_, "osc", "no");
  mpv_set_option_string(mpv_, "input-default-bindings", "no");
  mpv_set_option_string(mpv_, "config", "no");

  if (mpv_initialize(mpv_) < 0) {
    mpv_destroy(mpv_);
    mpv_ = nullptr;
    throw std::runtime_error("Failed to initialize mpv.");
  }

  mpv_observe_property(mpv_, 0, "time-pos", MPV_FORMAT_DOUBLE);
  mpv_observe_property(mpv_, 1, "duration", MPV_FORMAT_DOUBLE);
  mpv_observe_property(mpv_, 2, "pause", MPV_FORMAT_FLAG);

  m_seekFallbackTimer.setSingleShot(true);
  connect(&m_seekFallbackTimer, &QTimer::timeout, this,
          &MpvPlayer::onSeekFallbackTimeout);

  mpv_set_wakeup_callback(mpv_, &MpvPlayer::onMpvWakeup, this);
}

MpvPlayer::~MpvPlayer() {
  if (mpv_) {
    mpv_set_wakeup_callback(mpv_, nullptr, nullptr);
    mpv_destroy(mpv_);
    mpv_ = nullptr;
  }
}

void MpvPlayer::onMpvWakeup(void *ctx) {
  auto *self = static_cast<MpvPlayer *>(ctx);
  if (!self->m_wakeupQueued.exchange(true, std::memory_order_acq_rel)) {
    QMetaObject::invokeMethod(self, "processEvents", Qt::QueuedConnection);
  }
}

mpv_handle *MpvPlayer::getHandle() const { return mpv_; }
double MpvPlayer::frameRate() const { return m_fps; }
uint64_t MpvPlayer::frameCount() const { return totalFrames; }
uint64_t MpvPlayer::framePosition() const { return currentFrame; }
int MpvPlayer::videoWidth() const { return m_videoWidth; }
int MpvPlayer::videoHeight() const { return m_videoHeight; }
bool MpvPlayer::hasAudio() const { return m_hasAudio; }

void MpvPlayer::onSeekFallbackTimeout() {
  if (!m_seekInFlight)
    return;
  m_seekInFlight = false;
  if (m_hasPendingSeek) {
    const uint64_t nextFrame = m_pendingSeekFrame;
    const bool nextExact = m_pendingSeekExact;
    m_hasPendingSeek = false;
    dispatchSeek(nextFrame, nextExact);
  }
}

void MpvPlayer::processEvents() {
  m_wakeupQueued.store(false, std::memory_order_release);
  if (!mpv_)
    return;

  while (true) {
    mpv_event *event = mpv_wait_event(mpv_, 0);
    if (event->event_id == MPV_EVENT_NONE)
      break;

    if (event->event_id == MPV_EVENT_END_FILE) {
      m_seekInFlight = false;
      m_hasPendingSeek = false;
      m_seekFallbackTimer.stop();
      emit endOfFile();
      continue;
    }

    if (event->event_id == MPV_EVENT_COMMAND_REPLY) {
      if (event->reply_userdata == m_inFlightSeekId && event->error < 0) {
        m_seekInFlight = false;
        m_seekFallbackTimer.stop();
        if (m_hasPendingSeek) {
          const uint64_t nextFrame = m_pendingSeekFrame;
          const bool nextExact = m_pendingSeekExact;
          m_hasPendingSeek = false;
          dispatchSeek(nextFrame, nextExact);
        }
      }
      continue;
    }

    if (event->event_id == MPV_EVENT_PLAYBACK_RESTART) {
      if (m_seekInFlight) {
        m_seekInFlight = false;
        m_seekFallbackTimer.stop();
        if (m_hasPendingSeek) {
          const uint64_t nextFrame = m_pendingSeekFrame;
          const bool nextExact = m_pendingSeekExact;
          m_hasPendingSeek = false;
          dispatchSeek(nextFrame, nextExact);
        }
      }
      continue;
    }

    if (event->event_id != MPV_EVENT_PROPERTY_CHANGE || !event->data)
      continue;

    auto *property = static_cast<mpv_event_property *>(event->data);
    if (qstrcmp(property->name, "time-pos") == 0 &&
        property->format == MPV_FORMAT_DOUBLE && property->data && m_fps > 0) {
      if (m_seekInFlight || m_hasPendingSeek)
        continue;
      const auto seconds = *static_cast<double *>(property->data);
      uint64_t frame = static_cast<uint64_t>(
          std::max<long long>(0, std::llround(seconds * m_fps)));
      if (totalFrames > 0 && frame >= totalFrames)
        frame = totalFrames - 1;
      if (frame != currentFrame) {
        currentFrame = frame;
        emit framePositionChanged(currentFrame);
      }
    }
  }
}

bool MpvPlayer::loadFile(const QString &path) {
  if (!mpv_ || !QFile::exists(path))
    return false;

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
    if (fmt->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO &&
        !videoStream) {
      videoStream = fmt->streams[i];
    } else if (fmt->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
      m_hasAudio = true;
    }
  }

  if (!videoStream) {
    avformat_close_input(&fmt);
    return false;
  }

  AVRational fps = videoStream->avg_frame_rate.num ? videoStream->avg_frame_rate
                                                   : videoStream->r_frame_rate;
  const double parsedFps = fps.num && fps.den ? av_q2d(fps) : 0.0;
  const int parsedWidth = videoStream->codecpar->width;
  const int parsedHeight = videoStream->codecpar->height;
  uint64_t parsedFrames = videoStream->nb_frames > 0
                              ? static_cast<uint64_t>(videoStream->nb_frames)
                              : 0;
  if (!parsedFrames && parsedFps > 0.0 && fmt->duration > 0) {
    parsedFrames = static_cast<uint64_t>(std::ceil(
        (static_cast<double>(fmt->duration) / AV_TIME_BASE) * parsedFps));
  }
  avformat_close_input(&fmt);

  if (parsedFps <= 0.0 || parsedFrames == 0)
    return false;

  m_seekInFlight = false;
  m_hasPendingSeek = false;
  m_seekFallbackTimer.stop();
  setPaused(true);

  const char *cmd[] = {"loadfile", encodedPath.constData(), nullptr};
  if (mpv_command(mpv_, cmd) < 0)
    return false;

  m_fps = parsedFps;
  m_videoWidth = parsedWidth;
  m_videoHeight = parsedHeight;
  totalFrames = parsedFrames;
  currentFrame = 0;
  emit framePositionChanged(currentFrame);
  emit frameCountChanged(totalFrames);
  return true;
}

bool MpvPlayer::togglePause() {
  if (!mpv_)
    return false;
  const char *cmd[] = {"cycle", "pause", nullptr};
  return mpv_command_async(mpv_, 0, cmd) >= 0;
}

bool MpvPlayer::setPaused(bool paused) {
  if (!mpv_)
    return false;
  int value = paused ? 1 : 0;
  return mpv_set_property(mpv_, "pause", MPV_FORMAT_FLAG, &value) >= 0;
}

bool MpvPlayer::isPaused() const {
  if (!mpv_)
    return true;
  int value = 1;
  return mpv_get_property(mpv_, "pause", MPV_FORMAT_FLAG, &value) < 0 ||
         value != 0;
}

bool MpvPlayer::refreshVideo() { return seekToFrame(currentFrame, true); }

void MpvPlayer::dispatchSeek(uint64_t frameNo, bool exact) {
  const double seconds =
      frameNo == 0 ? 0.0 : static_cast<double>(frameNo) / m_fps;
  const QByteArray sec = QByteArray::number(seconds, 'f', 9);
  const char *flags = exact ? "absolute+exact" : "absolute+keyframes";
  const char *cmd[] = {"seek", sec.constData(), flags, nullptr};

  m_inFlightSeekId = ++m_seekRequestId;
  m_seekInFlight = true;
  m_seekFallbackTimer.start(350);

  if (mpv_command_async(mpv_, m_inFlightSeekId, cmd) < 0) {
    m_seekInFlight = false;
    m_seekFallbackTimer.stop();
  }
}

bool MpvPlayer::seekToFrame(uint64_t frameNo, bool exact) {
  if (!mpv_ || m_fps <= 0.0)
    return false;

  if (totalFrames > 0 && frameNo >= totalFrames)
    frameNo = totalFrames - 1;

  if (currentFrame != frameNo) {
    currentFrame = frameNo;
    emit framePositionChanged(currentFrame);
  }

  if (m_seekInFlight) {
    m_pendingSeekFrame = frameNo;
    m_pendingSeekExact = exact;
    m_hasPendingSeek = true;
    return true;
  }

  dispatchSeek(frameNo, exact);
  return true;
}

bool MpvPlayer::frameNext() {
  if (!mpv_)
    return false;
  m_hasPendingSeek = false;
  const char *cmd[] = {"frame-step", nullptr};
  return mpv_command_async(mpv_, 0, cmd) >= 0;
}

bool MpvPlayer::framePrevious() {
  if (!mpv_)
    return false;
  m_hasPendingSeek = false;
  const char *cmd[] = {"frame-back-step", nullptr};
  return mpv_command_async(mpv_, 0, cmd) >= 0;
}
