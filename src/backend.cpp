// backend.cpp

#include "backend.h"
#include "MpvPlayer.h"

#include <QDebug>
#include <QUrl>
#include <qdebug.h>
// #include "MpvPlayer.h"

Backend::Backend(QObject *parent) : QObject(parent), m_player(this) {}

// MpvPlayer Backend::mpvPlayer() const { return m_mpv_player; }
QString Backend::title() const { return m_title; }

void Backend::setTitle(const QString &text) {
  if (m_title == text)
    return;

  m_title = text;
  emit titleChanged();
}

// MpvPlayer Backend::setMpvPlayer() { return MpvPlayer(); }

void Backend::buttonHovered() { setTitle("Hello"); }

void Backend::openVideo() { qDebug() << "Opened video"; }

void Backend::openVideo(const QUrl &url) {
  QString path = url.toLocalFile();
  url.fileName();
  qDebug() << "Video file picked with path: " << path
           << " and name: " << url.fileName();
  m_player.loadFile(path);
  m_player.togglePause();
}

bool Backend::togglePause() { return m_player.togglePause();}
bool Backend::frameNext() {
  return m_player.frameNext();
}

bool Backend::framePrevious() {
  return m_player.framePrevious();
}

bool Backend::keyedFrameNext() {
  return m_player.keyedFrameNext();
}

bool Backend::keyedFramePrevious() {
  return m_player.keyedFramePrevious();
}

bool Backend::seekToFrame(uint64_t frameNo) {
  return m_player.seekToFrame(frameNo);
}




// void Backend::pauseFile() {
//   m_player.pauseFile();
// }

void Backend::buttonClicked() {
  qDebug() << "Button clicked";

  setTitle("Clicked!");
}
