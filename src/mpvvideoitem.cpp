// mpvvideoitem.cpp
#include "mpvvideoitem.h"
#include "backend.h"

#include <QDebug>
#include <QMetaObject>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFramebufferObjectFormat>
#include <QOpenGLFunctions>
#include <QPointer>
#include <mpv/render_gl.h>

class MpvRenderer : public QQuickFramebufferObject::Renderer {
public:
  explicit MpvRenderer(MpvVideoItem *item) : m_item(item) {}

  ~MpvRenderer() override {
    if (m_mpv_render) {
      mpv_render_context_set_update_callback(m_mpv_render, nullptr, nullptr);
      mpv_render_context_free(m_mpv_render);
      m_mpv_render = nullptr;
    }
  }

  void synchronize(QQuickFramebufferObject *item) override {
    auto *videoItem = static_cast<MpvVideoItem *>(item);
    m_item = videoItem;
    mpv_handle *handle = videoItem->mpvHandle();
    if (handle && !m_mpv_render) {
      initMpv(handle);
    }
  }

  void render() override {
    if (!m_mpv_render)
      return;

    QOpenGLFramebufferObject *fbo = framebufferObject();
    QOpenGLContext *ctx = QOpenGLContext::currentContext();
    if (!fbo || !ctx)
      return;

    mpv_render_context_update(m_mpv_render);

    auto *f = ctx->functions();
    const int w = fbo->size().width();
    const int h = fbo->size().height();

    mpv_opengl_fbo mpvFbo = {.fbo = static_cast<int>(fbo->handle()),
                             .w = w,
                             .h = h,
                             .internal_format = GL_RGBA8};
    int flip_y = 0;
    int block_for_target_time = 0;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_OPENGL_FBO, &mpvFbo},
        {MPV_RENDER_PARAM_FLIP_Y, &flip_y},
        {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block_for_target_time},
        {MPV_RENDER_PARAM_INVALID, nullptr}};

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

    mpv_render_context_set_update_callback(
        m_mpv_render,
        [](void *ctx) {
          auto *renderer = static_cast<MpvRenderer *>(ctx);
          QPointer<MpvVideoItem> target = renderer->m_item;
          if (!target)
            return;
          QMetaObject::invokeMethod(
              target,
              [target] {
                if (target)
                  target->update();
              },
              Qt::QueuedConnection);
        },
        this);
  }

  QPointer<MpvVideoItem> m_item;
  mpv_render_context *m_mpv_render = nullptr;
};

MpvVideoItem::MpvVideoItem(QQuickItem *parent)
    : QQuickFramebufferObject(parent) {
  setMirrorVertically(false);
  setTextureFollowsItemSize(true);
}

QQuickFramebufferObject::Renderer *MpvVideoItem::createRenderer() const {
  return new MpvRenderer(const_cast<MpvVideoItem *>(this));
}

void MpvVideoItem::setPlayer(QObject *obj) {
  auto *backend = qobject_cast<Backend *>(obj);
  if (!backend)
    return;

  m_mpv = backend->m_player.getHandle();
  emit playerChanged();
  update();
}

void MpvVideoItem::requestFrameUpdate() { update(); }

void MpvVideoItem::geometryChange(const QRectF &newGeometry,
                                  const QRectF &oldGeometry) {
  QQuickFramebufferObject::geometryChange(newGeometry, oldGeometry);
  if (newGeometry.size() != oldGeometry.size()) {
    update();
  }
}
