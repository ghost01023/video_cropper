#include "mpvvideoitem.h"
#include "backend.h"
#include <QOpenGLContext>
#include <QQuickWindow>
#include <mpv/render_gl.h>

#include "backend.h"
#include "mpvvideoitem.h"
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFramebufferObjectFormat>
#include <QOpenGLFunctions>
#include <QQuickWindow>
#include <mpv/render_gl.h>
class MpvRenderer : public QQuickFramebufferObject::Renderer {
public:
  explicit MpvRenderer(const MpvVideoItem *item) : m_item(item) {}

  ~MpvRenderer() override {
    if (m_mpv_render) {
      mpv_render_context_free(m_mpv_render);
    }
  }

  void synchronize(QQuickFramebufferObject *item) override {
    m_item = static_cast<const MpvVideoItem *>(item);
    mpv_handle *handle = m_item->mpvHandle();

    // Initialize the MPV OpenGL context if the handle is valid and not yet
    // created
    if (handle && !m_mpv_render) {
      initMpv(handle);
    }
  }

  void render() override {
    if (!m_mpv_render)
      return;

    QOpenGLFramebufferObject *fbo = framebufferObject();
    if (!fbo)
      return;

    QOpenGLContext *ctx = QOpenGLContext::currentContext();
    if (!ctx)
      return;

    auto *f = ctx->functions();

    int w = fbo->size().width();
    int h = fbo->size().height();

    // Since we render into a dedicated FBO, internal coordinate math is
    // trivial: FBO ID is fbo->handle(), origin is (0, 0), size matches FBO
    // texture size.
    mpv_opengl_fbo mpvFbo = {.fbo = static_cast<int>(fbo->handle()),
                             .w = w,
                             .h = h,
                             .internal_format = GL_RGBA8};

    int flip_y = 0; // FBO textures are already flipped properly by
                    // QQuickFramebufferObject
    mpv_render_param params[] = {{MPV_RENDER_PARAM_OPENGL_FBO, &mpvFbo},
                                 {MPV_RENDER_PARAM_FLIP_Y, &flip_y},
                                 {MPV_RENDER_PARAM_INVALID, nullptr}};

    // Clean baseline state for libmpv drawing inside the isolated FBO
    f->glDisable(GL_BLEND);
    f->glDisable(GL_SCISSOR_TEST);
    f->glDisable(GL_DEPTH_TEST);
    f->glDisable(GL_STENCIL_TEST);
    f->glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    f->glViewport(0, 0, w, h);

    mpv_render_context_render(m_mpv_render, params);
  }

  QOpenGLFramebufferObject *
  createFramebufferObject(const QSize &size) override {
    QOpenGLFramebufferObjectFormat format;
    format.setAttachment(QOpenGLFramebufferObject::NoAttachment);
    format.setInternalTextureFormat(GL_RGBA8);
    return new QOpenGLFramebufferObject(size, format);
  }

private:
  void initMpv(mpv_handle *handle) {
    mpv_opengl_init_params gl_init = {
        .get_proc_address = [](void *ctx, const char *name) -> void * {
          Q_UNUSED(ctx)
          auto *c = QOpenGLContext::currentContext();
          return c ? reinterpret_cast<void *>(c->getProcAddress(name))
                   : nullptr;
        },
        .get_proc_address_ctx = nullptr};

    int advanced = 0;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_API_TYPE,
         const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)},
        {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl_init},
        {MPV_RENDER_PARAM_ADVANCED_CONTROL, &advanced},
        {MPV_RENDER_PARAM_INVALID, nullptr}};

    if (mpv_render_context_create(&m_mpv_render, handle, params) < 0) {
      qWarning() << "Failed to create mpv render context in FBO renderer";
      return;
    }

    // Pass m_item (which is a QQuickItem/QObject) instead of this (MpvRenderer)
    mpv_render_context_set_update_callback(
        m_mpv_render,
        [](void *ctx) {
          auto *item = static_cast<QQuickItem *>(ctx);
          QMetaObject::invokeMethod(item, "update", Qt::QueuedConnection);
        },
        const_cast<MpvVideoItem *>(m_item));
  }
  const MpvVideoItem *m_item = nullptr;
  mpv_render_context *m_mpv_render = nullptr;
};
// --- MpvVideoItem Implementation ---
MpvVideoItem::MpvVideoItem(QQuickItem *parent)
    : QQuickFramebufferObject(parent) {
  setMirrorVertically(false); // Matches standard GL texture mapping
  setTextureFollowsItemSize(true);
}
// MpvVideoItem::MpvVideoItem(QQuickItem *parent)
//     : QQuickFramebufferObject(parent) {
//   setMirrorVertically(true); // Matches standard GL texture mapping
//   setTextureFollowsItemSize(true);
// }

QQuickFramebufferObject::Renderer *MpvVideoItem::createRenderer() const {
  return new MpvRenderer(this);
}

void MpvVideoItem::setPlayer(QObject *obj) {
  auto *backend = qobject_cast<Backend *>(obj);
  if (!backend)
    return;

  m_mpv = backend->m_player.getHandle();
  emit playerChanged();
  update(); // Triggers synchronize() in the renderer thread
}

void MpvVideoItem::initMpvRender() {
  // FIX 4: Ensure m_mpv is actually assigned before attempting to initialize
  if (m_initialized || !window() || !m_mpv)
    return;

  mpv_opengl_init_params gl_init = {
      .get_proc_address = [](void *ctx, const char *name) -> void * {
        Q_UNUSED(ctx)
        auto *c = QOpenGLContext::currentContext();
        return c ? reinterpret_cast<void *>(c->getProcAddress(name)) : nullptr;
      },
      .get_proc_address_ctx = nullptr};

  // FIX 3: Set advanced to 0. Otherwise libmpv will wait infinitely for
  // report_swap()
  int advanced = 0;
  mpv_render_param params[] = {{MPV_RENDER_PARAM_API_TYPE,
                                const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)},
                               {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl_init},
                               {MPV_RENDER_PARAM_ADVANCED_CONTROL, &advanced},
                               {MPV_RENDER_PARAM_INVALID, nullptr}};

  if (mpv_render_context_create(&m_mpv_render, m_mpv, params) < 0) {
    qWarning() << "Failed to create render context";
    return;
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

  QOpenGLContext *ctx = QOpenGLContext::currentContext();
  if (!ctx)
    return;

  auto *f = ctx->functions();

  qreal dpr = window()->devicePixelRatio();

  // Item geometry in physical pixels
  int itemW = qRound(width() * dpr);
  int itemH = qRound(height() * dpr);
  if (itemW <= 0 || itemH <= 0)
    return;

  // Window geometry in physical pixels
  int winW = qRound(window()->width() * dpr);
  int winH = qRound(window()->height() * dpr);

  // Calculate OpenGL coordinates (origin bottom-left)
  QPointF scenePos = mapToScene(QPointF(0, 0));
  int x = qRound(scenePos.x() * dpr);
  int y = winH - qRound(scenePos.y() * dpr) - itemH;

  GLint fbo_id = 0;
  f->glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo_id);

  // FBO dimensions MUST reflect the target framebuffer (the window), not the
  // item
  mpv_opengl_fbo fbo = {
      .fbo = fbo_id, .w = winW, .h = winH, .internal_format = 0};

  int flip_y = 0;
  mpv_render_param params[] = {{MPV_RENDER_PARAM_OPENGL_FBO, &fbo},
                               {MPV_RENDER_PARAM_FLIP_Y, &flip_y},
                               {MPV_RENDER_PARAM_INVALID, nullptr}};

  // Begin external commands for Qt 6 RHI
  window()->beginExternalCommands();

  // Reset dirty pipeline states before libmpv draws
  f->glDisable(GL_BLEND);
  f->glDisable(GL_SCISSOR_TEST);
  f->glDisable(GL_DEPTH_TEST);
  f->glDisable(GL_STENCIL_TEST);
  f->glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

  // Set the viewport to only draw inside this Item's bounds
  f->glViewport(x, y, itemW, itemH);

  mpv_render_context_render(m_mpv_render, params);

  // Restores all OpenGL states for Qt Quick's internal renderer
  window()->endExternalCommands();
}
void MpvVideoItem::geometryChange(const QRectF &newGeometry,
                                  const QRectF &oldGeometry) {
  QQuickItem::geometryChange(newGeometry, oldGeometry);
  if (newGeometry.size() != oldGeometry.size()) {
    update();
  }
}
