#include "mpvvideoitem.h"
#include "backend.h"
#include <QOpenGLContext>
#include <QQuickWindow>
#include <mpv/render_gl.h>

MpvVideoItem::MpvVideoItem(QQuickItem *parent) : QQuickItem(parent) {
  setFlag(ItemHasContents, true);

  connect(this, &QQuickItem::windowChanged, this, [this](QQuickWindow *win) {
    if (!win)
      return;

    connect(win, &QQuickWindow::beforeRendering, this,
            &MpvVideoItem::initMpvRender, Qt::DirectConnection);

    connect(win, &QQuickWindow::beforeRenderPassRecording, this,
            &MpvVideoItem::paintItem, Qt::DirectConnection);
  });
}
MpvVideoItem::~MpvVideoItem() {
  if (m_mpv_render) {
    mpv_render_context_free(m_mpv_render);
  }
}
void MpvVideoItem::setPlayer(QObject *backendObj) {
  auto *backend = qobject_cast<Backend *>(backendObj);
  if (!backend)
    return;

  m_mpv = backend->m_player.getHandle();

  qDebug() << "MpvVideoItem: m_mpv =" << m_mpv;
}
// void MpvVideoItem::setPlayer(QObject *backendObj) {
//   auto *backend = qobject_cast<Backend *>(backendObj);
//   if (!backend)
//     return;
//
//   m_mpv = backend->m_player.getHandle();
//
//   qDebug() << "MpvVideoItem: assigned mpv handle:" << m_mpv;
// }

void MpvVideoItem::initMpvRender() {
  qDebug() << "initMpvRender:"
           << "m_initialized =" << m_initialized << "m_mpv =" << m_mpv
           << "window =" << window()
           << "GL context =" << QOpenGLContext::currentContext();
  if (m_initialized || !window())
    return;

  // GL is current here — safe to create render context
  mpv_opengl_init_params gl_init = {
      .get_proc_address = [](void *ctx, const char *name) -> void * {
        Q_UNUSED(ctx)
        auto *c = QOpenGLContext::currentContext();
        return c ? reinterpret_cast<void *>(c->getProcAddress(name)) : nullptr;
      },
      .get_proc_address_ctx = nullptr};

  int advanced = 1;
  mpv_render_param params[] = {{MPV_RENDER_PARAM_API_TYPE,
                                const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)},
                               {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl_init},
                               {MPV_RENDER_PARAM_ADVANCED_CONTROL, &advanced},
                               {MPV_RENDER_PARAM_INVALID, nullptr}};

  if (mpv_render_context_create(&m_mpv_render, m_mpv, params) < 0) {
    qWarning() << "Failed to create render context";
    return;
  } else {
    qDebug() << "Create render context successfully!";
  }

  mpv_render_context_set_update_callback(
      m_mpv_render,
      [](void *ctx) {
        QMetaObject::invokeMethod(static_cast<MpvVideoItem *>(ctx), "update",
                                  Qt::QueuedConnection);
      },
      this);

  m_initialized = true;
}
void MpvVideoItem::paintItem() {
  if (!m_mpv_render || !window())
    return;

  // Get the dynamic dimensions and scale factors of the QML Item
  int w = static_cast<int>(width() * window()->devicePixelRatio());
  int h = static_cast<int>(height() * window()->devicePixelRatio());
  int x = static_cast<int>(mapToScene(QPointF(0, 0)).x() *
                           window()->devicePixelRatio());

  // Invert Y coordinate matching OpenGL's viewport space origin
  int windowHeight =
      static_cast<int>(window()->height() * window()->devicePixelRatio());
  int y = windowHeight -
          static_cast<int>(mapToScene(QPointF(0, 0)).y() *
                           window()->devicePixelRatio()) -
          h;

  mpv_opengl_fbo fbo = {
      .fbo = 0, // Draw directly into the primary window Framebuffer Object
      .w = w,
      .h = h,
      .internal_format = 0};

  int flip_y = 1;

  mpv_render_param params[] = {{MPV_RENDER_PARAM_OPENGL_FBO, &fbo},
                               {MPV_RENDER_PARAM_FLIP_Y, &flip_y},
                               {MPV_RENDER_PARAM_INVALID, nullptr}};

  // Tell mpv to render the specific frame inside our targeted viewport geometry
  glViewport(x, y, w, h);
  mpv_render_context_render(m_mpv_render, params);
}

void MpvVideoItem::geometryChange(const QRectF &newGeometry,
                                  const QRectF &oldGeometry) {
  QQuickItem::geometryChange(newGeometry, oldGeometry);
  if (newGeometry.size() != oldGeometry.size()) {
    update(); // Force paint logic to evaluate the new scale bounds
  }
}
