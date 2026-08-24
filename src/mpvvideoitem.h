#pragma once

#include <QQuickItem>
#include <mpv/render.h>

class MpvVideoItem : public QQuickItem {
  Q_OBJECT
  QML_ELEMENT

public:
  explicit MpvVideoItem(QQuickItem *parent = nullptr);
  ~MpvVideoItem();

  // Allows binding the player instance from QML
  Q_INVOKABLE void setPlayer(QObject *backendObj);

protected:
  void geometryChange(const QRectF &newGeometry,
                      const QRectF &oldGeometry) override;

private slots:
  void initMpvRender();
  void paintItem();
  // void onMpvUpdate(void *ctx);

private:
  mpv_render_context *m_mpv_render = nullptr;
  mpv_handle *m_mpv;
  bool m_initialized = false;

  static void *get_proc_address(void *ctx, const char *name);
};
