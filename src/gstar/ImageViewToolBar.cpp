/*-----------------------------------------------------------------------------
 * Copyright (c) 2012, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#include <gstar/ImageViewToolBar.h>
#include <gstar/ImageViewWidget.h>

#include<QToolBar>
#include <QAction>
#include <QActionGroup>
#include <QComboBox>
#include <algorithm>

using namespace gstar;

//---------------------------------------------------------------------------

ImageViewToolBar::ImageViewToolBar(ImageViewWidget* widget)
{
   m_toolbar = new QToolBar();
   m_cursorAction = std::make_unique<QAction>(QIcon(":images/cursor.png"),
                                tr("Cursor"),
                                nullptr);
   m_cursorAction->setCheckable(true);
   m_cursorAction->setChecked(true);
   connect(m_cursorAction.get(), &QAction::triggered, this, &ImageViewToolBar::clickCursor);

   m_zoomInAction = new QAction(QIcon(":/images/zoomin.png"),
                                tr("Zoom In"), this);
   m_zoomInAction -> setCheckable(true);
   connect(m_zoomInAction, &QAction::triggered, this, &ImageViewToolBar::clickZoomIn);

   // Toolbar zoom out action
   m_zoomOutAction = new QAction(QIcon(":/images/zoomout.png"),
                                 tr("Zoom Out"), this);
   m_zoomOutAction -> setCheckable(true);
   connect(m_zoomOutAction, &QAction::triggered, this, &ImageViewToolBar::clickZoomOut);

   // Toolbar zoom to original image.
   m_zoomOriginalAction = new QAction(QIcon(":/images/zoomoriginal.png"),
                                       tr("Actual Size"), this);
   connect(m_zoomOriginalAction, &QAction::triggered, this, &ImageViewToolBar::clickZoomOriginal);

   // Toolbar fill action
   m_fillAction = new QAction(QIcon(":/images/fill.png"),
                              tr("Fill"), this);
   //m_fillAction -> setCheckable(true);
   connect(m_fillAction, &QAction::triggered, this, &ImageViewToolBar::clickFill);

   QLabel* m_lbl = new QLabel("Zoom (%) :");
   m_zoomPercent = new QComboBox();
   m_zoomPercent->setEditable(true);

   appendImageViewWidget(widget);

   m_zoomSettings.push_front(12.5);
   m_zoomSettings.push_front(25);
   m_zoomSettings.push_front(50);
   m_zoomSettings.push_front(100);
   m_zoomSettings.push_front(200);
   m_zoomSettings.push_front(400);
   m_zoomSettings.push_front(800);

   for (int i=0; i<m_zoomSettings.size(); i++)
   {
      m_zoomPercent->addItem(QString::number(m_zoomSettings.at(i)));
   }

   m_zoomPercent->setCurrentIndex(3);
   m_zoomPercent->setMinimumSize(80, 10);

   m_zoomGroup = new QActionGroup(this);
   m_zoomGroup->addAction(m_cursorAction.get());
   m_zoomGroup->addAction(m_zoomInAction);
   m_zoomGroup->addAction(m_zoomOutAction);
   m_zoomGroup->addAction(m_zoomOriginalAction);
   
   m_toolbar->addAction(m_cursorAction.get());
   m_toolbar->addAction(m_zoomInAction);
   m_toolbar->addAction(m_zoomOutAction);
   m_toolbar->addAction(m_zoomOriginalAction);
   m_toolbar->addAction(m_fillAction);
   m_toolbar->addSeparator();
   m_toolbar->addWidget(m_lbl);
   m_toolbar->addWidget(m_zoomPercent);

   m_toolbar->setContentsMargins(QMargins(0, 0, 0, 0));

   // Set the fill button checked initially
   //m_cursorAction->setChecked(true);
   //m_fillAction->setChecked(true);
   //m_zoomGroup->setEnabled(false);
   //m_zoomPercent->setEnabled(false);

} 

//---------------------------------------------------------------------------

ImageViewToolBar::~ImageViewToolBar()
{
    clearImageViewWidgets();
}

//---------------------------------------------------------------------------

void ImageViewToolBar::appendImageViewWidget(ImageViewWidget* widget)
{
    m_imageWidget.erase(
        std::remove_if(m_imageWidget.begin(), m_imageWidget.end(),
                       [](const QPointer<ImageViewWidget>& item) { return item.isNull(); }),
        m_imageWidget.end());

    if (widget == nullptr)
    {
        return;
    }
    const auto existing = std::find_if(
        m_imageWidget.begin(), m_imageWidget.end(),
        [widget](const QPointer<ImageViewWidget>& item) { return item.data() == widget; });
    if (existing != m_imageWidget.end())
    {
        return;
    }

    m_imageWidget.push_back(QPointer<ImageViewWidget>(widget));
    connect(widget, &ImageViewWidget::resetZoomToolBar,
            this, &ImageViewToolBar::resetZoomToolBar, Qt::UniqueConnection);
    widget->setZoomPercentWidget(m_zoomPercent);
}

//---------------------------------------------------------------------------

void ImageViewToolBar::clearImageViewWidgets()
{
    for (const auto& widget : m_imageWidget)
    {
        if (widget != nullptr)
        {
            disconnect(widget, &ImageViewWidget::resetZoomToolBar,
                       this, &ImageViewToolBar::resetZoomToolBar);
            widget->setZoomPercentWidget(nullptr);
        }
    }
    m_imageWidget.clear();
}

//---------------------------------------------------------------------------

void ImageViewToolBar::clickCursor()
{

    for(auto &itr : m_imageWidget)
    {
        if (itr != nullptr) itr->clickCursor();
    }

}

//---------------------------------------------------------------------------

void ImageViewToolBar::clickZoomIn()
{
   for(auto &itr : m_imageWidget)
   {
      if (itr != nullptr) itr->clickZoomIn();
   }

}

//---------------------------------------------------------------------------

void ImageViewToolBar::resetZoomToolBar()
{
   //m_zoomGroup->setEnabled(true);
   //m_zoomPercent->setEnabled(true);
   //m_fillAction->setChecked(false);
   m_cursorAction->setChecked(true);
}

//---------------------------------------------------------------------------

void ImageViewToolBar::clickFill()
{
   // Make tool bar button look checked
   //m_cursorAction->setChecked(true);
   
   for(auto &itr : m_imageWidget)
   {
      if (itr != nullptr) itr->clickFill();
   }

   /*
   // Set scene mode
   if (m_fillAction->isChecked()) {
      m_zoomGroup->setEnabled(false);
      m_zoomPercent->setEnabled(false);
   }
   else {
      m_zoomGroup->setEnabled(true);
      m_zoomPercent->setEnabled(true);
   }
   */
}

//---------------------------------------------------------------------------

void ImageViewToolBar::clickZoomOriginal()
{

    for(auto &itr : m_imageWidget)
    {
        if (itr != nullptr) itr->clickZoomOriginal();
    }

}

//---------------------------------------------------------------------------

void ImageViewToolBar::clickZoomOut()
{

    for(auto &itr : m_imageWidget)
    {
        if (itr != nullptr) itr->clickZoomOut();
    }

}

//---------------------------------------------------------------------------

QToolBar* ImageViewToolBar::getToolBar()
{

   return m_toolbar;

}

//---------------------------------------------------------------------------
