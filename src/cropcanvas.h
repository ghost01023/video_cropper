// cropcanvas.h
#pragma once

#include <QColor>
#include <QCursor>
#include <QHoverEvent>
#include <QImage>
#include <QMap>
#include <QMouseEvent>
#include <QPainter>
#include <QQuickPaintedItem>
#include <qtmetamacros.h>

class CropCanvas : public QQuickPaintedItem {
  Q_OBJECT
  QML_ELEMENT

  Q_PROPERTY(
      QRectF cropRect READ cropRect WRITE setCropRect NOTIFY cropRectChanged)
  Q_PROPERTY(bool hasKeyframe READ hasKeyframe WRITE setHasKeyframe NOTIFY
                 hasKeyframeChanged)
  Q_PROPERTY(QColor outlineColor READ outlineColor WRITE setOutlineColor NOTIFY
                 outlineColorChanged)
  Q_PROPERTY(bool dragging READ dragging NOTIFY draggingChanged)

public:
  explicit CropCanvas(QQuickItem *parent = nullptr);

  void paint(QPainter *painter) override;

  QRectF cropRect() const;
  Q_INVOKABLE void setCropRect(const QRectF &rect);

  bool hasKeyframe() const;
  void setHasKeyframe(bool kf);

  QColor outlineColor() const;
  void setOutlineColor(const QColor &color);

  bool dragging() const;

  Q_INVOKABLE void setImage(const QImage &img);
  Q_INVOKABLE void moveHorizontal(double delta);
  Q_INVOKABLE void moveVertical(double delta);
  Q_INVOKABLE void moveLeft(bool tiny = true);
  Q_INVOKABLE void moveRight(bool tiny = true);
  Q_INVOKABLE void moveTop(bool tiny = true);
  Q_INVOKABLE void moveBottom(bool tiny = true);
  Q_INVOKABLE void selectRight();
  Q_INVOKABLE void selectLeft();
  Q_INVOKABLE void selectTop();
  Q_INVOKABLE void selectBottom();

signals:
  void cropRectChanged(const QRectF &rect);
  void hasKeyframeChanged(bool hasKf);
  void outlineColorChanged();
  void draggingChanged();

protected:
  void mousePressEvent(QMouseEvent *event) override;
  void mouseMoveEvent(QMouseEvent *event) override;
  void mouseReleaseEvent(QMouseEvent *event) override;
  void hoverMoveEvent(QHoverEvent *event) override;

private:
  enum Handle { NONE, MOVE, TL, TR, BL, BR, T, B, L, R };

  QRectF m_rect;
  QRectF m_rectAtDrag;
  QPointF m_dragStart;
  Handle m_dragHandle = NONE;
  bool m_hasKf = false;
  QColor m_outlineColor = QColor(80, 200, 255);
  bool leftSelected = false;
  bool rightSelected = false;
  bool topSelected = false;
  bool bottomSelected = false;
  QImage m_image;
  const qreal HANDLE_SIZE = 12.0;

  QRectF clampRect(const QRectF &rect, bool preserveSize) const;
  QMap<Handle, QRectF> getHandles() const;
  Handle hitTest(const QPointF &pos) const;
  Qt::CursorShape cursorForHandle(Handle h) const;
};
