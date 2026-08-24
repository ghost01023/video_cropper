#pragma once

#include <QQuickItem>
#include <mpv/render.h>
#pragma once

#include <QQuickFramebufferObject>
#include <mpv/client.h>
#include <mpv/render_gl.h>

class MpvVideoItem : public QQuickFramebufferObject {
  Q_OBJECT
  QML_ELEMENT
public:
  explicit MpvVideoItem(QQuickItem *parent = nullptr);
  ~MpvVideoItem() override = default;

  Renderer *createRenderer() const override;

  Q_INVOKABLE void setPlayer(QObject *obj);
  mpv_handle *mpvHandle() const { return m_mpv; }

protected:
  void geometryChange(const QRectF &newGeometry,
                      const QRectF &oldGeometry) override;
signals:
  void playerChanged();

private slots:
  void initMpvRender();
  void paintItem();

private:
  mpv_handle *m_mpv = nullptr;
  bool m_initialized = false;
  mpv_render_context *m_mpv_render = nullptr;
};
