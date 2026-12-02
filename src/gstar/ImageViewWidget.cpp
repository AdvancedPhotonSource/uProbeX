/*-----------------------------------------------------------------------------
 * Copyright (c) 2012, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#include <gstar/ImageViewWidget.h>
#include "core/str_defines.h"

using namespace gstar;

//---------------------------------------------------------------------------

ImageViewWidget::ImageViewWidget(int rows, int cols , QWidget* parent)
: QWidget(parent)
{

    _scale_bar_visible = Preferences::inst()->getValue(STR_PRF_ScaleBarVisible).toBool();
    m_coordWidget = nullptr;

    // Zoom in/out cursors
    m_zoomInCursor = QCursor(QPixmap(":/images/zoomin.png"));
    m_zoomOutCursor = QCursor(QPixmap(":/images/zoomout.png"));

    m_zoomPercent = nullptr;

    set_null_mouse_pos = true;

}

//---------------------------------------------------------------------------

ImageViewWidget::~ImageViewWidget()
{

}

//---------------------------------------------------------------------------

int ImageViewWidget::renderScaleAt(int grid_idx) const
{
    auto itr = _render_scales.find(grid_idx);
    if(itr == _render_scales.end())
    {
        return 1;
    }
    return std::max(1, itr->second);
}

//---------------------------------------------------------------------------

void ImageViewWidget::setRenderScaleAt(int grid_idx, int scale)
{
    _render_scales[grid_idx] = std::max(1, scale);
}

//---------------------------------------------------------------------------

void ImageViewWidget::clearRenderScales()
{
    _render_scales.clear();
}

//---------------------------------------------------------------------------

bool ImageViewWidget::pixelPosToDataIndex(const QPointF& pix_pos,
                                          const QPixmap& pix,
                                          int data_rows,
                                          int data_cols,
                                          int fallback_scale,
                                          int& out_col,
                                          int& out_row)
{
    if(pix.isNull())
    {
        return false;
    }
    if(pix_pos.x() < 0.0 || pix_pos.y() < 0.0)
    {
        return false;
    }

    int scale = std::max(1, fallback_scale);
    // The colorbar strip is appended to the right of the map, so the pixmap height is still a
    // whole number of measurement blocks and is the reliable place to recover the upscale from.
    if(data_rows > 0 && pix.height() >= data_rows)
    {
        scale = std::max(1, (int)(pix.height() / data_rows));
    }

    int col = (int)(pix_pos.x()) / scale;
    int row = (int)(pix_pos.y()) / scale;

    // Past the last column means the cursor is on the colorbar strip, not on the scan.
    if(data_cols > 0 && col >= data_cols)
    {
        return false;
    }
    if(data_rows > 0 && row >= data_rows)
    {
        return false;
    }

    out_col = col;
    out_row = row;
    return true;
}

//---------------------------------------------------------------------------

void ImageViewWidget::setCoordsVisible(bool val)
{
    if (m_coordWidget != nullptr)
    {
        m_coordWidget->setVisible(val, val, val);
    }
}

//---------------------------------------------------------------------------

QImage ImageViewWidget::generate_img(ArrayXXr<float>& int_img, QVector<QRgb>& colormap, GenerateImageProp &props)
{
    if(int_img.size() == 0)
    {
        return QImage();
    }

    float counts_max = int_img.maxCoeff();
    float counts_min = int_img.minCoeff();
    if(props.contrast_limits == STR_FULL_IMAGE)
    {
        if (props.global_contrast)
        {
            // normalize contrast. Both percentages apply to the original span,
            // so it has to be captured first - assigning counts_max before
            // reading it again made the min handle scale the already narrowed
            // range, moving the low limit whenever the high handle was dragged.
            const float base = counts_min;
            const float span = counts_max - counts_min;
            counts_max = base + (span * props.contrast_max);
            counts_min = base + (span * props.contrast_min);
        }
        else
        {
            //get user min max from contrast control
            counts_max = props.contrast_max;
            counts_min = props.contrast_min;
        }
    }
    else if (props.contrast_limits == STR_CENTER_2_3_IMAGE 
        || props.contrast_limits == STR_CENTER_1_3_IMAGE
        || props.contrast_limits == STR_CENTER_1_4_IMAGE
        || props.contrast_limits == STR_CENTER_1_6_IMAGE)
    {
        int sub_height = 0;
        int sub_width = 0;
        int center_x = int_img.cols() / 2;
        int center_y = int_img.rows() / 2;

        counts_max = std::numeric_limits<float>::min();
        counts_min = std::numeric_limits<float>::max();
        

        if (props.contrast_limits == STR_CENTER_2_3_IMAGE )
        {
            sub_height = (int_img.rows() / 3 );
            sub_width = (int_img.cols() / 3 );
        }
        else if (props.contrast_limits == STR_CENTER_1_3_IMAGE)
        {
            sub_height = (int_img.rows() / 3 ) / 2;
            sub_width = (int_img.cols() / 3 ) / 2;
        }
        else if (props.contrast_limits == STR_CENTER_1_4_IMAGE)
        {
            sub_height = (int_img.rows() / 4 ) / 2;
            sub_width = (int_img.cols() / 4 ) / 2;
        }
        else if (props.contrast_limits == STR_CENTER_1_6_IMAGE)
        {
            sub_height = (int_img.rows() / 5 ) / 2;
            sub_width = (int_img.cols() / 5 ) / 2;
        }
        for(int r = center_y - sub_height; r < center_y + sub_height; r++)
        {
            for(int c = center_x - sub_width; c < center_x + sub_width; c++)
            {
                float val = int_img(r,c);
                counts_max = std::max(val, counts_max);
                counts_min = std::min(val, counts_min);
            }
        }

        // Very small images can produce a zero-sized center region. Keep the
        // full-image limits in that case instead of using the numeric sentinels.
        if(counts_max < counts_min)
        {
            counts_max = int_img.maxCoeff();
            counts_min = int_img.minCoeff();
        }
    }

    int width = static_cast<unsigned int>(int_img.cols());
    int height = static_cast<unsigned int>(int_img.rows());
    QImage image(width, height, QImage::Format_Indexed8);
    image.setColorTable(colormap);

    float max_min = counts_max - counts_min;
    const bool flat = !(max_min > 0.0f);
    for (int row = 0; row < height; row++)
    {
        for (int col = 0; col < width; col++)
        {
            //first clamp the data to max min
            float cnts = int_img(row, col);
            cnts = std::min(counts_max, cnts);
            cnts = std::max(counts_min, cnts);
            //convert to pixel
            unsigned char data = 0;
            if(false == flat)
            {
                data = static_cast<unsigned char>(((cnts - counts_min) / max_min) * 255.0f);
            }
            image.setPixel(col, row, (uint)data);
        }
    }
    return image;
}

//---------------------------------------------------------------------------

CoordinateWidget* ImageViewWidget::coordinateWidget()
{

   return m_coordWidget;

}

//---------------------------------------------------------------------------

void ImageViewWidget::enterEvent(QEvent * event)
{

   QWidget::enterEvent(static_cast<QEnterEvent*>(event));

}

//---------------------------------------------------------------------------

void ImageViewWidget::leaveEvent(QEvent * event)
{

   if(set_null_mouse_pos && m_coordWidget != nullptr)
        m_coordWidget -> setnullptr();

   QLayout* lout = layout();
   if (set_null_mouse_pos && lout != nullptr && lout->count() > 0)
   {
      QLayoutItem* item = lout->itemAt(lout->count() - 1);
      QWidget* w = item != nullptr ? item->widget() : nullptr;
      CoordinateWidget* lightToMicroCoordWidget = dynamic_cast<CoordinateWidget*>(w);
      if (lightToMicroCoordWidget != nullptr)
      {
         lightToMicroCoordWidget->setnullptr();
      }
   }

   QWidget::leaveEvent(event);

}

//---------------------------------------------------------------------------

void ImageViewWidget::setCoordinateModel(CoordinateModel* model)
{

   if (m_coordWidget != nullptr)
   {
      m_coordWidget->setModel(model);
   }

}

//---------------------------------------------------------------------------

void ImageViewWidget::sceneRectUpdated(const QRectF& rect)
{

   Q_UNUSED(rect)

   // Force a resize
   resizeEvent(nullptr);

}

//---------------------------------------------------------------------------

void ImageViewWidget::setZoomPercentWidget(QComboBox* zoomPercent)
{

    if (m_zoomPercent != nullptr)
    {
        disconnect(m_zoomPercent.data(), &QComboBox::currentIndexChanged,
                   this, &ImageViewWidget::zoomValueChanged);
    }

    m_zoomPercent = zoomPercent;
    if (m_zoomPercent == nullptr)
    {
        return;
    }
    connect(m_zoomPercent.data(), &QComboBox::currentIndexChanged,
            this, &ImageViewWidget::zoomValueChanged, Qt::UniqueConnection);
    updateZoomPercentage();

}

//---------------------------------------------------------------------------

void ImageViewWidget::updateZoomPercentage()
{

    if (m_zoomPercent == nullptr) return;

    qreal wp = getCurrentZoomPercent();

    disconnect(m_zoomPercent.data(), &QComboBox::currentIndexChanged,
               this, &ImageViewWidget::zoomValueChanged);

    m_zoomPercent->setEditText(QString("%1").arg(wp, 0, 'f',  0));

    connect(m_zoomPercent.data(), &QComboBox::currentIndexChanged,
            this, &ImageViewWidget::zoomValueChanged, Qt::UniqueConnection);

}

//---------------------------------------------------------------------------
//---------------------------------------------------------------------------
