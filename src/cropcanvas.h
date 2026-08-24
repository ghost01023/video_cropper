#pragma once

#include <QQuickPaintedItem>
#include <QPainter>
#include <QImage>
#include <QMap>
#include <QMouseEvent>
#include <QHoverEvent>
#include <QCursor>
#include <qtmetamacros.h>

class CropCanvas : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QRectF cropRect READ cropRect WRITE setCropRect NOTIFY cropRectChanged)
    Q_PROPERTY(bool hasKeyframe READ hasKeyframe WRITE setHasKeyframe NOTIFY hasKeyframeChanged)

public:
    explicit CropCanvas(QQuickItem *parent = nullptr);

    void paint(QPainter *painter) override;

    QRectF cropRect() const;
    void setCropRect(const QRectF &rect);

    bool hasKeyframe() const;
    void setHasKeyframe(bool kf);

    Q_INVOKABLE void setImage(const QImage &img);

signals:
    void cropRectChanged(const QRectF &rect);
    void hasKeyframeChanged(bool hasKf);

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void hoverMoveEvent(QHoverEvent *event) override;
    Q_INVOKABLE void moveLeft(bool tiny = true);
    Q_INVOKABLE void moveRight(bool tiny = true);
    Q_INVOKABLE void moveTop(bool tiny = true);
    Q_INVOKABLE void moveBottom(bool tiny = true);
    Q_INVOKABLE void selectRight();
    Q_INVOKABLE void selectLeft();
    Q_INVOKABLE void selectTop();
    Q_INVOKABLE void selectBottom();

private:
    enum Handle { NONE, MOVE, TL, TR, BL, BR, T, B, L, R };

    QRectF m_rect;
    QRectF m_rectAtDrag;
    QPointF m_dragStart;
    Handle m_dragHandle;
    bool m_hasKf;
    bool leftSelected = false;
    bool rightSelected = false;
    bool topSelected = false;
    bool bottomSelected = false;
    QImage m_image;
    const qreal HANDLE_SIZE = 12.0;

    QMap<Handle, QRectF> getHandles() const;
    Handle hitTest(const QPointF &pos) const;
    Qt::CursorShape cursorForHandle(Handle h) const;
};
