/*-----------------------------------------------------------------------------
 * Copyright (c) 2012, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#ifndef GSTAR_IMAGE_VIEW_WIDGET_H
#define GSTAR_IMAGE_VIEW_WIDGET_H

//---------------------------------------------------------------------------

#include <map>
#include "gstar/CoordinateWidget.h"
#include "gstar/ImageViewScene.h"
#include "gstar/RangeWidget.h"

#include <QResizeEvent>
#include <QCursor>
#include <QGraphicsView>
#include <QIcon>
#include <QPixmap>
#include <QPointer>
#include <QStandardItemModel>
#include <QTableView>
#include <QToolBar>
#include <QVBoxLayout>
#include <QWidget>
#include <QLabel>
#include <QComboBox>
#include <QListView>
#include <QComboBox>
#include <gstar/CountsLookupTransformer.h>
#include "gstar/SubImageWindow.h"
#include "gstar/Annotation/RoiMaskGraphicsItem.h"
#include "preferences/Preferences.h"


//---------------------------------------------------------------------------
//---------------------------------------------------------------------------

namespace gstar
{
/**
 * @brief The ImageViewWidget class ...
 */
class ImageViewWidget
: public QWidget
{

   Q_OBJECT

public:

   enum ZoomMode
   {
      ZOOM_NONE,
      ZOOM_IN,
      ZOOM_OUT,
      ZOOM_FIT
   };

   /**
    * Constructor
    *
    * @param parent the Qt parent widget.
    */
   ImageViewWidget(int rows = 1, int cols = 1, QWidget* parent = 0);

   /**
    * Destructor
    */
   virtual ~ImageViewWidget();

   CoordinateWidget* coordinateWidget();

   void setCoordsVisible(bool val);

   void setCoordinateModel(CoordinateModel* model);

   QImage generate_img(ArrayXXr<float>& int_img, QVector<QRgb>& colormap, GenerateImageProp &props);

   int getViewCount(){return _grid_rows * _grid_cols;}

   void enterEvent(QEvent * event);
   
   void leaveEvent(QEvent * event);

   virtual void connectRoiGraphicsItemToMouseEvents(RoiMaskGraphicsItem* roi) = 0;

   virtual void disconnectRoiGraphicsItemToMouseEvents(RoiMaskGraphicsItem* roi) = 0;
   
   virtual QRectF getSceneRect() = 0;

   virtual void setZoomPercentWidget(QComboBox* zoomPercent);

   virtual QPointF getCenterPoint() const = 0;

   virtual void setSelectorVisible(bool val) = 0;

   virtual void setCountsVisible(bool val) = 0;

   virtual void setSceneModel(QAbstractItemModel* model) = 0;

   virtual void setSceneSelectionModel(QItemSelectionModel* selectionModel) = 0;

   virtual void setSceneModelAndSelection(QAbstractItemModel* model, QItemSelectionModel* selectionModel) = 0;

   virtual void sceneEnableAnnotations(bool state) = 0;

   virtual void setSceneUnitsLabel(QString label) = 0;

   virtual void setSceneUnitsPerPixelX(double val) = 0;

   virtual void setSceneUnitsPerPixelY(double val) = 0;

   virtual void sceneUpdateModel() = 0;

   virtual void setScenePixmap(const QPixmap& p) = 0;

   virtual void setSubScenePixmap(int idx, const QPixmap& p) = 0;

   virtual void setCountsTrasnformAt(unsigned int idx, const ArrayXXr<float>& normalized) = 0;

   virtual void setUnitLabel(int idx, QString label) = 0;

   virtual void setUnitLabels(QString label) = 0;

   virtual QGraphicsView* view() = 0;

   virtual QString getLabelAt(int idx) = 0;

   virtual void getMouseTrasnformAt(int idx, CountsLookupTransformer** counts_lookup, CountsStatsTransformer** counts_stats) = 0;

   virtual void resetCoordsToZero() = 0;

   virtual std::vector<QString> getLabelList() = 0;

   virtual void restoreLabels(const std::vector<QString>& labels) = 0;

   virtual void clearLabels() = 0;

   virtual void addLabel(QString lbl) = 0;

   virtual void setLabel(QString lbl) = 0;
   
   virtual void setGlobalContrast(bool val) = 0;

   virtual bool getMinMaxAt(int grid_idx, float &counts_min, float &counts_max) = 0;

   virtual bool getUpdatedMinMaxAt(int grid_idx, float &counts_min, float &counts_max) = 0;

   virtual void updateMinMax(unsigned int idx, const ArrayXXr<float>& normalized) = 0;

   /**
    * How many image pixels gen_image() gave each measurement in the pixmap at grid_idx. Anything
    * turning a scene or pixmap position into a data row/column has to divide by this, and
    * anything drawing over the map in data coordinates has to multiply by it. Defaults to 1.
    */
   int renderScaleAt(int grid_idx) const;

   void setRenderScaleAt(int grid_idx, int scale);

   /**
    * Forget every stored render scale. Call this whenever the set of pixmaps is torn down (a new
    * grid layout, a new dataset) so a scale left over from the previous images cannot be applied
    * to the new ones.
    */
   void clearRenderScales();

   /**
    * Turn a position in pixmap-pixel space into a data array row/column.
    *
    * gen_image() draws each measurement as a scale x scale block of identical pixels so the
    * colorbar labels baked into the image stay legible, then appends the colorbar strip to the
    * right of the map. The pixmap is therefore neither 1:1 with the data nor as wide as the map.
    *
    * The scale is recovered from the pixmap height and the data row count instead of being read
    * out of _render_scales: both come from the image actually on screen, so a stale or
    * never-written entry cannot silently leave the scale at 1 and send every lookup to the same
    * clamped row/column. fallback_scale is only consulted when the data dimensions are unknown.
    *
    * @return false when the position falls outside the map itself - over the colorbar strip, or
    *         past the last row/column - in which case out_col/out_row are left untouched.
    */
   static bool pixelPosToDataIndex(const QPointF& pix_pos,
                                   const QPixmap& pix,
                                   int data_rows,
                                   int data_cols,
                                   int fallback_scale,
                                   int& out_col,
                                   int& out_row);

   bool set_null_mouse_pos;

public slots:

   /**
    * Handle click on cursor tool bar icon
    */
   virtual void clickCursor() = 0;

   /**
    * Handle click on zoom in tool bar icon. Switch to zoom in mode.
    */
   virtual void clickZoomIn() = 0;

   /**
    * Handle click on fill tool bar icon. Switch to fill mode.
    *
    * @param check - The flag for the fill button state. 
    */
   virtual void clickFill() = 0;
   /**
    * Handle click on zoom back to original tool bar icon.
    */
   virtual void clickZoomOriginal() = 0;

   /**
    * Handle click on zoom out tool bar icon. Switch to zoom out mode.
    */
   virtual void clickZoomOut() = 0;

   virtual void customCursor(QCursor cursor) = 0;

   virtual void resizeEvent(QResizeEvent* event) = 0;

   virtual void newGridLayout(int rows, int cols) = 0;

   virtual void setScaleBarVisible(int val) = 0;

signals:

   /**
    ** This signal is emitted whenever the combox1's value is changed.
    * The new value is passed in value.
    * @param value the widget's new value.
    */
   void valueChangedWidth(int value);

   /**
    ** This signal is emitted whenever the combox1's value is changed.
    * The new value is passed in value.
    * @param value the widget's new value.
    */
   void valueChangedHeight(int value);

   /**
    ** This signal is emitted whenever the combox1's value is changed.
    * The new value is passed in value.
    * @param value the widget's new value.
    */
   void imageViewSignal(int value, int id);

   /**
    * Signal is emitted whenever the zoom toolbar should be reset.
    */
   void resetZoomToolBar();

   void cbLabelChanged(QString value, int viewIdx);

   void parent_redraw(int idx);

protected slots:

   virtual void onMouseMoveEvent(QGraphicsSceneMouseEvent* event) = 0;

   virtual void subwindow_redraw(SubImageWindow*) = 0;

   void updateZoomPercentage();

private slots:

   /**
    * Handle change to scene rectangle
    *
    * @param rect - scene rectangle
    */
   void sceneRectUpdated(const QRectF& rect);

   /**
    * A slot that performs a zoom to a particular item on the scene.
    *
    * @param zoomObject - object on the scene to zoom into.
    */
   virtual void zoomIn(QGraphicsItem* zoomObject) = 0;

   /**
    * Zoom in the region of the image selected by the user.
    * In case no selection was made, zoom-in on the image
    * by a fixed scale and anchor the image at center.
    *
    * @param zoomRect - zoom selection rectangle.
    */
   virtual void zoomInRect(QRectF zoomRect, QGraphicsSceneMouseEvent* event) = 0;

   /**
    * Zoom out
    */
   virtual void zoomOut(QGraphicsSceneMouseEvent* ) = 0;

   /**
    * Called when zoom percentage is updated by the user.
    */
   virtual void zoomValueChanged(int val) = 0;

   virtual void onComboBoxChange(QString lbl) = 0;

private:

   /**
    * @brief getCurrentZoomPercent
    * @return
    */
   virtual qreal getCurrentZoomPercent() = 0;
   
   /**
    * Create layout for widget
    */
   virtual void createLayout() = 0;

   /**
    * Create graphics scene and graphics view
    */
   virtual void createSceneAndView(int rows, int cols) = 0;

   virtual void updateScaleBar() = 0;

protected:

   /**
    * Image pixels per measurement, per grid index. Absent means 1.
    */
   std::map<int, int> _render_scales;

   CoordinateWidget* m_coordWidget;

   QWidget* m_widget;

   QCursor m_zoomInCursor;

   QCursor m_zoomOutCursor;

   QPointer<QComboBox> m_zoomPercent;

   int _grid_rows;

   int _grid_cols;

   QVBoxLayout* _main_layout;

   bool _scale_bar_visible;
};

}

//---------------------------------------------------------------------------

#endif

//---------------------------------------------------------------------------
