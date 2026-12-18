// backend.cpp
#include "backend.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QSaveFile>
#include <QScreen>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>
#include <set>

Backend::Backend(QObject *parent) : QObject(parent), m_player(this) {
  m_seekGuardTimer.setSingleShot(true);
  m_seekGuardTimer.setInterval(250);
  connect(&m_seekGuardTimer, &QTimer::timeout, this,
          [this] { m_seekGuardActive = false; });

  m_scrubExactTimer.setSingleShot(true);
  m_scrubExactTimer.setInterval(70);
  connect(&m_scrubExactTimer, &QTimer::timeout, this, [this] {
    if (!m_hasQueuedExactSeek)
      return;
    const qulonglong target = m_queuedExactSeekFrame;
    m_hasQueuedExactSeek = false;
    m_targetSeekFrame = target;
    m_seekGuardActive = true;
    m_seekGuardTimer.start();
    dispatchMpvSeek(target, true);
  });

  connect(&m_exportProcess, &QProcess::readyReadStandardOutput, this, [this] {
    if (m_exportConcatenating)
      return;
    m_exportOutputBuffer += m_exportProcess.readAllStandardOutput();
    const int lastNewline = m_exportOutputBuffer.lastIndexOf('\n');
    if (lastNewline < 0)
      return;
    const QByteArray completeLines = m_exportOutputBuffer.left(lastNewline + 1);
    m_exportOutputBuffer.remove(0, lastNewline + 1);
    const QList<QByteArray> lines = completeLines.split('\n');
    const double duration =
        m_player.frameRate() > 0.0 && m_exportFrameEnd > m_exportFrameOffset
            ? static_cast<double>(m_exportFrameEnd - m_exportFrameOffset) /
                  m_player.frameRate()
            : 0.0;
    for (const QByteArray &line : lines) {
      if (!line.startsWith("out_time_us=") || duration <= 0.0)
        continue;
      bool valid = false;
      const double elapsed =
          line.mid(sizeof("out_time_us=") - 1).toDouble(&valid) / 1e6;
      if (!valid)
        continue;
      const int perChunk =
          std::clamp(static_cast<int>(elapsed / duration * 100.0), 0, 99);
      const int progress =
          m_exportTotalChunks > 0
              ? std::clamp((m_exportCompletedChunks * 100 + perChunk) /
                               m_exportTotalChunks,
                           0, 99)
              : 0;
      if (progress != m_exportProgress) {
        m_exportProgress = progress;
        emit exportProgressChanged();
      }
    }
  });
  connect(&m_exportProcess,
          qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
          &Backend::finishExportProcess);
  connect(&m_exportProcess, &QProcess::errorOccurred, this,
          [this](QProcess::ProcessError error) {
            if (!m_exporting)
              return;
            if (error == QProcess::FailedToStart) {
              failExport("Could not start FFmpeg. Make sure ffmpeg is "
                         "installed and on PATH.");
            }
          });

  connect(&m_player, &MpvPlayer::framePositionChanged, this,
          [this](uint64_t frame) {
            if (m_seekGuardActive) {
              if (m_hasQueuedExactSeek)
                return;
              const qulonglong tol =
                  m_player.isPaused()
                      ? 0
                      : std::max<qulonglong>(
                            2, static_cast<qulonglong>(
                                   std::ceil(m_player.frameRate() * 0.25)));
              if (frame < m_targetSeekFrame || frame > m_targetSeekFrame + tol)
                return;
              m_seekGuardActive = false;
              m_seekGuardTimer.stop();
            }
            setCurrentFrame(frame);
          });
  connect(&m_player, &MpvPlayer::frameCountChanged, this,
          [this](uint64_t count) {
            m_frameCount = count;
            emit frameCountChanged();
          });
  connect(&m_player, &MpvPlayer::endOfFile, this, [this] {
    if (m_markedPlayback)
      advanceMarkedPlayback();
    else
      setMarkedPlayback(false);
  });

  const QString cachePath =
      QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
  if (cachePath.isEmpty() ||
      !QDir().mkpath(QDir(cachePath).filePath("frame-previews"))) {
    qWarning() << "Could not create frame preview cache.";
  } else {
    m_previewDirectory = QDir(cachePath).filePath("frame-previews");
  }
  connect(
      &m_previewProcess,
      qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
      [this](int exitCode, QProcess::ExitStatus exitStatus) {
        const bool stale = (m_activePreviewRequestId != m_previewRequestId);
        const QString finishedPath = m_activePreviewPath;
        const qulonglong finishedFrame = m_activePreviewFrame;
        m_activePreviewPath.clear();

        if (stale && !finishedPath.isEmpty())
          QFile::remove(finishedPath);

        if (m_previewPending) {
          startFramePreviewProcess();
          return;
        }
        if (stale)
          return;
        if (exitStatus != QProcess::NormalExit || exitCode != 0) {
          if (!finishedPath.isEmpty())
            QFile::remove(finishedPath);
          const QString error =
              QString::fromLocal8Bit(m_previewProcess.readAllStandardError())
                  .trimmed();
          if (!error.isEmpty())
            qWarning().noquote() << "Frame preview extraction failed:" << error;
          return;
        }
        if (finishedPath.isEmpty() || !QFileInfo::exists(finishedPath) ||
            QFileInfo(finishedPath).size() == 0) {
          qWarning() << "Frame preview extraction produced no image for frame"
                     << finishedFrame;
          return;
        }
        if (!m_previousPreviewPath.isEmpty() &&
            m_previousPreviewPath != finishedPath) {
          QFile::remove(m_previousPreviewPath);
        }
        m_previousPreviewPath = m_previewImagePath;
        m_previewImagePath = finishedPath;
        m_previewFrame = finishedFrame;
        emit previewImageChanged();
      });
  connect(&m_previewProcess, &QProcess::errorOccurred, this,
          [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
              qWarning() << "Could not start FFmpeg for the frame preview.";
          });
}

Backend::~Backend() {
  m_seekGuardTimer.stop();
  m_scrubExactTimer.stop();
  m_exportProcess.disconnect(this);
  m_previewProcess.disconnect(this);
  if (m_exportProcess.state() != QProcess::NotRunning) {
    m_exportProcess.kill();
    m_exportProcess.waitForFinished(1000);
  }
  if (m_previewProcess.state() != QProcess::NotRunning) {
    m_previewProcess.kill();
    m_previewProcess.waitForFinished(1000);
  }
  if (!m_previewImagePath.isEmpty())
    QFile::remove(m_previewImagePath);
  if (!m_previousPreviewPath.isEmpty())
    QFile::remove(m_previousPreviewPath);
  if (!m_activePreviewPath.isEmpty())
    QFile::remove(m_activePreviewPath);
}

QString Backend::title() const { return m_title; }
qulonglong Backend::currentFrame() const { return m_currentFrame; }
qulonglong Backend::frameCount() const { return m_frameCount; }
double Backend::frameRate() const { return m_player.frameRate(); }
int Backend::sourceWidth() const { return m_player.videoWidth(); }
int Backend::sourceHeight() const { return m_player.videoHeight(); }
bool Backend::sourceHasAudio() const { return m_player.hasAudio(); }
QUrl Backend::previewImageUrl() const {
  return m_previewImagePath.isEmpty() ? QUrl()
                                      : QUrl::fromLocalFile(m_previewImagePath);
}
qulonglong Backend::previewFrame() const { return m_previewFrame; }
QRectF Backend::currentCrop() const { return m_currentCrop; }
bool Backend::currentHasKeyframe() const {
  return hasKeyframeAt(m_currentFrame);
}
bool Backend::isKeyframeAt(qulonglong frame) const {
  return hasKeyframeAt(frame);
}
int Backend::selectedBar() const {
  if (m_selectionCursor >= 0 && m_selectionCursor < m_bars.size())
    return m_selectionCursor;
  return m_selectedBars.isEmpty() ? -1 : m_selectedBars.last();
}
QVariantList Backend::selectedBars() const {
  QVariantList result;
  for (int index : m_selectedBars)
    result.append(index);
  return result;
}
bool Backend::markedPlayback() const { return m_markedPlayback; }
bool Backend::hasPendingBar() const { return m_hasPendingBar; }
QString Backend::loopMode() const {
  return m_playbackLoop == PlaybackLoop::CurrentBar ? "One bar"
                                                    : "Marked sequence";
}
bool Backend::exporting() const { return m_exporting; }
int Backend::exportProgress() const { return m_exportProgress; }
QString Backend::status() const { return m_status; }

int Backend::defaultScreenWidthPx() const {
  if (QScreen *screen = QGuiApplication::primaryScreen()) {
    const QSize s = screen->geometry().size() * screen->devicePixelRatio();
    return std::max(2, s.width() & ~1);
  }
  return 1920;
}

int Backend::defaultScreenHeightPx() const {
  if (QScreen *screen = QGuiApplication::primaryScreen()) {
    const QSize s = screen->geometry().size() * screen->devicePixelRatio();
    return std::max(2, s.height() & ~1);
  }
  return 1080;
}

double Backend::defaultScreenWidthCm() const {
  if (QScreen *screen = QGuiApplication::primaryScreen()) {
    const QSizeF mm = screen->physicalSize();
    if (mm.width() > 0.0)
      return std::round(mm.width()) / 10.0;
  }
  return std::round((defaultScreenWidthPx() / 96.0 * 2.54) * 10.0) / 10.0;
}

double Backend::defaultScreenHeightCm() const {
  if (QScreen *screen = QGuiApplication::primaryScreen()) {
    const QSizeF mm = screen->physicalSize();
    if (mm.height() > 0.0)
      return std::round(mm.height()) / 10.0;
  }
  return std::round((defaultScreenHeightPx() / 96.0 * 2.54) * 10.0) / 10.0;
}

void Backend::removeBarAt(int index) {
  if (index < 0 || index >= m_bars.size())
    return;
  m_bars.removeAt(index);

  QVector<int> updatedSelection;
  for (int sel : m_selectedBars) {
    if (sel < index)
      updatedSelection.append(sel);
    else if (sel > index)
      updatedSelection.append(sel - 1);
  }
  m_selectedBars = updatedSelection;

  if (m_selectionAnchor == index)
    m_selectionAnchor = m_selectedBars.isEmpty() ? -1 : m_selectedBars.first();
  else if (m_selectionAnchor > index)
    --m_selectionAnchor;

  if (m_selectionCursor == index)
    m_selectionCursor = m_selectedBars.isEmpty() ? -1 : m_selectedBars.last();
  else if (m_selectionCursor > index)
    --m_selectionCursor;

  if (m_playbackBar == index) {
    m_playbackBar = -1;
    if (m_playbackLoop == PlaybackLoop::CurrentBar ||
        !std::any_of(m_bars.cbegin(), m_bars.cend(),
                     [](const Bar &b) { return b.marked; })) {
      setMarkedPlayback(false);
    }
  } else if (m_playbackBar > index) {
    --m_playbackBar;
  }
}

bool Backend::sameCrop(const QRectF &first, const QRectF &second) {
  constexpr double epsilon = 1e-8;
  return std::abs(first.x() - second.x()) < epsilon &&
         std::abs(first.y() - second.y()) < epsilon &&
         std::abs(first.width() - second.width()) < epsilon &&
         std::abs(first.height() - second.height()) < epsilon;
}

bool Backend::isFrameInCompletedBar(qulonglong frame) const {
  return std::any_of(m_bars.cbegin(), m_bars.cend(), [frame](const Bar &bar) {
    return frame >= bar.start && frame <= bar.end;
  });
}

bool Backend::canEditPendingBar(qulonglong frame) const {
  if (!m_hasPendingBar || frame < m_pendingBar.start)
    return false;
  for (const Bar &bar : m_bars) {
    if (bar.start > m_pendingBar.start)
      return frame < bar.start;
  }
  return true;
}

bool Backend::hasKeyframeAt(qulonglong frame) const {
  if (m_hasPendingBar && canEditPendingBar(frame) &&
      m_pendingBar.keyframes.contains(frame)) {
    return true;
  }
  return std::any_of(m_bars.cbegin(), m_bars.cend(), [frame](const Bar &bar) {
    return bar.keyframes.contains(frame);
  });
}

QVariantList Backend::timelineBars() const {
  QVariantList result;
  for (int i = 0; i < m_bars.size(); ++i) {
    const Bar &bar = m_bars.at(i);
    QVariantList keyframes;
    for (auto it = bar.keyframes.cbegin(); it != bar.keyframes.cend(); ++it)
      keyframes.append(QVariant::fromValue(it.key()));

    result.append(QVariantMap{{"start", QVariant::fromValue(bar.start)},
                              {"end", QVariant::fromValue(bar.end)},
                              {"keyframes", keyframes},
                              {"marked", bar.marked},
                              {"selected", m_selectedBars.contains(i)}});
  }
  return result;
}

QVariantList Backend::keyframeFrames() const {
  std::set<qulonglong> uniqueFrames;
  for (const Bar &bar : m_bars) {
    for (auto it = bar.keyframes.cbegin(); it != bar.keyframes.cend(); ++it)
      uniqueFrames.insert(it.key());
  }
  if (m_hasPendingBar) {
    for (auto it = m_pendingBar.keyframes.cbegin();
         it != m_pendingBar.keyframes.cend(); ++it) {
      if (canEditPendingBar(it.key()))
        uniqueFrames.insert(it.key());
    }
  }

  QVariantList result;
  result.reserve(static_cast<int>(uniqueFrames.size()));
  for (qulonglong frame : uniqueFrames)
    result.append(QVariant::fromValue(frame));
  return result;
}

void Backend::shiftIndicesAfterInsert(int insertPos) {
  for (int &index : m_selectedBars) {
    if (index >= insertPos)
      ++index;
  }
  if (m_selectionAnchor >= insertPos)
    ++m_selectionAnchor;
  if (m_selectionCursor >= insertPos)
    ++m_selectionCursor;
  if (m_playbackBar >= insertPos)
    ++m_playbackBar;
}

void Backend::clearSeekState() {
  m_scrubExactTimer.stop();
  m_seekGuardTimer.stop();
  m_hasQueuedExactSeek = false;
  m_seekGuardActive = false;
  m_lastSeekTimer.invalidate();
}

void Backend::clearPreviewState() {
  ++m_previewRequestId;
  m_previewPending = false;
  m_pendingPreviewPath.clear();
  m_pendingPreviewFrame = 0;
  if (m_previewProcess.state() != QProcess::NotRunning)
    m_previewProcess.kill();
  if (!m_previewImagePath.isEmpty())
    QFile::remove(m_previewImagePath);
  if (!m_previousPreviewPath.isEmpty())
    QFile::remove(m_previousPreviewPath);
  m_previewImagePath.clear();
  m_previousPreviewPath.clear();
  m_previewFrame = 0;
  emit previewImageChanged();
}

void Backend::setTitle(const QString &text) {
  if (m_title == text)
    return;
  m_title = text;
  emit titleChanged();
}

void Backend::setStatus(const QString &text) {
  if (m_status == text)
    return;
  m_status = text;
  emit statusChanged();
}

void Backend::setCurrentFrame(qulonglong frame, bool checkMarkedPlayback) {
  if (m_frameCount > 0)
    frame = std::min(frame, m_frameCount - 1);
  if (m_currentFrame == frame)
    return;
  m_currentFrame = frame;
  updateCropForFrame(frame);
  emit currentFrameChanged();
  emit currentHasKeyframeChanged();
  if (checkMarkedPlayback)
    handleMarkedPlaybackFrame(frame);
}

void Backend::openVideo() { setStatus("Choose a video to open."); }

void Backend::openVideo(const QUrl &url) {
  if (m_exporting) {
    setStatus(
        "Wait for the current export to finish before opening another video.");
    return;
  }

  const QString path = url.toLocalFile();
  if (path.isEmpty() || !QFileInfo::exists(path)) {
    setStatus("The selected video could not be found.");
    return;
  }

  clearSeekState();
  if (!m_player.loadFile(path)) {
    setStatus("Could not read video frame information.");
    return;
  }

  m_sourcePath = path;
  clearPreviewState();
  m_bars.clear();
  m_pendingBar = Bar{};
  m_hasPendingBar = false;
  m_selectedBars.clear();
  m_selectionAnchor = -1;
  m_selectionCursor = -1;
  m_playbackBar = -1;
  m_playbackLoop = PlaybackLoop::MarkedSequence;
  setMarkedPlayback(false);
  m_currentFrame = 0;
  m_frameCount = m_player.frameCount();
  m_currentCrop = QRectF(0, 0, 1, 1);

  m_player.setPaused(true);

  emit pendingBarChanged();
  emit loopModeChanged();
  emit currentFrameChanged();
  emit frameCountChanged();
  emit timelineChanged();
  emit selectionChanged();
  emit currentHasKeyframeChanged();
  emit currentCropChanged();
  setStatus(QString("Opened %1").arg(QFileInfo(path).fileName()));
}

bool Backend::saveSession(const QUrl &fileUrl) {
  if (m_sourcePath.isEmpty() || m_frameCount == 0) {
    setStatus("Open a video before saving a session.");
    return false;
  }
  const QString path = fileUrl.toLocalFile();
  if (path.isEmpty()) {
    setStatus("Choose a destination file to save the session.");
    return false;
  }

  QJsonArray cropData;
  for (const Bar &bar : m_bars) {
    QJsonArray keys;
    for (auto it = bar.keyframes.cbegin(); it != bar.keyframes.cend(); ++it) {
      const QRectF &crop = it.value();
      keys.append(QJsonArray{static_cast<double>(it.key()), crop.x(), crop.y(),
                             crop.width(), crop.height()});
    }
    cropData.append(QJsonObject{{"start", static_cast<double>(bar.start)},
                                {"end", static_cast<double>(bar.end)},
                                {"marked", bar.marked},
                                {"keyframes", keys}});
  }

  const QFileInfo sourceInfo(m_sourcePath);
  const QString canonical = sourceInfo.canonicalFilePath();
  QJsonObject root{{"version", 1},
                   {"source", canonical.isEmpty() ? m_sourcePath : canonical},
                   {"frameCount", static_cast<double>(m_frameCount)},
                   {"frameRate", m_player.frameRate()},
                   {"sourceWidth", m_player.videoWidth()},
                   {"sourceHeight", m_player.videoHeight()},
                   {"currentFrame", static_cast<double>(m_currentFrame)},
                   {"cropData", cropData}};

  if (m_hasPendingBar) {
    QJsonArray pendingKeys;
    for (auto it = m_pendingBar.keyframes.cbegin();
         it != m_pendingBar.keyframes.cend(); ++it) {
      const QRectF &crop = it.value();
      pendingKeys.append(QJsonArray{static_cast<double>(it.key()), crop.x(),
                                    crop.y(), crop.width(), crop.height()});
    }
    root.insert("pendingBar",
                QJsonObject{{"start", static_cast<double>(m_pendingBar.start)},
                            {"keyframes", pendingKeys}});
  }

  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly)) {
    setStatus(QString("Could not save session: %1").arg(file.errorString()));
    return false;
  }
  if (file.write(QJsonDocument(root).toJson(QJsonDocument::Indented)) < 0 ||
      !file.commit()) {
    setStatus(QString("Could not write session: %1").arg(file.errorString()));
    return false;
  }

  setStatus(QString("Saved session to %1").arg(QFileInfo(path).fileName()));
  return true;
}

bool Backend::loadSession(const QUrl &fileUrl) {
  if (m_exporting) {
    setStatus(
        "Wait for the current export to finish before loading a session.");
    return false;
  }
  const QString path = fileUrl.toLocalFile();
  QFile file(path);
  if (path.isEmpty() || !file.open(QIODevice::ReadOnly)) {
    setStatus("Could not open the selected session manifest.");
    return false;
  }

  const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
  if (!doc.isObject() || !doc.object().contains("cropData")) {
    setStatus("Selected file is not a valid session or export manifest.");
    return false;
  }

  const QJsonObject root = doc.object();
  const QString sourcePath = root.value("source").toString();
  if (!sourcePath.isEmpty() && QFileInfo::exists(sourcePath)) {
    const QString wanted = QFileInfo(sourcePath).canonicalFilePath();
    const QString current = m_sourcePath.isEmpty()
                                ? QString()
                                : QFileInfo(m_sourcePath).canonicalFilePath();
    if (wanted != current) {
      openVideo(QUrl::fromLocalFile(sourcePath));
      if (m_sourcePath.isEmpty() || m_frameCount == 0)
        return false;
    }
  } else if (m_sourcePath.isEmpty() || m_frameCount == 0) {
    setStatus(QString("Session source video not found: %1").arg(sourcePath));
    return false;
  }

  const qulonglong maxFrame = m_frameCount > 0 ? m_frameCount - 1 : 0;
  QVector<Bar> loadedBars;
  const QJsonArray cropData = root.value("cropData").toArray();
  for (const QJsonValue &barVal : cropData) {
    if (!barVal.isObject())
      continue;
    const QJsonObject barObj = barVal.toObject();
    Bar bar;
    bar.start = std::min(maxFrame, static_cast<qulonglong>(std::max(
                                       0.0, barObj.value("start").toDouble())));
    bar.end = std::min(maxFrame, static_cast<qulonglong>(std::max(
                                     0.0, barObj.value("end").toDouble())));
    bar.marked = barObj.value("marked").toBool(false);
    for (const QJsonValue &keyVal : barObj.value("keyframes").toArray()) {
      const QJsonArray arr = keyVal.toArray();
      if (arr.size() < 5)
        continue;
      const qulonglong frame = std::min(
          maxFrame,
          static_cast<qulonglong>(std::max(0.0, arr.at(0).toDouble())));
      const QRectF crop =
          normalizedCrop(QRectF(arr.at(1).toDouble(), arr.at(2).toDouble(),
                                arr.at(3).toDouble(), arr.at(4).toDouble()));
      bar.keyframes.insert(frame, crop);
    }
    if (!bar.keyframes.isEmpty()) {
      if (bar.end < bar.start)
        std::swap(bar.start, bar.end);
      loadedBars.append(bar);
    }
  }
  std::sort(loadedBars.begin(), loadedBars.end(),
            [](const Bar &a, const Bar &b) { return a.start < b.start; });

  m_bars = loadedBars;
  m_pendingBar = Bar{};
  m_hasPendingBar = false;
  if (root.value("pendingBar").isObject()) {
    const QJsonObject pObj = root.value("pendingBar").toObject();
    Bar pending;
    pending.start = std::min(
        maxFrame,
        static_cast<qulonglong>(std::max(0.0, pObj.value("start").toDouble())));
    for (const QJsonValue &keyVal : pObj.value("keyframes").toArray()) {
      const QJsonArray arr = keyVal.toArray();
      if (arr.size() < 5)
        continue;
      const qulonglong frame = std::min(
          maxFrame,
          static_cast<qulonglong>(std::max(0.0, arr.at(0).toDouble())));
      pending.keyframes.insert(
          frame,
          normalizedCrop(QRectF(arr.at(1).toDouble(), arr.at(2).toDouble(),
                                arr.at(3).toDouble(), arr.at(4).toDouble())));
    }
    if (!pending.keyframes.isEmpty()) {
      m_pendingBar = pending;
      m_hasPendingBar = true;
    }
  }

  m_selectedBars.clear();
  m_selectionAnchor = -1;
  m_selectionCursor = -1;
  m_playbackBar = -1;
  setMarkedPlayback(false);

  emit pendingBarChanged();
  emit timelineChanged();
  emit selectionChanged();
  if (root.contains("currentFrame")) {
    const qulonglong targetFrame =
        std::min(maxFrame, static_cast<qulonglong>(std::max(
                               0.0, root.value("currentFrame").toDouble())));
    seekToFrame(targetFrame);
  } else {
    updateCropForFrame(m_currentFrame);
    emit currentHasKeyframeChanged();
  }

  setStatus(QString("Loaded session from %1").arg(QFileInfo(path).fileName()));
  return true;
}

bool Backend::togglePause() {
  if (!m_player.isPaused())
    return m_player.setPaused(true);

  if (m_hasQueuedExactSeek) {
    const qulonglong target = m_queuedExactSeekFrame;
    m_scrubExactTimer.stop();
    m_hasQueuedExactSeek = false;
    m_targetSeekFrame = target;
    m_seekGuardActive = true;
    m_seekGuardTimer.start();
    dispatchMpvSeek(target, true);
  }

  if (m_markedPlayback) {
    const bool validPlayback = m_playbackBar >= 0 &&
                               m_playbackBar < m_bars.size() &&
                               (m_playbackLoop == PlaybackLoop::CurrentBar ||
                                m_bars.at(m_playbackBar).marked);
    if (validPlayback)
      return m_player.setPaused(false);
    setMarkedPlayback(false);
    m_playbackBar = -1;
  }

  if (std::any_of(m_bars.cbegin(), m_bars.cend(),
                  [](const Bar &bar) { return bar.marked; })) {
    startMarkedPlayback();
    return m_markedPlayback;
  }

  const bool ok = m_player.togglePause();
  if (!ok)
    setStatus("Playback could not be toggled.");
  return ok;
}

void Backend::setMarkedPlayback(bool playing) {
  if (m_markedPlayback == playing)
    return;
  m_markedPlayback = playing;
  emit markedPlaybackChanged();
}

int Backend::nextMarkedBar(int afterIndex) const {
  for (int i = std::max(0, afterIndex + 1); i < m_bars.size(); ++i) {
    if (m_bars.at(i).marked)
      return i;
  }
  return -1;
}

void Backend::handleMarkedPlaybackFrame(qulonglong frame) {
  if (!m_markedPlayback || m_playbackBar < 0 ||
      m_playbackBar >= m_bars.size() || m_player.isPaused())
    return;

  if (frame <= m_bars.at(m_playbackBar).end)
    return;

  advanceMarkedPlayback();
}

void Backend::advanceMarkedPlayback() {
  if (!m_markedPlayback || m_playbackBar < 0 || m_playbackBar >= m_bars.size())
    return;

  int next = m_playbackLoop == PlaybackLoop::CurrentBar
                 ? m_playbackBar
                 : nextMarkedBar(m_playbackBar);
  if (next < 0) {
    for (int i = 0; i < m_bars.size(); ++i) {
      if (m_bars.at(i).marked) {
        next = i;
        break;
      }
    }
  }
  if (next < 0) {
    setMarkedPlayback(false);
    m_playbackBar = -1;
    m_player.setPaused(true);
    return;
  }

  m_playbackBar = next;
  const qulonglong target = m_bars.at(next).start;
  m_scrubExactTimer.stop();
  m_hasQueuedExactSeek = false;
  m_targetSeekFrame = target;
  m_seekGuardActive = true;
  m_seekGuardTimer.start();
  dispatchMpvSeek(target, true);
  setCurrentFrame(target, false);
  if (!m_player.setPaused(false)) {
    setMarkedPlayback(false);
    setStatus("Marked-bar playback could not advance.");
  }
}

void Backend::startMarkedPlayback() {
  int first = -1;
  for (int i = 0; i < m_bars.size(); ++i) {
    if (m_bars.at(i).marked &&
        (m_bars.at(i).end >= m_currentFrame || first < 0)) {
      first = i;
      if (m_bars.at(i).end >= m_currentFrame)
        break;
    }
  }
  if (first < 0) {
    setStatus("Mark at least one bar before starting marked playback.");
    return;
  }

  m_playbackLoop = PlaybackLoop::MarkedSequence;
  emit loopModeChanged();
  m_playbackBar = first;
  setMarkedPlayback(true);
  const qulonglong start = m_currentFrame >= m_bars.at(first).start &&
                                   m_currentFrame <= m_bars.at(first).end
                               ? m_currentFrame
                               : m_bars.at(first).start;
  m_scrubExactTimer.stop();
  m_hasQueuedExactSeek = false;
  m_targetSeekFrame = start;
  m_seekGuardActive = true;
  m_seekGuardTimer.start();
  dispatchMpvSeek(start, true);
  setCurrentFrame(start, false);
  if (!m_player.setPaused(false)) {
    setMarkedPlayback(false);
    setStatus("Could not start marked-bar playback.");
    return;
  }
  setStatus("Playing marked bars in a loop.");
}

void Backend::loopCurrentBar() {
  int index = -1;
  for (int i = 0; i < m_bars.size(); ++i) {
    if (m_currentFrame >= m_bars.at(i).start &&
        m_currentFrame <= m_bars.at(i).end) {
      index = i;
      break;
    }
  }
  if (index < 0)
    index = selectedBar();
  if (index < 0 || index >= m_bars.size()) {
    setStatus("Select a bar or place the playhead inside one to loop it.");
    return;
  }
  m_playbackBar = index;
  m_playbackLoop = PlaybackLoop::CurrentBar;
  emit loopModeChanged();
  setMarkedPlayback(true);
  const qulonglong start = m_bars.at(index).start;
  m_scrubExactTimer.stop();
  m_hasQueuedExactSeek = false;
  m_targetSeekFrame = start;
  m_seekGuardActive = true;
  m_seekGuardTimer.start();
  dispatchMpvSeek(start, true);
  setCurrentFrame(start, false);
  if (!m_player.setPaused(false)) {
    setMarkedPlayback(false);
    setStatus("Could not start bar loop.");
    return;
  }
  setStatus(QString("Looping bar %1 only.").arg(index + 1));
}

void Backend::loopMarkedSequence() {
  m_playbackLoop = PlaybackLoop::MarkedSequence;
  emit loopModeChanged();
  startMarkedPlayback();
}

void Backend::moveBarSelection(int delta, bool extend) {
  if (m_bars.isEmpty())
    return;
  const int current =
      (m_selectionCursor >= 0 && m_selectionCursor < m_bars.size())
          ? m_selectionCursor
          : (m_selectedBars.isEmpty() ? 0 : m_selectedBars.last());
  const int next =
      std::clamp(current + delta, 0, static_cast<int>(m_bars.size()) - 1);
  if (extend) {
    if (m_selectionAnchor < 0 || m_selectionAnchor >= m_bars.size())
      m_selectionAnchor = current;
    m_selectedBars.clear();
    const int first = std::min(m_selectionAnchor, next);
    const int last = std::max(m_selectionAnchor, next);
    for (int i = first; i <= last; ++i)
      m_selectedBars.append(i);
  } else {
    m_selectionAnchor = next;
    m_selectedBars = {next};
  }
  m_selectionCursor = next;
  emit timelineChanged();
  emit selectionChanged();
  setStatus(QString("Selected bar %1 of %2.").arg(next + 1).arg(m_bars.size()));
}

void Backend::toggleSelectedMarks() {
  if (m_bars.isEmpty())
    return;
  if (m_selectedBars.isEmpty()) {
    int current = -1;
    for (int i = 0; i < m_bars.size(); ++i) {
      if (m_currentFrame >= m_bars.at(i).start &&
          m_currentFrame <= m_bars.at(i).end) {
        current = i;
        break;
      }
    }
    if (current < 0) {
      setStatus("Select a bar in the timeline before marking it.");
      return;
    }
    m_selectedBars = {current};
    m_selectionAnchor = current;
    m_selectionCursor = current;
  }

  const bool mark =
      !std::all_of(m_selectedBars.cbegin(), m_selectedBars.cend(),
                   [this](int index) { return m_bars.at(index).marked; });
  for (int index : m_selectedBars)
    m_bars[index].marked = mark;

  if (m_markedPlayback && m_playbackLoop == PlaybackLoop::MarkedSequence &&
      !std::any_of(m_bars.cbegin(), m_bars.cend(),
                   [](const Bar &bar) { return bar.marked; })) {
    setMarkedPlayback(false);
    m_playbackBar = -1;
  }

  emit timelineChanged();
  emit selectionChanged();
  setStatus(mark ? "Selected bars marked." : "Selected bars unmarked.");
}

void Backend::invertSelectedMarks() {
  if (m_bars.isEmpty())
    return;
  if (m_selectedBars.isEmpty()) {
    for (Bar &bar : m_bars)
      bar.marked = !bar.marked;
    setStatus("Inverted marks on all bars.");
  } else {
    for (int index : m_selectedBars)
      m_bars[index].marked = !m_bars[index].marked;
    setStatus("Inverted marks on selected bars.");
  }

  if (m_markedPlayback && m_playbackLoop == PlaybackLoop::MarkedSequence &&
      !std::any_of(m_bars.cbegin(), m_bars.cend(),
                   [](const Bar &bar) { return bar.marked; })) {
    setMarkedPlayback(false);
    m_playbackBar = -1;
  }

  emit timelineChanged();
}

void Backend::splitBarAtCurrentFrame() {
  int index = -1;
  for (int i = 0; i < m_bars.size(); ++i) {
    if (m_currentFrame >= m_bars.at(i).start &&
        m_currentFrame <= m_bars.at(i).end) {
      index = i;
      break;
    }
  }
  if (index < 0 && m_selectedBars.size() == 1)
    index = m_selectedBars.first();
  if (index < 0 || index >= m_bars.size()) {
    setStatus("Place the playhead inside a bar to split it.");
    return;
  }

  const Bar original = m_bars.at(index);
  if (m_currentFrame <= original.start || m_currentFrame > original.end) {
    setStatus("The split point must be after the bar start and no later than "
              "its end.");
    return;
  }

  Bar left = original;
  Bar right = original;
  left.end = m_currentFrame - 1;
  right.start = m_currentFrame;
  const QRectF leftEndCrop = cropForBar(original, left.end);
  const QRectF rightStartCrop = cropForBar(original, right.start);

  for (auto it = left.keyframes.begin(); it != left.keyframes.end();) {
    if (it.key() > left.end)
      it = left.keyframes.erase(it);
    else
      ++it;
  }
  left.keyframes.insert(left.end, leftEndCrop);
  for (auto it = right.keyframes.begin(); it != right.keyframes.end();) {
    if (it.key() < right.start)
      it = right.keyframes.erase(it);
    else
      ++it;
  }
  right.keyframes.insert(right.start, rightStartCrop);

  m_bars[index] = left;
  m_bars.insert(index + 1, right);
  if (m_playbackBar > index)
    ++m_playbackBar;
  m_selectedBars = {index, index + 1};
  m_selectionAnchor = index;
  m_selectionCursor = index + 1;
  emit timelineChanged();
  emit selectionChanged();
  emit currentHasKeyframeChanged();
  updateCropForFrame(m_currentFrame);
  setStatus(QString("Split bar at frame %1.").arg(m_currentFrame));
}

void Backend::joinSelectedBars() {
  if (m_selectedBars.size() != 2) {
    setStatus("Select exactly two neighboring bars with Shift+H/L to join.");
    return;
  }
  const int firstIndex = std::min(m_selectedBars.at(0), m_selectedBars.at(1));
  const int secondIndex = std::max(m_selectedBars.at(0), m_selectedBars.at(1));
  if (secondIndex != firstIndex + 1 || firstIndex < 0 ||
      secondIndex >= m_bars.size()) {
    setStatus("Only consecutive timeline bars can be joined.");
    return;
  }

  const Bar left = m_bars.at(firstIndex);
  const Bar right = m_bars.at(secondIndex);
  Bar joined;
  joined.start = left.start;
  joined.end = right.end;
  joined.marked = left.marked || right.marked;
  joined.keyframes = left.keyframes;
  if (left.end != left.start)
    joined.keyframes.remove(left.end);
  for (auto it = right.keyframes.cbegin(); it != right.keyframes.cend(); ++it) {
    if (it.key() != right.start || right.start == right.end)
      joined.keyframes.insert(it.key(), it.value());
  }
  if (joined.keyframes.isEmpty()) {
    setStatus("These bars have no crop keyframes to join.");
    return;
  }

  m_bars[firstIndex] = joined;
  m_bars.removeAt(secondIndex);
  m_selectedBars = {firstIndex};
  m_selectionAnchor = firstIndex;
  m_selectionCursor = firstIndex;
  if (m_playbackBar == secondIndex)
    m_playbackBar = firstIndex;
  else if (m_playbackBar > secondIndex)
    --m_playbackBar;
  emit timelineChanged();
  emit selectionChanged();
  emit currentHasKeyframeChanged();
  updateCropForFrame(m_currentFrame);
  setStatus("Joined selected bars and removed the boundary crop keys.");
}

bool Backend::frameNext() {
  m_scrubExactTimer.stop();
  m_hasQueuedExactSeek = false;
  m_seekGuardActive = false;
  m_seekGuardTimer.stop();
  mpv_handle *handle = m_player.getHandle();
  if (!handle)
    return false;
  const char *cmd[] = {"frame-step", nullptr};
  return mpv_command_async(handle, 0, cmd) >= 0;
}

bool Backend::framePrevious() {
  m_scrubExactTimer.stop();
  m_hasQueuedExactSeek = false;
  m_seekGuardActive = false;
  m_seekGuardTimer.stop();
  mpv_handle *handle = m_player.getHandle();
  if (!handle)
    return false;
  const char *cmd[] = {"frame-back-step", nullptr};
  return mpv_command_async(handle, 0, cmd) >= 0;
}

void Backend::dispatchMpvSeek(qulonglong frameNo, bool exact) {
  mpv_handle *handle = m_player.getHandle();
  const double fps = m_player.frameRate();
  if (!handle || fps <= 0.0)
    return;

  const double seconds = (static_cast<double>(frameNo) + 0.001) / fps;
  const QByteArray sec = QByteArray::number(seconds, 'f', 6);
  const char *flags = exact ? "absolute+exact" : "absolute+keyframes";
  const char *cmd[] = {"seek", sec.constData(), flags, nullptr};
  if (mpv_command_async(handle, 0, cmd) < 0)
    m_player.seekToFrame(frameNo);
}

bool Backend::seekToFrame(qulonglong frameNo) {
  if (m_frameCount > 0)
    frameNo = std::min(frameNo, m_frameCount - 1);

  mpv_handle *handle = m_player.getHandle();
  if (!handle || m_player.frameRate() <= 0.0) {
    if (!m_player.seekToFrame(frameNo))
      return false;
    setCurrentFrame(frameNo);
    return true;
  }

  const bool rapidScrub =
      m_lastSeekTimer.isValid() && m_lastSeekTimer.elapsed() < 50;
  m_lastSeekTimer.restart();

  m_targetSeekFrame = frameNo;
  m_seekGuardActive = true;
  m_seekGuardTimer.start();

  if (rapidScrub) {
    m_queuedExactSeekFrame = frameNo;
    m_hasQueuedExactSeek = true;
    dispatchMpvSeek(frameNo, false);
    m_scrubExactTimer.start();
  } else {
    m_scrubExactTimer.stop();
    m_hasQueuedExactSeek = false;
    dispatchMpvSeek(frameNo, true);
  }

  setCurrentFrame(frameNo);
  return true;
}

int Backend::barIndexContaining(qulonglong frame) const {
  for (int i = 0; i < m_bars.size(); ++i) {
    if (frame >= m_bars.at(i).start && frame <= m_bars.at(i).end)
      return i;
  }
  if (canEditPendingBar(frame))
    return -2;
  return -1;
}

void Backend::addCropKeyframeAtCurrentFrame() {
  const int index = barIndexContaining(m_currentFrame);
  if (index == -1) {
    setStatus("The current frame is not inside a bar.");
    return;
  }
  QMap<qulonglong, QRectF> *keyframes =
      index == -2 ? &m_pendingBar.keyframes : &m_bars[index].keyframes;
  if (keyframes->contains(m_currentFrame)) {
    setStatus(QString("Frame %1 is already marked as a crop keyframe.")
                  .arg(m_currentFrame));
    return;
  }
  keyframes->insert(m_currentFrame, m_currentCrop);
  emit timelineChanged();
  emit currentHasKeyframeChanged();
  setStatus(QString("Added crop keyframe at frame %1.").arg(m_currentFrame));
}

void Backend::removeCropKeyframeAtCurrentFrame() {
  const int index = barIndexContaining(m_currentFrame);
  if (index == -1) {
    setStatus("The current frame is not inside a bar.");
    return;
  }

  if (index == -2) {
    if (!m_pendingBar.keyframes.contains(m_currentFrame)) {
      setStatus(QString("Frame %1 is not a marked crop keyframe.")
                    .arg(m_currentFrame));
      return;
    }
    m_pendingBar.keyframes.remove(m_currentFrame);
    if (m_pendingBar.keyframes.isEmpty()) {
      m_hasPendingBar = false;
      m_pendingBar = Bar{};
      emit pendingBarChanged();
    } else if (m_currentFrame == m_pendingBar.start) {
      m_pendingBar.start = m_pendingBar.keyframes.firstKey();
    }
    emit timelineChanged();
    emit currentHasKeyframeChanged();
    updateCropForFrame(m_currentFrame);
    setStatus(
        QString("Removed crop keyframe at frame %1.").arg(m_currentFrame));
    return;
  }

  Bar &bar = m_bars[index];
  if (!bar.keyframes.contains(m_currentFrame)) {
    setStatus(
        QString("Frame %1 is not a marked crop keyframe.").arg(m_currentFrame));
    return;
  }

  if (m_currentFrame != bar.keyframes.lastKey()) {
    setStatus("Keyframe is inside a bar. Use Ctrl+Shift+- to hard delete.");
    return;
  }

  bar.keyframes.remove(m_currentFrame);
  if (bar.keyframes.isEmpty()) {
    removeBarAt(index);
    emit selectionChanged();
  } else if (m_currentFrame == bar.end) {
    bar.end = bar.keyframes.lastKey();
  }
  emit timelineChanged();
  emit currentHasKeyframeChanged();
  updateCropForFrame(m_currentFrame);
  setStatus(QString("Removed crop keyframe at frame %1.").arg(m_currentFrame));
}
void Backend::hardRemoveCropKeyframeAtCurrentFrame() {
  const int index = barIndexContaining(m_currentFrame);
  if (index == -1) {
    setStatus("The current frame is not inside a bar.");
    return;
  }

  if (index == -2) {
    if (!m_pendingBar.keyframes.contains(m_currentFrame)) {
      setStatus(QString("Frame %1 is not a marked crop keyframe.")
                    .arg(m_currentFrame));
      return;
    }
    m_pendingBar.keyframes.remove(m_currentFrame);
    if (m_pendingBar.keyframes.isEmpty()) {
      m_hasPendingBar = false;
      m_pendingBar = Bar{};
      emit pendingBarChanged();
    } else if (m_currentFrame == m_pendingBar.start) {
      m_pendingBar.start = m_pendingBar.keyframes.firstKey();
    }
    emit timelineChanged();
    emit currentHasKeyframeChanged();
    updateCropForFrame(m_currentFrame);
    setStatus(
        QString("Hard-deleted crop keyframe at frame %1.").arg(m_currentFrame));
    return;
  }

  Bar &bar = m_bars[index];
  if (!bar.keyframes.contains(m_currentFrame)) {
    setStatus(
        QString("Frame %1 is not a marked crop keyframe.").arg(m_currentFrame));
    return;
  }

  bar.keyframes.remove(m_currentFrame);
  if (bar.keyframes.isEmpty()) {
    removeBarAt(index);
    emit selectionChanged();
  } else {
    if (m_currentFrame == bar.start)
      bar.start = bar.keyframes.firstKey();
    if (m_currentFrame == bar.end)
      bar.end = bar.keyframes.lastKey();
  }

  emit timelineChanged();
  emit currentHasKeyframeChanged();
  updateCropForFrame(m_currentFrame);
  setStatus(
      QString("Hard-deleted crop keyframe at frame %1.").arg(m_currentFrame));
}
void Backend::requestFramePreview(qulonglong frame) {
  if (m_sourcePath.isEmpty() || m_frameCount == 0 ||
      m_player.frameRate() <= 0.0 || m_previewDirectory.isEmpty()) {
    setStatus("Open a video before browsing frame previews.");
    return;
  }
  frame = std::min(frame, m_frameCount - 1);
  ++m_previewRequestId;
  m_pendingPreviewFrame = frame;
  m_pendingPreviewPath =
      QDir(m_previewDirectory)
          .filePath(
              QString("frame_%1_%2.jpg").arg(frame).arg(m_previewRequestId));
  m_previewPending = true;
  if (m_previewProcess.state() != QProcess::NotRunning) {
    m_previewProcess.kill();
    return;
  }
  startFramePreviewProcess();
}

void Backend::startFramePreviewProcess() {
  if (!m_previewPending || m_sourcePath.isEmpty() ||
      m_pendingPreviewPath.isEmpty() || m_player.frameRate() <= 0.0) {
    return;
  }
  m_previewPending = false;
  m_activePreviewFrame = m_pendingPreviewFrame;
  m_activePreviewPath = m_pendingPreviewPath;
  m_activePreviewRequestId = m_previewRequestId;
  const double seconds = (static_cast<double>(m_activePreviewFrame) + 0.001) /
                         m_player.frameRate();
  m_previewProcess.setProgram(QStringLiteral("ffmpeg"));
  m_previewProcess.setArguments(
      {"-hide_banner", "-nostdin", "-loglevel", "error", "-ss",
       QLocale::c().toString(seconds, 'f', 9), "-i", m_sourcePath, "-frames:v",
       "1", "-vf", "scale=640:-2", "-q:v", "2", "-y", m_activePreviewPath});
  m_previewProcess.start();
}

QRectF Backend::normalizedCrop(const QRectF &crop) {
  const QRectF normalized = crop.normalized();
  double left = std::clamp(normalized.left(), 0.0, 1.0);
  double top = std::clamp(normalized.top(), 0.0, 1.0);
  double right = std::clamp(normalized.right(), 0.0, 1.0);
  double bottom = std::clamp(normalized.bottom(), 0.0, 1.0);
  if (right - left < 0.001) {
    left = std::min(left, 0.999);
    right = left + 0.001;
  }
  if (bottom - top < 0.001) {
    top = std::min(top, 0.999);
    bottom = top + 0.001;
  }
  return QRectF(left, top, right - left, bottom - top);
}

bool Backend::rangeOverlaps(qulonglong start, qulonglong end) const {
  return std::any_of(m_bars.cbegin(), m_bars.cend(),
                     [start, end](const Bar &bar) {
                       return start <= bar.end && end >= bar.start;
                     });
}

void Backend::beginBar() {
  if (m_frameCount == 0) {
    setStatus("Open a video before creating a timeline bar.");
    return;
  }
  if (m_hasPendingBar) {
    setStatus("Finish the current bar with E before starting another.");
    return;
  }
  if (rangeOverlaps(m_currentFrame, m_currentFrame)) {
    setStatus("A bar already covers this frame.");
    return;
  }

  m_pendingBar = Bar{};
  m_pendingBar.start = m_currentFrame;
  m_pendingBar.keyframes.insert(m_currentFrame, m_currentCrop);
  m_hasPendingBar = true;
  emit pendingBarChanged();
  emit timelineChanged();
  emit currentHasKeyframeChanged();
  setStatus(QString("Bar starts at frame %1; move to its end and press E.")
                .arg(m_currentFrame));
}

void Backend::endBar() {
  if (!m_hasPendingBar) {
    setStatus("Press I to mark a bar start first.");
    return;
  }
  if (m_currentFrame <= m_pendingBar.start) {
    setStatus("A bar must end after its start frame.");
    return;
  }
  if (rangeOverlaps(m_pendingBar.start, m_currentFrame)) {
    m_hasPendingBar = false;
    m_pendingBar = Bar{};
    emit pendingBarChanged();
    emit timelineChanged();
    emit currentHasKeyframeChanged();
    updateCropForFrame(m_currentFrame);
    setStatus("That bar overlaps an existing bar and was discarded.");
    return;
  }

  Bar finishedBar = m_pendingBar;
  finishedBar.end = m_currentFrame;
  for (auto it = finishedBar.keyframes.begin();
       it != finishedBar.keyframes.end();) {
    if (it.key() > finishedBar.end)
      it = finishedBar.keyframes.erase(it);
    else
      ++it;
  }
  finishedBar.keyframes.insert(finishedBar.end, m_currentCrop);

  int insertPos = 0;
  while (insertPos < m_bars.size() &&
         m_bars.at(insertPos).start < finishedBar.start) {
    ++insertPos;
  }
  m_bars.insert(insertPos, finishedBar);
  shiftIndicesAfterInsert(insertPos);

  m_hasPendingBar = false;
  m_pendingBar = Bar{};
  emit pendingBarChanged();
  emit timelineChanged();
  emit selectionChanged();
  emit currentHasKeyframeChanged();
  updateCropForFrame(m_currentFrame);
  setStatus(QString("Bar created: frames %1-%2.")
                .arg(finishedBar.start)
                .arg(finishedBar.end));
}

void Backend::setCropForCurrentFrame(const QRectF &crop) {
  const QRectF adjusted = normalizedCrop(crop);
  if (sameCrop(adjusted, m_currentCrop))
    return;

  m_currentCrop = adjusted;
  emit currentCropChanged();

  for (Bar &bar : m_bars) {
    if (m_currentFrame >= bar.start && m_currentFrame <= bar.end) {
      bar.keyframes.insert(m_currentFrame, adjusted);
      emit timelineChanged();
      emit currentHasKeyframeChanged();
      return;
    }
  }

  if (canEditPendingBar(m_currentFrame)) {
    m_pendingBar.keyframes.insert(m_currentFrame, adjusted);
    emit timelineChanged();
    emit currentHasKeyframeChanged();
  }
}

QRectF Backend::cropForBar(const Bar &bar, qulonglong frame) const {
  if (bar.keyframes.isEmpty())
    return QRectF(0, 0, 1, 1);
  auto upper = bar.keyframes.lowerBound(frame);
  if (upper == bar.keyframes.cbegin())
    return upper.value();
  if (upper == bar.keyframes.cend())
    return std::prev(upper).value();
  if (upper.key() == frame)
    return upper.value();

  const auto lower = std::prev(upper);
  const double amount = static_cast<double>(frame - lower.key()) /
                        static_cast<double>(upper.key() - lower.key());
  const QRectF &from = lower.value();
  const QRectF &to = upper.value();
  return QRectF(from.x() + (to.x() - from.x()) * amount,
                from.y() + (to.y() - from.y()) * amount,
                from.width() + (to.width() - from.width()) * amount,
                from.height() + (to.height() - from.height()) * amount);
}

void Backend::updateCropForFrame(qulonglong frame) {
  QRectF crop(0, 0, 1, 1);
  bool matchedBar = false;
  for (const Bar &bar : m_bars) {
    if (frame >= bar.start && frame <= bar.end) {
      crop = cropForBar(bar, frame);
      matchedBar = true;
      break;
    }
  }
  if (!matchedBar && canEditPendingBar(frame))
    crop = cropForBar(m_pendingBar, frame);
  if (sameCrop(crop, m_currentCrop))
    return;
  m_currentCrop = crop;
  emit currentCropChanged();
}

bool Backend::keyedFramePrevious() {
  qulonglong target = 0;
  bool found = false;
  for (const Bar &bar : m_bars) {
    for (auto it = bar.keyframes.cbegin(); it != bar.keyframes.cend(); ++it) {
      if (it.key() < m_currentFrame && (!found || it.key() > target)) {
        target = it.key();
        found = true;
      }
    }
  }
  if (m_hasPendingBar) {
    for (auto it = m_pendingBar.keyframes.cbegin();
         it != m_pendingBar.keyframes.cend(); ++it) {
      if (canEditPendingBar(it.key()) && it.key() < m_currentFrame &&
          (!found || it.key() > target)) {
        target = it.key();
        found = true;
      }
    }
  }
  return found && seekToFrame(target);
}

bool Backend::keyedFrameNext() {
  qulonglong target = 0;
  bool found = false;
  for (const Bar &bar : m_bars) {
    for (auto it = bar.keyframes.cbegin(); it != bar.keyframes.cend(); ++it) {
      if (it.key() > m_currentFrame && (!found || it.key() < target)) {
        target = it.key();
        found = true;
      }
    }
  }
  if (m_hasPendingBar) {
    for (auto it = m_pendingBar.keyframes.cbegin();
         it != m_pendingBar.keyframes.cend(); ++it) {
      if (canEditPendingBar(it.key()) && it.key() > m_currentFrame &&
          (!found || it.key() < target)) {
        target = it.key();
        found = true;
      }
    }
  }
  return found && seekToFrame(target);
}

QString Backend::cropExpression(const Bar &bar, int component,
                                qulonglong frameOffset) const {
  const auto valueFor = [component](const QRectF &crop) {
    switch (component) {
    case 0:
      return crop.x();
    case 1:
      return crop.y();
    case 2:
      return crop.width();
    default:
      return crop.height();
    }
  };
  const auto number = [](double value) {
    return QLocale::c().toString(value, 'g', 12);
  };

  if (bar.keyframes.isEmpty())
    return component < 2 ? QStringLiteral("0") : QStringLiteral("1");

  const QString frame = frameOffset == 0
                            ? QStringLiteral("n")
                            : QStringLiteral("(n+%1)").arg(frameOffset);
  QString expression = number(valueFor(bar.keyframes.last()));
  if (bar.keyframes.size() == 1)
    return expression;

  auto next = std::prev(bar.keyframes.cend());
  while (next != bar.keyframes.cbegin()) {
    const auto current = std::prev(next);
    const double fromValue = valueFor(current.value());
    const double toValue = valueFor(next.value());
    const qulonglong span = next.key() - current.key();
    const QString amount =
        QStringLiteral("(%1-%2)/%3").arg(frame).arg(current.key()).arg(span);
    const QString interpolation =
        QStringLiteral("(%1+(%2-%1)*%3)")
            .arg(number(fromValue), number(toValue), amount);
    expression = QStringLiteral("if(lt(%1,%2),%3,%4)")
                     .arg(frame)
                     .arg(next.key())
                     .arg(interpolation, expression);
    next = current;
  }
  return expression;
}
QSize Backend::exportCanvasSize(int exportIndex) const {
  const double landscapeAspect =
      m_exportTargetAspect > 0.0 ? m_exportTargetAspect : (16.0 / 9.0);
  const int height = std::max(2, m_player.videoHeight() & ~1);
  const double targetAspect =
      exportIndex == 0 ? landscapeAspect : (1.0 / landscapeAspect);
  const int width =
      std::max(2, static_cast<int>(std::llround(height * targetAspect)) & ~1);
  return QSize(width, height);
}

bool Backend::writeExportSendCmdFile(const QString &cmdPath, int sourceWidth,
                                     int sourceHeight, double fps,
                                     qulonglong frameOffset,
                                     qulonglong frameEnd,
                                     QRect &initialCrop) const {
  QSaveFile cmdFile(cmdPath);
  if (!cmdFile.open(QIODevice::WriteOnly | QIODevice::Text))
    return false;

  auto pixelCropForFrame = [&](qulonglong frame) -> QRect {
    QRectF norm(0.0, 0.0, 1.0, 1.0);
    for (const Bar &bar : m_bars) {
      if (frame >= bar.start && frame <= bar.end) {
        norm = cropForBar(bar, frame);
        break;
      }
    }
    int cw = std::clamp(
        static_cast<int>(std::llround(norm.width() * sourceWidth)) & ~1, 2,
        sourceWidth);
    int ch = std::clamp(
        static_cast<int>(std::llround(norm.height() * sourceHeight)) & ~1, 2,
        sourceHeight);
    int cx = std::clamp(static_cast<int>(std::llround(norm.x() * sourceWidth)),
                        0, sourceWidth - cw);
    int cy = std::clamp(static_cast<int>(std::llround(norm.y() * sourceHeight)),
                        0, sourceHeight - ch);
    return QRect(cx, cy, cw, ch);
  };

  QRect lastCrop;
  for (qulonglong f = frameOffset; f < frameEnd; ++f) {
    const QRect cur = pixelCropForFrame(f);
    if (f == frameOffset) {
      initialCrop = cur;
      lastCrop = cur;
      continue;
    }
    if (cur == lastCrop)
      continue;
    lastCrop = cur;

    const double relFrame = static_cast<double>(f - frameOffset);
    const double t = std::max(0.0, (relFrame - 0.5) / fps);
    const QString line =
        QStringLiteral("%1 crop w %2, crop h %3, crop x %4, crop y %5;\n")
            .arg(QLocale::c().toString(t, 'f', 6))
            .arg(cur.width())
            .arg(cur.height())
            .arg(cur.x())
            .arg(cur.y());
    cmdFile.write(line.toUtf8());
  }

  return cmdFile.commit();
}

QString Backend::buildExportFilter(int width, int height, double fps,
                                   qulonglong frameOffset, qulonglong frameEnd,
                                   const QString &cmdPath,
                                   const QRect &initialCrop) const {
  const QString trimPrefix =
      QStringLiteral(
          "[0:v]trim=start_frame=%1:end_frame=%2,setpts=PTS-STARTPTS")
          .arg(frameOffset)
          .arg(frameEnd);

  if (cmdPath.isEmpty()) {
    return QStringLiteral("%1,scale=%2:%3:force_original_aspect_ratio=decrease:"
                          "flags=lanczos,"
                          "pad=%2:%3:(ow-iw)/2:(oh-ih)/"
                          "2:black,setsar=1,format=yuv420p[vout]")
        .arg(trimPrefix)
        .arg(width)
        .arg(height);
  }

  QString escapedPath = cmdPath;
  escapedPath.replace('\\', "\\\\");
  escapedPath.replace('\'', "\\'");
  escapedPath.replace(':', "\\:");
  const QString scaleW =
      QStringLiteral("if(gt(iw*%2,ih*%1),%1,max(2,trunc(iw*%2/ih/2)*2))")
          .arg(width)
          .arg(height);
  const QString scaleH =
      QStringLiteral("if(gt(iw*%2,ih*%1),max(2,trunc(ih*%1/iw/2)*2),%2)")
          .arg(width)
          .arg(height);

  const QString fpsStr = QLocale::c().toString(fps, 'f', 6);
  return QStringLiteral("%1,sendcmd=f='%2',crop=w=%3:h=%4:x=%5:y=%6,setsar=1,"
                        "scale=w='%7':h='%8':flags=lanczos:eval=frame[fg];"
                        "color=c=black:s=%9x%10:r=%11[bg];"
                        "[bg][fg]overlay=(W-w)/2:(H-h)/"
                        "2:eval=frame:shortest=1,setsar=1,format=yuv420p[vout]")
      .arg(trimPrefix, escapedPath)
      .arg(initialCrop.width())
      .arg(initialCrop.height())
      .arg(initialCrop.x())
      .arg(initialCrop.y())
      .arg(scaleW, scaleH)
      .arg(width)
      .arg(height)
      .arg(fpsStr);
}

void Backend::exportVideos(const QUrl &folderUrl) {
  exportVideos(folderUrl, defaultScreenWidthPx(), defaultScreenHeightPx(),
               QStringLiteral("px"));
}

void Backend::exportVideos(const QUrl &folderUrl, double targetWidth,
                           double targetHeight, const QString &unit) {
  if (m_exporting) {
    setStatus("An export is already running.");
    return;
  }
  if (m_sourcePath.isEmpty() || m_frameCount == 0 ||
      m_player.frameRate() <= 0.0) {
    setStatus("Open a video before exporting.");
    return;
  }

  const QString folderPath = folderUrl.toLocalFile();
  const QDir outputDirectory(folderPath);
  if (folderPath.isEmpty() || !outputDirectory.exists()) {
    setStatus("Choose an existing folder for the exports.");
    return;
  }
  if (m_player.videoWidth() <= 0 || m_player.videoHeight() <= 0) {
    setStatus("Could not determine the source video dimensions.");
    return;
  }
  if (targetWidth <= 0.0 || targetHeight <= 0.0) {
    setStatus("Enter positive target screen width and height.");
    return;
  }

  Q_UNUSED(unit)
  const double majorDim = std::max(targetWidth, targetHeight);
  const double minorDim = std::min(targetWidth, targetHeight);
  m_exportTargetAspect = majorDim / minorDim;
  m_exportLandscapeSize =
      QSize(std::max(2, static_cast<int>(std::llround(majorDim)) & ~1),
            std::max(2, static_cast<int>(std::llround(minorDim)) & ~1));

  const QFileInfo source(m_sourcePath);
  const QString base = source.completeBaseName();
  m_exportPaths = {outputDirectory.filePath(base + "_width_more.mp4"),
                   outputDirectory.filePath(base + "_height_more.mp4")};

  m_exportChunkFrames =
      std::max(1, static_cast<int>(std::llround(m_player.frameRate() * 10.0)));
  m_exportChunkCount = static_cast<int>(
      (m_frameCount + m_exportChunkFrames - 1) / m_exportChunkFrames);
  m_exportTotalChunks = m_exportChunkCount * 2;
  m_exportCompletedChunks = 0;
  m_exportIndex = 0;
  m_exportProgress = 0;
  m_exportConcatenating = false;
  m_exportOutputBuffer.clear();
  m_exporting = true;
  emit exportProgressChanged();
  startNextExport();
}

void Backend::startNextExport() {
  if (!m_exporting || m_exportIndex >= m_exportPaths.size())
    return;

  const QSize canvas = exportCanvasSize(m_exportIndex);
  const int width = canvas.width();
  const int height = canvas.height();
  const QString suffix = m_exportIndex == 0 ? QStringLiteral("width_more")
                                            : QStringLiteral("height_more");
  m_exportWorkDirectory =
      QFileInfo(m_exportPaths.at(m_exportIndex)).absolutePath() +
      QStringLiteral("/.%1_%2.resume")
          .arg(QFileInfo(m_sourcePath).completeBaseName(), suffix);
  QDir work(m_exportWorkDirectory);
  if (!work.exists() && !QDir().mkpath(m_exportWorkDirectory)) {
    failExport(QString("Could not create resume folder: %1")
                   .arg(m_exportWorkDirectory));
    return;
  }
  m_exportManifestPath = work.filePath("manifest.json");

  QJsonArray cropData;
  for (const Bar &bar : m_bars) {
    QJsonArray keys;
    for (auto it = bar.keyframes.cbegin(); it != bar.keyframes.cend(); ++it) {
      const QRectF &crop = it.value();
      keys.append(QJsonArray{static_cast<double>(it.key()), crop.x(), crop.y(),
                             crop.width(), crop.height()});
    }
    cropData.append(QJsonObject{{"start", static_cast<double>(bar.start)},
                                {"end", static_cast<double>(bar.end)},
                                {"keyframes", keys}});
  }
  const QFileInfo source(m_sourcePath);
  const QJsonObject expected{
      {"source", source.canonicalFilePath()},
      {"sourceSize", static_cast<double>(source.size())},
      {"sourceModified", source.lastModified().toMSecsSinceEpoch()},
      {"frameCount", static_cast<double>(m_frameCount)},
      {"frameRate", m_player.frameRate()},
      {"sourceWidth", m_player.videoWidth()},
      {"sourceHeight", m_player.videoHeight()},
      {"canvasWidth", width},
      {"canvasHeight", height},
      {"chunkFrames", m_exportChunkFrames},
      {"cropData", cropData}};

  if (QFileInfo::exists(m_exportManifestPath)) {
    QFile manifestFile(m_exportManifestPath);
    if (!manifestFile.open(QIODevice::ReadOnly)) {
      failExport(QString("Could not read resume manifest: %1")
                     .arg(m_exportManifestPath));
      return;
    }
    const QJsonDocument existing =
        QJsonDocument::fromJson(manifestFile.readAll());
    bool matches = existing.isObject();
    if (matches) {
      for (auto it = expected.constBegin(); it != expected.constEnd(); ++it) {
        if (existing.object().value(it.key()) != it.value()) {
          matches = false;
          break;
        }
      }
    }
    if (!matches) {
      failExport(
          QString(
              "Resume data at %1 does not match this source, crop, or display. "
              "Use another export folder or remove that resume folder.")
              .arg(m_exportWorkDirectory));
      return;
    }
  } else {
    m_exportManifest = expected;
    writeExportManifest();
    if (!m_exporting)
      return;
  }

  if (QFileInfo::exists(m_exportPaths.at(m_exportIndex))) {
    QFile manifestFile(m_exportManifestPath);
    const QJsonObject completedManifest =
        manifestFile.open(QIODevice::ReadOnly)
            ? QJsonDocument::fromJson(manifestFile.readAll()).object()
            : QJsonObject{};
    if (completedManifest.value("completed").toBool()) {
      m_exportCompletedChunks += m_exportChunkCount;
      ++m_exportIndex;
      if (m_exportIndex >= m_exportPaths.size()) {
        m_exporting = false;
        m_exportProgress = 100;
        emit exportProgressChanged();
        setStatus(QString("Both exports are already complete in %1.")
                      .arg(QFileInfo(m_exportPaths.first()).absolutePath()));
        return;
      }
      startNextExport();
      return;
    }
    failExport(
        QString("Output already exists without a completed resume record: %1")
            .arg(m_exportPaths.at(m_exportIndex)));
    return;
  }

  m_exportManifest = expected;
  m_exportChunkIndex = 0;
  while (m_exportChunkIndex < m_exportChunkCount &&
         QFileInfo::exists(exportChunkPath(m_exportChunkIndex)) &&
         QFileInfo(exportChunkPath(m_exportChunkIndex)).size() > 0) {
    ++m_exportChunkIndex;
    ++m_exportCompletedChunks;
  }
  m_exportProgress = m_exportTotalChunks > 0
                         ? m_exportCompletedChunks * 100 / m_exportTotalChunks
                         : 0;
  emit exportProgressChanged();
  startNextExportChunk();
}

QString Backend::exportChunkPath(int index) const {
  return QDir(m_exportWorkDirectory)
      .filePath(QString("chunk_%1.mp4").arg(index, 6, 10, QLatin1Char('0')));
}

void Backend::startNextExportChunk() {
  if (!m_exporting)
    return;
  if (m_exportChunkIndex >= m_exportChunkCount) {
    startExportConcatenation();
    return;
  }

  m_exportOutputBuffer.clear();
  m_exportFrameOffset = static_cast<qulonglong>(m_exportChunkIndex) *
                        static_cast<qulonglong>(m_exportChunkFrames);
  m_exportFrameEnd = std::min<qulonglong>(
      m_frameCount, m_exportFrameOffset + m_exportChunkFrames);
  const qulonglong frameCount = m_exportFrameEnd - m_exportFrameOffset;
  const double fps = m_player.frameRate();
  const double startSeconds = static_cast<double>(m_exportFrameOffset) / fps;
  const double duration = static_cast<double>(frameCount) / fps;
  const QString suffix = m_exportIndex == 0 ? "width_more" : "height_more";
  const QSize canvas = exportCanvasSize(m_exportIndex);
  const int width = canvas.width();
  const int height = canvas.height();
  const QString partialPath =
      QDir(m_exportWorkDirectory)
          .filePath(QString("chunk_%1.part.mp4")
                        .arg(m_exportChunkIndex, 6, 10, QLatin1Char('0')));
  bool hasActiveBar = false;
  for (const Bar &bar : m_bars) {
    if (bar.start < m_exportFrameEnd && bar.end >= m_exportFrameOffset) {
      hasActiveBar = true;
      break;
    }
  }

  QString cmdPath;
  QRect initialCrop;
  if (hasActiveBar) {
    cmdPath =
        QDir(m_exportWorkDirectory)
            .filePath(QString("chunk_%1.cmd")
                          .arg(m_exportChunkIndex, 6, 10, QLatin1Char('0')));
    if (!writeExportSendCmdFile(
            cmdPath, m_player.videoWidth(), m_player.videoHeight(), fps,
            m_exportFrameOffset, m_exportFrameEnd, initialCrop)) {
      failExport("Could not write per-frame crop command file.");
      return;
    }
  }

  const QString filterGraph =
      buildExportFilter(width, height, fps, m_exportFrameOffset,
                        m_exportFrameEnd, cmdPath, initialCrop);
  setStatus(QString("Rendering %1, segment %2 of %3 (%4 of 2 formats)...")
                .arg(suffix)
                .arg(m_exportChunkIndex + 1)
                .arg(m_exportChunkCount)
                .arg(m_exportIndex + 1));

  QStringList arguments{
      "-hide_banner", "-nostdin", "-loglevel",  "error",           "-progress",
      "pipe:1",       "-i",       m_sourcePath, "-filter_complex", filterGraph};
  if (m_player.hasAudio()) {
    const QString audioFilter =
        QString("atrim=start=%1:duration=%2,asetpts=PTS-STARTPTS")
            .arg(QLocale::c().toString(startSeconds, 'f', 9),
                 QLocale::c().toString(duration, 'f', 9));
    arguments << "-af" << audioFilter;
  }
  arguments << "-map" << "[vout]" << "-map" << "0:a?"
            << "-c:v" << "h264_nvenc" << "-preset" << "p4" << "-rc" << "vbr"
            << "-cq" << "19" << "-b:v" << "0" << "-pix_fmt" << "yuv420p"
            << "-c:a" << "aac" << "-b:a" << "192k" << "-movflags"
            << "+faststart" << "-y" << partialPath;
  m_exportManifest.insert("activeFormat", suffix);
  writeExportManifest();
  if (!m_exporting)
    return;
  m_exportProcess.setProgram(QStringLiteral("ffmpeg"));
  m_exportProcess.setArguments(arguments);
  m_exportProcess.start();
}

void Backend::startExportConcatenation() {
  QSaveFile listFile(QDir(m_exportWorkDirectory).filePath("concat.txt"));
  if (!listFile.open(QIODevice::WriteOnly | QIODevice::Text)) {
    failExport(QString("Could not create the resume concat list: %1")
                   .arg(listFile.errorString()));
    return;
  }
  for (int i = 0; i < m_exportChunkCount; ++i) {
    QString path = QFileInfo(exportChunkPath(i)).absoluteFilePath();
    path.replace("'", "'\\''");
    listFile.write(QString("file '%1'\n").arg(path).toUtf8());
  }
  if (!listFile.commit()) {
    failExport(QString("Could not save the resume concat list: %1")
                   .arg(listFile.errorString()));
    return;
  }

  m_exportOutputBuffer.clear();
  m_exportConcatenating = true;
  const QString stagedOutput =
      QDir(m_exportWorkDirectory).filePath("final.part.mp4");
  setStatus(QString("Joining saved segments for %1...")
                .arg(QFileInfo(m_exportPaths.at(m_exportIndex)).fileName()));
  const QString listPath = QDir(m_exportWorkDirectory).filePath("concat.txt");
  m_exportProcess.setProgram(QStringLiteral("ffmpeg"));
  m_exportProcess.setArguments({"-hide_banner", "-nostdin", "-loglevel",
                                "error", "-progress", "pipe:1", "-f", "concat",
                                "-safe", "0", "-i", listPath, "-c", "copy",
                                "-movflags", "+faststart", "-y", stagedOutput});
  m_exportProcess.start();
}

void Backend::finishExportProcess(int exitCode,
                                  QProcess::ExitStatus exitStatus) {
  if (!m_exporting)
    return;
  if (exitStatus != QProcess::NormalExit || exitCode != 0) {
    const QString details =
        QString::fromLocal8Bit(m_exportProcess.readAllStandardError())
            .trimmed();
    failExport(
        details.isEmpty()
            ? QString("FFmpeg export failed (%1). Resume data is preserved.")
                  .arg(exitCode)
            : QString("FFmpeg export failed: %1. Resume data is preserved.")
                  .arg(details));
    return;
  }

  if (m_exportConcatenating) {
    m_exportConcatenating = false;
    const QString stagedOutput =
        QDir(m_exportWorkDirectory).filePath("final.part.mp4");
    if (!QFile::rename(stagedOutput, m_exportPaths.at(m_exportIndex))) {
      failExport(QString("Could not finalize export file: %1")
                     .arg(m_exportPaths.at(m_exportIndex)));
      return;
    }
    m_exportManifest.insert("completed", true);
    writeExportManifest();
    if (!m_exporting)
      return;
    ++m_exportIndex;
    if (m_exportIndex < m_exportPaths.size()) {
      startNextExport();
      return;
    }
    m_exporting = false;
    m_exportProgress = 100;
    emit exportProgressChanged();
    setStatus(QString("Exported both display formats to %1.")
                  .arg(QFileInfo(m_exportPaths.first()).absolutePath()));
    return;
  }

  const QString partialPath =
      QDir(m_exportWorkDirectory)
          .filePath(QString("chunk_%1.part.mp4")
                        .arg(m_exportChunkIndex, 6, 10, QLatin1Char('0')));
  const QString finalChunk = exportChunkPath(m_exportChunkIndex);
  if (!QFileInfo::exists(partialPath) || QFileInfo(partialPath).size() == 0 ||
      !QFile::rename(partialPath, finalChunk)) {
    failExport(
        "FFmpeg did not produce a valid segment. Resume data is preserved.");
    return;
  }
  ++m_exportChunkIndex;
  ++m_exportCompletedChunks;
  m_exportProgress =
      m_exportTotalChunks > 0
          ? std::min(99, m_exportCompletedChunks * 100 / m_exportTotalChunks)
          : 0;
  emit exportProgressChanged();
  writeExportManifest();
  startNextExportChunk();
}

void Backend::writeExportManifest() {
  QSaveFile file(m_exportManifestPath);
  if (!file.open(QIODevice::WriteOnly)) {
    failExport(
        QString("Could not write resume manifest: %1").arg(file.errorString()));
    return;
  }
  if (file.write(QJsonDocument(m_exportManifest).toJson()) < 0 ||
      !file.commit()) {
    failExport(
        QString("Could not save resume manifest: %1").arg(file.errorString()));
  }
}

void Backend::failExport(const QString &message) {
  if (m_exportProcess.state() != QProcess::NotRunning)
    m_exportProcess.kill();
  m_exportConcatenating = false;
  m_exportOutputBuffer.clear();
  m_exporting = false;
  emit exportProgressChanged();
  setStatus(message);
}
