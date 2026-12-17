// cropcanvas.cpp
#include "cropcanvas.h"

#include <QBrush>
#include <QFont>
#include <QPen>
#include <algorithm>

CropCanvas::CropCanvas(QQuickItem *parent)
    : QQuickPaintedItem(parent), m_rect(0, 0, 0, 0) {
  setAcceptedMouseButtons(Qt::LeftButton);
  setAcceptHoverEvents(true);
  setOpaquePainting(false);
}

QRectF CropCanvas::cropRect() const { return m_rect; }

void CropCanvas::setCropRect(const QRectF &rect) {
  if (m_rect != rect) {
    m_rect = rect;
    emit cropRectChanged(m_rect);
    update();
  }
}

bool CropCanvas::hasKeyframe() const { return m_hasKf; }

void CropCanvas::setHasKeyframe(bool kf) {
  if (m_hasKf != kf) {
    m_hasKf = kf;
    emit hasKeyframeChanged(m_hasKf);
    update();
  }
}

QColor CropCanvas::outlineColor() const { return m_outlineColor; }

void CropCanvas::setOutlineColor(const QColor &color) {
  if (m_outlineColor == color)
    return;
  m_outlineColor = color;
  emit outlineColorChanged();
  update();
}

bool CropCanvas::dragging() const { return m_dragHandle != NONE; }

void CropCanvas::setImage(const QImage &img) {
  m_image = img;
  update();
}

QRectF CropCanvas::clampRect(const QRectF &rect, bool preserveSize) const {
  const qreal w = width();
  const qreal h = height();
  if (w <= 0.0 || h <= 0.0)
    return rect;

  const qreal minW = std::max<qreal>(2.0, w * 0.001);
  const qreal minH = std::max<qreal>(2.0, h * 0.001);
  QRectF r = rect.normalized();

  if (preserveSize) {
    const qreal rw = std::clamp(r.width(), minW, w);
    const qreal rh = std::clamp(r.height(), minH, h);
    const qreal x = std::clamp(r.left(), 0.0, w - rw);
    const qreal y = std::clamp(r.top(), 0.0, h - rh);
    return QRectF(x, y, rw, rh);
  }

  qreal left = std::clamp(r.left(), 0.0, w);
  qreal top = std::clamp(r.top(), 0.0, h);
  qreal right = std::clamp(r.right(), 0.0, w);
  qreal bottom = std::clamp(r.bottom(), 0.0, h);
  if (right - left < minW) {
    left = std::min(left, w - minW);
    right = left + minW;
  }
  if (bottom - top < minH) {
    top = std::min(top, h - minH);
    bottom = top + minH;
  }
  return QRectF(left, top, right - left, bottom - top);
}

QMap<CropCanvas::Handle, QRectF> CropCanvas::getHandles() const {
  QMap<Handle, QRectF> handles;
  const qreal hs = HANDLE_SIZE / 2.0;
  const QRectF r = m_rect;
  const QPointF c = r.center();

  handles[TL] = QRectF(r.left() - hs, r.top() - hs, HANDLE_SIZE, HANDLE_SIZE);
  handles[TR] = QRectF(r.right() - hs, r.top() - hs, HANDLE_SIZE, HANDLE_SIZE);
  handles[BL] =
      QRectF(r.left() - hs, r.bottom() - hs, HANDLE_SIZE, HANDLE_SIZE);
  handles[BR] =
      QRectF(r.right() - hs, r.bottom() - hs, HANDLE_SIZE, HANDLE_SIZE);
  handles[T] = QRectF(c.x() - hs, r.top() - hs, HANDLE_SIZE, HANDLE_SIZE);
  handles[B] = QRectF(c.x() - hs, r.bottom() - hs, HANDLE_SIZE, HANDLE_SIZE);
  handles[L] = QRectF(r.left() - hs, c.y() - hs, HANDLE_SIZE, HANDLE_SIZE);
  handles[R] = QRectF(r.right() - hs, c.y() - hs, HANDLE_SIZE, HANDLE_SIZE);
  return handles;
}

CropCanvas::Handle CropCanvas::hitTest(const QPointF &pos) const {
  const QMap<Handle, QRectF> handles = getHandles();
  for (auto it = handles.constBegin(); it != handles.constEnd(); ++it) {
    if (it.value().adjusted(-2, -2, 2, 2).contains(pos))
      return it.key();
  }
  if (m_rect.contains(pos))
    return MOVE;
  return NONE;
}

Qt::CursorShape CropCanvas::cursorForHandle(Handle h) const {
  switch (h) {
  case MOVE:
    return Qt::SizeAllCursor;
  case TL:
  case BR:
    return Qt::SizeFDiagCursor;
  case TR:
  case BL:
    return Qt::SizeBDiagCursor;
  case T:
  case B:
    return Qt::SizeVerCursor;
  case L:
  case R:
    return Qt::SizeHorCursor;
  default:
    return Qt::ArrowCursor;
  }
}

void CropCanvas::mousePressEvent(QMouseEvent *event) {
  const QPointF p(std::clamp(event->position().x(), 0.0, width()),
                  std::clamp(event->position().y(), 0.0, height()));
  const Handle h = hitTest(p);

  if (h == NONE) {
    m_dragHandle = BR;
    m_dragStart = p;
    m_rect = clampRect(QRectF(p, QSizeF(2, 2)), false);
  } else {
    m_dragHandle = h;
    m_dragStart = p;
  }
  m_rectAtDrag = m_rect;
  emit draggingChanged();
}

void CropCanvas::mouseMoveEvent(QMouseEvent *event) {
  if (m_dragHandle == NONE)
    return;

  const QPointF p(std::clamp(event->position().x(), 0.0, width()),
                  std::clamp(event->position().y(), 0.0, height()));
  const qreal dx = p.x() - m_dragStart.x();
  const qreal dy = p.y() - m_dragStart.y();
  QRectF r = m_rectAtDrag;

  switch (m_dragHandle) {
  case MOVE:
    r.translate(dx, dy);
    break;
  case TL:
    r.setTopLeft(r.topLeft() + QPointF(dx, dy));
    break;
  case TR:
    r.setTopRight(r.topRight() + QPointF(dx, dy));
    break;
  case BL:
    r.setBottomLeft(r.bottomLeft() + QPointF(dx, dy));
    break;
  case BR:
    r.setBottomRight(r.bottomRight() + QPointF(dx, dy));
    break;
  case T:
    r.setTop(r.top() + dy);
    break;
  case B:
    r.setBottom(r.bottom() + dy);
    break;
  case L:
    r.setLeft(r.left() + dx);
    break;
  case R:
    r.setRight(r.right() + dx);
    break;
  default:
    break;
  }

  m_rect = clampRect(r, m_dragHandle == MOVE);
  emit cropRectChanged(m_rect);
  update();
}

void CropCanvas::mouseReleaseEvent(QMouseEvent *event) {
  Q_UNUSED(event)
  if (m_dragHandle != NONE) {
    m_dragHandle = NONE;
    emit draggingChanged();
    emit cropRectChanged(m_rect);
  }
}

void CropCanvas::hoverMoveEvent(QHoverEvent *event) {
  if (m_dragHandle == NONE)
    setCursor(cursorForHandle(hitTest(event->position())));
}

void CropCanvas::moveHorizontal(double delta) {
  if (width() <= 0.0)
    return;

  QRectF r = m_rect.normalized();
  const qreal minW = std::max<qreal>(2.0, width() * 0.001);

  if (leftSelected) {
    r.setLeft(std::clamp(r.left() + delta, 0.0, r.right() - minW));
  } else if (rightSelected) {
    r.setRight(std::clamp(r.right() + delta, r.left() + minW, width()));
  } else {
    r.translate(delta, 0.0);
    r = clampRect(r, true);
  }

  m_rect = r;
  emit cropRectChanged(m_rect);
  update();
}

void CropCanvas::moveVertical(double delta) {
  if (height() <= 0.0)
    return;

  QRectF r = m_rect.normalized();
  const qreal minH = std::max<qreal>(2.0, height() * 0.001);

  if (topSelected) {
    r.setTop(std::clamp(r.top() + delta, 0.0, r.bottom() - minH));
  } else if (bottomSelected) {
    r.setBottom(std::clamp(r.bottom() + delta, r.top() + minH, height()));
  } else {
    r.translate(0.0, delta);
    r = clampRect(r, true);
  }

  m_rect = r;
  emit cropRectChanged(m_rect);
  update();
}

void CropCanvas::moveLeft(bool tiny) { moveHorizontal(tiny ? -1.0 : -10.0); }
void CropCanvas::moveRight(bool tiny) { moveHorizontal(tiny ? 1.0 : 10.0); }
void CropCanvas::moveTop(bool tiny) { moveVertical(tiny ? -1.0 : -10.0); }
void CropCanvas::moveBottom(bool tiny) { moveVertical(tiny ? 1.0 : 10.0); }

void CropCanvas::selectLeft() {
  leftSelected = !leftSelected;
  rightSelected = topSelected = bottomSelected = false;
  update();
}

void CropCanvas::selectRight() {
  rightSelected = !rightSelected;
  leftSelected = topSelected = bottomSelected = false;
  update();
}

void CropCanvas::selectTop() {
  topSelected = !topSelected;
  leftSelected = rightSelected = bottomSelected = false;
  update();
}

void CropCanvas::selectBottom() {
  bottomSelected = !bottomSelected;
  topSelected = leftSelected = rightSelected = false;
  update();
}

void CropCanvas::paint(QPainter *p) {
  if (!m_image.isNull())
    p->drawImage(boundingRect(), m_image);

  const QRectF r = m_rect.normalized();
  const QColor dim(0, 0, 0, 30);

  p->fillRect(QRectF(0, 0, width(), r.top()), dim);
  p->fillRect(QRectF(0, r.bottom(), width(), height() - r.bottom()), dim);
  p->fillRect(QRectF(0, r.top(), r.left(), r.height()), dim);
  p->fillRect(QRectF(r.right(), r.top(), width() - r.right(), r.height()), dim);

  const QColor col = m_hasKf ? QColor(255, 210, 0) : m_outlineColor;
  p->setPen(QPen(col, 2));
  p->drawRect(r);

  p->setPen(QPen(Qt::green, 2));
  if (topSelected)
    p->drawLine(r.topLeft(), r.topRight());
  else if (bottomSelected)
    p->drawLine(r.bottomLeft(), r.bottomRight());
  else if (leftSelected)
    p->drawLine(r.topLeft(), r.bottomLeft());
  else if (rightSelected)
    p->drawLine(r.topRight(), r.bottomRight());

  p->setPen(QPen(QColor(255, 255, 255, 55), 1, Qt::DashLine));
  for (int i = 1; i <= 2; ++i) {
    const qreal x = r.left() + r.width() * i / 3.0;
    const qreal y = r.top() + r.height() * i / 3.0;
    p->drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
    p->drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
  }

  p->setPen(Qt::NoPen);
  p->setBrush(col);
  const QMap<Handle, QRectF> handles = getHandles();
  for (auto it = handles.constBegin(); it != handles.constEnd(); ++it)
    p->drawRect(it.value());

  if (m_hasKf) {
    p->setPen(QColor(255, 210, 0));
    p->setFont(QFont("monospace", 9));
    p->drawText(r.topLeft() + QPointF(4, 14), "● keyframe");
  }
}
