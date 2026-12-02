/*-----------------------------------------------------------------------------
 * Copyright (c) 2021, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#include <gstar/SubImageWindow.h>

using namespace gstar;

//---------------------------------------------------------------------------

SubImageWindow::SubImageWindow() : QObject()
{
    _contrast_updated = false;
    _contrast_min = 0.;
    _contrast_max = 1.;
    // Initialize scene
    scene = new ImageViewScene();
    //// scene->setSceneRect(scene->itemsBoundingRect());

    // Initialize view
    view = new QGraphicsView();
    view->setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    view->setScene(scene);

    cb_image_label = new QComboBox();

    counts_lookup = new gstar::CountsLookupTransformer();
    counts_coord_model = new gstar::CoordinateModel(counts_lookup);
    counts_coord_widget = new gstar::CoordinateWidget(true);
    counts_coord_widget->setModel(counts_coord_model);
    counts_coord_widget->setLabel("Counts: ", "Min:  ", "Max:  ");
    counts_coord_widget->setUnitsLabel("cts/s");
    counts_coord_widget->setContentsMargins(0, 0, 0, 0);

    counts_stats = new gstar::CountsStatsTransformer();
    counts_stats_model = new gstar::CoordinateModel(counts_stats);
    counts_stats_widget = new gstar::CoordinateWidget(true);
    counts_stats_widget->setModel(counts_stats_model);
    counts_stats_widget->setLabel("Avg: ", "Median:  ", "StDev:  ");
    counts_stats_widget->setUnitsLabel("");
    counts_stats_widget->setContentsMargins(0, 0, 0, 0);

    btn_contrast = new QPushButton("C");
    // clicked, not pressed: on_contrast_show() allocates and walks the whole
    // counts array twice to build the histogram, and pressed fires on
    // mouse-down with no press/release pairing, so a double-click ran it twice
    // back to back on a multi-megapixel map.
    connect(btn_contrast, &QPushButton::clicked, this, &SubImageWindow::on_contrast_show);
    btn_contrast->setVisible(false);

    QHBoxLayout *hbox = new QHBoxLayout();
    hbox->addWidget(counts_coord_widget);
    hbox->addWidget(counts_stats_widget);
    hbox->addWidget(btn_contrast);
    hbox->setContentsMargins(0, 0, 0, 0);

    layout = new QVBoxLayout();
    layout->addItem(hbox);
    layout->addWidget(view);
    layout->addWidget(cb_image_label);
    layout->setContentsMargins(0, 0, 0, 0);
}

//---------------------------------------------------------------------------

SubImageWindow::SubImageWindow(SubImageWindow &&other) noexcept : QObject()
{
    scene = other.scene;
    view = other.view;
    cb_image_label = other.cb_image_label;
    counts_coord_model = other.counts_coord_model;
    counts_coord_widget = other.counts_coord_widget;
    counts_stats_model = other.counts_stats_model;
    counts_stats_widget = other.counts_stats_widget;
    btn_contrast = other.btn_contrast;
    counts_lookup = other.counts_lookup;
    counts_stats = other.counts_stats;
    layout = other.layout;
    _contrast_updated = other._contrast_updated;
    _contrast_min = other._contrast_min;
    _contrast_max = other._contrast_max;

    other.scene = nullptr;
    other.view = nullptr;
    other.cb_image_label = nullptr;
    other.counts_coord_model = nullptr;
    other.counts_coord_widget = nullptr;
    other.counts_stats_model = nullptr;
    other.counts_stats_widget = nullptr;
    other.btn_contrast = nullptr;
    other.counts_lookup = nullptr;
    other.counts_stats = nullptr;
    other.layout = nullptr;
}

//---------------------------------------------------------------------------

SubImageWindow::~SubImageWindow()
{
    delete view;
    delete cb_image_label;
    delete counts_coord_model;
    delete counts_coord_widget;
    delete counts_stats_model;
    delete counts_stats_widget;
    delete btn_contrast;
    delete scene;
}

//---------------------------------------------------------------------------

void SubImageWindow::setCountsVisible(bool val)
{
    counts_coord_widget->setVisible(val, val, val);
    counts_stats_widget->setVisible(val, val, val);
}

//---------------------------------------------------------------------------

void SubImageWindow::on_contrast_show()
{

    _contrast_updated = true;

    _contrast_dialog.setWindowTitle("Contrast");
    _contrast_dialog.set_array(counts_lookup->get_count_array());
    // Qt::UniqueConnection because this runs on every open of a dialog that
    // lives as long as the window; without it the Nth open ran each slot N
    // times, so one slider move triggered N full map redraws.
    // These stay here rather than moving to the constructor: the move
    // constructor default-constructs a fresh _contrast_dialog, so connections
    // made at construction would not survive it.
    connect(&_contrast_dialog, &ContrastDialog::on_min_max_update, this, &SubImageWindow::on_update_min_max, Qt::UniqueConnection);
    connect(&_contrast_dialog, &ContrastDialog::accepted, this, &SubImageWindow::on_accept_contrast, Qt::UniqueConnection);
    connect(&_contrast_dialog, &ContrastDialog::rejected, this, &SubImageWindow::on_cancel_contrast, Qt::UniqueConnection);
    _contrast_dialog.min_max_updated(false);

    _contrast_dialog.show();
    _contrast_dialog.raise();
    _contrast_dialog.activateWindow();
}

//---------------------------------------------------------------------------

void SubImageWindow::on_update_min_max(float minCoef, float maxCoef, float min_perc, float max_perc, bool send_draw_event)
{
    _contrast_min = minCoef;
    _contrast_max = maxCoef;
    if (send_draw_event)
    {
        emit redraw_event(this);
    }
}

//---------------------------------------------------------------------------

void SubImageWindow::on_accept_contrast()
{
    _contrast_updated = true;
}

//---------------------------------------------------------------------------

void SubImageWindow::on_cancel_contrast()
{
    _contrast_updated = false;
    emit redraw_event(this);
}

//---------------------------------------------------------------------------
