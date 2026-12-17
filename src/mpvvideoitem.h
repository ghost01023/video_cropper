// mpvvideoitem.h
#pragma once

#include <QQuickFramebufferObject>
#include <mpv/client.h>

class MpvVideoItem : public QQuickFramebufferObject {
  Q_OBJECT
  QML_ELEMENT

public:
  explicit MpvVideoItem(QQuickItem *parent = nullptr);
  ~MpvVideoItem() override = default;

  Renderer *createRenderer() const override;

  Q_INVOKABLE void setPlayer(QObject *obj);
  Q_INVOKABLE void requestFrameUpdate();
  mpv_handle *mpvHandle() const { return m_mpv; }

protected:
  void geometryChange(const QRectF &newGeometry,
                      const QRectF &oldGeometry) override;

signals:
  void playerChanged();

private:
  mpv_handle *m_mpv = nullptr;
};
