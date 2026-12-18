// backend.h
#pragma once

#include "MpvPlayer.h"

#include <QElapsedTimer>
#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QProcess>
#include <QRectF>
#include <QSize>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVector>
#include <qqmlintegration.h>

class Backend : public QObject {
  Q_OBJECT
  QML_ELEMENT
  Q_PROPERTY(int defaultScreenWidthPx READ defaultScreenWidthPx CONSTANT)
  Q_PROPERTY(int defaultScreenHeightPx READ defaultScreenHeightPx CONSTANT)
  Q_PROPERTY(double defaultScreenWidthCm READ defaultScreenWidthCm CONSTANT)
  Q_PROPERTY(double defaultScreenHeightCm READ defaultScreenHeightCm CONSTANT)
  Q_PROPERTY(QString title READ title WRITE setTitle NOTIFY titleChanged)
  Q_PROPERTY(
      qulonglong currentFrame READ currentFrame NOTIFY currentFrameChanged)
  Q_PROPERTY(qulonglong frameCount READ frameCount NOTIFY frameCountChanged)
  Q_PROPERTY(double frameRate READ frameRate NOTIFY frameCountChanged)
  Q_PROPERTY(int sourceWidth READ sourceWidth NOTIFY frameCountChanged)
  Q_PROPERTY(int sourceHeight READ sourceHeight NOTIFY frameCountChanged)
  Q_PROPERTY(bool sourceHasAudio READ sourceHasAudio NOTIFY frameCountChanged)
  Q_PROPERTY(
      QUrl previewImageUrl READ previewImageUrl NOTIFY previewImageChanged)
  Q_PROPERTY(
      qulonglong previewFrame READ previewFrame NOTIFY previewImageChanged)
  Q_PROPERTY(QVariantList timelineBars READ timelineBars NOTIFY timelineChanged)
  Q_PROPERTY(
      QVariantList keyframeFrames READ keyframeFrames NOTIFY timelineChanged)
  Q_PROPERTY(QRectF currentCrop READ currentCrop NOTIFY currentCropChanged)
  Q_PROPERTY(bool currentHasKeyframe READ currentHasKeyframe NOTIFY
                 currentHasKeyframeChanged)
  Q_PROPERTY(int selectedBar READ selectedBar NOTIFY selectionChanged)
  Q_PROPERTY(
      QVariantList selectedBars READ selectedBars NOTIFY selectionChanged)
  Q_PROPERTY(
      bool markedPlayback READ markedPlayback NOTIFY markedPlaybackChanged)
  Q_PROPERTY(bool hasPendingBar READ hasPendingBar NOTIFY pendingBarChanged)
  Q_PROPERTY(QString loopMode READ loopMode NOTIFY loopModeChanged)
  Q_PROPERTY(bool exporting READ exporting NOTIFY exportProgressChanged)
  Q_PROPERTY(
      int exportProgress READ exportProgress NOTIFY exportProgressChanged)
  Q_PROPERTY(QString status READ status NOTIFY statusChanged)

public:
  explicit Backend(QObject *parent = nullptr);
  ~Backend() override;
  int defaultScreenWidthPx() const;
  int defaultScreenHeightPx() const;
  double defaultScreenWidthCm() const;
  double defaultScreenHeightCm() const;
  QString title() const;
  qulonglong currentFrame() const;
  qulonglong frameCount() const;
  double frameRate() const;
  int sourceWidth() const;
  int sourceHeight() const;
  bool sourceHasAudio() const;
  QUrl previewImageUrl() const;
  qulonglong previewFrame() const;
  QVariantList timelineBars() const;
  QVariantList keyframeFrames() const;
  QRectF currentCrop() const;
  bool currentHasKeyframe() const;
  int selectedBar() const;
  QVariantList selectedBars() const;
  bool markedPlayback() const;
  bool hasPendingBar() const;
  QString loopMode() const;
  bool exporting() const;
  int exportProgress() const;
  QString status() const;
  MpvPlayer m_player;

  void setTitle(const QString &text);
  Q_INVOKABLE void openVideo();
  Q_INVOKABLE void openVideo(const QUrl &url);
  Q_INVOKABLE bool togglePause();
  Q_INVOKABLE bool frameNext();
  Q_INVOKABLE bool framePrevious();
  Q_INVOKABLE bool keyedFramePrevious();
  Q_INVOKABLE bool keyedFrameNext();
  Q_INVOKABLE bool seekToFrame(qulonglong frameNo);
  Q_INVOKABLE bool isKeyframeAt(qulonglong frame) const;
  Q_INVOKABLE void beginBar();
  Q_INVOKABLE void endBar();
  Q_INVOKABLE void setCropForCurrentFrame(const QRectF &crop);
  Q_INVOKABLE void addCropKeyframeAtCurrentFrame();
  Q_INVOKABLE void removeCropKeyframeAtCurrentFrame();
  Q_INVOKABLE void requestFramePreview(qulonglong frame);
  Q_INVOKABLE void moveBarSelection(int delta, bool extend);
  Q_INVOKABLE void toggleSelectedMarks();
  Q_INVOKABLE void invertSelectedMarks();
  Q_INVOKABLE void splitBarAtCurrentFrame();
  Q_INVOKABLE void joinSelectedBars();
  Q_INVOKABLE void startMarkedPlayback();
  Q_INVOKABLE void loopCurrentBar();
  Q_INVOKABLE void loopMarkedSequence();
  Q_INVOKABLE void exportVideos(const QUrl &folderUrl);
  Q_INVOKABLE void setStatus(const QString &text);
  Q_INVOKABLE bool saveSession(const QUrl &fileUrl);
  Q_INVOKABLE bool loadSession(const QUrl &fileUrl);
  Q_INVOKABLE void hardRemoveCropKeyframeAtCurrentFrame();
  Q_INVOKABLE void exportVideos(const QUrl &folderUrl, double targetWidth,
                                double targetHeight, const QString &unit);

signals:
  void titleChanged();
  void currentFrameChanged();
  void frameCountChanged();
  void timelineChanged();
  void currentCropChanged();
  void currentHasKeyframeChanged();
  void selectionChanged();
  void markedPlaybackChanged();
  void pendingBarChanged();
  void loopModeChanged();
  void exportProgressChanged();
  void previewImageChanged();
  void statusChanged();

private:
  struct Bar {
    qulonglong start = 0;
    qulonglong end = 0;
    QMap<qulonglong, QRectF> keyframes;
    bool marked = false;
  };

  QString m_title = "Video Cropper";
  QString m_status;
  qulonglong m_currentFrame = 0;
  qulonglong m_frameCount = 0;
  QRectF m_currentCrop = QRectF(0, 0, 1, 1);
  QVector<Bar> m_bars;
  Bar m_pendingBar;
  bool m_hasPendingBar = false;
  QVector<int> m_selectedBars;
  int m_selectionAnchor = -1;
  int m_selectionCursor = -1;
  int m_playbackBar = -1;
  enum class PlaybackLoop { MarkedSequence, CurrentBar };
  PlaybackLoop m_playbackLoop = PlaybackLoop::MarkedSequence;
  bool m_markedPlayback = false;
  QString m_sourcePath;

  QTimer m_seekGuardTimer;
  QTimer m_scrubExactTimer;
  QElapsedTimer m_lastSeekTimer;
  qulonglong m_targetSeekFrame = 0;
  bool m_seekGuardActive = false;
  bool m_hasQueuedExactSeek = false;
  qulonglong m_queuedExactSeekFrame = 0;

  QProcess m_exportProcess;
  QProcess m_previewProcess;
  QStringList m_exportPaths;
  QByteArray m_exportOutputBuffer;
  int m_exportIndex = 0;
  int m_exportChunkIndex = 0;
  int m_exportChunkCount = 0;
  int m_exportCompletedChunks = 0;
  int m_exportTotalChunks = 0;
  int m_exportChunkFrames = 0;
  qulonglong m_exportFrameOffset = 0;
  qulonglong m_exportFrameEnd = 0;
  bool m_exportConcatenating = false;
  QString m_exportWorkDirectory;
  QString m_exportManifestPath;
  QJsonObject m_exportManifest;
  QSize m_exportLandscapeSize;
  double m_exportTargetAspect = 16.0 / 9.0;
  int m_exportProgress = 0;
  bool m_exporting = false;

  QString m_previewDirectory;
  QString m_previewImagePath;
  QString m_previousPreviewPath;
  QString m_activePreviewPath;
  QString m_pendingPreviewPath;
  qulonglong m_previewFrame = 0;
  qulonglong m_activePreviewFrame = 0;
  qulonglong m_pendingPreviewFrame = 0;
  qulonglong m_previewRequestId = 0;
  qulonglong m_activePreviewRequestId = 0;
  bool m_previewPending = false;

  void setCurrentFrame(qulonglong frame, bool checkMarkedPlayback = true);
  void updateCropForFrame(qulonglong frame);
  QRectF cropForBar(const Bar &bar, qulonglong frame) const;
  bool rangeOverlaps(qulonglong start, qulonglong end) const;
  void removeBarAt(int index);
  bool isFrameInCompletedBar(qulonglong frame) const;
  bool canEditPendingBar(qulonglong frame) const;
  bool hasKeyframeAt(qulonglong frame) const;
  void shiftIndicesAfterInsert(int insertPos);
  void setMarkedPlayback(bool playing);
  int nextMarkedBar(int afterIndex) const;
  void advanceMarkedPlayback();
  void handleMarkedPlaybackFrame(qulonglong frame);
  void dispatchMpvSeek(qulonglong frameNo, bool exact);
  void clearSeekState();
  void clearPreviewState();
  void startNextExport();
  void startNextExportChunk();
  void startExportConcatenation();
  void finishExportProcess(int exitCode, QProcess::ExitStatus exitStatus);
  void writeExportManifest();
  void failExport(const QString &message);
  void startFramePreviewProcess();
  int barIndexContaining(qulonglong frame) const;
  QString exportChunkPath(int index) const;
  QSize exportCanvasSize(int exportIndex) const;
  bool writeExportSendCmdFile(const QString &cmdPath, int sourceWidth,
                              int sourceHeight, double fps,
                              qulonglong frameOffset, qulonglong frameEnd,
                              QRect &initialCrop) const;
  QString buildExportFilter(int width, int height, double fps,
                            qulonglong frameOffset, qulonglong frameEnd,
                            const QString &cmdPath,
                            const QRect &initialCrop) const;
  QString cropExpression(const Bar &bar, int component,
                         qulonglong frameOffset = 0) const;
  static bool sameCrop(const QRectF &first, const QRectF &second);
  static QRectF normalizedCrop(const QRectF &crop);
};
