/*-----------------------------------------------------------------------------
 * Copyright (c) 2012, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#include <mvc/MapsElementsWidget.h>

#include <gstar/ImageViewWidget.h>

#include <gstar/Annotation/RoiMaskGraphicsItem.h>
#include <preferences/Preferences.h>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QSplitter>
#include <QFileDialog>
#include <QMessageBox>
#include <tiffio.h>
#include "io/file/aps/aps_fit_params_import.h"
#include <gstar/CountsLookupTransformer.h>
#include <limits>
#include "core/GlobalThreadPool.h"
#include "core/Hdf5Mutex.h"
#include "io/file/csv_io.h"
#include "core/ColorMap.h"
#include "io/file/mca_io.h"

using gstar::AbstractImageWidget;
using gstar::ImageViewWidget;

#define ANNO_TAB 0
#define ROI_TAB 1

//---------------------------------------------------------------------------

// Result of one off thread image generation. The pixel work happens on the thread pool, the
// QPixmap conversion and the scene update happen back on the gui thread.
struct ImageJobResult
{
    QImage image;
    ArrayXXr<float> normalized;
    // Image pixels per measurement in image. Computed on the worker because it needs the props
    // the job was enqueued with, which are not kept past the enqueue on the gui side.
    int render_scale = 1;
};

// Counts arrays are not guaranteed to agree with the axis dims, and roi pixel lists can come from
// a differently sized map, so indexes have to be checked before they are used.
static inline bool array_contains(const data_struct::ArrayXXr<float>& arr, int row, int col)
{
    return row >= 0 && col >= 0 && row < (int)arr.rows() && col < (int)arr.cols();
}

// The spectra to plot for a roi: the elapsed live time normalized copy when the roi has one for
// this dataset, otherwise the raw integrated spectra. Both live inside the model's Map_ROI storage,
// so the returned shared_ptr is non owning and only valid while that roi is in the model. Returns
// null when the roi has no spectra at all for this dataset.
static std::shared_ptr<ArrayDr> non_owning_roi_spectra(const Map_ROI& roi, const std::string& dataset_name)
{
    auto norm_itr = roi.int_spec_normalized.find(dataset_name);
    if (norm_itr != roi.int_spec_normalized.end())
    {
        return std::shared_ptr<ArrayDr>((ArrayDr*)&(norm_itr->second), [](ArrayDr*) {});
    }
    auto itr = roi.int_spec.find(dataset_name);
    if (itr != roi.int_spec.end())
    {
        // No log here: normalize_int_spec_by_elt already warned once, at the point where the
        // reason is known. This runs for every roi on every model_updated(), so warning again
        // just buries that message.
        return std::shared_ptr<ArrayDr>((ArrayDr*)&(itr->second), [](ArrayDr*) {});
    }
    return nullptr;
}

// The spectra to fit for a roi: always the raw integrated counts, never the normalized copy.
// Rois are shown normalized so that different dwell times are comparable on screen, but the fit
// and the quantification after it work in counts and read the acquisition time off the Spectra -
// and the normalized copy deliberately carries a live time of 1.0. Non owning, same lifetime
// rules as non_owning_roi_spectra above.
static std::shared_ptr<ArrayDr> non_owning_roi_raw_spectra(const Map_ROI& roi, const std::string& dataset_name)
{
    auto itr = roi.int_spec.find(dataset_name);
    if (itr != roi.int_spec.end())
    {
        return std::shared_ptr<ArrayDr>((ArrayDr*)&(itr->second), [](ArrayDr*) {});
    }
    return nullptr;
}

//---------------------------------------------------------------------------

MapsElementsWidget::MapsElementsWidget(int rows, int cols, bool compact_view, bool create_image_nav, bool restore_floating, QWidget* parent)
    : AbstractImageWidget(rows, cols, compact_view, parent)
{
    
    _model = nullptr;
    _normalizer = nullptr;
    _calib_curve = nullptr;
    _restoring_view_labels = false;

    // Heat colormap stops: black -> red -> orange -> yellow -> white
    static const int heat_stops[][3] = {
        {0, 0, 0},          // black
        {255, 0, 0},        // red
        {255, 165, 0},      // orange
        {255, 255, 0},      // yellow
        {255, 255, 255}     // white
    };
    const int num_segs = (int)(sizeof(heat_stops) / sizeof(heat_stops[0])) - 1;

    for (int i = 0; i < 256; ++i)
    {
        _gray_colormap.append(qRgb(i, i, i));

        // Map i in [0,255] to a position along the stop list and linearly
        // interpolate between the two surrounding stops.
        float pos = (float)i / 255.0f * num_segs;
        int seg = (int)pos;
        if (seg >= num_segs)
        {
            seg = num_segs - 1;
        }
        float t = pos - seg;
        int r = (int)(heat_stops[seg][0] + t * (heat_stops[seg + 1][0] - heat_stops[seg][0]) + 0.5f);
        int g = (int)(heat_stops[seg][1] + t * (heat_stops[seg + 1][1] - heat_stops[seg][1]) + 0.5f);
        int b = (int)(heat_stops[seg][2] + t * (heat_stops[seg + 1][2] - heat_stops[seg][2]) + 0.5f);
        _heat_colormap.append(qRgb(r, g, b));
    }
	_selected_colormap = &_gray_colormap;

    connect(&_img_seg_diag, &ImageSegRoiDialog::onNewROIs, this, &MapsElementsWidget::on_add_new_ROIs);

    _plotPixelSpectraAction = new QAction("Plot Pixel Spectra", this);

    setAttribute(Qt::WA_DeleteOnClose, true);
    _createLayout(create_image_nav, restore_floating);
}

//---------------------------------------------------------------------------

MapsElementsWidget::~MapsElementsWidget()
{

    _co_loc_widget->setModel(nullptr);
    _scatter_plot_widget->setModel(nullptr);
}

//---------------------------------------------------------------------------

void MapsElementsWidget::_createLayout(bool create_image_nav, bool restore_floating)
{

    QHBoxLayout *tmp_layout;
    QWidget *tmp_widget;

    _tw_image_controls = new QTabWidget();

    _tab_widget = new QTabWidget();
    _spectra_widget = new FitSpectraWidget();
    connect(_spectra_widget, &FitSpectraWidget::export_fit_paramters, this, &MapsElementsWidget::on_export_fit_params);
    connect(_spectra_widget, &FitSpectraWidget::export_csv_and_png, this, &MapsElementsWidget::on_export_csv_and_png);


    _cb_analysis = new QComboBox(this);

    //QWidget* toolbar_widget = new QWidget();
    //QHBoxLayout* toolbar_hbox = new QHBoxLayout();

    QHBoxLayout* hbox = new QHBoxLayout();
    hbox->setContentsMargins(0, 0, 0, 0);
    //QHBoxLayout* hbox2 = new QHBoxLayout();
    //hbox2->setContentsMargins(0, 0, 0, 0);
    QVBoxLayout* counts_layout = new QVBoxLayout();
    counts_layout->setContentsMargins(0, 0, 0, 0);
    QVBoxLayout* layout = new QVBoxLayout();

    QHBoxLayout* counts_annotationHbox = new QHBoxLayout();

	connect(&iDiag, &ImageGridDialog::onNewGridLayout, this, &MapsElementsWidget::onNewGridLayout);

    _dataset_directory = new QLabel();
    _dataset_name = new QLabel();
    //hbox2->addWidget(new QLabel("Dataset: "));
    //hbox2->addWidget(_dataset_directory);
    //hbox2->addItem(new QSpacerItem(9999, 40, QSizePolicy::Maximum));


    _anim_widget = new AnnimateSlideWidget();
    _anim_widget->setAnimWidget(m_tabWidget);
 
    //counts_annotationHbox->addWidget(m_imageViewWidget);
    //counts_annotationHbox->addWidget(_anim_widget);
    
    QSplitter* splitter = new QSplitter();
    splitter->setOrientation(Qt::Horizontal);
    splitter->addWidget(m_imageViewWidget);
    splitter->setStretchFactor(0, 1);
    splitter->addWidget(_anim_widget);
    splitter->setCollapsible(0, false);
    splitter->setCollapsible(1, true);
    
    createToolBar(m_imageViewWidget, create_image_nav);

	_cb_colormap = new QComboBox();
	_cb_colormap->addItem(STR_COLORMAP_GRAY);
	_cb_colormap->addItem(STR_COLORMAP_HEAT);

    const std::map<QString, QVector<QRgb> >* color_maps = ColorMap::inst()->color_maps();
    for (auto itr : *color_maps)
    {
        _cb_colormap->addItem(itr.first);
    }

    _color_map_legend_lbl = new QLabel();
    _color_maps_legend = QImage(256, 10, QImage::Format_Indexed8);
    _color_maps_legend.setColorTable(_gray_colormap);
    for (uint c = 0; c < 256; c++)
    {
        for (int r = 0; r < 10; r++)
        {
            _color_maps_legend.setPixel(c, r, c);
        }
    }

    _color_map_legend_lbl->setPixmap(QPixmap::fromImage(_color_maps_legend.convertToFormat(QImage::Format_RGB32)));

    _chk_disp_color_legend = new QCheckBox("Display Color Legend");
    _chk_disp_color_legend->setChecked(Preferences::inst()->getValue(STR_DISPLAY_COLOR_LEGEND).toBool());
    connect(_chk_disp_color_legend, &QCheckBox::stateChanged, this, &MapsElementsWidget::on_log_color_changed);

    QWidget* color_maps_widgets = new QWidget();
    QHBoxLayout* colormapsHBox = new QHBoxLayout();
    colormapsHBox->setContentsMargins(0, 0, 0, 0);
    colormapsHBox->addWidget(new QLabel(" ColorMap :"));
    colormapsHBox->addWidget(_cb_colormap);
    colormapsHBox->addWidget(_color_map_legend_lbl);
    colormapsHBox->addWidget(_chk_disp_color_legend);
    color_maps_widgets->setLayout(colormapsHBox);

    _chk_log_color = new QCheckBox("Log scale");
    _chk_log_color->setChecked(Preferences::inst()->getValue(STR_LOG_SCALE_COLOR).toBool());
    connect(_chk_log_color, &QCheckBox::stateChanged, this, &MapsElementsWidget::on_log_color_changed);

    _chk_invert_y = new QCheckBox("Invert Y Axis");
    _chk_invert_y->setChecked(Preferences::inst()->getValue(STR_INVERT_Y_AXIS).toBool());
    connect(_chk_invert_y, &QCheckBox::stateChanged, this, &MapsElementsWidget::on_invert_y_axis);


    _chk_show_scalebar = new QCheckBox("Show Scalebar");
    _chk_show_scalebar->setChecked(Preferences::inst()->getValue(STR_PRF_ScaleBarVisible).toBool());
    connect(_chk_show_scalebar, &QCheckBox::stateChanged, m_imageViewWidget, &ImageViewWidget::setScaleBarVisible);

    
    _grid_button = new QPushButton();
	_grid_button->setIcon(QIcon(":/images/grid.png"));
	_grid_button->setIconSize(QSize(15, 15)); 

	connect(_grid_button, &QPushButton::pressed, this, &MapsElementsWidget::onGridDialog);

    _btn_export_as_image = new QPushButton("Export Images");
    // The dialog belongs to the model, so the press has to be forwarded to whichever one is loaded.
    connect(_btn_export_as_image, &QPushButton::pressed, this, [this]()
        {
            if (_model != nullptr)
            {
                _model->on_export_image_pressed();
            }
        });

    QWidget* options_widgets = new QWidget();
    QHBoxLayout* optionsHBox = new QHBoxLayout();
    optionsHBox->setContentsMargins(0, 0, 0, 0);
    QHBoxLayout* optionsHboxS = new QHBoxLayout();
    optionsHboxS->setContentsMargins(0, 0, 0, 0);
    QHBoxLayout* optionsHboxM = new QHBoxLayout();
    optionsHboxM->setContentsMargins(0, 0, 0, 0);
    optionsHBox->addWidget(_chk_invert_y);
    optionsHBox->addWidget(_chk_show_scalebar);
    optionsHboxS->addWidget(new QLabel("Layout:"));
    optionsHboxS->addWidget(_grid_button);
    optionsHboxS->addWidget(_btn_export_as_image);

    optionsHboxM->addItem(optionsHBox);
    if(isCompactView())
    {
        _element_select_button = new QPushButton("Select Elements");
        _element_select_button->setMaximumWidth(200);
        connect(_element_select_button, &QPushButton::pressed, this, &MapsElementsWidget::onSelectElements);
        optionsHboxM->addWidget(_element_select_button);
    }
    optionsHboxM->addItem(optionsHboxS);
    options_widgets->setLayout(optionsHboxM);
    options_widgets->setContentsMargins(0, 0, 0, 0);

    
    _cb_normalize = new QComboBox();
    _cb_normalize->setMinimumContentsLength(20);
    _cb_normalize->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    _cb_normalize->addItem("1");
    connect(_cb_normalize, &QComboBox::currentTextChanged, this, &MapsElementsWidget::onSelectNormalizer);

    //_pb_perpixel_fitting = new QPushButton("Per Pixel Fitting");
    //counts_layout->addWidget(_pb_perpixel_fitting);

    QStringList extra_pv_header = { "Name", "Value", "Unit", "Description" };

    _extra_pvs_table_widget = new QTableWidget(1, 4);
    _extra_pvs_table_widget->setHorizontalHeaderLabels(extra_pv_header);
    _extra_pvs_table_widget->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    
    QWidget* w_normalize = new QWidget();
    QHBoxLayout* hbox_normalize = new QHBoxLayout();
    hbox_normalize->addWidget(_cb_analysis);
    hbox_normalize->addWidget(new QLabel("  Normalize By: "));
    hbox_normalize->addWidget(_cb_normalize);
    w_normalize->setLayout(hbox_normalize);
    w_normalize->setContentsMargins(0, 0, 0, 0);
    
    connect(_contrast_widget, &ContrastWidget::call_redraw, this, &MapsElementsWidget::redrawCounts);

    _tw_image_controls->addTab(m_toolbar, "Zoom");
    _tw_image_controls->addTab(color_maps_widgets, "Color Map");
    _tw_image_controls->addTab(options_widgets, "Options");
    _tw_image_controls->addTab(w_normalize, "Normalize");
    _tw_image_controls->setProperty("padding", QVariant("1px"));
    _tw_image_controls->setMaximumHeight(110);
    _tw_image_controls->setContentsMargins(0, 0, 0, 0);

    counts_layout->addWidget(_tw_image_controls);
    counts_layout->addWidget(splitter);
    //counts_layout->addItem(counts_annotationHbox);

    counts_layout->setSpacing(0);
	counts_layout->setContentsMargins(0, 0, 0, 0);

    _counts_window = new QWidget();
    _counts_window->setLayout(counts_layout);

    _polar_xanes_widget = new PolarXanesWidget();

    _co_loc_widget = new CoLocalizationWidget();
    _quant_widget = new QuantificationWidget();

    _scatter_plot_widget = new ScatterPlotWidget();
    connect(_scatter_plot_widget, &ScatterPlotWidget::updateProgressBar, this, &MapsElementsWidget::loaded_perc);

    _counts_dock = new QDockWidget("Analyzed Counts", this);
    _counts_dock->setFeatures(QDockWidget::DockWidgetFloatable | QDockWidget::DockWidgetMovable);
	_counts_dock->setWidget(_counts_window);
    _counts_dock->setContentsMargins(0, 0, 0, 0);
    _dockMap[STR_COUNTS_DOCK] = _counts_dock;
        
    _intspectra_dock = new QDockWidget(DEF_STR_INT_SPECTRA, this);
    _intspectra_dock->setFeatures(QDockWidget::DockWidgetFloatable | QDockWidget::DockWidgetMovable);
	_intspectra_dock->setWidget(_spectra_widget);
    _intspectra_dock->setContentsMargins(0, 0, 0, 0);
    _dockMap[STR_INTSPEC_DOCK] = _intspectra_dock;

    _polar_dock = new QDockWidget("POLAR XANES", this);
    _polar_dock->setFeatures(QDockWidget::DockWidgetFloatable | QDockWidget::DockWidgetMovable);
	_polar_dock->setWidget(_polar_xanes_widget);
    _polar_dock->setContentsMargins(0, 0, 0, 0);
    _dockMap[STR_POLAR_DOCK] = _polar_dock;

    _quant_dock = new QDockWidget("Quantification", this);
    _quant_dock->setFeatures(QDockWidget::DockWidgetFloatable | QDockWidget::DockWidgetMovable);
	_quant_dock->setWidget(_quant_widget);
    _quant_dock->setContentsMargins(0, 0, 0, 0);
    _dockMap[STR_QUANT_DOCK] = _quant_dock;

    _coloc_dock = new QDockWidget("CoLocalization", this);
    _coloc_dock->setFeatures(QDockWidget::DockWidgetFloatable | QDockWidget::DockWidgetMovable);
	_coloc_dock->setWidget(_co_loc_widget);
    _coloc_dock->setContentsMargins(0, 0, 0, 0);
    _dockMap[STR_COLOR_DOCK] = _coloc_dock;

    _scatter_dock = new QDockWidget("Scatter Plot", this);
    _scatter_dock->setFeatures(QDockWidget::DockWidgetFloatable | QDockWidget::DockWidgetMovable);
	_scatter_dock->setWidget(_scatter_plot_widget);
    _scatter_dock->setContentsMargins(0, 0, 0, 0);
    _dockMap[STR_SCATTER_DOCK] = _scatter_dock;
 
    _extra_dock = new QDockWidget("Extra PV's", this);
    _extra_dock->setFeatures(QDockWidget::DockWidgetFloatable | QDockWidget::DockWidgetMovable);
	_extra_dock->setWidget(_extra_pvs_table_widget);
    _extra_dock->setContentsMargins(0, 0, 0, 0);
    _dockMap[STR_EXTRA_DOCK] = _extra_dock;

    // This is done this way so that you can undock a widget and change tabs without hiding it.
    tmp_layout = new QHBoxLayout();
	tmp_layout->setSpacing(0);
	tmp_layout->setContentsMargins(0, 0, 0, 0);
    tmp_layout->addWidget(_counts_dock);
    tmp_widget = new QWidget();
    tmp_widget->setLayout(tmp_layout);
    _tab_widget->addTab(tmp_widget, "Analyzed Counts");
    
    tmp_layout = new QHBoxLayout();
    tmp_layout->setSpacing(0);
	tmp_layout->setContentsMargins(0, 0, 0, 0);
    tmp_layout->addWidget(_intspectra_dock);
    tmp_widget = new QWidget();
    tmp_widget->setLayout(tmp_layout);
    _tab_widget->addTab(tmp_widget, DEF_STR_INT_SPECTRA);

    tmp_layout = new QHBoxLayout();
    tmp_layout->setSpacing(0);
	tmp_layout->setContentsMargins(0, 0, 0, 0);
    tmp_layout->addWidget(_polar_dock);
    tmp_widget = new QWidget();
    tmp_widget->setLayout(tmp_layout);
    _tab_widget->addTab(tmp_widget, "POLAR XANES");

    tmp_layout = new QHBoxLayout();
    tmp_layout->setSpacing(0);
	tmp_layout->setContentsMargins(0, 0, 0, 0);
    tmp_layout->addWidget(_quant_dock);
    tmp_widget = new QWidget();
    tmp_widget->setLayout(tmp_layout);
    _tab_widget->addTab(tmp_widget, "Quantification");

    tmp_layout = new QHBoxLayout();
    tmp_layout->setSpacing(0);
	tmp_layout->setContentsMargins(0, 0, 0, 0);
    tmp_layout->addWidget(_coloc_dock);
    tmp_widget = new QWidget();
    tmp_widget->setLayout(tmp_layout);
    _tab_widget->addTab(tmp_widget, "CoLocalization");

    tmp_layout = new QHBoxLayout();
    tmp_layout->setSpacing(0);
	tmp_layout->setContentsMargins(0, 0, 0, 0);
    tmp_layout->addWidget(_scatter_dock);
    tmp_widget = new QWidget();
    tmp_widget->setLayout(tmp_layout);
    _tab_widget->addTab(tmp_widget, "Scatter Plot");

    tmp_layout = new QHBoxLayout();
    tmp_layout->setSpacing(0);
	tmp_layout->setContentsMargins(0, 0, 0, 0);
    tmp_layout->addWidget(_extra_dock);
    tmp_widget = new QWidget();
    tmp_widget->setLayout(tmp_layout);
    _tab_widget->addTab(tmp_widget, "Extra PV's");


    _tab_widget->setProperty("padding", QVariant("1px"));

    //layout->addItem(hbox2);
    layout->addWidget(_tab_widget);

    //don't erase counts when mouse is off scene
    m_imageViewWidget->set_null_mouse_pos = false;
    connect(m_imageViewWidget, &ImageViewWidget::cbLabelChanged, this, &MapsElementsWidget::onElementSelect);

	connect(m_imageViewWidget, &ImageViewWidget::parent_redraw, this, &MapsElementsWidget::singleRedrawCounts);


    appendAnnotationTab();

    _appendRoiTab();

    createActions();

    int rows = Preferences::inst()->getValue(STR_GRID_ROWS).toInt();
    int cols = Preferences::inst()->getValue(STR_GRID_COLS).toInt();
    if (rows < 1)
        rows = 1;
    if (cols < 1)
        cols = 1;
    onNewGridLayout(rows, cols);

    QString colormap = Preferences::inst()->getValue(STR_COLORMAP).toString();
    if (colormap.length() > 0)
    {
        _cb_colormap->setCurrentText(colormap);
    }
    checkColormapSelect(colormap);

    connect(_cb_colormap, &QComboBox::currentTextChanged, this, &MapsElementsWidget::onColormapSelect);
    connect(m_treeModel.get(), &gstar::AnnotationTreeModel::deletedNode, this, &MapsElementsWidget::on_delete_annotation);
    connect(m_treeModel.get(), &gstar::AnnotationTreeModel::deleteAll, this, &MapsElementsWidget::on_delete_all_annotations);

    connect(m_tabWidget, &QTabWidget::currentChanged, this, &MapsElementsWidget::annoTabChanged);

    restoreGeometry(Preferences::inst()->getValue(STR_MAPS_WIDGET_GEOMETRY).toByteArray());
    //restoreState(Preferences::inst()->getValue(STR_MAPS_WIDGET_WINDOWSTATE).toByteArray());

    setCoordinateModel(new gstar::CoordinateModel(&_motor_trans, false));

    hbox->setSpacing(0);
	hbox->setContentsMargins(0, 0, 0, 0);
    //hbox2->setSpacing(0);
	//hbox2->setContentsMargins(0, 0, 0, 0);

	layout->setSpacing(0);
	layout->setContentsMargins(0, 0, 0, 0);
    setLayout(layout);

    if(restore_floating)
    {
        for (auto& mItr : _dockMap)
        {
            QVariant variant = Preferences::inst()->getValue(mItr.first+"_floating");
            if (variant.isValid())
            {
                mItr.second->setFloating(variant.toBool());
            }
            variant = Preferences::inst()->getValue(mItr.first + "_geometry");
            if (variant.isValid())
            {
                mItr.second->restoreGeometry(variant.toByteArray());
            }
            
            connect(mItr.second, &QDockWidget::topLevelChanged, this, &MapsElementsWidget::onDockFloatChanged);
        }
    }
   
}

//---------------------------------------------------------------------------

void MapsElementsWidget::onDockFloatChanged(bool floating)
{
    for (auto& mItr : _dockMap)
    {
        Preferences::inst()->setValue(mItr.first + "_floating", mItr.second->isFloating());
        //Preferences::inst()->setValue(mItr.first + "_geometry", mItr.second->saveGeometry());
    }
}

//---------------------------------------------------------------------------

void MapsElementsWidget::savePref()
{
    for (auto& mItr : _dockMap)
    {
        Preferences::inst()->setValue(mItr.first+"_floating", mItr.second->isFloating());
        Preferences::inst()->setValue(mItr.first + "_geometry", mItr.second->saveGeometry());
    }
}

//---------------------------------------------------------------------------

void MapsElementsWidget::_save_grid_selection()
{
    // The compact view has one combobox for the whole grid and already saves its ordered list
    // under STR_PFR_SELECTED_ELEMENTS, so there is no per-view selection to record here.
    if (_restoring_view_labels || isCompactView())
    {
        return;
    }

    QStringList itemList;
    for (const QString& itr : m_imageViewWidget->getLabelList())
    {
        itemList.append(itr);
    }

    // A grid of empty comboboxes means no dataset is loaded. Writing that out would wipe the
    // selection the user is about to come back to.
    bool any_set = false;
    for (const QString& itr : itemList)
    {
        if (itr.length() > 0)
        {
            any_set = true;
            break;
        }
    }
    if (false == any_set)
    {
        return;
    }

    // Keep whatever was saved for views beyond the current grid size. Shrinking to a 1x1, picking
    // a map and going back to 3x3 would otherwise lose the other eight selections, since only the
    // one visible view can report itself here.
    const QStringList prev = Preferences::inst()->getValue(STR_PFR_GRID_SELECTED_ELEMENTS).toStringList();
    for (int i = itemList.size(); i < prev.size(); i++)
    {
        itemList.append(prev.at(i));
    }

    Preferences::inst()->setValue(STR_PFR_GRID_SELECTED_ELEMENTS, itemList);
    Preferences::inst()->save();
}

//---------------------------------------------------------------------------

std::vector<QString> MapsElementsWidget::_load_grid_selection() const
{
    std::vector<QString> saved;
    for (const QString& itr : Preferences::inst()->getValue(STR_PFR_GRID_SELECTED_ELEMENTS).toStringList())
    {
        saved.push_back(itr);
    }
    return saved;
}

//---------------------------------------------------------------------------

void MapsElementsWidget::_appendRoiTab()
{   
    m_roiTreeModel = std::make_unique<gstar::AnnotationTreeModel>();
    connect(m_roiTreeModel.get(),&gstar::AnnotationTreeModel::dataChanged,this,&MapsElementsWidget::roiModelDataChanged);

    m_roiSelectionModel = new QItemSelectionModel(m_roiTreeModel.get());

    m_roiTreeView = new QTreeView();
    //m_roiTreeView->setPalette(pal);
    //m_roiTreeView->setAutoFillBackground(true);
    m_roiTreeView->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_roiTreeView->setAnimated(true);
    m_roiTreeView->setModel(m_roiTreeModel.get());
    m_roiTreeView->setHeaderHidden(true);
    m_roiTreeView->setSelectionModel(m_roiSelectionModel);
    m_roiTreeView->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_roiTreeView,&QTreeView::customContextMenuRequested,this,&MapsElementsWidget::roiTreeContextMenu);
    /*
    connect(m_roiTreeView,
        doubleClicked,
        this,
        roiTreeDoubleClicked);
        */
    //infoLayout->addWidget(m_annotationToolbar->getToolBar());

    QHBoxLayout *roi_button_layout = new QHBoxLayout();

    QVBoxLayout* roiVbox = new QVBoxLayout();
    _btn_roi_img_seg = new QPushButton("ROI Dialog");
    connect(_btn_roi_img_seg, &QPushButton::released, this, &MapsElementsWidget::openRoiDialog);

    _btn_roi_stats = new QPushButton("ROI Statistics");
    connect(_btn_roi_stats, &QPushButton::released, this, &MapsElementsWidget::openRoiStatsWidget);

    roi_button_layout->addWidget(_btn_roi_img_seg);
    roi_button_layout->addWidget(_btn_roi_stats);

    roiVbox->addItem(roi_button_layout);
    roiVbox->addWidget(m_roiTreeView);

    m_roiTreeTabWidget = new QWidget(this);
    //m_treeTabWidget->setPalette(pal);
    //m_treeTabWidget->setAutoFillBackground(true);
    m_roiTreeTabWidget->setLayout(roiVbox);

    m_tabWidget->addTab(m_roiTreeTabWidget, QIcon(), "ROI's");
}

//---------------------------------------------------------------------------

void MapsElementsWidget::plotPixelSpectra(const QPoint& pos)
{
    /*
    if(_model != nullptr)
    {
        data_struct::Spectra<double> spectra;
        if(_model->load_pixel_spectra(pos, spectra))
        {

        }
    }
        */
}

//---------------------------------------------------------------------------

void MapsElementsWidget::roiTreeContextMenu(const QPoint& pos)
{

    displayRoiContextMenu(m_roiTreeView, m_roiTreeView->viewport()->mapToGlobal(pos));

}

//---------------------------------------------------------------------------

void MapsElementsWidget::displayRoiContextMenu(QWidget* parent, const QPoint& pos)
{

    //if (m_roisEnabled == false)
    //    return;

    QMenu menu(parent);
    menu.addAction(_addKMeansRoiAction);
    menu.addAction(_convertToMcaAction);
    /*
    if (m_roiTreeModel != nullptr && m_roiTreeModel->rowCount() > 0)
    {
        if (m_roiSelectionModel->hasSelection())
        {
            menu.addSeparator();
            menu.addAction(m_duplicateAction);
            menu.addSeparator();
            menu.addAction(m_deleteAction);
        }
    }
    */
    QAction* result = menu.exec(pos);
    if (result == nullptr)
    {
        m_roiSelectionModel->clearSelection();
    }

}


//---------------------------------------------------------------------------

void MapsElementsWidget::roiModelDataChanged(const QModelIndex& topLeft, const QModelIndex& bottomRight)
{

    m_roiTreeView->resizeColumnToContents(topLeft.column());
    m_roiTreeView->resizeColumnToContents(bottomRight.column());

}

//---------------------------------------------------------------------------

void MapsElementsWidget::annoTabChanged(int idx)
{
    if (idx == ANNO_TAB) // Annotations
    {
        m_imageViewWidget->setSceneModel(m_treeModel.get());
        _spectra_widget->displayROIs(false);
    }
    else if (idx == ROI_TAB) //ROI's
    {
        m_imageViewWidget->setSceneModel(m_roiTreeModel.get());
        _spectra_widget->displayROIs(true);
    }

}

//---------------------------------------------------------------------------

void MapsElementsWidget::onGridDialog()
{
	
	iDiag.show();

}

//---------------------------------------------------------------------------

void MapsElementsWidget::on_log_color_changed(int state)
{
    Preferences::inst()->setValue(STR_LOG_SCALE_COLOR, _chk_log_color->isChecked());
    Preferences::inst()->setValue(STR_DISPLAY_COLOR_LEGEND, _chk_disp_color_legend->isChecked());
    redrawCounts();
}

//---------------------------------------------------------------------------

void MapsElementsWidget::on_invert_y_axis(int state)
{
    Preferences::inst()->setValue(STR_INVERT_Y_AXIS, _chk_invert_y->isChecked());
    redrawCounts();
}

//---------------------------------------------------------------------------

void MapsElementsWidget::onNewGridLayout(int rows, int cols)
{
    //const std::vector<QString> element_view_list = m_imageViewWidget->getLabelList();
    m_imageViewWidget->setSceneModelAndSelection(nullptr, nullptr);
    m_imageViewWidget->newGridLayout(rows, cols);
    model_updated();
    //m_imageViewWidget->restoreLabels(element_view_list);
    //redrawCounts();
    Preferences::inst()->setValue(STR_GRID_ROWS,rows);
    Preferences::inst()->setValue(STR_GRID_COLS,cols);
    Preferences::inst()->save();
}

//---------------------------------------------------------------------------

void MapsElementsWidget::openImageSegDialog()
{
    // Bring up dialog for settings and run kmeans.
    if (_model != nullptr)
    {
        std::string analysis_text = _cb_analysis->currentText().toStdString();

        data_struct::Fit_Count_Dict<float> fit_counts;
        _model->getAnalyzedCounts(analysis_text, fit_counts);
        const std::map<std::string, data_struct::ArrayXXr<float>>* scalers = _model->getScalers();
        if (scalers != nullptr)
        {
            for (auto& itr : *scalers)
            {
                fit_counts.insert(itr);
            }
        }
        _img_seg_diag.setColorMap(_selected_colormap);
        _img_seg_diag.setImageData(fit_counts);
        _img_seg_diag.setModel(_model);

        // The dialog is a member that survives between presses, and setImageData
        // only resets the image list. Without this, a second press appends a
        // second copy of every roi, so Accept writes back 2N duplicates and
        // reports a wrong roi count to the file list.
        _img_seg_diag.clear_all_rois();

        // add any roi's that were loaded.
        std::vector<gstar::RoiMaskGraphicsItem*> roi_list;
        QImage i;
        QColor q;
        gstar::RoiMaskGraphicsItem item(i, q, 0);
        if (m_roiTreeModel != nullptr)
        {
            m_roiTreeModel->get_all_of_type(item.classId(), roi_list);
        }
        for (auto itr : roi_list)
        {
            gstar::RoiMaskGraphicsItem* copy = (gstar::RoiMaskGraphicsItem*)(itr->duplicate());
            // The dialog draws its maps at one pixel per measurement, unlike this widget, so the
            // copy goes back to painting the mask at its own size.
            copy->setRenderScale(1);
            _img_seg_diag.append_roi(copy);
        }
        _spectra_widget->deleteAllROISpectra();

        _img_seg_diag.show();
    }
}

//---------------------------------------------------------------------------

void MapsElementsWidget::openRoiDialog()
{
    if (_model == nullptr)
    {
        return;
    }

    m_tabWidget->setCurrentIndex(ROI_TAB);
    openImageSegDialog();
}

//---------------------------------------------------------------------------

void MapsElementsWidget::convertRoiToMca()
{
    if (_model == nullptr)
    {
        return;
    }
    if (m_roiSelectionModel->hasSelection())
    {
        QModelIndexList selectedIndexes = m_roiSelectionModel->selectedRows();

        for (int i = selectedIndexes.count() - 1; i >= 0; i--)
        {
            QModelIndex index = selectedIndexes[i];
            // The tree can hold other annotation types, so this has to be a checked cast.
            gstar::RoiMaskGraphicsItem* item = dynamic_cast<gstar::RoiMaskGraphicsItem*>(static_cast<gstar::AbstractGraphicsItem*>(index.internalPointer()));
            if(item != nullptr)
            {
                QDir export_dir = _model->getDir();
                QString filename = _model->getDatasetName();
                export_dir.cdUp();
                export_dir.cdUp();
                export_dir.cd("output");
                for (auto& itr : _model->get_map_rois())
                {
                    if(itr.first == item->getName().toStdString() && itr.second.int_spec.count(filename.toStdString()) > 0)
                    {
                        QString export_path = export_dir.absolutePath() + QDir::separator() + filename;
                        export_path += "_" + itr.first + ".mca";
                        logI<<"Exporting  "<<itr.first<<" to "<< export_path.toStdString()<<"\n";
                        const Spectra<double> *spec = &(itr.second.int_spec.at(filename.toStdString()));
                        io::file::mca::save_integrated_spectra(export_path.toStdString(), spec, itr.second.scaler_sum_map);
                    }
                }
            }
        }
    }
}

//---------------------------------------------------------------------------

void MapsElementsWidget::openRoiStatsWidget()
{
    if (_model != nullptr)
    {
        if (_roi_stats_diag == nullptr)
        {
            _roi_stats_diag = std::make_unique<RoiStatisticsWidget>();
        }
        _roi_stats_diag->clear_all();

        std::string analysis_text = _cb_analysis->currentText().toStdString();

        data_struct::Fit_Count_Dict<float> fit_counts;
        _model->getAnalyzedCounts(analysis_text, fit_counts);
        const std::map<std::string, data_struct::ArrayXXr<float>>* scalers = _model->getScalers();
        if (scalers != nullptr)
        {
            for (auto& itr : *scalers)
            {
                fit_counts.insert(itr);
            }
        }
        // add any roi's that were loaded.
        std::vector<gstar::RoiMaskGraphicsItem*> roi_list;
        QImage i;
        QColor c;
        gstar::RoiMaskGraphicsItem item(i, c, 0);
        if (m_roiTreeModel != nullptr)
        {
            m_roiTreeModel->get_all_of_type(item.classId(), roi_list);
        }

        const data_struct::ArrayXXr<float> x_axis = _model->get_x_axis();
        const data_struct::ArrayXXr<float> y_axis = _model->get_y_axis();

        // Measuring a pixel takes two neighboring points on each axis. Line scans only have one,
        // and a dataset saved without x/y axis has none at all.
        float sq_area = 1.0f;
        if (x_axis.rows() > 0 && x_axis.cols() > 1 && y_axis.cols() > 0 && y_axis.rows() > 1)
        {
            int xidx = std::min((int)(x_axis.cols() / 2), (int)x_axis.cols() - 2);
            int yidx = std::min((int)(y_axis.rows() / 2), (int)y_axis.rows() - 2);
            sq_area = ((x_axis(0,xidx+1) - x_axis(0,xidx)) * (y_axis(yidx+1,0) - y_axis(yidx,0)));
        }
        else
        {
            logW << "Dataset has no 2D x/y axis, using 1.0 for the pixel area in roi statistics\n";
        }

        // keep the roi table on the same scale as the displayed map
        double roi_amp_factor = (_calib_curve != nullptr) ? _model->amp_norm_factor(_calib_curve->scaler_name) : 1.0;
        _roi_stats_diag->setData(_model->getDir(), _model->getDatasetName(), _cb_analysis->currentText(), _cb_normalize->currentText(), sq_area, fit_counts, roi_list, _normalizer, _calib_curve, roi_amp_factor);

        _roi_stats_diag->show();
    }
}

//---------------------------------------------------------------------------

void MapsElementsWidget::roiUpdated(gstar::RoiMaskGraphicsItem* ano, bool reload)
{
    if (ano != nullptr && reload)
    {

    }
    
}

//---------------------------------------------------------------------------

void MapsElementsWidget::createActions()
{
    AbstractImageWidget::createActions();
    // TODO: change Roi to spectra region and add back in
    /*
    _addRoiMaskAction = new QAction("Add ROI Mask", this);

    connect(_addRoiMaskAction,
            triggered,
            this,
            addRoiMask);
            */
    _addKMeansRoiAction = new QAction("ROI Image Seg Dialog", this);
    connect(_addKMeansRoiAction,&QAction::triggered,this,&MapsElementsWidget::openImageSegDialog);

    _convertToMcaAction = new QAction("Convert to MCA", this);
    connect(_convertToMcaAction,&QAction::triggered,this,&MapsElementsWidget::convertRoiToMca);
            
}

//---------------------------------------------------------------------------

void MapsElementsWidget::displayContextMenu(QWidget* parent,
                                             const QPoint& pos)
{

   if (m_annotationsEnabled == false)
      return;

   QMenu menu(parent);
   //menu.addAction(_plotPixelSpectraAction); // TODO : future impl
   menu.addAction(m_addMarkerAction);
   menu.addAction(m_addRulerAction);
   

   if (m_treeModel != nullptr && m_treeModel->rowCount() > 0)
   {
      if (m_selectionModel->hasSelection())
      {
         menu.addSeparator();
         menu.addAction(m_duplicateAction);
         menu.addSeparator();
         menu.addAction(m_deleteAction);
      }
   }

   //ruler properties
   menu.addSeparator();
   menu.addAction(m_showRulerDialogAction);

   QAction* result = menu.exec(pos);
   if (result == nullptr)
   {
      m_selectionModel->clearSelection();
   }
   else if(result == _plotPixelSpectraAction)
   {
        plotPixelSpectra(pos);
   }

}

//---------------------------------------------------------------------------

void MapsElementsWidget::onAnalysisSelect(QString name)
{
    if (_model == nullptr)
    {
        return;
    }
    _calib_curve = _model->get_calibration_curve(name.toStdString(), _cb_normalize->currentText().toStdString());
    _co_loc_widget->onSetAnalysisType(name);
    _scatter_plot_widget->setAnalysisType(name);
    redrawCounts();
}

//---------------------------------------------------------------------------

void MapsElementsWidget::onElementSelect(QString name, int viewIdx)
{
    // update label on element select since it could be scaler

    int cnt = m_imageViewWidget->getViewCount();
    for (int i = 0; i < cnt; i++)
    {
        QString label = m_imageViewWidget->getLabelAt(i);
        std::string label_str = label.toStdString();
        if (_normalizer != nullptr && _calib_curve != nullptr && _calib_curve->calib_curve.count(label_str) > 0)
        {
            m_imageViewWidget->setUnitLabel(i, "ug/cm2");
        }
        else if(label_str == STR_ELT || label_str == STR_ERT)
        {
            m_imageViewWidget->setUnitLabel(i, "secs");
        }
        else
        {
            m_imageViewWidget->setUnitLabel(i, "cts/s");
        }
    }
    

    if (_model != nullptr && _model->regionLinks().count(name) > 0)
    {
        // Not produced by gen_image, so it never got the render upscale. Without this the scale
        // from whatever map was in this slot before would still be applied to it.
        m_imageViewWidget->setRenderScaleAt(viewIdx, 1);
        m_imageViewWidget->setSubScenePixmap(viewIdx, QPixmap::fromImage((_model->regionLinks().at(name))));
    }
    else
    {
        QString analysisName = _cb_analysis->currentText();
        if (analysisName.length() > 0 && name.length() > 0)
        {
            displayCounts(analysisName.toStdString(), name.toStdString(), _chk_log_color->isChecked(), viewIdx);
        }
    }

    // Only reached for a real combobox change once the grid is built, so this is the user
    // picking a map for a view. Record it so the layout comes back on the next run.
    _save_grid_selection();
}

//---------------------------------------------------------------------------

void MapsElementsWidget::checkColormapSelect(QString colormap)
{
	if(colormap == STR_COLORMAP_GRAY)
	{
		_selected_colormap = &_gray_colormap;
        Preferences::inst()->setValue(STR_COLORMAP, STR_COLORMAP_GRAY);
	}
	else if(colormap == STR_COLORMAP_HEAT)
	{
		_selected_colormap = &_heat_colormap;
        Preferences::inst()->setValue(STR_COLORMAP, STR_COLORMAP_HEAT);
	}
    else
    {
        _selected_colormap = ColorMap::inst()->get_color_map(colormap);
        // The legend and the count images are indexed 8 bit, so anything that does not cover all
        // 256 indices would be read past the end of when converting to rgb.
        if (_selected_colormap == nullptr || _selected_colormap->size() != 256)
        {
            logW << "Colormap " << colormap.toStdString() << " is unusable, falling back to gray\n";
            _selected_colormap = &_gray_colormap;
            Preferences::inst()->setValue(STR_COLORMAP, STR_COLORMAP_GRAY);
        }
        else
        {
            Preferences::inst()->setValue(STR_COLORMAP, colormap);
        }
    }
    _color_maps_legend.setColorTable(*_selected_colormap);
    _color_map_legend_lbl->setPixmap(QPixmap::fromImage(_color_maps_legend.convertToFormat(QImage::Format_RGB32)));
}

//---------------------------------------------------------------------------

void MapsElementsWidget::onColormapSelect(QString colormap)
{
    checkColormapSelect(colormap);

	redrawCounts();
    
    Preferences::inst()->save();
}

//---------------------------------------------------------------------------

void MapsElementsWidget::onSelectElements()
{
    if (_model == nullptr)
    {
        return;
    }

    data_struct::Fit_Count_Dict<float> element_counts;

    std::string current_a;
    QString current_analysis = _cb_analysis->currentText();
    std::vector<std::string> analysis_types = _model->getAnalyzedTypes();
    _model->getAnalyzedCounts(current_analysis.toStdString(), element_counts);
    const std::map<std::string, data_struct::ArrayXXr<float>>* scalers = _model->getScalers();

    _element_select_dialog.setListData(element_counts, scalers);
    if (_element_select_dialog.exec() == QDialog::Accepted)
    {
        QStringList itemList = _element_select_dialog.getSelection();
        m_imageViewWidget->clearLabels();
        /*
        // insert any region links
        for (const auto& itr : _model->regionLinks())
        {
            m_imageViewWidget->addLabel(itr.first);
        }
        */
        
        // insert in z order
        for (QString val : itemList)
        {
            m_imageViewWidget->addLabel(val);
        }

        Preferences::inst()->setValue(STR_PFR_SELECTED_ELEMENTS, itemList);
        Preferences::inst()->save();
        redrawCounts();
        
    }
}

//---------------------------------------------------------------------------

void MapsElementsWidget::onSelectNormalizer(QString name)
{
    if (name == "1")
    {
        _normalizer = nullptr;
        _calib_curve = nullptr;
        
        int cnt = m_imageViewWidget->getViewCount();
        for (int i = 0; i < cnt; i++)
        {
            QString label = m_imageViewWidget->getLabelAt(i);
            if (label.toStdString() == STR_ELT || label.toStdString() == STR_ERT)
            {
                m_imageViewWidget->setUnitLabel(i,"secs");
            }
            else
            {
                m_imageViewWidget->setUnitLabel(i,"cts/s");
            }
        }
    }
    else
    {
        if (_model != nullptr)
        {
            const std::map<std::string, data_struct::ArrayXXr<float>>* scalers = _model->getScalers();
            if (scalers != nullptr && scalers->count(name.toStdString()) > 0)
            {
                _normalizer = &(scalers->at(name.toStdString()));
            }
            _calib_curve = _model->get_calibration_curve(_cb_analysis->currentText().toStdString(), name.toStdString());
        }
    }

    if (_normalizer != nullptr && _calib_curve != nullptr)
    {
        int cnt = m_imageViewWidget->getViewCount();
        for (int i = 0; i < cnt; i++)
        {
            QString label = m_imageViewWidget->getLabelAt(i);
            if (_calib_curve->calib_curve.count(label.toStdString()) > 0)
            {
                m_imageViewWidget->setUnitLabel(i, "ug/cm2");
            }
            else if (label.toStdString() == STR_ELT || label.toStdString() == STR_ERT)
            {
                m_imageViewWidget->setUnitLabels("secs");
            }
        }
    }
    else if(_normalizer != nullptr)
    {
        // normalize just by scaler
        int cnt = m_imageViewWidget->getViewCount();
        for (int i = 0; i < cnt; i++)
        {
            QString label = m_imageViewWidget->getLabelAt(i);
            if (label.toStdString() == STR_ELT || label.toStdString() == STR_ERT)
            {
                m_imageViewWidget->setUnitLabel(i,"secs");
            }
            else
            {
                m_imageViewWidget->setUnitLabel(i, " ");
            }
        }
    }

    _scatter_plot_widget->setQuantType(name);

    redrawCounts();
}

 //---------------------------------------------------------------------------

void MapsElementsWidget::setModel(std::shared_ptr<MapsH5Model> model)
{
    if (_model != model)
    {
        if (_model != nullptr)
        {
            // Has to happen while we can still name the old sender, model_updated() only ever
            // sees the new one.
            disconnect(_model.get(), &MapsH5Model::model_int_spec_updated, _spectra_widget, &FitSpectraWidget::replot_integrated_spectra);
            disconnect(_model.get(), &MapsH5Model::export_requested, this, &MapsElementsWidget::on_export_images);
        }
        // Both dialogs are modeless and outlive the dataset they were opened
        // for. _img_seg_diag's Accept reads whatever _model is at that moment,
        // so leaving it up across a dataset switch wiped the new dataset's rois
        // and saved the old dataset's masks over its .r0i file.
        _img_seg_diag.hide();
        _img_seg_diag.clear_all_rois();
        _img_seg_diag.clear_image();
        if (_roi_stats_diag != nullptr)
        {
            _roi_stats_diag->hide();
            _roi_stats_diag->clear_all();
        }

        _normalizer = nullptr;
        _calib_curve = nullptr;
        _model = model;
        model_updated();
    }
}

//---------------------------------------------------------------------------

void MapsElementsWidget::_clear_model_bindings()
{
    // The combo boxes stay populated after a dataset is unloaded and their slots use _model, so
    // the signals have to come off before anything else.
    disconnect(_cb_analysis, &QComboBox::currentTextChanged, this, &MapsElementsWidget::onAnalysisSelect);
    disconnect(_cb_normalize, &QComboBox::currentTextChanged, this, &MapsElementsWidget::onSelectNormalizer);

    // Both point into the model's own storage.
    _normalizer = nullptr;
    _calib_curve = nullptr;

    if (_model != nullptr)
    {
        // model_updated() repopulates everything below from the new model.
        return;
    }

    // No dataset anymore. Every non owning reference into the one we just let go of has to be
    // dropped here, it will be freed as soon as the workspace unloads it.
    _spectra_widget->setParamOverride(nullptr);
    _spectra_widget->setIntegratedSpectra(nullptr);
    _spectra_widget->clearFitIntSpectra();
    _spectra_widget->clearMaxChanSpectra();
    _spectra_widget->clearROISpectra();
    _polar_xanes_widget->setModel(nullptr);
    _co_loc_widget->setModel(nullptr);
    _scatter_plot_widget->setModel(nullptr);
    _quant_widget->setModel(nullptr);

    m_roiTreeModel->clearAll();
    _dataset_directory->clear();
    _dataset_name->clear();
    _cb_analysis->clear();
    _cb_normalize->clear();
    _cb_normalize->addItem("1");
    _extra_pvs_table_widget->clearContents();
    _extra_pvs_table_widget->setRowCount(0);
    m_imageViewWidget->clearLabels();
}

//---------------------------------------------------------------------------

void MapsElementsWidget::on_export_csv_and_png(QPixmap png, ArrayDr* ev, ArrayDr* int_spec, ArrayDr* back_spec , ArrayDr* fit_spec, std::unordered_map<std::string, ArrayDr>* labeled_spectras)
{
    QDir save_path = QDir(_dataset_directory->text());
    QFileInfo file_info = QFileInfo(_dataset_directory->text());
    QString file_name = file_info.fileName();
    QString save_png;
    QString save_csv;
    save_path.cdUp();
    QString mesg = "";
    bool found = false;
    if (save_path.cd("output"))
    {
        found = true;
    }
    else
    {
        save_path.cdUp();
        if (save_path.cd("output"))
        {
            found = true;
        }
    }

    if (false == found)
    {
        QString dirName = QFileDialog::getExistingDirectory(this, "Export directory", ".", FILE_DIALOG_OPTIONS | QFileDialog::ShowDirsOnly);

        // Dialog returns a nullptr string if user press cancel.
        if (dirName.isNull() || dirName.isEmpty()) return;

        save_path = QDir(dirName);

    }

    save_png = QDir::cleanPath(save_path.absolutePath() + QDir::separator() + file_name + "_int_spec.png");
    save_csv = QDir::cleanPath(save_path.absolutePath() + QDir::separator() + file_name + "_int_spec.csv");

    
    if (false == png.save(save_png, "PNG"))
    {
        mesg.append("Failed to save PNG of spectra: ");
        mesg.append(save_png);
        mesg.append("  ");
    }
    else
    {
        mesg.append("Saved PNG of spectra: ");
        mesg.append(save_png);
        mesg.append("  ");
    }

    
    //bool save_fit_and_int_spectra(const std::string fullpath, const ArrayDr* energy, const ArrayDr* spectra, const ArrayDr* spectra_model, const ArrayDr* background, const unordered_map<string, ArrayDr*>* fit_int_def_spec)
    if (false == io::file::csv::save_fit_and_int_spectra_labeled(save_csv.toStdString(), ev, int_spec, fit_spec, back_spec, labeled_spectras))
    {
        mesg.append("Failed to save CSV of spectra: ");
        mesg.append(save_csv);
    }
    else
    {
        mesg.append("Saved CSV of spectra: ");
        mesg.append(save_csv);
    }
    


    QMessageBox::information(nullptr, "Export to CSV", mesg);
}

//---------------------------------------------------------------------------

void MapsElementsWidget::on_export_fit_params(data_struct::Fit_Parameters<double> fit_params, data_struct::Fit_Element_Map_Dict<double> elements_to_fit)
{
    if (_model != nullptr)
    {
        
        QString dataset_path = _model->getFilePath();

		QStringList path_list = dataset_path.split("img.dat");
		dataset_path = path_list[0];
		dataset_path += "maps_fit_parameters_override.txt";

		if (path_list.size() > 1)
		{
            QString dataset_leftover = path_list[1];
            for (int a = 0; a < MAX_DETECTORS; a++)
            {
                QString check = "h5" + QString::number(a);
                if (dataset_leftover.endsWith(check))
                {
                    dataset_path += QString::number(a);
                    break;
                }
            }
		}

        data_struct::Params_Override<double>* param_overrides = _model->getParamOverride();

        //check if file exists and warn user
        if (param_overrides != nullptr)
        {

            QString fileName = QFileDialog::getSaveFileName(this, "Save parameters override", dataset_path, tr("All Files(*.*)"), nullptr, FILE_DIALOG_OPTIONS);
            if (fileName.length() > 0)
            {
                data_struct::Fit_Parameters<double>* nfit_params = &(param_overrides->fit_params);
                nfit_params->append_and_update(fit_params);
                param_overrides->elements_to_fit.clear();
                for (const auto& itr : elements_to_fit)
                {
                    param_overrides->elements_to_fit[itr.first] = itr.second;
                }
                if (io::file::aps::save_parameters_override(fileName.toStdString(), param_overrides))
                {
                    QMessageBox::information(nullptr, "Export Fit Parameters", "Saved");
                    emit fit_params_updated();
                }
                else
                {
                    QMessageBox::critical(nullptr, "Export Fit Parameters", "Failed to Saved");
                }
            }
        }
        else
        {
            QMessageBox::critical(nullptr, "Export Fit Parameters", "Param override variable is nullptr, can't save data.");
        }
    }
    else
        {
            QMessageBox::critical(nullptr, "Export Fit Parameters", "Model is nullptr, can't save data.");
        }
}

//---------------------------------------------------------------------------

void MapsElementsWidget::model_updated()
{
    // Everything below tears down and rebuilds the view comboboxes, which emits
    // currentTextChanged for each of them as it goes. onElementSelect() must not write a half
    // built grid back over the saved selection while that happens, so the flag covers the whole
    // rebuild, including the clearLabels() inside _clear_model_bindings().
    _restoring_view_labels = true;

    // Runs before the early return below on purpose, the previous dataset has to be released
    // whether or not there is a new one to show.
    _clear_model_bindings();

    if(_model == nullptr)
    {
        _restoring_view_labels = false;
        return;
    }

    _dataset_directory->setText(_model->getFilePath());
    _dataset_name->setText(_model->getDatasetName());

    std::string current_a;

    QString current_analysis = _cb_analysis->currentText();

    QString save_normal_val = _cb_normalize->currentText();
    
    _cb_normalize->clear();
    _cb_normalize->addItem("1");

    const std::map<std::string, data_struct::ArrayXXr<float>>* scalers = _model->getScalers();
    static const std::map<std::string, data_struct::ArrayXXr<float>> empty_scalers;
    if (scalers == nullptr)
    {
        scalers = &empty_scalers;
    }

    if (scalers->count(STR_DS_IC) > 0)
    {
        _cb_normalize->addItem(QString(STR_DS_IC.c_str()));
    }
    if (scalers->count(STR_US_IC) > 0)
    {
        _cb_normalize->addItem(QString(STR_US_IC.c_str()));
    }
    if (scalers->count(STR_US_FM) > 0)
    {
        _cb_normalize->addItem(QString(STR_US_FM.c_str()));
    }
    if (scalers->count(STR_SR_CURRENT) > 0)
    {
        _cb_normalize->addItem(QString(STR_SR_CURRENT.c_str()));
    }

    /* // only show sr current, ds_ic, and us_ic for now
    for (const auto& itr : *scalers)
    {
        if (itr.first == STR_DS_IC || itr.first == STR_US_IC || itr.first == STR_SR_CURRENT)
        {
            continue;
        }
        _cb_normalize->addItem(QString(itr.first.c_str()));
    }
    */
    _cb_normalize->setMinimumWidth(_cb_normalize->minimumSizeHint().width());

    _cb_analysis->clear();
    std::vector<std::string> analysis_types = _model->getAnalyzedTypes();

    bool found_analysis = false;
    bool first = true;
    for(auto& itr: analysis_types)
    {
        QString newVal = QString(itr.c_str());
        _cb_analysis->addItem(newVal);
        if (first)
        {
            current_a = itr;
            first = false;
        }
        if(current_analysis == newVal)
        {
            found_analysis = true;
        }
    }

    std::vector<std::string> element_lines;
	std::vector<std::string> scalers_to_add_first;
	std::vector<std::string> final_counts_to_add_before_scalers;
	gen_insert_order_lists(element_lines, scalers_to_add_first, final_counts_to_add_before_scalers);

    data_struct::Fit_Count_Dict<float> element_counts;
    _model->getAnalyzedCounts(current_a, element_counts);

    std::vector<QString> element_view_list = m_imageViewWidget->getLabelList();

    if (false == isCompactView())
    {
        // Nothing is on screen to carry over: either this is the first dataset since startup or
        // the grid was just rebuilt by onNewGridLayout(). Seed from the saved per-view selection
        // so the user's layout comes back instead of the first n maps in the dataset.
        bool any_on_screen = false;
        for (const QString& itr : element_view_list)
        {
            if (itr.length() > 0)
            {
                any_on_screen = true;
                break;
            }
        }
        if (false == any_on_screen)
        {
            element_view_list = _load_grid_selection();
        }
    }

    // get copy of elements to add the ones that were missed, usually pileups
    data_struct::Fit_Count_Dict<float> element_counts_not_added;
    _model->getAnalyzedCounts(current_a, element_counts_not_added);

    m_imageViewWidget->clearLabels();

    // insert any region links
    for (const auto& itr : _model->regionLinks())
    {
        m_imageViewWidget->addLabel(itr.first);
    }

    // insert in z order
    for (std::string el_name : element_lines)
    {
        if(element_counts.count(el_name) > 0)
        {
            QString val = QString(el_name.c_str());
            m_imageViewWidget->addLabel(val);
            element_counts_not_added.erase(el_name);
        }

    }

    //add leftovers ( pile ups )
    for(auto& itr: element_counts_not_added)
    {
        // if it is not in the final add then add it
        if(std::find(final_counts_to_add_before_scalers.begin(), final_counts_to_add_before_scalers.end(), itr.first) == final_counts_to_add_before_scalers.end())
        {
            QString val = QString(itr.first.c_str());
            m_imageViewWidget->addLabel(val);
        }
    }

    // add end of element list that are not elements
    for (auto& itr : final_counts_to_add_before_scalers)
    {
        QString val = QString(itr.c_str());
        m_imageViewWidget->addLabel(val);
    }
    

    std::map<std::string, data_struct::ArrayXXr<float>> left_over_scalers = *scalers;
    // add scalers in certain order
    for (auto& itr : scalers_to_add_first)
    {
        if(itr.length() > 0 && scalers->count(itr) > 0)
        {
            m_imageViewWidget->addLabel(QString(itr.c_str()));
            left_over_scalers.erase(itr);
        }
    }

    // add rest of scalers
    for (auto& itr : left_over_scalers)
    {
        m_imageViewWidget->addLabel(QString(itr.first.c_str()));
    }

    if(false == found_analysis)
    {
        current_analysis = QString(current_a.c_str());
    }
    _cb_analysis->setCurrentText(current_analysis);

    m_imageViewWidget->restoreLabels(element_view_list);

    for (int cntr = 0; cntr < _cb_normalize->count(); cntr++)
    {
        if (save_normal_val == _cb_normalize->itemText(cntr))
        {
            onSelectNormalizer(save_normal_val);
            _cb_normalize->setCurrentText(save_normal_val);
        }
    }

    
    if(isCompactView())
    {
        QStringList itemList = Preferences::inst()->getValue(STR_PFR_SELECTED_ELEMENTS).toStringList();
        std::vector<QString> cur_list = m_imageViewWidget->getLabelList();
        m_imageViewWidget->clearLabels();
        for (QString val : itemList)
        {
            m_imageViewWidget->addLabel(val);
            //cur_list.erase(std::remove(cur_list.begin(), cur_list.end(), val), cur_list.end());
            auto itr = std::find(cur_list.begin(), cur_list.end(), val);
            if (itr != cur_list.end()) cur_list.erase(itr);
        }
        for(QString val: cur_list)
        {
            m_imageViewWidget->addLabel(val);
        }
    }

    // Grid is fully built now, so changes from here on are the user's and worth saving.
    _restoring_view_labels = false;

    m_imageWidgetToolBar->clickFill();


    data_struct::Params_Override<double>* po = _model->getParamOverride();
    if (po != nullptr)
    {
        _spectra_widget->setParamOverride(po);
    }
    disconnect(_model.get(), &MapsH5Model::model_int_spec_updated, _spectra_widget, &FitSpectraWidget::replot_integrated_spectra);
    _spectra_widget->clearFitIntSpectra();
    _spectra_widget->clearROISpectra();
    for (auto& itr : _model->_fit_int_spec_dict)
    {
        _spectra_widget->appendFitIntSpectra(itr.first, itr.second);
    }

    for (auto& itr : _model->_max_chan_spec_dict)
    {
        _spectra_widget->appendMaxChanSpectra(itr.first, itr.second);
    }
    

    if(_model->is_polar_xanes_scan() )
    {
        _tab_widget->setTabVisible(2, true); // set polar xanes visible
        _tab_widget->setTabVisible(3, false); // set quantification not visible   
        _tab_widget->setTabVisible(4, false); // set coloc not visible   
        _tab_widget->setTabVisible(6, false); // set extra pvs not visible   

        _polar_xanes_widget->setModel(_model);                

        // non-owning: these point at _model's own Spectra members, not separately heap-allocated
        _spectra_widget->appendMaxChanSpectra(STR_LHCP_SPECTRA, std::shared_ptr<const ArrayDr>(_model->get_lhcp_spectra(), [](const ArrayDr*) {}));
        _spectra_widget->appendMaxChanSpectra(STR_RHCP_SPECTRA, std::shared_ptr<const ArrayDr>(_model->get_rhcp_spectra(), [](const ArrayDr*) {}));

        _model->getIntegratedSpectra(_int_spec);
        _int_spec /= 2.0;
        _spectra_widget->setIntegratedSpectra(&_int_spec);
        _tab_widget->setCurrentIndex(2);
    }
    else
    {
        _tab_widget->setTabVisible(2, false); // set polar xanes not visible
        _tab_widget->setTabVisible(3, true); // set quantification  visible
        _tab_widget->setTabVisible(4, true); // set coloc visible   
        _tab_widget->setTabVisible(6, true); // set extra pvs visible   
        _model->getIntegratedSpectra(_int_spec);
        _spectra_widget->setIntegratedSpectra(&_int_spec);
    
    }

    _spectra_widget->setDatasetDir(_model->getDir());

    connect(_model.get(), &MapsH5Model::model_int_spec_updated, _spectra_widget, &FitSpectraWidget::replot_integrated_spectra);
    // The model owns the export dialog, this widget does the writing since it knows what is on screen.
    connect(_model.get(), &MapsH5Model::export_requested, this, &MapsElementsWidget::on_export_images, Qt::UniqueConnection);

    const data_struct::Scan_Info<double>* scan_info = _model->getScanInfo();

    if (scan_info != nullptr)
    {
        _extra_pvs_table_widget->hide();
        _extra_pvs_table_widget->setUpdatesEnabled(false);
        _extra_pvs_table_widget->clear();
        _extra_pvs_table_widget->setRowCount(scan_info->extra_pvs.size());
        int i = 0;
        for (const auto& itr : scan_info->extra_pvs)
        {
            _extra_pvs_table_widget->setItem(i, 0, new QTableWidgetItem(QString::fromLatin1(itr.name.c_str(), itr.name.length())));
            _extra_pvs_table_widget->setItem(i, 1, new QTableWidgetItem(QString::fromLatin1(itr.value.c_str(), itr.value.length())));
            _extra_pvs_table_widget->setItem(i, 2, new QTableWidgetItem(QString::fromLatin1(itr.unit.c_str(), itr.unit.length())));
            _extra_pvs_table_widget->setItem(i, 3, new QTableWidgetItem(QString::fromLatin1(itr.description.c_str(), itr.description.length())));
            i++;
        }
        
        _extra_pvs_table_widget->setUpdatesEnabled(true);
        _extra_pvs_table_widget->show();
    }
    // add map_roi's 
    // clear old roi's 
    m_roiTreeModel->clearAll();
    _model->loadAllRoiMaps();
    for (auto& itr : _model->get_map_rois())
    {
        
        // pixel_list holds data indices, so the mask is sized in measurements, not in scene
        // pixels - the scene is both upscaled by the render scale and widened by the colorbar.
        int width = (int)_model->get_x_axis().cols();
        int height = (int)_model->get_y_axis().rows();
        // No axes on this dataset. Falling back keeps the mask from coming out 0x0, which would
        // silently drop every roi pixel.
        if (width < 1 || height < 1)
        {
            for (const auto& p_itr : itr.second.pixel_list)
            {
                width = std::max(width, p_itr.first + 1);
                height = std::max(height, p_itr.second + 1);
            }
        }
        if (width < 1 || height < 1)
        {
            QRectF scene_dims = m_imageViewWidget->getSceneRect();
            int scale = std::max(1, m_imageViewWidget->renderScaleAt(0));
            width = (int)scene_dims.width() / scale;
            height = (int)scene_dims.height() / scale;
        }
        logI<< "Loading roi: "<< itr.first<<"\n";
        gstar::RoiMaskGraphicsItem* roi = new gstar::RoiMaskGraphicsItem(QString(itr.first.c_str()), itr.second.color, itr.second.color_alpha, width, height, itr.second.pixel_list);
        roi->setRenderScale(m_imageViewWidget->renderScaleAt(0));
        insertAndSelectAnnotation(m_roiTreeModel.get(), m_roiTreeView, m_roiSelectionModel, roi);
        // plot roi int spec
        const std::string roi_dataset_name = _model->getDatasetName().toStdString();
        std::shared_ptr<ArrayDr> roi_spec = non_owning_roi_spectra(itr.second, roi_dataset_name);
        if (roi_spec != nullptr)
        {
            _spectra_widget->appendROISpectra(itr.first, roi_spec, non_owning_roi_raw_spectra(itr.second, roi_dataset_name), itr.second.color);
        }
    }

    QString analysis_text = _cb_analysis->currentText();
    if (analysis_text.length() > 0)
    {
        _co_loc_widget->onSetAnalysisType(analysis_text);
        _scatter_plot_widget->setAnalysisType(analysis_text);
    }

    _co_loc_widget->setModel(_model);
    _scatter_plot_widget->setModel(_model);
    _quant_widget->setModel(_model);

    _motor_trans.setMotors(_model->get_x_axis(), _model->get_y_axis());
    {
        // A dataset can carry axes that are empty, degenerate, or all zero. The transformer then
        // has nothing to look up and the readout can only print 0 for both motors, which on screen
        // is indistinguishable from a broken pixel-to-motor mapping. Say which one it is.
        const ArrayXXr<float>& xa = _model->get_x_axis();
        const ArrayXXr<float>& ya = _model->get_y_axis();
        if(xa.size() < 1 || ya.size() < 1)
        {
            logW << "Dataset " << _model->getDatasetName().toStdString()
                 << " has no x_axis/y_axis; mouse-over motor positions will read 0.\n";
        }
        else if(ya.rows() < 2)
        {
            logW << "Dataset " << _model->getDatasetName().toStdString() << " y_axis is "
                 << ya.rows() << "x" << ya.cols()
                 << "; mouse-over motor Y is looked up by row and cannot vary.\n";
        }
    }

    annoTabChanged(m_tabWidget->currentIndex());

    redrawCounts();
    connect(_cb_normalize, &QComboBox::currentTextChanged, this, &MapsElementsWidget::onSelectNormalizer);
    connect(_cb_analysis, &QComboBox::currentTextChanged, this, &MapsElementsWidget::onAnalysisSelect);
}

//---------------------------------------------------------------------------

void MapsElementsWidget::singleRedrawCounts(int idx)
{
    std::string analysis_text = _cb_analysis->currentText().toStdString();
    int view_cnt = m_imageViewWidget->getViewCount();
    
    if ( idx > -1 && idx < view_cnt)
    {
        QString element = m_imageViewWidget->getLabelAt(idx);
        displayCounts(analysis_text, element.toStdString(), _chk_log_color->isChecked(), idx);
    }
}

//---------------------------------------------------------------------------

void MapsElementsWidget::redrawCounts()
{
    int view_cnt = m_imageViewWidget->getViewCount();
    std::string analysis_text = _cb_analysis->currentText().toStdString();

    // Has to come from the widget we actually built, not from the preference. The preference can
    // be toggled while this window is open, the type of m_imageViewWidget cannot.
    if(isCompactView())
    {
        for (int vidx = 0; vidx < view_cnt; vidx++)
        {
            QString element = m_imageViewWidget->getLabelAt(vidx);
            m_imageViewWidget->setSubScenePixmap(vidx, generate_pixmap(analysis_text, element.toStdString(), _chk_log_color->isChecked(), vidx));
        }
    }
    else
    {
        if (view_cnt == 1)
        {
            for (int vidx = 0; vidx < view_cnt; vidx++)
            {
                QString element = m_imageViewWidget->getLabelAt(vidx);
                displayCounts(analysis_text, element.toStdString(), _chk_log_color->isChecked(), vidx);
            }
        }
        else
        {
            std::map<int, std::future<ImageJobResult> > job_queue;

            for (int vidx = 0; vidx < view_cnt; vidx++)
            {
                QString element = m_imageViewWidget->getLabelAt(vidx);
                if (_model == nullptr)
                {
                    continue;
                }
                if (_model->regionLinks().count(element) > 0)
                {
                    // Not produced by gen_image, so it never got the render upscale.
                    m_imageViewWidget->setRenderScaleAt(vidx, 1);
                    m_imageViewWidget->setSubScenePixmap(vidx, QPixmap::fromImage((_model->regionLinks().at(element))));
                }
                else
                {
                    // Read the widgets here, on the gui thread, and hand the worker nothing but
                    // plain data. QPixmap and the scene are touched below, also on the gui thread.
                    GenerateImageProp props = generate_image_props(analysis_text, element.toStdString(), _chk_log_color->isChecked(), vidx);
                    std::shared_ptr<MapsH5Model> model = _model;
                    job_queue[vidx] = Global_Thread_Pool::inst()->enqueue([model, props]
                        {
                            ImageJobResult job;
                            job.image = model->gen_image(props, job.normalized);
                            job.render_scale = map_render_scale(props, (int)job.normalized.rows());
                            return job;
                        });
                }
            }

            for (auto& itr : job_queue)
            {
                ImageJobResult job;
                try
                {
                    job = itr.second.get();
                }
                catch (const std::exception& error)
                {
                    logE << "Could not render image " << itr.first << ": " << error.what() << "\n";
                    continue;
                }
                catch (...)
                {
                    logE << "Could not render image " << itr.first << ": unknown error\n";
                    continue;
                }
                if (job.normalized.rows() > 0 && job.normalized.cols() > 0)
                {
                    m_imageViewWidget->setCountsTrasnformAt(itr.first, job.normalized);
                }
                m_imageViewWidget->setRenderScaleAt(itr.first, job.render_scale);
                m_imageViewWidget->setSubScenePixmap(itr.first, QPixmap::fromImage(job.image));
            }
        }
    }
    if (m_imageHeightDim != nullptr && m_imageWidthDim != nullptr)
    {
        //m_imageViewWidget->getMapDims();
        //m_imageHeightDim->setText(QString::number(normalized.rows()));
        //m_imageWidthDim->setText(QString::number(normalized.cols()));
    }
     m_imageViewWidget->resetCoordsToZero();

    // redraw annotations
    m_selectionModel->clear();
    m_imageViewWidget->setSceneModelAndSelection(m_treeModel.get(), m_selectionModel);

    annoTabChanged(m_tabWidget->currentIndex());
}

//---------------------------------------------------------------------------
/*
void MapsElementsWidget::_get_min_max_vals(float &min_val, float &max_val, const Eigen::Array<double, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>& element_counts)
{
    
    gstar::RoiMaskGraphicsItem item(0,0);

    QList<gstar::AbstractGraphicsItem*>  Rois;
    if(m_treeModel != nullptr)
    {
        Rois = m_treeModel->get_all_of_type( item.classId() );
    }
    
    QImage *sum_of_masks = nullptr;
    if(Rois.size() > 0)
    {
        foreach(gstar::AbstractGraphicsItem* item , Rois)
        {
            gstar::RoiMaskGraphicsItem* mask = dynamic_cast<gstar::RoiMaskGraphicsItem*>(item);
            if(mask->isEnabled())
            {
                if(sum_of_masks == nullptr)
                {
                    sum_of_masks = mask->image_mask();
                }
                else
                {
                    QImage * tmpImg = mask->image_mask();
                    for(int row = 0; row < sum_of_masks->height(); row++)
                    {
                        for(int col = 0; col < sum_of_masks->width(); col++)
                        {
                            QColor color = tmpImg->pixelColor(col, row);
                            if(color.green() > 0)
                            {
                                sum_of_masks->setPixelColor(col, row, color);
                            }
                        }
                    }
                }
            }
        }
    }
    
    if(sum_of_masks != nullptr)
    {
        max_val = std::numeric_limits<float>::min();
        min_val = std::numeric_limits<float>::max();
        int height = static_cast<int>(element_counts.rows());
        int width = static_cast<int>(element_counts.cols());

        for(int row = 0; row < height; row++)
        {
            for(int col = 0; col < width; col++)
            {
                QColor color = sum_of_masks->pixelColor(col, row);
                //green is what we set the mask to so if it isn't green we use this for min max
                if(color.green() == 0)
                {
                    float val = element_counts(row, col);
                    min_val = std::min(min_val, val);
                    max_val = std::max(max_val, val);
                }
            }
        }
        if(max_val < min_val)
        {
            max_val = min_val;
        }
    }
    else
    {
        max_val = element_counts.maxCoeff();
        min_val = element_counts.minCoeff();
    }
    
}
*/
//---------------------------------------------------------------------------

GenerateImageProp MapsElementsWidget::generate_image_props(const std::string analysis_type, const std::string element, bool log_color, int grid_idx)
{
    GenerateImageProp props;
    props.analysis_type = analysis_type;
    props.element = element;
    props.log_color = log_color;
    props.selected_colormap = _selected_colormap;
    props.normalizer = _normalizer;
    props.calib_curve = _calib_curve;
    props.contrast_limits = _contrast_widget->get_contrast_limits();
    props.show_legend = _chk_disp_color_legend->isChecked();
    props.invert_y = _chk_invert_y->isChecked();
    props.global_contrast = _contrast_widget->is_global_contrast_checked();
    if (props.global_contrast)
    {
        props.contrast_max = _contrast_widget->max_contrast_perc();
        props.contrast_min =  _contrast_widget->min_contrast_perc();
    }
    else
    {
        if(!m_imageViewWidget->getUpdatedMinMaxAt(grid_idx, props.contrast_min, props.contrast_max))
        {
            props.contrast_max = _contrast_widget->max_contrast_perc();
            props.contrast_min = _contrast_widget->min_contrast_perc();
            props.global_contrast = true;
        }
    }
    return props;
}

//---------------------------------------------------------------------------

void MapsElementsWidget::displayCounts(const std::string analysis_type, const std::string element, bool log_color, int grid_idx)
{    
	if (_model != nullptr)
	{
        
        ArrayXXr<float> normalized;
        GenerateImageProp props = generate_image_props(analysis_type, element, log_color, grid_idx);
        
        QPixmap p = _model->gen_pixmap(props, normalized);
        m_imageViewWidget->setRenderScaleAt(grid_idx, map_render_scale(props, (int)normalized.rows()));
        m_imageViewWidget->setSubScenePixmap(grid_idx, p);
        if(normalized.rows() > 0 && normalized.cols() > 0)
        {
            if(grid_idx == 0)
            {
                if (m_imageHeightDim != nullptr && m_imageWidthDim != nullptr)
                {
                    m_imageHeightDim->setText(QString::number(normalized.rows()));
                    m_imageWidthDim->setText(QString::number(normalized.cols()));
                }
                m_imageViewWidget->resetCoordsToZero();
            }
            m_imageViewWidget->setCountsTrasnformAt(grid_idx, normalized);
        }
	}
    if (m_imageViewWidget != nullptr)
    {
        m_imageViewWidget->resetCoordsToZero();
    }
    
}

//---------------------------------------------------------------------------

QPixmap MapsElementsWidget::generate_pixmap(const std::string analysis_type, const std::string element, bool log_color, int grid_idx)
{

    if (_model != nullptr)
    {
        ArrayXXr<float> normalized;
        GenerateImageProp props = generate_image_props(analysis_type, element, log_color, grid_idx);
        QPixmap pm = _model->gen_pixmap(props, normalized);
        m_imageViewWidget->setRenderScaleAt(grid_idx, map_render_scale(props, (int)normalized.rows()));
        if(normalized.rows() > 0 && normalized.cols() > 0)
        {
            m_imageViewWidget->setCountsTrasnformAt(grid_idx, normalized);
        }
        return pm;
    }
        
    return QPixmap();
}

//---------------------------------------------------------------------------

void MapsElementsWidget::windowChanged(Qt::WindowStates oldState,
                                       Qt::WindowStates newState)
{
    Q_UNUSED(oldState);

    if(Qt::WindowMaximized == newState || Qt::WindowActive == newState)
    {
        m_imageViewWidget->resizeEvent(nullptr);
    }

}

//---------------------------------------------------------------------------

void MapsElementsWidget::on_add_new_ROIs(std::vector<gstar::RoiMaskGraphicsItem*> roi_list)
{
    // Each ROI below reads its integrated spectra under the HDF5 mutex. A per
    // pixel or batch fit owns that mutex for its whole run, so blocking here
    // freezes the GUI for minutes. Decline before clearing anything, so the
    // existing ROIs survive and the user can re-add once the fit is done.
    if (hdf5::busy_for_gui_thread())
    {
        logW << "HDF5 is busy with a running fit, can not add ROIs right now\n";
        return;
    }

    if (_model != nullptr)
    {

        _model->clearAllMapRois();
        m_roiTreeModel->clearAll();

        for (auto& itr : roi_list)
        {
            // The copy is drawn over this widget's maps, which are upscaled; the original came
            // from a view that is not. Only the painting changes - the mask stays one pixel per
            // measurement, so to_roi_vec below still yields data indices.
            gstar::AbstractGraphicsItem* copy = itr->duplicate();
            gstar::RoiMaskGraphicsItem* roi_copy = dynamic_cast<gstar::RoiMaskGraphicsItem*>(copy);
            if (roi_copy != nullptr)
            {
                roi_copy->setRenderScale(m_imageViewWidget->renderScaleAt(0));
            }
            insertAndSelectAnnotation(m_roiTreeModel.get(), m_roiTreeView, m_roiSelectionModel, copy);
            std::vector<std::pair<int, int>> pixel_list;
            itr->to_roi_vec(pixel_list);
            data_struct::Spectra<double> int_spectra;
            std::unordered_map<std::string, double> scaler_maps;
            hdf5::Lock hdf5_lock(hdf5::mutex());
            if (io::file::HDF5_IO::inst()->load_integrated_spectra_analyzed_h5_roi(_model->getFilePath().toStdString(), pixel_list, &int_spectra, scaler_maps))
            {
                std::string roi_f_name = _model->getDatasetName().toStdString();
                std::string roi_name = itr->getName().toStdString();
                struct Map_ROI roi(roi_name, itr->getColor(), itr->alphaValue(), pixel_list, roi_f_name, int_spectra, scaler_maps);

                // plot the elapsed live time normalized spectra off the copy the model now owns,
                // the local roi above goes out of scope at the end of this iteration
                const Map_ROI& model_roi = _model->appendMapRoi(roi_name, roi);
                std::shared_ptr<ArrayDr> roi_spec = non_owning_roi_spectra(model_roi, roi_f_name);
                if (roi_spec != nullptr)
                {
                    _spectra_widget->appendROISpectra(roi_name, roi_spec, non_owning_roi_raw_spectra(model_roi, roi_f_name), itr->getColor());
                }

                /*
                 // duplicate , need to normalize to a function
                // TODO: check preferences if we want to display this
                std::vector<std::string> fittings;
                
                if( Preferences::inst()->getValue(STR_PFR_SHOW_FIT_INT_MATRIX).toBool() )
                {
                    fittings.push_back(STR_FIT_GAUSS_MATRIX);
                }
                if( Preferences::inst()->getValue(STR_PFR_SHOW_FIT_INT_NNLS).toBool() )
                {
                    fittings.push_back(STR_FIT_NNLS);
                }
                for(auto f_itr : fittings)
                {
                    QColor color = Qt::darkBlue;
                    if(f_itr == STR_FIT_NNLS)
                    {
                        color = Qt::darkGreen;
                    }
                    // create per pixel fitted spec for this roi and add it to spec widget 
                    ArrayDr* roi_fitted_int_spec = new ArrayDr(int_spectra->size());
                    roi_fitted_int_spec->setZero();
                    _model_custom_spectra(f_itr, roi.pixel_list, roi_fitted_int_spec);
                    if(roi_fitted_int_spec->maxCoeff() > 0)
                    {
                        // need to load and do per pixel snip_background to have correct fit
                        
                        std::string fitted_name = roi.name+"_"+f_itr;
                        _spectra_widget->appendROISpectra(fitted_name, roi_fitted_int_spec, color);
                    }
                    else
                    {
                        logW<<"Failed to model per pixel spectra fitting for roi "<<roi.name<<" "<<f_itr<<"\n";
                    }
                }
                */
            }
        }
    
        _model->saveAllRoiMaps();
    
        //refresh roi's
        _scatter_plot_widget->setModel(_model);
        // update num rois in file widget
        emit new_rois(_model->getDatasetName(), roi_list.size());
    }
    _spectra_widget->replot_integrated_spectra(false);
    annoTabChanged(ROI_TAB);
    _img_seg_diag.clear_all_rois();
    _img_seg_diag.clear_image();
}

//---------------------------------------------------------------------------

void MapsElementsWidget::on_export_images()
{
    if (_model == nullptr)
    {
        return;
    }

    // The dialog is owned by the model and is what raised export_requested, so it exists by now.
    ExportMapsDialog* export_dialog = _model->get_export_dialog();
    if (export_dialog == nullptr)
    {
        return;
    }

    export_dialog->setRunEnabled(false);

    //get all maps
    int view_cnt = m_imageViewWidget->getViewCount();
    std::string analysis_text = _cb_analysis->currentText().toStdString();
    std::map<std::string, std::future<QImage> > job_queue;


    QDir export_model_dir = export_dialog->get_dir();
    int cur = 0;

    QDir png_dir = export_model_dir;
    QDir tif8_dir = export_model_dir;
    QDir tiff_dir = export_model_dir;
    QDir ascii_dir = export_model_dir;

    if (export_dialog->get_save_png())
    {
        png_dir.mkdir("PNG");
        png_dir.cd("PNG");
    }
    if (export_dialog->get_save_tiff())
    {
        tif8_dir.mkdir("TIF_8bit");
        tif8_dir.cd("TIF_8bit");
        tiff_dir.mkdir("TIF_32FP");
        tiff_dir.cd("TIF_32FP");
    }


    if (export_dialog->get_save_png() || export_dialog->get_save_tiff())
    {
        if (export_dialog->get_export_all())
        {
            std::vector<std::string> normalizers = { STR_DS_IC , STR_US_IC, STR_US_FM, STR_SR_CURRENT, "Counts" };

            std::vector<std::string> analysis_types = _model->getAnalyzedTypes();
            for (auto& a_itr : analysis_types)
            {
                data_struct::Fit_Count_Dict<float> element_counts;
                _model->getAnalyzedCounts(a_itr, element_counts);
             
                if (export_dialog->get_save_png())
                {
                    png_dir.mkdir(QString(a_itr.c_str()));
                    png_dir.cd(QString(a_itr.c_str()));
                }
                if (export_dialog->get_save_tiff())
                {
                    tif8_dir.mkdir(QString(a_itr.c_str()));
                    tif8_dir.cd(QString(a_itr.c_str()));
                    tiff_dir.mkdir(QString(a_itr.c_str()));
                    tiff_dir.cd(QString(a_itr.c_str()));
                }

                // Save 8 bit png and/or tiff
                for (auto& e_itr : element_counts)
                {
                    QPixmap pixmap = generate_pixmap(a_itr, e_itr.first, false, -1);
                    if (export_dialog->get_save_png())
                    {
                        std::string save_file_name = a_itr + "-" + e_itr.first + ".png";
                        if (false == pixmap.save(QDir::cleanPath(png_dir.absolutePath() + QDir::separator() + QString(save_file_name.c_str())), "PNG"))
                        {
                            logE << "Could not save PNG for " << QDir::cleanPath(png_dir.absolutePath() + QDir::separator() + QString(save_file_name.c_str())).toStdString() << "\n";
                        }
                    }
                    if (export_dialog->get_save_tiff())
                    {
                        std::string save_file_name = a_itr + "-" + e_itr.first + "_8bit.tif";
                        if (false == pixmap.save(QDir::cleanPath(tif8_dir.absolutePath() + QDir::separator() + QString(save_file_name.c_str())), "TIFF"))
                        {
                            logE << "Could not save 8 bit TIFF for " << QDir::cleanPath(tif8_dir.absolutePath() + QDir::separator() + QString(save_file_name.c_str())).toStdString() << "\n";
                        }
                    }
                }

                // save normalized 32 bit float tiff
                if (export_dialog->get_save_tiff())
                {
                    for (auto n_itr : normalizers)
                    {
                        tiff_dir.mkdir(QString(n_itr.c_str()));
                        tiff_dir.cd(QString(n_itr.c_str()));

                        // Has to be reset per scaler, otherwise a scaler that is missing from the
                        // dataset would be normalized by whichever one came before it.
                        const data_struct::ArrayXXr<float>* normalizer = nullptr;
                        const std::map<std::string, data_struct::ArrayXXr<float>>* scalers = _model->getScalers();
                        if (scalers != nullptr && scalers->count(n_itr) > 0)
                        {
                            normalizer = &(scalers->at(n_itr));
                        }
                        Calibration_curve<double>* calib_curve = _model->get_calibration_curve(a_itr, n_itr);

                        for (auto& e_itr : element_counts)
                        {
                            std::string save_file_name_fp = a_itr + "-" + e_itr.first + "-";
                            TIFF* tif = nullptr;

                            data_struct::ArrayXXr<float> counts = e_itr.second;

                            //out_stream << e_itr.first;
                            // Eigen does not check sizes in release, so a scaler saved at a
                            // different scan size than the counts would read off the end.
                            if (calib_curve != nullptr && normalizer != nullptr
                                && normalizer->rows() == counts.rows() && normalizer->cols() == counts.cols())
                            {
                                if (calib_curve->calib_curve.count(e_itr.first) > 0)
                                {
                                    save_file_name_fp += n_itr;

                                    float calib_val = static_cast<float>(calib_curve->calib_curve.at(e_itr.first));

                                    counts /= (*normalizer);
                                    counts /= calib_val;
                                }
                                else
                                {
                                    save_file_name_fp += "cts_s";
                                }
                            }
                            else
                            {
                                save_file_name_fp += "cts_s";
                            }

                            save_file_name_fp += ".tif";

                            QString save_path = QDir::cleanPath(tiff_dir.absolutePath() + QDir::separator() + QString(save_file_name_fp.c_str()));
                            if ((tif = TIFFOpen(save_path.toStdString().c_str(), "w")) == NULL)
                            {
                                logE << "Could not open " << save_path.toStdString() << " for writing\n";
                                continue;
                            }

                            TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, e_itr.second.cols());
                            TIFFSetField(tif, TIFFTAG_IMAGELENGTH, e_itr.second.rows());
                            TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 32);
                            TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1);
                            TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, e_itr.second.rows());
                            TIFFSetField(tif, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_IEEEFP);
                            //TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_DEFLATE);
                            TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
                            TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
                            //TIFFSetField(tif, TIFFTAG_FILLORDER, FILLORDER_MSB2LSB);

                            // Write the information to the file
                            // need to normaize the data by IC also 
                            TIFFWriteEncodedStrip(tif, 0, counts.data(), 4 * counts.cols() * counts.rows());
                            TIFFClose(tif);
                        }

                        tiff_dir.cdUp();
                    }
                }

                if (export_dialog->get_save_png())
                {
                    png_dir.cdUp();
                }
                if (export_dialog->get_save_tiff())
                {
                    tif8_dir.cdUp();
                    tiff_dir.cdUp();
                }
            }
        }
        else
        {
            export_dialog->status_callback(cur, view_cnt);
            for (int vidx = 0; vidx < view_cnt; vidx++)
            {
                QString element = m_imageViewWidget->getLabelAt(vidx);
                std::string el_str = element.toStdString();

                // Widgets are read here and the QPixmap is built when the job is drained, both on
                // the gui thread. The worker only sees plain data.
                GenerateImageProp props = generate_image_props(analysis_text, el_str, _chk_log_color->isChecked(), vidx);
                std::shared_ptr<MapsH5Model> model = _model;
                job_queue[el_str] = Global_Thread_Pool::inst()->enqueue([model, props]
                    {
                        ArrayXXr<float> normalized;
                        return model->gen_image(props, normalized);
                    });


                // save normalized 32 bit float tiff
                std::string save_file_name_fp = analysis_text + "-" + el_str + "-";
                Calibration_curve<double>* calib_curve = _model->get_calibration_curve(analysis_text, _cb_normalize->currentText().toStdString());
                TIFF* tif = nullptr;
                data_struct::ArrayXXr<float> counts;

                data_struct::Fit_Count_Dict<float> element_counts;
                _model->getAnalyzedCounts(analysis_text, element_counts);
                if (element_counts.count(el_str) > 0)
                {
                    counts = element_counts.at(el_str);

                    if (calib_curve != nullptr && _normalizer != nullptr
                        && _normalizer->rows() == counts.rows() && _normalizer->cols() == counts.cols())
                    {
                        if (calib_curve->calib_curve.count(el_str) > 0)
                        {
                            save_file_name_fp += _cb_normalize->currentText().toStdString();

                            float calib_val = static_cast<float>(calib_curve->calib_curve.at(el_str));

                            counts /= (*_normalizer);
                            counts /= calib_val;
                            // keep the exported tiff on the same scale as the displayed
                            // map: correct for the standard and this dataset having run
                            // at different amplifier sensitivities
                            counts *= static_cast<float>(_model->amp_norm_factor(calib_curve->scaler_name));
                        }
                    }
                }
                else
                {
                    const std::map<std::string, data_struct::ArrayXXr<float>>* scalers = _model->getScalers();
                    if (scalers != nullptr && scalers->count(el_str) > 0)
                    {
                        counts = scalers->at(el_str);
                    }
                }
                save_file_name_fp += ".tif";

                if (counts.rows() < 1 || counts.cols() < 1)
                {
                    logW << "No counts for " << el_str << ", skipping tiff\n";
                    continue;
                }

                QString save_path = QDir::cleanPath(tiff_dir.absolutePath() + QDir::separator() + QString(save_file_name_fp.c_str()));
                if ((tif = TIFFOpen(save_path.toStdString().c_str(), "w")) == NULL)
                {
                    logE << "Could not open " << save_path.toStdString() << " for writing\n";
                    continue;
                }

                TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, counts.cols());
                TIFFSetField(tif, TIFFTAG_IMAGELENGTH, counts.rows());
                TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 32);
                TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1);
                TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, counts.rows());
                TIFFSetField(tif, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_IEEEFP);
                //TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_DEFLATE);
                TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
                TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
                //TIFFSetField(tif, TIFFTAG_FILLORDER, FILLORDER_MSB2LSB);

                // Write the information to the file
                // need to normaize the data by IC also 
                TIFFWriteEncodedStrip(tif, 0, counts.data(), 4 * counts.cols() * counts.rows());
                TIFFClose(tif);

            }

            {
                for (auto& itr : job_queue)
                {
                    QImage image;
                    try
                    {
                        image = itr.second.get();
                    }
                    catch (const std::exception& error)
                    {
                        logE << "Could not export image " << itr.first << ": " << error.what() << "\n";
                        cur++;
                        export_dialog->status_callback(cur, view_cnt);
                        continue;
                    }
                    catch (...)
                    {
                        logE << "Could not export image " << itr.first << ": unknown error\n";
                        cur++;
                        export_dialog->status_callback(cur, view_cnt);
                        continue;
                    }
                    QPixmap pixmap = QPixmap::fromImage(image);

                    if (export_dialog->get_save_png())
                    {
                        if (false == pixmap.save(QDir::cleanPath(png_dir.absolutePath() + QDir::separator() + QString(itr.first.c_str()) + ".png"), "PNG"))
                        {
                            logE << "Could not save PNG for " << QDir::cleanPath(png_dir.absolutePath() + QDir::separator() + QString(itr.first.c_str()) + ".png").toStdString() << "\n";
                        }
                    }
                    if (export_dialog->get_save_tiff())
                    {
                        //save 8 bit tiff
                        if (false == pixmap.save(QDir::cleanPath(tif8_dir.absolutePath() + QDir::separator() + QString(itr.first.c_str()) + ".tif"), "TIFF"))
                        {
                            logE << "Could not save 8 bit TIFF for " << QDir::cleanPath(tif8_dir.absolutePath() + QDir::separator() + QString(itr.first.c_str()) + ".tif").toStdString() << "\n";
                        }
                    }
                    cur++;
                    export_dialog->status_callback(cur, view_cnt);
                }
                job_queue.clear();
            }
        }
    }
    if (export_dialog->get_save_ascii())
    {
        ascii_dir.mkdir("CSV");
        ascii_dir.cd("CSV");

        std::vector<std::string> normalizers = { STR_DS_IC , STR_US_IC, STR_US_FM, STR_SR_CURRENT, "Counts" };

        const data_struct::ArrayXXr<float> x_axis = _model->get_x_axis();
        const data_struct::ArrayXXr<float> y_axis = _model->get_y_axis();

        std::vector<std::string> analysis_types = _model->getAnalyzedTypes();

        size_t cur = 0;
        size_t total = analysis_types.size() * x_axis.cols() * y_axis.rows() * normalizers.size();
        export_dialog->status_callback(cur, total);


        for (auto& a_itr : analysis_types)
        {
            data_struct::Fit_Count_Dict<float> element_counts;
            _model->getAnalyzedCounts(a_itr, element_counts);

            ascii_dir.mkdir(QString(a_itr.c_str()));
            ascii_dir.cd(QString(a_itr.c_str()));

            for (auto n_itr : normalizers)
            {

                ascii_dir.mkdir(QString(n_itr.c_str()));
                ascii_dir.cd(QString(n_itr.c_str()));

                // Has to be reset per scaler, otherwise a scaler that is missing from the
                // dataset would be normalized by whichever one came before it.
                const data_struct::ArrayXXr<float>* normalizer = nullptr;
                const std::map<std::string, data_struct::ArrayXXr<float>>* scalers = _model->getScalers();
                if (scalers != nullptr && scalers->count(n_itr) > 0)
                {
                    normalizer = &(scalers->at(n_itr));
                }
                Calibration_curve<double>* calib_curve = _model->get_calibration_curve(a_itr, n_itr);

                std::string save_file_name = ascii_dir.absolutePath().toStdString() + QDir::separator().toLatin1() + _model->getDatasetName().toStdString();

                std::string sub_save_file = save_file_name + "-" + a_itr + "-" + n_itr + ".csv";
                std::ofstream out_stream(sub_save_file);

                logI << save_file_name << "\n";

                if (out_stream.is_open())
                {

                    out_stream << "ascii information for file: " << _model->getDatasetName().toStdString() << "\n";



                    if (a_itr == STR_FIT_ROI || n_itr == "Counts")
                    {
                        out_stream << "Analysis " << a_itr << " in cts/s \n";
                    }
                    else
                    {
                        out_stream << "Analysis " << a_itr << " Normalized by " << n_itr << " ug/cm2 \n";
                    }

                    out_stream << "Y Pixel, X Pixel, Y Position, X Position, ";
                    for (auto& e_itr : element_counts)
                    {
                        out_stream << e_itr.first;
                        if (calib_curve != nullptr && normalizer != nullptr)
                        {
                            if (calib_curve->calib_curve.count(e_itr.first) > 0)
                            {
                                out_stream << " (ug/cm2) ";
                            }
                            else
                            {
                                out_stream << " (cts/s) ";
                            }
                        }
                        else
                        {
                            out_stream << " (cts/s) ";
                        }
                        out_stream << " , ";
                    }
                    out_stream << "\n";

                    for (int yidx = 0; yidx < y_axis.rows(); yidx++)
                    {
                        for (int xidx = 0; xidx < x_axis.cols(); xidx++)
                        {

                            float y_pos = array_contains(y_axis, yidx, 0) ? y_axis(yidx, 0) : 0.0f;
                            float x_pos = array_contains(x_axis, 0, xidx) ? x_axis(0, xidx) : 0.0f;
                            out_stream << yidx << " , " << xidx << " , " << y_pos << " , " << x_pos << " , ";

                            for (auto& e_itr : element_counts)
                            {
                                // Counts arrays are not guaranteed to be the same size as the
                                // axis, so the index has to be checked before it is used.
                                if (false == array_contains(e_itr.second, yidx, xidx))
                                {
                                    out_stream << " , ";
                                    continue;
                                }
                                float calib_val = 1.0;
                                double val = 1.0;
                                float e_val = (e_itr.second)(yidx, xidx);
                                if (a_itr == STR_FIT_ROI || n_itr == "Counts")
                                {
                                    val = e_val;
                                }
                                else
                                {
                                    if (calib_curve != nullptr && normalizer != nullptr && array_contains(*normalizer, yidx, xidx))
                                    {
                                        if (calib_curve->calib_curve.count(e_itr.first) > 0)
                                        {
                                            calib_val = static_cast<float>(calib_curve->calib_curve.at(e_itr.first));
                                            float n_val = (*normalizer)(yidx, xidx);
                                            val = e_val / n_val / calib_val;
                                        }
                                        else
                                        {
                                            val = e_val;
                                        }
                                    }
                                    else
                                    {
                                        val = e_val;
                                    }
                                }
                                out_stream << val << " , ";
                            }
                            cur++;
                            export_dialog->status_callback(cur, total);
                            out_stream << "\n";
                        }
                        if (false == export_dialog->isActiveWindow())
                        {
                            out_stream.close();
                            export_dialog->setRunEnabled(true);
                            return;
                        }
                        out_stream << "\n";
                    }

                    out_stream << "\n";
                    // check if there are any ROI's and export them
                    const std::unordered_map<std::string, Map_ROI>& rois = _model->get_map_rois();
                    for (const auto& itr_roi : rois)
                    {
                        out_stream << "ROI: "<<itr_roi.first<<"\n";
                        for (auto& p_itr : itr_roi.second.pixel_list)
                        {
                            int yidx = p_itr.second;
                            int xidx = p_itr.first;
                            // Roi's can be drawn against a different dataset than the one being
                            // exported, so the pixels are not guaranteed to be on this map.
                            float y_pos = array_contains(y_axis, yidx, 0) ? y_axis(yidx, 0) : 0.0f;
                            float x_pos = array_contains(x_axis, 0, xidx) ? x_axis(0, xidx) : 0.0f;
                            out_stream << yidx << " , " << xidx << " , " << y_pos << " , " << x_pos << " , ";

                            for (auto& e_itr : element_counts)
                            {
                                if (false == array_contains(e_itr.second, yidx, xidx))
                                {
                                    out_stream << " , ";
                                    continue;
                                }
                                float calib_val = 1.0;
                                double val = 1.0;
                                float e_val = (e_itr.second)(yidx, xidx);
                                if (a_itr == STR_FIT_ROI || n_itr == "Counts")
                                {
                                    val = e_val;
                                }
                                else
                                {
                                    if (calib_curve != nullptr && normalizer != nullptr && array_contains(*normalizer, yidx, xidx))
                                    {
                                        if (calib_curve->calib_curve.count(e_itr.first) > 0)
                                        {
                                            calib_val = static_cast<float>(calib_curve->calib_curve.at(e_itr.first));
                                            float n_val = (*normalizer)(yidx, xidx);
                                            val = e_val / n_val / calib_val;
                                        }
                                        else
                                        {
                                            val = e_val;
                                        }
                                    }
                                    else
                                    {
                                        val = e_val;
                                    }
                                }
                                out_stream << val << " , ";
                            }
                            out_stream << "\n";
                        }    
                        out_stream << "\n";                
                    }
                    out_stream.close();
                }
                else
                {
                    logE << "Could not save file for " << save_file_name << "\n";
                }

                ascii_dir.cdUp();
            }
            ascii_dir.cdUp();
        }
    }
    if (export_dialog->get_save_screen())
    {

        QPixmap pixmap(_counts_window->rect().size());
        _counts_window->render(&pixmap, QPoint(), QRegion(_counts_window->rect()));

        QDateTime date = QDateTime::currentDateTime();
        QString formattedTime = date.toString("yyyy_MM_dd_hh_mm_ss");
        QByteArray formattedTimeMsg = formattedTime.toLocal8Bit();

        qDebug() << "Date:" + formattedTime;
        if (false == pixmap.save(QDir::cleanPath(export_model_dir.absolutePath() + QDir::separator() + QString("screenshot_"+formattedTime+".png")), "PNG"))
        {
            logE << "Could not save PNG for " << QDir::cleanPath(export_model_dir.absolutePath() + QDir::separator() + QString("screenshot_" + formattedTime + ".png")).toStdString() << "\n";
        }
    }

    export_dialog->setRunEnabled(true);
    export_dialog->on_open();
    export_dialog->close();
}

//---------------------------------------------------------------------------

void MapsElementsWidget::on_delete_all_annotations(QString classid)
{
    QImage i;
    QColor c;
    gstar::RoiMaskGraphicsItem item(i,c,0);

    if (classid == item.classId())
    {
        _spectra_widget->deleteAllROISpectra();
    }
}

//---------------------------------------------------------------------------

void MapsElementsWidget::on_delete_annotation(QString classid, QString name)
{
    QImage i;
    QColor c;
    gstar::RoiMaskGraphicsItem item(i, c, 0);

    if (classid == item.classId())
    {
        _spectra_widget->deleteROISpectra(name.toStdString());
    }
}

//---------------------------------------------------------------------------
//---------------------------------------------------------------------------
