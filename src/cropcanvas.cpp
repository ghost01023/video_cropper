#include "cropcanvas.h"
#include <QBrush>
#include <QFont>
#include <QPen>
#include <qlogging.h>
#include <qnamespace.h>

CropCanvas::CropCanvas(QQuickItem *parent)
    : QQuickPaintedItem(parent), m_rect(50, 50, 200, 150), m_dragHandle(NONE),
      m_hasKf(false) {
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

void CropCanvas::setImage(const QImage &img) {
  m_image = img;
  update();
}

QMap<CropCanvas::Handle, QRectF> CropCanvas::getHandles() const {
  QMap<Handle, QRectF> handles;
  qreal hs = HANDLE_SIZE / 2.0;
  QRectF r = m_rect;
  QPointF c = r.center();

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
  QMap<Handle, QRectF> handles = getHandles();
  for (auto it = handles.constBegin(); it != handles.constEnd(); ++it) {
    if (it.value().adjusted(-2, -2, 2, 2).contains(pos)) {
      return it.key();
    }
  }
  if (m_rect.contains(pos)) {
    return MOVE;
  }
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
  QPointF p = event->position();
  Handle h = hitTest(p);

  if (h == NONE) {
    m_dragHandle = BR;
    m_dragStart = p;
    m_rect = QRectF(p, QSizeF(2, 2));
  } else {
    m_dragHandle = h;
    m_dragStart = p;
  }
  m_rectAtDrag = m_rect;
}

void CropCanvas::mouseMoveEvent(QMouseEvent *event) {
  QPointF p = event->position();
  if (m_dragHandle == NONE)
    return;

  qreal dx = p.x() - m_dragStart.x();
  qreal dy = p.y() - m_dragStart.y();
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

  m_rect = r.normalized();
  emit cropRectChanged(m_rect);
  update();
}

void CropCanvas::mouseReleaseEvent(QMouseEvent *event) {
  Q_UNUSED(event)
  m_dragHandle = NONE;
  emit cropRectChanged(m_rect);
}

void CropCanvas::hoverMoveEvent(QHoverEvent *event) {
  if (m_dragHandle == NONE) {
    setCursor(cursorForHandle(hitTest(event->position())));
  }
}

void CropCanvas::moveLeft(bool tiny) {
  QRectF r = m_rect;
  double translateFactor = tiny ? 1.0 : 10.0;

  if (leftSelected) {
    if (!(r.left() - translateFactor < 0)) {
      r.setLeft(r.left() + -translateFactor);
    }
  } else if (rightSelected) {
    if (!(r.right() - translateFactor < r.left())) {
      r.setRight(r.right() + -translateFactor);
    }
  } else {
    if (topSelected || bottomSelected) {
      topSelected = false;
      bottomSelected = false;
      update();
      return;
    }
    r.translate(-translateFactor, 0.0);
  }

  if (r.left() < 0) {
    r.translate(translateFactor, 0.0);
    // r.translate(-(r.left()), 0.0);
  }
  m_rect = r.normalized();
  emit cropRectChanged(m_rect);
  update();
}

void CropCanvas::moveRight(bool tiny) {
  // qDebug() << (tiny ? "tiny" : "more") << "right";
  double translateFactor = tiny ? 1.0 : 10.0;
  QRectF r = m_rect;

  if (leftSelected) {
    if (!(r.left() + translateFactor > r.right())) {

      r.setLeft(r.left() + translateFactor);
    }
  } else if (rightSelected) {
    if (!(r.right() + translateFactor > width())) {
      r.setRight(r.right() + translateFactor);
    }
  } else {
    if (topSelected || bottomSelected) {
      topSelected = false;
      bottomSelected = false;
      update();
      return;
    }

    r.translate(translateFactor, 0.0);
  }
  if (r.left() + r.width() > width()) {
    r.translate(-translateFactor, 0.0);
    // r.translate(width() - r.left() - r.width(), 0.0);
  }
  m_rect = r.normalized();
  emit cropRectChanged(m_rect);
  update();
  width();

  // if (r.right() > )
}

void CropCanvas::moveTop(bool tiny) {
  // qDebug() << (tiny ? "tiny" : "more") << "top";
  double translateFactor = tiny ? 1.0 : 10.0;
  QRectF r = m_rect;

  if (topSelected) {
    if (!(r.top() - translateFactor < 0)) {
      r.setTop(r.top() - translateFactor);
    }
  } else if (bottomSelected) {
    if (!(r.bottom() - translateFactor < r.top())) {
      r.setBottom(r.bottom() - translateFactor);
    }
  } else {
    if (rightSelected || leftSelected) {
      rightSelected = false;
      leftSelected = false;
      update();
    }
    r.translate(0.0, -translateFactor);
  }
  if (r.top() < 0.0) { // undo because bounds exceeded
    r.translate(0.0, translateFactor);
  }
  qDebug() << r.bottom() - r.height() << "B + H";
  m_rect = r.normalized();
  emit cropRectChanged(m_rect);
  update();
  height();
}

void CropCanvas::moveBottom(bool tiny) {
  // qDebug() << (tiny ? "tiny" : "more") << "bottom";
  double translateFactor = tiny ? 1.0 : 10.0;
  QRectF r = m_rect;

  if (bottomSelected) {
    if (!(r.bottom() + translateFactor > height())) {
      r.setBottom(r.bottom() + translateFactor);
    }
  } else if (topSelected) {
    if (!(r.top() + translateFactor > r.bottom())) {
      r.setTop(r.top() + translateFactor);
    }
  } else {
    if (rightSelected || leftSelected) {
      rightSelected = false;
      leftSelected = false;
      update();
    }
    r.translate(0.0, translateFactor);
  }

  if (r.bottom() > height()) {
    // qDebug() << "Bottom exceeds screen border. Resetting...";
    r.translate(0.0, -translateFactor);
  }

  m_rect = r.normalized();
  emit cropRectChanged(m_rect);
  update();
  height();

  // qDebug() << r.bottom() - r.height() << "B + M";
}
// at any point, (left or right) AND (top or bottom)
void CropCanvas::selectLeft() {
  // qDebug() << "Select left";
  leftSelected = !leftSelected;
  rightSelected = topSelected = bottomSelected = false;
  update();
  /*
  // Draw Top
p->setPen(QPen(Qt::red, 2));
p->drawLine(r.topLeft(), r.topRight());

// Draw Right
p->setPen(QPen(Qt::green, 2));
p->drawLine(r.topRight(), r.bottomRight());

// Draw Bottom
p->setPen(QPen(Qt::blue, 2));
p->drawLine(r.bottomLeft(), r.bottomRight());

// Draw Left
p->setPen(QPen(Qt::yellow, 2));
p->drawLine(r.topLeft(), r.bottomLeft());
*/
}

void CropCanvas::selectRight() {
  // qDebug() << "Select right";
  rightSelected = !rightSelected;
  leftSelected = topSelected = bottomSelected = false;
  update();
}

void CropCanvas::selectTop() {
  // qDebug() << "Select Top";
  topSelected = !topSelected;
  leftSelected = rightSelected = bottomSelected = false;
  update();
}

void CropCanvas::selectBottom() {
  // qDebug() << "Select Bottom";
  bottomSelected = !bottomSelected;
  topSelected = leftSelected = rightSelected = false;
  update();
}

void CropCanvas::paint(QPainter *p) {
  // p->fillRect(boundingRect(), QColor(20, 20, 20));

  if (!m_image.isNull()) {
    p->drawImage(boundingRect(), m_image);
  }

  QRectF r = m_rect.normalized();
  QColor dim(0, 0, 0, 30);

  p->fillRect(QRectF(0, 0, width(), r.top()), dim);
  p->fillRect(QRectF(0, r.bottom(), width(), height() - r.bottom()), dim);
  p->fillRect(QRectF(0, r.top(), r.left(), r.height()), dim);
  p->fillRect(QRectF(r.right(), r.top(), width() - r.right(), r.height()), dim);

  QColor col = m_hasKf ? QColor(255, 210, 0) : QColor(80, 200, 255);
  p->setPen(QPen(col, 2));
  p->drawRect(r);
  // Draw Top
  p->setPen(QPen(Qt::green, 2));
  if (topSelected) {
    p->drawLine(r.topLeft(), r.topRight());

  } else if (bottomSelected) {
    p->drawLine(r.bottomLeft(), r.bottomRight());

  } else if (leftSelected) {

    p->drawLine(r.topLeft(), r.bottomLeft());
  } else if (rightSelected) {

    p->drawLine(r.topRight(), r.bottomRight());
  }
  p->setPen(QPen(QColor(255, 255, 255, 55), 1, Qt::DashLine));
  for (int i = 1; i <= 2; ++i) {
    qreal x = r.left() + r.width() * i / 3.0;
    qreal y = r.top() + r.height() * i / 3.0;
    p->drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
    p->drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
  }

  p->setPen(Qt::NoPen);
  p->setBrush(col);
  QMap<Handle, QRectF> handles = getHandles();
  for (auto it = handles.constBegin(); it != handles.constEnd(); ++it) {
    p->drawRect(it.value());
  }

  if (m_hasKf) {
    p->setPen(QColor(255, 210, 0));
    p->setFont(QFont("monospace", 9));
    p->drawText(r.topLeft() + QPointF(4, 14), "● keyframe");
  }
}
