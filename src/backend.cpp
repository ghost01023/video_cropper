#include "backend.h"

#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QLocale>
#include <QScreen>
#include <algorithm>
#include <cmath>

Backend::Backend(QObject *parent) : QObject(parent), m_player(this) {
  connect(&m_exportProcess, &QProcess::readyReadStandardOutput, this, [this] {
    if (m_exportConcatenating)
      return;
    m_exportOutputBuffer += m_exportProcess.readAllStandardOutput();
    const int lastNewline = m_exportOutputBuffer.lastIndexOf('\n');
    if (lastNewline < 0)
      return;
    const QByteArray completeLines =
        m_exportOutputBuffer.left(lastNewline + 1);
    m_exportOutputBuffer.remove(0, lastNewline + 1);
    const QList<QByteArray> lines = completeLines.split('\n');
    const double duration =
        m_player.frameRate() > 0
            ? static_cast<double>(m_exportFrameEnd - m_exportFrameOffset) /
                  m_player.frameRate()
            : 0.0;
    for (const QByteArray &line : lines) {
      if (!line.startsWith("out_time_us=") || duration <= 0)
        continue;
      bool valid = false;
      const double elapsed =
          line.mid(sizeof("out_time_us=") - 1).toDouble(&valid) / 1e6;
      if (!valid)
        continue;
      const int perChunk = duration > 0
                               ? static_cast<int>(elapsed / duration * 100.0)
                               : 0;
      const int progress = m_exportTotalChunks > 0
                               ? std::clamp(
                                     (m_exportCompletedChunks * 100 +
                                      std::min(perChunk, 99)) /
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
              failExport("Could not start FFmpeg. Make sure ffmpeg is installed and on PATH.");
            }
          });

  connect(&m_player, &MpvPlayer::framePositionChanged, this,
          [this](uint64_t frame) { setCurrentFrame(frame); });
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
}

QString Backend::title() const { return m_title; }
qulonglong Backend::currentFrame() const { return m_currentFrame; }
qulonglong Backend::frameCount() const { return m_frameCount; }
double Backend::frameRate() const { return m_player.frameRate(); }
int Backend::sourceWidth() const { return m_player.videoWidth(); }
int Backend::sourceHeight() const { return m_player.videoHeight(); }
bool Backend::sourceHasAudio() const { return m_player.hasAudio(); }
QRectF Backend::currentCrop() const { return m_currentCrop; }
bool Backend::currentHasKeyframe() const {
  return hasKeyframeAt(m_currentFrame);
}
int Backend::selectedBar() const {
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
  return m_playbackLoop == PlaybackLoop::CurrentBar ? "One bar" : "Marked sequence";
}
bool Backend::exporting() const { return m_exporting; }
int Backend::exportProgress() const { return m_exportProgress; }
QString Backend::status() const { return m_status; }

bool Backend::sameCrop(const QRectF &first, const QRectF &second) {
  constexpr double epsilon = 1e-8;
  return std::abs(first.x() - second.x()) < epsilon &&
         std::abs(first.y() - second.y()) < epsilon &&
         std::abs(first.width() - second.width()) < epsilon &&
         std::abs(first.height() - second.height()) < epsilon;
}

bool Backend::hasKeyframeAt(qulonglong frame) const {
  if (m_hasPendingBar && m_pendingBar.keyframes.contains(frame))
    return true;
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

void Backend::setCurrentFrame(qulonglong frame) {
  if (m_frameCount > 0)
    frame = std::min(frame, m_frameCount - 1);
  if (m_currentFrame == frame)
    return;
  m_currentFrame = frame;
  emit currentFrameChanged();
  emit currentHasKeyframeChanged();
  updateCropForFrame(frame);
  handleMarkedPlaybackFrame(frame);
}

void Backend::openVideo() { setStatus("Choose a video to open."); }

void Backend::openVideo(const QUrl &url) {
  const QString path = url.toLocalFile();
  if (path.isEmpty() || !QFileInfo::exists(path)) {
    setStatus("The selected video could not be found.");
    return;
  }

  if (!m_player.loadFile(path)) {
    setStatus("Could not read video frame information.");
    return;
  }

  m_sourcePath = path;
  m_bars.clear();
  m_hasPendingBar = false;
  emit pendingBarChanged();
  m_selectedBars.clear();
  m_selectionAnchor = -1;
  setMarkedPlayback(false);
  m_currentFrame = 0;
  m_frameCount = m_player.frameCount();
  m_currentCrop = QRectF(0, 0, 1, 1);
  emit currentFrameChanged();
  emit frameCountChanged();
  emit timelineChanged();
  emit selectionChanged();
  emit currentHasKeyframeChanged();
  emit currentCropChanged();
  setStatus(QString("Opened %1").arg(QFileInfo(path).fileName()));
  togglePause();
}

bool Backend::togglePause() {
  if (!m_player.isPaused())
    return m_player.setPaused(true);
  if (m_markedPlayback)
    return m_player.setPaused(false);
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
  if (!m_markedPlayback || m_playbackBar < 0 ||
      m_playbackBar >= m_bars.size())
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
    m_player.setPaused(true);
    return;
  }

  m_playbackBar = next;
  if (!m_player.seekToFrame(m_bars.at(next).start) ||
      !m_player.setPaused(false)) {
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
  if (!m_player.seekToFrame(start) || !m_player.setPaused(false)) {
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
  if (index < 0) {
    setStatus("Select a bar or place the playhead inside one to loop it.");
    return;
  }
  m_playbackBar = index;
  m_playbackLoop = PlaybackLoop::CurrentBar;
  emit loopModeChanged();
  setMarkedPlayback(true);
  if (!m_player.seekToFrame(m_bars.at(index).start) ||
      !m_player.setPaused(false)) {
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
  const int current = selectedBar() < 0
                          ? 0
                          : selectedBar();
  const int next =
      std::clamp(current + delta, 0, static_cast<int>(m_bars.size()) - 1);
  if (extend) {
    if (m_selectionAnchor < 0)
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
  emit timelineChanged();
  emit selectionChanged();
  setStatus(QString("Selected bar %1 of %2.")
                .arg(next + 1)
                .arg(m_bars.size()));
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
  }

  const bool mark = !std::all_of(
      m_selectedBars.cbegin(), m_selectedBars.cend(),
      [this](int index) { return m_bars.at(index).marked; });
  for (int index : m_selectedBars)
    m_bars[index].marked = mark;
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
      m_bars[index].marked = !m_bars.at(index).marked;
    setStatus("Inverted marks on selected bars.");
  }
  emit timelineChanged();
}

void Backend::splitBarAtCurrentFrame() {
  if (!m_selectedBars.isEmpty() && m_selectedBars.size() != 1) {
    setStatus("Select one bar before splitting.");
    return;
  }
  int index = selectedBar();
  if (index < 0 || index >= m_bars.size()) {
    for (int i = 0; i < m_bars.size(); ++i) {
      if (m_currentFrame >= m_bars.at(i).start &&
          m_currentFrame <= m_bars.at(i).end) {
        index = i;
        break;
      }
    }
  }
  if (index < 0 || index >= m_bars.size()) {
    setStatus("Place the playhead inside a bar to split it.");
    return;
  }

  const Bar original = m_bars.at(index);
  if (m_currentFrame <= original.start || m_currentFrame > original.end) {
    setStatus("The split point must be after the bar start and no later than its end.");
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
  m_selectedBars = {index, index + 1};
  m_selectionAnchor = index;
  emit timelineChanged();
  emit selectionChanged();
  emit currentHasKeyframeChanged();
  setStatus(QString("Split bar at frame %1.").arg(m_currentFrame));
}

void Backend::joinSelectedBars() {
  if (m_selectedBars.size() != 2) {
    setStatus("Select exactly two neighboring bars with Shift+H/L to join.");
    return;
  }
  const int firstIndex = m_selectedBars.at(0);
  const int secondIndex = m_selectedBars.at(1);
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
  joined.keyframes.remove(left.end);
  for (auto it = right.keyframes.cbegin(); it != right.keyframes.cend(); ++it) {
    if (it.key() != right.start)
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

bool Backend::frameNext() { return m_player.frameNext(); }
bool Backend::framePrevious() { return m_player.framePrevious(); }

bool Backend::seekToFrame(qulonglong frameNo) {
  if (!m_player.seekToFrame(frameNo))
    return false;
  setCurrentFrame(frameNo);
  return true;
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
  return std::any_of(m_bars.cbegin(), m_bars.cend(), [start, end](const Bar &bar) {
    return start <= bar.end && end >= bar.start;
  });
}

void Backend::beginBar() {
  if (m_frameCount == 0) {
    setStatus("Open a video before creating a timeline bar.");
    return;
  }
  if (m_hasPendingBar) {
    setStatus("Finish the current bar with O before starting another.");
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
  emit currentHasKeyframeChanged();
  setStatus(QString("Bar starts at frame %1; move to its end and press O.")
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
    emit pendingBarChanged();
    emit currentHasKeyframeChanged();
    setStatus("That bar overlaps an existing bar and was discarded.");
    return;
  }

  m_pendingBar.end = m_currentFrame;
  m_pendingBar.keyframes.insert(m_currentFrame, m_currentCrop);
  m_bars.append(m_pendingBar);
  std::sort(m_bars.begin(), m_bars.end(),
            [](const Bar &a, const Bar &b) { return a.start < b.start; });
  m_hasPendingBar = false;
  emit pendingBarChanged();
  emit timelineChanged();
  emit currentHasKeyframeChanged();
  updateCropForFrame(m_currentFrame);
  setStatus(QString("Bar created: frames %1-%2.")
                .arg(m_pendingBar.start)
                .arg(m_pendingBar.end));
}

void Backend::setCropForCurrentFrame(const QRectF &crop) {
  const QRectF adjusted = normalizedCrop(crop);
  if (sameCrop(adjusted, m_currentCrop))
    return;

  m_currentCrop = adjusted;
  emit currentCropChanged();
  if (m_hasPendingBar && m_currentFrame >= m_pendingBar.start) {
    m_pendingBar.keyframes.insert(m_currentFrame, adjusted);
    emit currentHasKeyframeChanged();
    return;
  }

  for (Bar &bar : m_bars) {
    if (m_currentFrame >= bar.start && m_currentFrame <= bar.end) {
      bar.keyframes.insert(m_currentFrame, adjusted);
      emit timelineChanged();
      emit currentHasKeyframeChanged();
      return;
    }
  }
}

QRectF Backend::cropForBar(const Bar &bar, qulonglong frame) const {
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
  for (const Bar &bar : m_bars) {
    if (frame >= bar.start && frame <= bar.end) {
      crop = cropForBar(bar, frame);
      break;
    }
  }
  if (m_hasPendingBar && frame >= m_pendingBar.start) {
    crop = cropForBar(m_pendingBar, frame);
  }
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
  return found && seekToFrame(target);
}

QString Backend::cropExpression(const Bar &bar, int component,
                                int frameOffset) const {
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
                            ? QStringLiteral("N")
                            : QStringLiteral("(N+%1)").arg(frameOffset);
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

QString Backend::buildExportFilter(int width, int height, int sourceWidth,
                                   int sourceHeight, int frameOffset) const {
  QString xExpression = QStringLiteral("0");
  QString yExpression = QStringLiteral("0");
  QString widthExpression = QStringLiteral("1");
  QString heightExpression = QStringLiteral("1");

  for (const Bar &bar : m_bars) {
    const QString frame = frameOffset == 0
                              ? QStringLiteral("N")
                              : QStringLiteral("(N+%1)").arg(frameOffset);
    const QString inBar = QStringLiteral("between(%1,%2,%3)")
                              .arg(frame)
                              .arg(bar.start)
                              .arg(bar.end);
    xExpression = QStringLiteral("if(%1,%2,%3)")
                      .arg(inBar, cropExpression(bar, 0, frameOffset), xExpression);
    yExpression = QStringLiteral("if(%1,%2,%3)")
                      .arg(inBar, cropExpression(bar, 1, frameOffset), yExpression);
    widthExpression = QStringLiteral("if(%1,%2,%3)")
                          .arg(inBar, cropExpression(bar, 2, frameOffset), widthExpression);
    heightExpression =
        QStringLiteral("if(%1,%2,%3)")
            .arg(inBar, cropExpression(bar, 3, frameOffset), heightExpression);
  }

  const QString aspect =
      QStringLiteral("((%1)*%2/((%3)*%4))")
          .arg(widthExpression)
          .arg(sourceWidth)
          .arg(heightExpression)
          .arg(sourceHeight);
  const QString outputAspect =
      QStringLiteral("(%1/%2)").arg(width).arg(height);
  const QString contentWidth =
      QStringLiteral("if(gt(%1,%2),%3,%4*%1)")
          .arg(aspect, outputAspect)
          .arg(width)
          .arg(height);
  const QString contentHeight =
      QStringLiteral("if(gt(%1,%2),%3/%1,%4)")
          .arg(aspect, outputAspect)
          .arg(width)
          .arg(height);
  const QString offsetX = QStringLiteral("((%1-%2)/2)").arg(width).arg(contentWidth);
  const QString offsetY =
      QStringLiteral("((%1-%2)/2)").arg(height).arg(contentHeight);
  const QString sampleX =
      QStringLiteral("((%1+((X-%2)/%3)*%4)*%5)")
          .arg(xExpression, offsetX, contentWidth, widthExpression)
          .arg(width);
  const QString sampleY =
      QStringLiteral("((%1+((Y-%2)/%3)*%4)*%5)")
          .arg(yExpression, offsetY, contentHeight, heightExpression)
          .arg(height);
  const QString inside =
      QStringLiteral("(between(X,%1,(%1+%2))*between(Y,%3,(%3+%4)))")
          .arg(offsetX, contentWidth, offsetY, contentHeight);
  const QString red =
      QStringLiteral("if(%1,r(%2,%3),0)").arg(inside, sampleX, sampleY);
  const QString green =
      QStringLiteral("if(%1,g(%2,%3),0)").arg(inside, sampleX, sampleY);
  const QString blue =
      QStringLiteral("if(%1,b(%2,%3),0)").arg(inside, sampleX, sampleY);

  return QStringLiteral(
             "scale=%1:%2:flags=bilinear,format=gbrp,"
             "geq=r='%3':g='%4':b='%5',format=yuv420p")
      .arg(width)
      .arg(height)
      .arg(red, green, blue);
}

void Backend::exportVideos(const QUrl &folderUrl) {
  if (m_exporting) {
    setStatus("An export is already running.");
    return;
  }
  if (m_sourcePath.isEmpty() || m_frameCount == 0) {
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

  QScreen *screen = QGuiApplication::primaryScreen();
  if (!screen) {
    setStatus("Could not determine the display dimensions.");
    return;
  }
  QSize display = screen->geometry().size() * screen->devicePixelRatio();
  int landscapeWidth = std::max(display.width(), display.height());
  int landscapeHeight = std::min(display.width(), display.height());
  landscapeWidth &= ~1;
  landscapeHeight &= ~1;
  if (landscapeWidth < 2 || landscapeHeight < 2) {
    setStatus("The display dimensions are too small to export.");
    return;
  }

  const QFileInfo source(m_sourcePath);
  const QString base = source.completeBaseName();
  m_exportPaths = {
      outputDirectory.filePath(base + "_width_more.mp4"),
      outputDirectory.filePath(base + "_height_more.mp4")};

  m_exportLandscapeSize = QSize(landscapeWidth, landscapeHeight);
  m_exportChunkFrames = std::max(
      1, static_cast<int>(std::llround(m_player.frameRate() * 10.0)));
  m_exportChunkCount =
      static_cast<int>((m_frameCount + m_exportChunkFrames - 1) /
                       m_exportChunkFrames);
  m_exportTotalChunks = m_exportChunkCount * 2;
  m_exportCompletedChunks = 0;
  m_exportIndex = 0;
  m_exportProgress = 0;
  m_exportOutputBuffer.clear();
  m_exporting = true;
  emit exportProgressChanged();
  startNextExport();
}

void Backend::startNextExport() {
  if (!m_exporting || m_exportIndex >= m_exportPaths.size())
    return;

  int width = m_exportLandscapeSize.width();
  int height = m_exportLandscapeSize.height();
  if (m_exportIndex == 1)
    std::swap(width, height);

  const QString suffix =
      m_exportIndex == 0 ? QStringLiteral("width_more")
                         : QStringLiteral("height_more");
  m_exportWorkDirectory =
      QFileInfo(m_exportPaths.at(m_exportIndex)).absolutePath() +
      QStringLiteral("/.%1_%2.resume")
          .arg(QFileInfo(m_sourcePath).completeBaseName(), suffix);
  QDir work(m_exportWorkDirectory);
  if (!work.exists() && !QDir().mkpath(m_exportWorkDirectory)) {
    failExport(QString("Could not create resume folder: %1").arg(m_exportWorkDirectory));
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
    const QJsonDocument existing = QJsonDocument::fromJson(manifestFile.readAll());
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
      failExport(QString("Resume data at %1 does not match this source, crop, or display. Use another export folder or remove that resume folder.")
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
    failExport(QString("Output already exists without a completed resume record: %1")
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

  m_exportFrameOffset = m_exportChunkIndex * m_exportChunkFrames;
  m_exportFrameEnd =
      std::min<qulonglong>(m_frameCount, m_exportFrameOffset +
                                              m_exportChunkFrames);
  const int frameCount = m_exportFrameEnd - m_exportFrameOffset;
  const double fps = m_player.frameRate();
  const double startSeconds = m_exportFrameOffset / fps;
  const double duration = frameCount / fps;
  const QString suffix = m_exportIndex == 0 ? "width_more" : "height_more";
  int width = m_exportLandscapeSize.width();
  int height = m_exportLandscapeSize.height();
  if (m_exportIndex == 1)
    std::swap(width, height);
  const QString partialPath =
      QDir(m_exportWorkDirectory)
          .filePath(QString("chunk_%1.part.mp4")
                        .arg(m_exportChunkIndex, 6, 10, QLatin1Char('0')));
  const QString videoFilter =
      QString("trim=start_frame=%1:end_frame=%2,setpts=PTS-STARTPTS,%3")
          .arg(m_exportFrameOffset)
          .arg(m_exportFrameEnd)
          .arg(buildExportFilter(width, height, m_player.videoWidth(),
                                 m_player.videoHeight(),
                                 m_exportFrameOffset));
  setStatus(QString("Rendering %1, segment %2 of %3 (%4 of 2 formats)...")
                .arg(suffix)
                .arg(m_exportChunkIndex + 1)
                .arg(m_exportChunkCount)
                .arg(m_exportIndex + 1));

  QStringList arguments{"-hide_banner", "-nostdin", "-loglevel", "error",
                        "-progress", "pipe:1", "-i", m_sourcePath, "-vf",
                        videoFilter};
  if (m_player.hasAudio()) {
    const QString audioFilter =
        QString("atrim=start=%1:duration=%2,asetpts=PTS-STARTPTS")
            .arg(QLocale::c().toString(startSeconds, 'f', 9),
                 QLocale::c().toString(duration, 'f', 9));
    arguments << "-af" << audioFilter;
  }
  arguments << "-map" << "0:v:0" << "-map" << "0:a?"
            << "-c:v" << "libx264" << "-preset" << "medium" << "-crf"
            << "18" << "-pix_fmt" << "yuv420p" << "-c:a" << "aac" << "-b:a"
            << "192k" << "-movflags" << "+faststart" << "-y" << partialPath;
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

  m_exportConcatenating = true;
  const QString stagedOutput =
      QDir(m_exportWorkDirectory).filePath("final.part.mp4");
  setStatus(QString("Joining saved segments for %1...")
                .arg(QFileInfo(m_exportPaths.at(m_exportIndex)).fileName()));
  const QString listPath =
      QDir(m_exportWorkDirectory).filePath("concat.txt");
  m_exportProcess.setProgram(QStringLiteral("ffmpeg"));
  m_exportProcess.setArguments(
      {"-hide_banner", "-nostdin", "-loglevel", "error", "-progress",
       "pipe:1", "-f", "concat", "-safe", "0", "-i", listPath, "-c", "copy",
       "-movflags", "+faststart", "-y", stagedOutput});
  m_exportProcess.start();
}

void Backend::finishExportProcess(int exitCode,
                                  QProcess::ExitStatus exitStatus) {
  if (!m_exporting)
    return;
  if (exitStatus != QProcess::NormalExit || exitCode != 0) {
    const QString details =
        QString::fromLocal8Bit(m_exportProcess.readAllStandardError()).trimmed();
    failExport(details.isEmpty()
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
    m_exportManifest.insert("completed", true);
    writeExportManifest();
    if (!m_exporting)
      return;
    if (!QFile::rename(stagedOutput, m_exportPaths.at(m_exportIndex))) {
      failExport(QString("Could not finalize export file: %1")
                     .arg(m_exportPaths.at(m_exportIndex)));
      return;
    }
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
  if (!QFileInfo::exists(partialPath) ||
      QFileInfo(partialPath).size() == 0 || !QFile::rename(partialPath, finalChunk)) {
    failExport("FFmpeg did not produce a valid segment. Resume data is preserved.");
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
    failExport(QString("Could not write resume manifest: %1")
                   .arg(file.errorString()));
    return;
  }
  if (file.write(QJsonDocument(m_exportManifest).toJson()) < 0 ||
      !file.commit()) {
    failExport(QString("Could not save resume manifest: %1")
                   .arg(file.errorString()));
  }
}

void Backend::failExport(const QString &message) {
  if (m_exportProcess.state() != QProcess::NotRunning)
    m_exportProcess.kill();
  m_exporting = false;
  emit exportProgressChanged();
  setStatus(message);
}
