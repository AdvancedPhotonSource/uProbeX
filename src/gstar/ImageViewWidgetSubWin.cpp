/*-----------------------------------------------------------------------------
 * Copyright (c) 2012, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#include "gstar/ImageViewWidgetSubWin.h"
#include <QSpacerItem>
#include <QSet>
#include <cmath>
using namespace gstar;

//---------------------------------------------------------------------------

ImageViewWidgetSubWin::ImageViewWidgetSubWin(int rows, int cols , QWidget* parent) : ImageViewWidget(rows, cols, parent)
{

   // Create main layout and add widgets
    createSceneAndView(rows,cols);
    createLayout();

}

//---------------------------------------------------------------------------

ImageViewWidgetSubWin::~ImageViewWidgetSubWin()
{

    _sub_windows.clear();
    _scale_bar_lines.clear();
    _scale_bar_texts.clear();

}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::setGlobalContrast(bool val)
{
    for (auto& itr : _sub_windows)
    {
        itr.btn_contrast->setVisible(val);
    }
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::clickCursor()
{

   // Set scene mode
    for (auto& itr : _sub_windows)
	{
		itr.scene->setZoomModeToNone();
        itr.view->viewport()->setCursor(Qt::ArrowCursor);
	}

}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::customCursor(QCursor cursor)
{
    for (auto& itr : _sub_windows)
    {
        itr.view->viewport()->setCursor(cursor);
    }
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::setSelectorVisible(bool val)
{
    for (auto& itr : _sub_windows)
    {
        itr.setImageLabelVisible(val);
    }
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::setCountsVisible(bool val)
{
    for (auto& itr : _sub_windows)
    {
        itr.setCountsVisible(val);
    }
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::clickFill()
{
   
    // Get out of zoom mode
    clickCursor();

    for (auto& itr : _sub_windows)
    {
        // Set scene mode
        itr.scene->setZoomModeToFit();

        // Set regular cursor
        itr.view->viewport()->setCursor(Qt::ArrowCursor);
    }

    resizeEvent(nullptr);
    m_zoomPercent->setCurrentIndex(-1);

}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::clickZoomIn()
{

    for (auto& itr : _sub_windows)
    {
        itr.scene->setZoomModeToZoomIn();
        itr.view->viewport()->setCursor(m_zoomInCursor);
    }

}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::clickZoomOriginal()
{

    for (auto& itr : _sub_windows)
	{
		itr.view->resetTransform();
		itr.view->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
		itr.view->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
	}
  

   updateZoomPercentage();

}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::clickZoomOut()
{

    // Set zoom out mode
    for (auto& itr : _sub_windows)
    {
        itr.scene->setZoomModeToZoomOut();
        itr.view->viewport()->setCursor(m_zoomOutCursor);
    }

}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::createLayout()
{

    // Layout
    _main_layout = new QVBoxLayout();
    _main_layout->setSpacing(0);
    _main_layout->setContentsMargins(0, 0, 0, 0);

    _image_view_grid_layout = new QGridLayout();
    _image_view_grid_layout->setContentsMargins(0, 0, 0, 0);
    _image_view_grid_layout->setVerticalSpacing(0);
    _image_view_grid_layout->setHorizontalSpacing(0);
   
    for (int i = 0; i < _grid_rows; i++)
    {
        //QHBoxLayout *new_row = new QHBoxLayout();
        //new_row->setContentsMargins(0, 0, 0, 0);
        //_main_layout->addItem(new_row);
        for (int j = 0; j < _grid_cols; j++)
        {
            int idx = (i * _grid_cols) + j;
            //_cb_image_label
            //new_row->addItem(_sub_windows[idx].layout);
            _image_view_grid_layout->addItem(_sub_windows[idx].layout, i, j);
        }
        //new_row->addItem(new QSpacerItem(1000,10,QSizePolicy::Maximum));
    }

    _main_layout->addItem(_image_view_grid_layout);
    if(m_coordWidget == nullptr)
    {
        m_coordWidget = new CoordinateWidget();
    }
    _main_layout->addWidget(m_coordWidget);


    // Set widget's layout
    setLayout(_main_layout);

}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::createSceneAndView(int rows, int cols)
{
	_grid_rows = rows;
	_grid_cols = cols;

    _sub_windows.resize(_grid_rows * _grid_cols);
    _scale_bar_lines.clear();
    _scale_bar_texts.clear();
    _scale_bar_lines.reserve(_sub_windows.size());
    _scale_bar_texts.reserve(_sub_windows.size());

	for (auto &itr : _sub_windows)
	{
		connect(itr.scene, &ImageViewScene::zoomIn, this, &ImageViewWidgetSubWin::zoomIn);
		connect(itr.scene, &ImageViewScene::zoomInRect, this, &ImageViewWidgetSubWin::zoomInRect);
		connect(itr.scene, &ImageViewScene::zoomOut, this, &ImageViewWidgetSubWin::zoomOut);
		//connect(itr.scene, &ImageViewScene::sceneRectChanged, this, &ImageViewWidgetSubWin::sceneRectUpdated);
        connect(itr.scene, &ImageViewScene::onMouseMoveEvent, this, &ImageViewWidgetSubWin::onMouseMoveEvent);

        connect(itr.cb_image_label, &QComboBox::currentTextChanged, this, &ImageViewWidgetSubWin::onComboBoxChange);

		connect(&itr, &SubImageWindow::redraw_event, this, &ImageViewWidgetSubWin::subwindow_redraw);

        QGraphicsLineItem* bar = new QGraphicsLineItem();
        bar->setPen(QPen(Qt::white, 0));
        bar->setVisible(_scale_bar_visible);
        QGraphicsTextItem* label = new QGraphicsTextItem();
        label->setDefaultTextColor(Qt::white);
        label->setFont(QFont("Ariel", 6));
        label->setVisible(_scale_bar_visible);
        itr.scene->addStaticItem(bar);
        itr.scene->addStaticItem(label);
        _scale_bar_lines.push_back(bar);
        _scale_bar_texts.push_back(label);
	}
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::setUnitLabel(int idx, QString label)
{
    if (idx > -1 && idx < _sub_windows.size())
    {
        _sub_windows[idx].counts_coord_widget->setUnitsLabel(label);
       // _sub_windows[idx].counts_stats_widget->setUnitsLabel(label);
    }
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::setUnitLabels(QString label)
{
    for (auto& itr : _sub_windows)
    {
        itr.counts_coord_widget->setUnitsLabel(label);
        //itr.counts_stats_widget->setUnitsLabel(label);
    }
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::newGridLayout(int rows, int cols)
{
	// The pixmaps these belonged to are about to be destroyed; a leftover scale applied to a new
	// image would put every pixel-to-motor lookup on the wrong measurement.
	clearRenderScales();

	for (auto &itr : _sub_windows)
	{
		disconnect(itr.scene, &ImageViewScene::zoomIn, this, &ImageViewWidgetSubWin::zoomIn);
		disconnect(itr.scene, &ImageViewScene::zoomInRect, this, &ImageViewWidgetSubWin::zoomInRect);
		disconnect(itr.scene, &ImageViewScene::zoomOut, this, &ImageViewWidgetSubWin::zoomOut);
		//disconnect(itr.scene, &ImageViewScene::sceneRectChanged, this, &ImageViewWidgetSubWin::sceneRectUpdated);
		disconnect(itr.scene, &ImageViewScene::onMouseMoveEvent, this, &ImageViewWidgetSubWin::onMouseMoveEvent);
		disconnect(itr.cb_image_label, &QComboBox::currentTextChanged, this, &ImageViewWidgetSubWin::onComboBoxChange);
		disconnect(&itr, &SubImageWindow::redraw_event, this, &ImageViewWidgetSubWin::subwindow_redraw);
	}
    _sub_windows.clear();
    _scale_bar_lines.clear();
    _scale_bar_texts.clear();

    delete _main_layout;
    //create new layout
    createSceneAndView(rows, cols);
    createLayout();
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::subwindow_redraw(SubImageWindow* win)
{
    int idx = 0;
    for (auto &itr : _sub_windows)
	{
        if (&itr == win)
        {
            emit parent_redraw(idx);
            break;
        }
        idx ++;
    }
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::onComboBoxChange(QString lbl)
{
    QObject* obj = sender();
    for(int i =0; i< _sub_windows.size(); i++)
    {
        if(_sub_windows[i].cb_image_label == obj)
        {
            emit cbLabelChanged(lbl, i);
            break;
        }
    }
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::clearLabels()
{
    for(auto &itr : _sub_windows)
    {
        itr.cb_image_label->clear();
    }
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::addLabel(QString lbl)
{
    for(auto &itr : _sub_windows)
    {
        disconnect(itr.cb_image_label, &QComboBox::currentTextChanged, this, &ImageViewWidgetSubWin::onComboBoxChange);

        itr.cb_image_label->addItem(lbl);

        connect(itr.cb_image_label, &QComboBox::currentTextChanged, this, &ImageViewWidgetSubWin::onComboBoxChange);
    }
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::setLabel(QString lbl)
{
    for(auto &itr : _sub_windows)
    {
        itr.cb_image_label->setCurrentText(lbl);
    }
}

//---------------------------------------------------------------------------

qreal ImageViewWidgetSubWin::getCurrentZoomPercent()
{
    qreal wp = 0;
    if (_sub_windows.size() > 0)
    {
        QTransform t = _sub_windows[0].view->transform();
        QRectF tImage = t.mapRect(_sub_windows[0].scene->pixRect());

        wp = tImage.width() / _sub_windows[0].scene->pixRect().width() * 100.0;
    }
    return wp;
}

//---------------------------------------------------------------------------

QPointF ImageViewWidgetSubWin::getCenterPoint() const
{
    const QRectF centerRect;
    if (_sub_windows.size() > 0)
    {
        return _sub_windows[0].view->mapToScene(_sub_windows[0].view->viewport()->geometry()).boundingRect().center();
    }
    return centerRect.center();

}

//---------------------------------------------------------------------------

QRectF ImageViewWidgetSubWin::getSceneRect()
{  
    const QRectF rect;
    if (_sub_windows.size() > 0)
    {
        // Get image size
        return _sub_windows[0].scene->sceneRect();
    }
    return rect;
}

//---------------------------------------------------------------------------

int ImageViewWidgetSubWin::effectiveRenderScaleAt(int idx)
{
    if(idx < 0 || idx >= (int)_sub_windows.size())
    {
        return renderScaleAt(idx);
    }
    SubImageWindow& win = _sub_windows[idx];
    if(win.scene == nullptr || win.counts_lookup == nullptr)
    {
        return renderScaleAt(idx);
    }
    QGraphicsPixmapItem* item = win.scene->getPixmapItem();
    const ArrayXXr<float>* arr = win.counts_lookup->get_count_array();
    if(item == nullptr || arr == nullptr || arr->rows() <= 0)
    {
        return renderScaleAt(idx);
    }
    int data_rows = (int)arr->rows();
    int pix_h = item->pixmap().height();
    if(pix_h < data_rows)
    {
        return renderScaleAt(idx);
    }
    return std::max(1, pix_h / data_rows);
}

//---------------------------------------------------------------------------

bool ImageViewWidgetSubWin::sceneToDataIndex(int idx, const QPointF& scene_pos, int& out_col, int& out_row)
{
    if(idx < 0 || idx >= (int)_sub_windows.size())
    {
        return false;
    }
    SubImageWindow& win = _sub_windows[idx];
    if(win.scene == nullptr)
    {
        return false;
    }
    QGraphicsPixmapItem* item = win.scene->getPixmapItem();
    if(item == nullptr)
    {
        return false;
    }

    int data_rows = 0;
    int data_cols = 0;
    if(win.counts_lookup != nullptr)
    {
        const ArrayXXr<float>* arr = win.counts_lookup->get_count_array();
        if(arr != nullptr)
        {
            data_rows = (int)arr->rows();
            data_cols = (int)arr->cols();
        }
    }

    return pixelPosToDataIndex(scene_pos, item->pixmap(), data_rows, data_cols, renderScaleAt(idx), out_col, out_row);
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::onMouseMoveEvent(QGraphicsSceneMouseEvent* event)
{
    if(event == nullptr)
    {
        return;
    }

    // scenePos() is in the pixmap pixels of the sub window that emitted this, so the measurement
    // under the cursor has to be resolved against that window. Every sub window shows the same
    // scan, so the one row/column found here is then what all of them report; converting per
    // window with each window's own scale would mean a region link pixmap (never upscaled) and a
    // map pixmap (upscaled) disagreeing about where the cursor is.
    int src_idx = -1;
    QObject* src = sender();
    for(size_t i = 0; i < _sub_windows.size(); i++)
    {
        if(static_cast<QObject*>(_sub_windows[i].scene) == src)
        {
            src_idx = (int)i;
            break;
        }
    }
    if(src_idx < 0)
    {
        src_idx = 0;
    }

    int col = 0;
    int row = 0;
    if(false == sceneToDataIndex(src_idx, event->scenePos(), col, row))
    {
        // Off the map - the colorbar strip gen_image appends to the right lands here. Leave the
        // last readout up rather than report a clamped position as if it were a real one.
        return;
    }

    if(m_coordWidget != nullptr)
    {
        m_coordWidget->setCoordinate(col, row);
    }
    for(auto &itr : _sub_windows)
    {
        if(itr.counts_coord_widget != nullptr)
        {
            itr.counts_coord_widget->setCoordinate((double)col, (double)row, 0.0);
        }
    }
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::resizeEvent(QResizeEvent* event)
{

   Q_UNUSED(event)
   
   if (_sub_windows.size() > 0)
   {
       // Get image size
       QRectF r(0, 0, (_sub_windows[0].scene->sceneRect()).width(), (_sub_windows[0].scene->sceneRect()).height());
       for (auto& itr : _sub_windows)
       {
           itr.view->fitInView(r, Qt::KeepAspectRatio);
           itr.view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
           itr.view->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
       }
   }
   updateZoomPercentage();
   update();
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::connectRoiGraphicsItemToMouseEvents(RoiMaskGraphicsItem* roi)
{
    // _sub_windows is empty between clear() and resize() in newGridLayout(), and
    // operator[] on an empty vector is undefined. Guarded the same way as the
    // _sub_windows[0] access in restoreLabels() above.
    if (_sub_windows.empty())
    {
        return;
    }
    connect(_sub_windows[0].scene, &ImageViewScene::onMousePressEvent, roi, &RoiMaskGraphicsItem::onMousePressEvent);
    connect(_sub_windows[0].scene, &ImageViewScene::onMouseMoveEvent, roi, &RoiMaskGraphicsItem::onMouseMoveEvent);
    connect(_sub_windows[0].scene, &ImageViewScene::onMouseReleaseEvent, roi, &RoiMaskGraphicsItem::onMouseReleaseEvent);
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::disconnectRoiGraphicsItemToMouseEvents(RoiMaskGraphicsItem* roi)
{
    if (_sub_windows.empty())
    {
        return;
    }
    disconnect(_sub_windows[0].scene, &ImageViewScene::onMousePressEvent, roi, &RoiMaskGraphicsItem::onMousePressEvent);
    disconnect(_sub_windows[0].scene, &ImageViewScene::onMouseMoveEvent, roi, &RoiMaskGraphicsItem::onMouseMoveEvent);
    disconnect(_sub_windows[0].scene, &ImageViewScene::onMouseReleaseEvent, roi, &RoiMaskGraphicsItem::onMouseReleaseEvent);
}
//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::setSceneModel(QAbstractItemModel* model)
{
    bool multi_win =  (_sub_windows.size() > 1) ? true : false;
    for (auto& itr : _sub_windows)
    {
        itr.scene->setModel(model, multi_win);
    }
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::setSceneSelectionModel(QItemSelectionModel* selectionModel)
{
    for (auto& itr : _sub_windows)
    {
        itr.scene->setSelectionModel(selectionModel);
    }
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::setSceneModelAndSelection(QAbstractItemModel* model, QItemSelectionModel* selectionModel)
{
    bool multi_win = (_sub_windows.size() > 1) ? true : false;
    for (auto& itr : _sub_windows)
    {
        itr.scene->setModel(model, multi_win);
        itr.scene->setSelectionModel(selectionModel);
    }
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::sceneEnableAnnotations(bool state)
{
    for (auto& itr : _sub_windows)
    {
        itr.scene->enableAnnotations(state);
    }
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::setSceneUnitsLabel(QString label)
{
    for (auto& itr : _sub_windows)
    {
        itr.scene->setUnitsLabel(label);
    }
    updateScaleBar();
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::setSceneUnitsPerPixelX(double val)
{
    for (auto& itr : _sub_windows)
    {
        itr.scene->setUnitsPerPixelX(val);
    }
    updateScaleBar();
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::setSceneUnitsPerPixelY(double val)
{
    for (auto& itr : _sub_windows)
    {
        itr.scene->setUnitsPerPixelY(val);
    }
    updateScaleBar();
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::sceneUpdateModel()
{
    for (auto& itr : _sub_windows)
    {
        itr.scene->updateModel();
    }
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::setScenePixmap(const QPixmap& p)
{
    for (auto& itr : _sub_windows)
    {
        itr.scene->setPixmap(p);
    }
    updateScaleBar();
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::setSubScenePixmap(int idx, const QPixmap& p)
{
    if(idx > -1 && idx < _sub_windows.size())
    {
        _sub_windows[idx].scene->setPixmap(p);
        updateScaleBar();
    }
}

//---------------------------------------------------------------------------

QGraphicsView* ImageViewWidgetSubWin::view()
{

    if (_sub_windows.size() > 0)
    {
        return _sub_windows[0].view;
    }
    // Return current scene
    return nullptr;

}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::zoomIn(QGraphicsItem* zoomObject)
{
	for (auto & itr : _sub_windows)
	{
		itr.view->fitInView(zoomObject, Qt::KeepAspectRatio);

		// Force update scroll bars
		itr.view->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
		itr.view->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
	}
   updateZoomPercentage();

   clickCursor();
   emit resetZoomToolBar();
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::zoomInRect(QRectF zoomRect, QGraphicsSceneMouseEvent* event)
{

    qreal wp = getCurrentZoomPercent();
    if (wp >= 800) return;

    //int zoomRecPer = 500 - wp;
    int zoomWidth = zoomRect.normalized().width();
    int zoomHeight = zoomRect.normalized().height();
    // Zoom in

    for (auto& itr : _sub_windows)
    {
        if ((!zoomRect.isEmpty() || !zoomRect.normalized().isEmpty()) && (zoomWidth > 10 && zoomHeight > 10))
        {
            
            itr.view->fitInView(QRectF(itr.view->mapToScene(zoomRect.topLeft().toPoint()), itr.view->mapToScene(zoomRect.bottomRight().toPoint())), Qt::KeepAspectRatio);
            
            /*
            QRect viewport = m_view -> rect();

            float xscale = viewport.width()  / zoomRect.normalized().width();
            float yscale = viewport.height() / zoomRect.normalized().height();

            // To preserve aspect ratio in the scaled image,
            // pick the smallest of two dimensions as scaling factor.
            float scalev = xscale;
            if (xscale > yscale) {
               scalev = yscale;
            }

            m_view -> scale(scalev, scalev);

            // Center the zoomed-in image at the center of zoom selection
            QPointF imageonScene = m_view -> mapToScene(zoomRect.normalized().topLeft().toPoint());
            m_view -> centerOn(imageonScene);
            */
        }

        else
        {
            // Without zoom rectangle, scale using fixed value
            itr.view->scale(1.50, 1.50);
            itr.view->centerOn(event->lastScenePos());
            
        }
        
        // Force update scroll bars
        itr.view->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        itr.view->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        
    }

   updateZoomPercentage();

}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::zoomOut(QGraphicsSceneMouseEvent* event)
{

   qreal wp = getCurrentZoomPercent();

   if (wp <= 12.5) return;
   for (auto & itr : _sub_windows)
   {
	   itr.view->scale(.66, .66);

	   // Force update scroll bars
	   itr.view->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
	   itr.view->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
   }
   updateZoomPercentage();

}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::zoomValueChanged(int val)
{

   bool isOK = false;
   float value = m_zoomPercent->currentText().toFloat(&isOK);
   if (!isOK || value < 12.5 || value > 800) {
      // Do NOT removeItem() here - this is the combo's own currentIndexChanged
      // handler, so removing the current row selects the next one and re-emits,
      // re-entering this slot. Restoring the edit text is enough.
      updateZoomPercentage();
      return;
   }

   if (_sub_windows.size() > 0)
   {
       QTransform t = _sub_windows[0].view->transform();
       QRectF image = _sub_windows[0].scene->pixRect();
       QRectF tImage = t.mapRect(image);

       qreal sx = (value / 100 * image.width()) / tImage.width();
       qreal sy = (value / 100 * image.height()) / tImage.height();

       qreal s = sx;
       if (sy < sx) s = sy;

       for (auto& itr : _sub_windows)
       {
           itr.view->scale(s, s);
       }
   }
}

//---------------------------------------------------------------------------

QString ImageViewWidgetSubWin::getLabelAt(int idx)
{
    if(idx < _sub_windows.size())
    {
        return _sub_windows[idx].cb_image_label->currentText();
    }
    return QString();
}

//---------------------------------------------------------------------------

 void ImageViewWidgetSubWin::getMouseTrasnformAt(int idx, CountsLookupTransformer** counts_lookup, CountsStatsTransformer** counts_stats)
{
    if(idx < _sub_windows.size())
    {
        *counts_lookup = _sub_windows[idx].counts_lookup;
        *counts_stats = _sub_windows[idx].counts_stats;
    }
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::setCountsTrasnformAt(unsigned int idx, const ArrayXXr<float>& normalized)
{
    if(idx < _sub_windows.size())
    {
        if(_sub_windows[idx].counts_lookup != nullptr)
        {
            _sub_windows[idx].counts_lookup->setCounts(normalized);
        }
        if(_sub_windows[idx].counts_stats != nullptr)
        {
            _sub_windows[idx].counts_stats->setCounts(normalized);
        }
    }
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::updateMinMax(unsigned int idx, const ArrayXXr<float>& normalized)
{
    if(idx < _sub_windows.size() && normalized.size() > 0)
    {
        _sub_windows[idx].on_update_min_max(normalized.minCoeff(), normalized.maxCoeff(), 0.0, 1.0, false);
    }
}

//---------------------------------------------------------------------------

std::vector<QString> ImageViewWidgetSubWin::getLabelList()
{
    std::vector<QString> label_list;
    for( auto& itr : _sub_windows)
    {
        label_list.push_back(itr.cb_image_label->currentText());
    }
    return label_list;
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::restoreLabels(const std::vector<QString>& labels)
{
    const int win_cnt = (int)_sub_windows.size();
    const int label_cnt = (int)labels.size();

    // Two passes on purpose. Assigning a fallback as soon as a view comes up empty lets that
    // fallback claim a map that a later view was actually asking for, so every label that still
    // exists in this dataset is placed first and only then are the gaps filled.
    std::vector<bool> resolved(win_cnt, false);
    QSet<QString> taken;

    for(int i = 0; i < win_cnt; i++)
    {
        QComboBox* cb = _sub_windows[i].cb_image_label;
        if(i < label_cnt && labels[i].length() > 0 && cb->findText(labels[i]) > -1)
        {
            cb->setCurrentText(labels[i]);
            taken.insert(labels[i]);
            resolved[i] = true;
        }
    }

    for(int i = 0; i < win_cnt; i++)
    {
        if(resolved[i])
        {
            continue;
        }

        QComboBox* cb = _sub_windows[i].cb_image_label;
        // This view's map is not in the dataset that was just opened, so fall forward to the
        // first one no other view has, otherwise opening a workspace that is missing a couple of
        // elements comes up showing the same map in several cells.
        QString pick;
        for(int j = 0; j < cb->count(); j++)
        {
            if(false == taken.contains(cb->itemText(j)))
            {
                pick = cb->itemText(j);
                break;
            }
        }
        if(pick.length() == 0 && cb->count() > 0)
        {
            // More views than the dataset has maps, so duplicates are unavoidable; keep the old
            // by index behavior rather than leaving the cell blank.
            pick = cb->itemText(i < cb->count() ? i : cb->count() - 1);
        }
        if(pick.length() > 0)
        {
            cb->setCurrentText(pick);
            taken.insert(pick);
        }
    }
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::resetCoordsToZero()
{

    for( auto& itr : _sub_windows)
    {
        itr.counts_coord_widget->setCoordinate(0, 0, 0);
        itr.counts_stats_widget->setCoordinate(0, 0, 0);
    }
}

//---------------------------------------------------------------------------

bool ImageViewWidgetSubWin::getMinMaxAt(int grid_idx, float &counts_min, float &counts_max)
{
	if (grid_idx > -1 && grid_idx < _sub_windows.size())
	{
        counts_min = _sub_windows[grid_idx].contrast_min();
        counts_max = _sub_windows[grid_idx].contrast_max();
        return true;
	}
    return false;
}

//---------------------------------------------------------------------------

bool ImageViewWidgetSubWin::getUpdatedMinMaxAt(int grid_idx, float &counts_min, float &counts_max)
{
	if (grid_idx > -1 && grid_idx < _sub_windows.size())
	{
		if (_sub_windows[grid_idx].contrast_updated())
		{
			counts_min = _sub_windows[grid_idx].contrast_min();
			counts_max = _sub_windows[grid_idx].contrast_max();
            return true;
		}
	}
    return false;
}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::setScaleBarVisible(int val)
{
    if(val == 2)
    {
        _scale_bar_visible = true;
    }
    else
    {
        _scale_bar_visible = false;
    }
    Preferences::inst()->setValue(STR_PRF_ScaleBarVisible, _scale_bar_visible);
    for (auto* line : _scale_bar_lines)
    {
        if (line) line->setVisible(_scale_bar_visible);
    }
    for (auto* text : _scale_bar_texts)
    {
        if (text) text->setVisible(_scale_bar_visible);
    }
    
    updateScaleBar();

}

//---------------------------------------------------------------------------

void ImageViewWidgetSubWin::updateScaleBar()
{
    if (!_scale_bar_visible)
    {
        return;
    }
    if (_scale_bar_lines.size() != _sub_windows.size() ||
        _scale_bar_texts.size() != _sub_windows.size())
    {
        return;
    }

    //for (size_t i = 0; i < _sub_windows.size(); ++i)
    if(_sub_windows.size() > 0)
    {
        ImageViewScene* scene = _sub_windows[0].scene;
        QGraphicsLineItem* line = _scale_bar_lines[0];
        QGraphicsTextItem* text = _scale_bar_texts[0];
        if (scene == nullptr || line == nullptr || text == nullptr)
        {
            //continue;
            return;
        }

        QColor fg;
        QColor bg = _sub_windows[0].scene->backgroundBrush().color();
        // If brush is NoBrush (the default — see ImageViewScene.cpp:41), fall back to the view's palette:
        if (_sub_windows[0].scene->backgroundBrush().style() == Qt::NoBrush)
        {
            bg = _sub_windows[0].view->palette().color(QPalette::Base);
        }
            // Rec. 601 luma, 0..255
        double luma = 0.299 * bg.redF() + 0.587 * bg.greenF() + 0.114 * bg.blueF();
        if(luma > 0.5)
        { 
            fg = Qt::black;
        }
        else
        {
            fg = Qt::white;
        }


        text->setFont(QFont("Ariel", 6));
        text->setDefaultTextColor(fg);
        // QRectF pix = scene->pixRect();
        QRectF pix = scene->getPixmapItem()->boundingRect();
        if (pix.width() <= 0 || pix.height() <= 0)
        {
            line->setVisible(false);
            text->setVisible(false);
            return;
            //continue;
        }

        double units_per_pixel = scene->getUnitsPerPixelX();
        if (units_per_pixel <= 0.0) units_per_pixel = 1.0;
        QString unit_label = scene->getUnitsLabel();

        // pix.width() includes the colorbar strip gen_image appends to the right, so size the bar
        // against the map itself, otherwise the "about a fifth of the image" heuristic drifts.
        double map_width = pix.width();
        if(_sub_windows[0].counts_lookup != nullptr)
        {
            const ArrayXXr<float>* arr = _sub_windows[0].counts_lookup->get_count_array();
            if(arr != nullptr && arr->cols() > 0)
            {
                map_width = std::min(map_width, (double)arr->cols() * (double)effectiveRenderScaleAt(0));
            }
        }

        double target_pixels = map_width / 5.0;
        double target_units = target_pixels * units_per_pixel;
        if (target_units <= 0.0)
        {
            line->setVisible(false);
            text->setVisible(false);
            return;
            //continue;
        }

        double mag = std::pow(10.0, std::floor(std::log10(target_units)));
        double frac = target_units / mag;
        double nice;
        if (frac < 1.5)      nice = 1.0;
        else if (frac < 3.5) nice = 2.0;
        else if (frac < 7.5) nice = 5.0;
        else                 nice = 10.0;
        double nice_units = nice * mag;
        double nice_pixels = nice_units / units_per_pixel;

        qreal margin = pix.width() * 0.02;
        qreal bar_x = pix.left() + margin;
        qreal bar_y = pix.bottom() - margin;

        line->setLine(bar_x, bar_y, bar_x + nice_pixels, bar_y);

        if(m_coordWidget->model() != nullptr)
        {
            
            double outX0, outX1, outY, outZ;
            // nice_pixels is a length in image pixels; the motor transformer is indexed in data
            // pixels, so step it by the measurement count the bar actually spans.
            double nice_data_px = nice_pixels / (double)effectiveRenderScaleAt(0);
            m_coordWidget->model()->runTransformer(0.0, 0.0, 0.0, &outX0, &outY, &outZ);
            m_coordWidget->model()->runTransformer(nice_data_px, 0.0, 0.0, &outX1, &outY, &outZ);
            // reuse outY since outY and outZ not needed.
            outY = std::abs(outX1 - outX0);
            text->setPlainText(QString("%1 um").arg(outY));
        }
        else
        {
            //text->setPlainText(QString("%1 px").arg(nice_pixels));
        }
  
        if(pix.width() < 40)
        {   
            text->setScale(.3);
            qreal text_h = text->boundingRect().height() * .2;
            text->setPos(bar_x + nice_pixels, bar_y - text_h);
        }
        else
        {
            text->setScale(1.);
            qreal text_h = text->boundingRect().height() * .5;
            text->setPos(bar_x + nice_pixels, bar_y - text_h);
        }
        //text->setPos(bar_x, bar_y - text_h);
        
        line->setVisible(true);
        text->setVisible(true);


        ///
        QLineF localLine = line->line();

        // 2. Map the endpoints from item coordinates to scene coordinates
        QPointF sceneP1 = line->mapToScene(localLine.p1());
        QPointF sceneP2 = line->mapToScene(localLine.p2());

        // 3. Map the scene coordinates to your QGraphicsView's viewport pixels
        QPoint viewP1 = _sub_windows[0].view->mapFromScene(sceneP1);
        QPoint viewP2 = _sub_windows[0].view->mapFromScene(sceneP2);

        // 4. Calculate the size (width and height in screen pixels)
        int pixelWidth = qAbs(viewP2.x() - viewP1.x());
        int pixelHeight = qAbs(viewP2.y() - viewP1.y());
        //logI<<target_pixels<<"::\n";
        ///
    }
}

//---------------------------------------------------------------------------
