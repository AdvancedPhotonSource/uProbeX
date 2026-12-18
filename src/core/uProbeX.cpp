/*-----------------------------------------------------------------------------
 * Copyright (c) 2014, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#include <QAction>
#include <QActionGroup>
#include <QDateTime>
#include <QDockWidget>
#include <QFormLayout>
#include <QLabel>
#include <QMenuBar>
#include <QToolBar>
#include <QVBoxLayout>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QFileInfo>
#include <QTimer>

#include <core/uProbeX.h>
#include <mvc/AbstractWindowController.h>
#include <core/SubWindow.h>
#include <core/ColorMap.h>
#include <core/Hdf5Mutex.h>
#include <mvc/SWSModel.h>
#include <mvc/VLM_Widget.h>
#include <preferences/PreferencesDialog.h>
#include <preferences/PreferencesFitting.h>
#include <QFileDialog>
#include <mvc/MapsElementsWidget.h>
#include <mvc/MapsWorkspaceModel.h>
#include <mvc/FitSpectraWidget.h>
#include <mvc/MDA_Widget.h>
#include <gstar/Splash.h>

#include <stdio.h>

static const QString PREFERENCES_XML_SECTION_NAME = "preferences";

QTextEdit * uProbeX::log_textedit = 0;

//---------------------------------------------------------------------------

uProbeX::uProbeX(QWidget* parent, Qt::WindowFlags flags) : QMainWindow(parent, flags)
{
	check_and_set_default_pref();

	log_textedit = new QTextEdit();
    //m_autosaveTimer = nullptr;
    _liveMapsViewer = nullptr;

    initialize();

	_log_dock = new QDockWidget("Log", this);
	_log_dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    _log_dock->setFeatures(QDockWidget::DockWidgetFloatable | QDockWidget::DockWidgetMovable);
	_log_dock->setWidget(log_textedit);
	this->addDockWidget(Qt::BottomDockWidgetArea, _log_dock);

    // Create menu
    createMenuBar();

    int w = Preferences::inst()->getValue(STR_PRF_MainWindowSavedWidth).toInt();
    int h = Preferences::inst()->getValue(STR_PRF_MainWindowSavedHeight).toInt();

    if(w > 0 && h > 0)
    {
        resize(w, h);
    }
    else
    {
        resize(sizeHint());
    }


    // Update preferences; also creates solver
    processPreferencesUpdate();

    // Creat MDI window
    m_mdiArea = new QMdiArea();

    m_mdiArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_mdiArea->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_mdiArea->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    setCentralWidget(m_mdiArea);

    ColorMap::inst()->reload_color_maps();

    restoreGeometry(Preferences::inst()->getValue(STR_GEOMETRY).toByteArray());
    restoreState(Preferences::inst()->getValue(STR_WINDOWSTATE).toByteArray());

    show();
}

//---------------------------------------------------------------------------

uProbeX::~uProbeX()
{
	log_textedit = nullptr;
    if(_liveMapsViewer != nullptr)
    {
        QString strIp = _liveMapsViewer->getIpAddress();
        QString strPort = _liveMapsViewer->getPort();
        Preferences::inst()->setValue(STR_PRF_LastIP, strIp);
        Preferences::inst()->setValue(STR_PRF_LastPort, strPort);
        _liveMapsViewer = nullptr;
    }

    Preferences::inst()->setValue(STR_PRF_MainWindowSavedWidth, width());
    Preferences::inst()->setValue(STR_PRF_MainWindowSavedHeight, height());

    // Close all open HDF5 files
    foreach(auto& i , m_subWindows.values())
    {
        if (i != nullptr)
        {
            delete i;
        }
    }
    m_subWindows.clear();
    exitApplication();
}

//---------------------------------------------------------------------------

void uProbeX::adjustDisplaySettings()
{

    // Adjust font size
    int fontSize = Preferences::inst()->getValue(STR_PRF_FontSize).toInt();
    //TODO Remove hard-coded values.
    if (fontSize > 6 && fontSize < 40)
    {
        QFont font("Sans", fontSize);
        QApplication::setFont(font);
    }

}

//---------------------------------------------------------------------------

void uProbeX::check_and_set_default_pref()
{

    Preferences::inst()->checkAndSet(STR_PREF_SPRECTRA_CONTROLS_HORIZONTAL_OPTION, QVariant(1));
    Preferences::inst()->checkAndSet(STR_PRF_FontSize, QVariant(14));
    Preferences::inst()->checkAndSet(STR_PRF_SHOW_DATASET_ON_FILE_SELECT, QVariant(true));
    Preferences::inst()->checkAndSet(STR_PRF_STRICT_REGEX, QVariant(true));
    Preferences::inst()->checkAndSet(STR_PRF_DecimalPrecision, QVariant(3));
    Preferences::inst()->checkAndSet(STR_PRF_FILE_SIZE, QVariant(2));
    Preferences::inst()->checkAndSet(STR_PRF_SHOW_DATASET_ON_LOAD, QVariant(true));
    Preferences::inst()->checkAndSet(STR_PREF_RADIO_LOAD_SELECTED_OPTION, QVariant(true));
    Preferences::inst()->checkAndSet(STR_PFR_SHOW_SCAN_QUEUE_HEADER, QVariant(true));
    Preferences::inst()->checkAndSet(STR_PFR_LOG_10, QVariant(true));
    Preferences::inst()->checkAndSet(STR_PFR_SHOW_SCAN_QUEUE_HEADER, QVariant(true));
    Preferences::inst()->checkAndSet(STR_PRF_ScaleBarVisible, QVariant(true));
    Preferences::inst()->checkAndSet(STR_PFR_SHOW_ELEMENT_RATIOS, QVariant(true));
    // Default to the historic reference tables so existing results are unchanged.
    Preferences::inst()->checkAndSet(STR_PRF_USE_XRAYLIB, QVariant(false));

    // The xraylib switch is deliberately NOT applied here: it decides how
    // Element_Info_Map is filled, which main() has already done by the time this
    // runs. Applying it now would leave absorption and branching ratios on xraylib
    // while the table still held csv values. main() calls
    // PreferencesFitting::apply_startup_preference() before the load instead.
}

//---------------------------------------------------------------------------

bool uProbeX::checkSameFileWindow(QString& filePath)
{

    for(SubWindow* con : m_subWindows.values())
    {
        // qobject_cast, not static_cast + typeid: con->widget() is not always an
        // AbstractImageWidget (an MDA_Widget is a plain QWidget), so the downcast was
        // UB and typeid read a vptr off a wrongly-typed object.
        VLM_Widget* widget = qobject_cast<VLM_Widget*>(con->widget());
        if(widget != nullptr)
        {
            if(widget->getModelFileName()  == filePath)
            {
                QMessageBox::critical(nullptr, "SWS Window",
                                      "You already have opened this image!!");
                return true;
            }
        }
    }

    return false;

}

//---------------------------------------------------------------------------

void uProbeX::closeEvent(QCloseEvent* event)
{

    Q_UNUSED(event);

    bool saveWithoutPrompt = Preferences::inst()->getValue(STR_PRF_AutoSaveOnExit).toBool();
    saveAllXML(!saveWithoutPrompt);

    //cleanUpAutoSafeData();
    Preferences::inst()->setValue(STR_GEOMETRY, saveGeometry());
    Preferences::inst()->setValue(STR_WINDOWSTATE, saveState());
    // Quit
    exitApplication();

}

//---------------------------------------------------------------------------

void uProbeX::createMenuBar()
{

    QAction * action;
    // Menu bar
    m_menu = new QMenuBar(this);
    setMenuBar(m_menu);

    // File menu
    _menu_file = new QMenu("File");
    action = _menu_file->addAction("Open Maps Workspace");
    connect(action, &QAction::triggered, this, &uProbeX::openMapsWorkspaceA);

    _menu_recent_workspace = _menu_file->addMenu("Open Recent Workspace");
    updateRecentMapsWorkspaces();

    _menu_file->addSeparator();
    action = _menu_file->addAction("Open VLM Workspace");
    connect(action, &QAction::triggered, this, &uProbeX::open_VLM_File);
    action = _menu_file->addAction("Open HDF5 Analyzed");
    connect(action, &QAction::triggered, this, &uProbeX::open_HDF_File);
    action = _menu_file->addAction("Open Raw Spectra");
    connect(action, &QAction::triggered, this, &uProbeX::open_spectra_file);
    action = _menu_file->addAction("Open Raw Spectra and Override");
    connect(action, &QAction::triggered, this, &uProbeX::open_spectra_and_override_file);
    _menu_file->addSeparator();
    action = _menu_file->addAction("Save Screen Shot");
    connect(action, &QAction::triggered, this, &uProbeX::saveScreenShot);
    _menu_file->addSeparator();
    action = _menu_file->addAction("Save Activated VLM DATA");
    connect(action, &QAction::triggered, this, &uProbeX::saveActivatedXML);
    action = _menu_file->addAction("Save All VLM DATA");
    connect(action, &QAction::triggered, this, &uProbeX::saveAllXMLA);
    _menu_file->addSeparator();
    action = _menu_file->addAction("Convert v9 ROI's to V10");
    connect(action, &QAction::triggered, this, &uProbeX::upgradeV9Rois);
    action = _menu_file->addAction("Convert v10 ROI's to mca");
    connect(action, &QAction::triggered, this, &uProbeX::convertRoisToMca);

    _menu_file->addSeparator();
    action = _menu_file->addAction("Preferences");
    connect(action, &QAction::triggered, this, &uProbeX::showPreferences);
    _menu_file->addSeparator();
    action = _menu_file->addAction("Exit");
    connect(action, &QAction::triggered, this, &uProbeX::exitApplication);
    m_menu->addMenu(_menu_file);

    connect(_menu_file, &QMenu::aboutToShow, this, &uProbeX::menuBarEnable);

    // View menu
    _menu_view = std::make_unique<QMenu>("View");
    _action_roi_dialog = _menu_view->addAction("ROI Dialog");
    connect(_action_roi_dialog, &QAction::triggered, this, &uProbeX::openRoiDialog);
    connect(_menu_view.get(), &QMenu::aboutToShow, this, &uProbeX::updateRoiDialogActionEnabled);
    m_menu->addMenu(_menu_view.get());
    updateRoiDialogActionEnabled();

    // Batch menu
    _menu_batch = new QMenu("Batch Processing");
    //_action_per_pixel = _menu_batch->addAction("Per Pixel Processing");
    //connect(_action_per_pixel, &QAction::triggered, this, &uProbeX::batchPerPixel);
    _action_export_images = _menu_batch->addAction("Export Images");
    connect(_action_export_images, &QAction::triggered, this, &uProbeX::BatchExportImages);
    _action_roi_stats = _menu_batch->addAction("Roi Stats");
    connect(_action_roi_stats, &QAction::triggered, this, &uProbeX::BatchRoiStats);
    _action_gen_scan_vlm = _menu_batch->addAction("Generate Scan VLM");
    connect(_action_gen_scan_vlm, &QAction::triggered, this, &uProbeX::BatcGenScanVlm);

    m_menu->addMenu(_menu_batch);

    setBatchActionsEnabled(false);

    // Stream menu
    _menu_stream = new QMenu(tr("Live Stream"));
    action = _menu_stream->addAction("Open Live Stream Viewer");
    connect(action, &QAction::triggered, this, &uProbeX::openLiveStreamViewer);
    m_menu->addMenu(_menu_stream);

    // Help menu
    _menu_help = new QMenu(tr("Help"));
    action = _menu_help->addAction("About");
    connect(action, &QAction::triggered, this, &uProbeX::showAbout);
	_menu_help->addAction(_log_dock->toggleViewAction());
    m_menu->addMenu(_menu_help);

}

//---------------------------------------------------------------------------

void uProbeX::setBatchActionsEnabled(bool val)
{
    /*
   _action_per_pixel->setEnabled(val);
   _action_export_images->setEnabled(val);
   _action_roi_stats->setEnabled(val);
   _action_gen_scan_vlm->setEnabled(val);
   */
  _menu_batch->setEnabled(val);
}

//---------------------------------------------------------------------------

void uProbeX::updateRoiDialogActionEnabled()
{
    if (_action_roi_dialog == nullptr)
    {
        return;
    }

    bool enabled = false == _mapsWorkspaceControllers.isEmpty();
    if (false == enabled)
    {
        for (SubWindow* window : m_subWindows)
        {
            if (window != nullptr && qobject_cast<MapsElementsWidget*>(window->widget()) != nullptr)
            {
                enabled = true;
                break;
            }
        }
    }

    _action_roi_dialog->setEnabled(enabled);
}

//---------------------------------------------------------------------------

void uProbeX::openRoiDialog()
{
    MapsWorkspaceController* controller = nullptr;
    if (_focused_workspace != nullptr && _mapsWorkspaceControllers.contains(_focused_workspace))
    {
        controller = _focused_workspace;
    }
    if (controller != nullptr)
    {
        if (controller->openRoiDialog())
        {
            return;
        }

        QMessageBox::information(this, "ROI Dialog",
            "Open or select an analyzed dataset in the workspace first.");
        return;
    }

    if (m_mdiArea != nullptr && m_mdiArea->activeSubWindow() != nullptr)
    {
        MapsElementsWidget* dataset = qobject_cast<MapsElementsWidget*>(m_mdiArea->activeSubWindow()->widget());
        if (dataset != nullptr && dataset->getModel() != nullptr)
        {
            dataset->openRoiDialog();
            return;
        }
    }

    if (_mapsWorkspaceControllers.size() == 1)
    {
        controller = _mapsWorkspaceControllers.first();
        if (controller != nullptr && controller->openRoiDialog())
        {
            return;
        }

        QMessageBox::information(this, "ROI Dialog",
            "Open or select an analyzed dataset in the workspace first.");
        return;
    }

    // If there is exactly one analyzed dataset window, use it even when another
    // MDI window is currently active. More than one would be ambiguous.
    MapsElementsWidget* only_dataset = nullptr;
    SubWindow* only_window = nullptr;
    for (SubWindow* window : m_subWindows)
    {
        MapsElementsWidget* dataset = window != nullptr
            ? qobject_cast<MapsElementsWidget*>(window->widget()) : nullptr;
        if (dataset == nullptr || dataset->getModel() == nullptr)
        {
            continue;
        }
        if (only_dataset != nullptr)
        {
            only_dataset = nullptr;
            only_window = nullptr;
            break;
        }
        only_dataset = dataset;
        only_window = window;
    }

    if (only_dataset != nullptr)
    {
        m_mdiArea->setActiveSubWindow(only_window);
        only_dataset->openRoiDialog();
        return;
    }

    QMessageBox::information(this, "ROI Dialog",
        "Activate an analyzed dataset, then try again.");
}

//---------------------------------------------------------------------------

void uProbeX::batchPerPixel()
{
    if(_mapsWorkspaceControllers.size() > 0)
    {
        MapsWorkspaceController *controller = _mapsWorkspaceControllers.first();
        if(controller != nullptr)
        {
            MapsWorkspaceModel* model =  controller->get_model();
            if(model != nullptr)
            {
                // Detach the display widgets before freeing the models they point at.
                controller->detach_all_models();
                model->unload_all_H5_Model();
                model->unload_all_RAW_Model();
                _per_pixel_fit_widget.setDir(model->get_directory_name().toStdString());
                _per_pixel_fit_widget.updateFileList(model->get_raw_names_as_qstringlist());
                _per_pixel_fit_widget.show();
            }
            else
            {
                logW<<"Model is nullptr\n";
            }
        }
        else
        {
            logW<<"Controller is nullptr\n";
        }
    }
}

//---------------------------------------------------------------------------

void uProbeX::BatchExportImages()
{
    MapsWorkspaceController* controller = focusedWorkspaceController();
    if (controller == nullptr)
    {
        QMessageBox::information(this, "Batch Export Images",
            "Click on the workspace window you want to export, then try again.");
        return;
    }

    MapsWorkspaceModel* model = controller->get_model();
    if (model == nullptr)
    {
        logW << "Model is nullptr\n";
        return;
    }

    if (model->get_hdf5_file_list().size() == 0)
    {
        QMessageBox::information(this, "Batch Export Images",
            "This workspace has no analyzed h5 datasets to export.");
        return;
    }

    // Each dataset is reloaded one at a time below, holding them all open would run us out of
    // memory on a large workspace.
    // Detach first: _raw_models holds unique_ptrs, so unload_all_RAW_Model() really frees them,
    // while the workspace window's MDA and VLM widgets keep raw pointers to the same objects.
    // The export dialog below is modeless, so that window stays clickable the whole time.
    controller->detach_all_models();
    model->unload_all_H5_Model();
    model->unload_all_RAW_Model();

    QDir export_dir = model->get_directory();
    export_dir.mkdir("export");
    export_dir.cd("export");

    if (_batch_export_dialog == nullptr)
    {
        _batch_export_dialog = std::make_unique<ExportMapsDialog>(export_dir);
        _batch_export_dialog->set_batch_mode(true);
        connect(_batch_export_dialog.get(), &ExportMapsDialog::export_released, this, &uProbeX::onBatchExportImages);
    }
    else
    {
        // The dialog outlives the workspace, so it has to be re pointed or the export lands in
        // the folder of whichever workspace was open first.
        _batch_export_dialog->set_dir(export_dir);
    }
    _batch_export_workspace = controller;
    _batch_export_dialog->setWindowTitle("Batch Export Images : " + model->get_directory_name());
    _batch_export_dialog->show();
}

//---------------------------------------------------------------------------

void uProbeX::onBatchExportImages()
{
    if (_batch_export_dialog == nullptr)
    {
        return;
    }

    // Deliberately not focusedWorkspaceController() here, the user may have clicked on a
    // different workspace while the dialog was up.
    MapsWorkspaceController* controller = _batch_export_workspace;
    if (controller == nullptr || false == _mapsWorkspaceControllers.contains(controller) || controller->get_model() == nullptr)
    {
        logW << "Workspace went away before the export started\n";
        _batch_export_dialog->close();
        return;
    }
    MapsWorkspaceModel* model = controller->get_model();

    QString str_colormap = Preferences::inst()->getValue(STR_COLORMAP).toString();
    if (str_colormap.length() == 0)
    {
        str_colormap = STR_COLORMAP_HEAT;
    }
    QVector<QRgb>* colormap = ColorMap::inst()->get_color_map(str_colormap);
    QString saved_contrast = Preferences::inst()->getValue(STR_PREF_SAVED_CONTRAST).toString();

    const std::map<QString, QFileInfo> h5_list = model->get_hdf5_file_list();
    QDir out_dir = _batch_export_dialog->get_dir();
    bool save_png = _batch_export_dialog->get_save_png();
    bool save_tiff = _batch_export_dialog->get_save_tiff();
    bool save_ascii = _batch_export_dialog->get_save_ascii();

    // MapsH5Model::load() declines while a per pixel or batch fit owns the HDF5
    // mutex, so starting now would "succeed" with every dataset skipped and write
    // an empty export. Refuse up front and say why instead.
    if (hdf5::busy_for_gui_thread())
    {
        logW << "HDF5 is busy with a running fit, not starting batch export\n";
        return;
    }

    _batch_export_dialog->setRunEnabled(false);

    size_t cur = 0;
    size_t total = h5_list.size();
    _batch_export_dialog->status_callback(cur, total);

    // This loop runs on the GUI thread and nothing pumps the event loop, so the
    // window does not repaint and there is no way to cancel until it finishes.
    // There used to be an isVisible() check here, with a comment claiming that
    // status_callback() pumped events. It does not - see
    // ExportMapsDialog::status_callback(), which only moves the progress bar - so
    // the close event could never arrive, isVisible() could never go false, and
    // the check was dead. Both are removed rather than left to mislead.
    //
    // Do NOT "fix" the missing cancel by calling processEvents() here. This loop
    // holds raw controller / model / h5_list / colormap pointers, and pumping
    // would let the user close the workspace and free them mid iteration - the
    // exact use after free commit 5703005 removed from the fit widgets. The real
    // fix is to move this onto a worker thread the way BatchRoiFitWidget does.
    for (const auto& itr : h5_list)
    {
        MapsH5Model h5model;
        if (h5model.load(itr.second.absoluteFilePath()))
        {
            h5model.export_images(save_png, save_tiff, save_ascii, saved_contrast, colormap, out_dir);
        }
        else
        {
            logE << "Could not load " << itr.second.absoluteFilePath().toStdString() << ", skipping\n";
        }

        cur++;
        _batch_export_dialog->status_callback(cur, total);
    }

    _batch_export_dialog->setRunEnabled(true);
    if (_batch_export_dialog->isVisible())
    {
        _batch_export_dialog->on_open();
        _batch_export_dialog->close();
    }
}

//---------------------------------------------------------------------------

void uProbeX::BatchRoiStats()
{

}

//---------------------------------------------------------------------------

void uProbeX::BatcGenScanVlm()
{
    if(_mapsWorkspaceControllers.size() > 0)
    {
        MapsWorkspaceController *controller = _mapsWorkspaceControllers.first();
        if(controller != nullptr)
        {
            MapsWorkspaceModel* model =  controller->get_model();
            if(model != nullptr)
            {
                _gen_scan_vlm_widget.setDir(model->get_directory_name());
                _gen_scan_vlm_widget.updateFileList(model->get_hdf5_file_list());
                _gen_scan_vlm_widget.show();
            }
            else
            {
                logW<<"Model is nullptr\n";
            }
        }
        else
        {
            logW<<"Controller is nullptr\n";
        }
    }

}

//---------------------------------------------------------------------------

void uProbeX::openLiveStreamViewer()
{
    if (_liveMapsViewer == nullptr)
    {
        _liveMapsViewer = std::make_unique<LiveMapsElementsWidget>();
    }
    _liveMapsViewer->show();
}

//---------------------------------------------------------------------------

void uProbeX::exitApplication()
{
    if(_liveMapsViewer != nullptr)
    {
        Preferences::inst()->setValue(STR_PRF_LastQServerIP, _liveMapsViewer->getQServerIpAddress());
        Preferences::inst()->setValue(STR_PRF_LastIP, _liveMapsViewer->getIpAddress());
        Preferences::inst()->setValue(STR_PRF_LastPort, _liveMapsViewer->getPort());
        _liveMapsViewer = nullptr;
    }
    // Quit
    qInstallMessageHandler(nullptr);
    QCoreApplication::quit();

}

//---------------------------------------------------------------------------

void uProbeX::initialize()
{

    m_mdiArea = nullptr;
    _focused_workspace = nullptr;
    _batch_export_workspace = nullptr;
    _action_roi_dialog = nullptr;

    // Each workspace is its own top level window, so this is the only way to know which one the
    // user means when they reach up to the main window's Batch menu.
    connect(qApp, &QApplication::focusChanged, this, &uProbeX::onFocusChanged);

}

//---------------------------------------------------------------------------

void uProbeX::onFocusChanged(QWidget* old, QWidget* now)
{
    if (now == nullptr)
    {
        return;
    }

    QWidget* win = now->window();
    for (MapsWorkspaceController* controller : _mapsWorkspaceControllers)
    {
        if (controller != nullptr && controller->get_widget() == win)
        {
            _focused_workspace = controller;
            return;
        }
    }

    // Clicking the main menu moves focus away from a workspace before its action
    // fires. Preserve that workspace for the menu click, but clear a stale workspace
    // once the user is actually working in a main-window dataset.
    QWidget* old_win = old != nullptr ? old->window() : nullptr;
    for (MapsWorkspaceController* controller : _mapsWorkspaceControllers)
    {
        if (controller != nullptr && controller->get_widget() == old_win && win == this)
        {
            _focused_workspace = controller;
            return;
        }
    }
    if (win == this)
    {
        _focused_workspace = nullptr;
    }
}

//---------------------------------------------------------------------------

MapsWorkspaceController* uProbeX::focusedWorkspaceController()
{
    if (_focused_workspace != nullptr && _mapsWorkspaceControllers.contains(_focused_workspace))
    {
        return _focused_workspace;
    }

    // Nothing focused yet, or the focused one was closed. With a single workspace open there is
    // no ambiguity, with several we cannot guess so the user has to click one first.
    if (_mapsWorkspaceControllers.size() == 1)
    {
        return _mapsWorkspaceControllers.first();
    }

    return nullptr;
}

//---------------------------------------------------------------------------
/*
void uProbeX::adjustAutoSaveSettings()
{
    if (Preferences::inst()->getValue(STR_PRF_AutoSaveRecoveryEnable).toBool())
    {
        if (m_autosaveTimer == nullptr) {
            m_autosaveTimer = new QTimer(this);

            connect(m_autosaveTimer,
                    &timeout,
                    this,
                    &performAutoSave);
        }

        int time = Preferences::inst()->getValue(STR_PRF_AutoSaveRecoveryEveryMiliseconds).toInt();

        // Enforce a minimum time of 1 second.
        if (time < 1000)
        {
            time = 1000;
            Preferences::inst()->setValue(STR_PRF_AutoSaveRecoveryEveryMiliseconds, time);
        }

        m_autosaveTimer->start(time);
    }
    else
    {
        //  autosafe functionality is disabled.
        if (m_autosaveTimer != nullptr)
        {
            disconnect(m_autosaveTimer,
                       &timeout,
                       this,
                       &performAutoSave);

            delete m_autosaveTimer;
            m_autosaveTimer = nullptr;
        }
    }
}
*/
//---------------------------------------------------------------------------

void uProbeX::make_VLM_Window(VLM_Model* model)
{
    VLM_Widget* widget = new VLM_Widget();
    widget->resize(1027, 768);
    widget->setModel(model);
  
    SubWindow* w = new SubWindow(m_mdiArea);
    connect(w, &SubWindow::windowClosing, this, &uProbeX::subWindowClosed);


    m_mdiArea->addSubWindow(w);
    w->setWidget(widget);
    w->resize(1024, 768);
    w->setWindowTitle(model->getFilePath());
    w->showMaximized();

    m_subWindows[w->getUuid()] = w;

    connect(w, &SubWindow::windowStateChanged, widget, &VLM_Widget::windowChanged);
}

//---------------------------------------------------------------------------

void uProbeX::make_VLM_Window(QString path, bool newWindow)
{

    if (newWindow == false) 
        return;

    // Owned here until the widget takes it. Nothing else ever owned this model:
    // VLM_Widget only borrows what setModel() is given, and the models it is
    // normally handed belong to a MapsWorkspaceModel. So the success path below
    // leaked one model per VLM file opened, and the catch freed the widget but
    // not the model.
    std::unique_ptr<VLM_Model> model;
    QFileInfo fileinfo(path);

    QString ext = fileinfo.suffix().toLower();
    if (ext == "tif" || ext == "tiff")
    {
        model = std::make_unique<TIFF_Model>();
    }
    else if (ext == "sws")
    {
        model = std::make_unique<SWSModel>();
    }

    if (model != nullptr)
    {
        // Create general window view widget and image model
        VLM_Widget* widget = new VLM_Widget();
        widget->resize(800, 600);

        try
        {
            //this->setCursor(Qt::WaitCursor);
            model->load(path);
            if (model->loaded())
            {
                widget->setOwnedModel(std::move(model));
            }
            else
            {
                delete widget;
                return;
            }
        }
        catch (std::string& s)
        {
            delete widget;
            //delete tiffController;

            // Restore cursor
            QApplication::restoreOverrideCursor();

            // Display error to user
            QMessageBox::critical(this, tr("uProbeX"),
                tr("Failed to open recorded VLM file.\n\n") + tr("Error:  ") +
                QString(s.c_str()));

            return;
        }

        SubWindow* w = nullptr;
        if (newWindow == true)
        {
            w = new SubWindow(m_mdiArea);
            connect(w, &SubWindow::windowClosing, this, &uProbeX::subWindowClosed);
        }

        m_mdiArea->addSubWindow(w);
        w->setWidget(widget);
        w->resize(1024, 768);
        w->setWindowTitle(path);
        w->showMaximized();

        m_subWindows[w->getUuid()] = w;

        connect(w, &SubWindow::windowStateChanged, widget, &VLM_Widget::windowChanged);
    }
    else
    {
        QMessageBox::warning(this, "Error opening file", "Error opening file" + path);
    }
}

//---------------------------------------------------------------------------

void uProbeX::open_spectra_file()
{

    QString fileName = QFileDialog::getOpenFileName(this,
        "Open Spectra", ".",
        "RAW Spectra (*.csv *.mda *.mca *.hdf5 *.emd);;All Files (*.*)", nullptr, FILE_DIALOG_OPTIONS);

    // Dialog returns a nullptr string if user press cancel.
    if (fileName.isNull() || fileName.isEmpty()) return;

    QString filePath = QFileInfo(fileName).canonicalFilePath();

    make_spectra_window(filePath, nullptr);
}

//---------------------------------------------------------------------------

void uProbeX::open_spectra_and_override_file()
{

    QString fileName = QFileDialog::getOpenFileName(this,
        "Open Spectra", ".",
        "RAW Spectra (*.csv *.mda *.mca *.hdf5 *.emd);;All Files (*.*)", nullptr, FILE_DIALOG_OPTIONS);

    // Dialog returns a nullptr string if user press cancel.
    if (fileName.isNull() || fileName.isEmpty()) return;

    QString filePath = QFileInfo(fileName).canonicalFilePath();

    QString po_fileName = QFileDialog::getOpenFileName(this,
        "Override Params", ".",
        "TXT (*.txt *.txt0 *.txt1 *.txt2 *.txt3)", nullptr, FILE_DIALOG_OPTIONS);

    std::shared_ptr<data_struct::Params_Override<double>> po;
    if (false == (fileName.isNull() || fileName.isEmpty()))
    {
        po = std::make_shared<data_struct::Params_Override<double>>();
        if (false == io::file::load_override_params(po_fileName.toStdString(), -1, *po, false))
        {
            po.reset();
        }
    }
    make_spectra_window(filePath, po);
}

//---------------------------------------------------------------------------

void uProbeX::make_spectra_window(QString path, std::shared_ptr<data_struct::Params_Override<double>> po)
{
    RAW_Model* model = new RAW_Model();
    if (model->load(path))
    {
        if (po)
        {
            model->setParamOverride(-1, po);
        }
        make_MDA_Window(model);
    }
    else
    {
        QMessageBox::warning(this, "Error opening", "Could not open " + path);
    }
}

//---------------------------------------------------------------------------

void uProbeX::onLoadMapsWorkspace(MapsWorkspaceController* controller, QString path)
{

    controller->setWorkingDir(path);

}

//---------------------------------------------------------------------------

void uProbeX::mapsControllerClosed(MapsWorkspaceController* controller)
{
    if (controller != nullptr)
    {
        if (_focused_workspace == controller)
        {
            _focused_workspace = nullptr;
        }
        if (_batch_export_workspace == controller)
        {
            _batch_export_workspace = nullptr;
        }
        int i = _mapsWorkspaceControllers.indexOf(controller);
        if (i >= 0)
        {
            _mapsWorkspaceControllers.removeAt(i);
        }
        delete controller;
    }
    if(_mapsWorkspaceControllers.size() == 0)
    {
        setBatchActionsEnabled(false);
    }
    updateRoiDialogActionEnabled();
}

//---------------------------------------------------------------------------

void uProbeX::make_HDF_Window(QString path)
{

    std::shared_ptr<MapsH5Model> model = std::make_shared<MapsH5Model>();
    try
    {
        model->load(path);
    }
    catch(std::string& s)
    {
        // Restore cursor
        //QApplication::restoreOverrideCursor();

        // Display error to user
        QMessageBox::critical(this, tr("uProbeX"),
                              tr("Failed to open recorded HDF5 file.\n\n") + tr("Error:  ") +
                              QString(s.c_str()));

        return;
    }
    make_HDF_Window(model);
}

//---------------------------------------------------------------------------

void uProbeX::make_HDF_Window(std::shared_ptr<MapsH5Model> model)
{
    MapsElementsWidget* widget = new MapsElementsWidget();
    widget->setModel(model);
    //widget->resize(800, 600);


    SubWindow* w = nullptr;
    w = new SubWindow(m_mdiArea);
    connect(w, &SubWindow::windowClosing, this, &uProbeX::subWindowClosed);


    m_mdiArea->addSubWindow(w);

    w->setWidget(widget);
    w->resize(1024, 768);
    w->setWindowTitle(model->getFilePath());
    w->showMaximized();

    m_subWindows[w->getUuid()] = w;

    connect(w, &SubWindow::windowStateChanged, widget, &MapsElementsWidget::windowChanged);

    updateRoiDialogActionEnabled();


}

//---------------------------------------------------------------------------

void uProbeX::make_MDA_Window(RAW_Model* model)
{
    MDA_Widget* widget = new MDA_Widget();
    widget->setModel(model);

    SubWindow* w = nullptr;
    w = new SubWindow(m_mdiArea);
    connect(w, &SubWindow::windowClosing, this, &uProbeX::subWindowClosed);


    m_mdiArea->addSubWindow(w);

    w->setWidget(widget);
    w->resize(1024, 768);
    w->setWindowTitle(model->getFilePath());
    w->show();

    m_subWindows[w->getUuid()] = w;

    //connect(w, &SubWindow::windowStateChanged, widget, &MDA_Widget::windowChanged);
}

//---------------------------------------------------------------------------

void uProbeX::menuBarEnable()
{

//    if(m_mdiArea->activeSubWindow() != 0)
//    {

//        m_saveActivatedXMLAction->setEnabled(saveActivatedXmlRequired());
//        m_saveAllXMLAction->setEnabled(saveAllXMLRequired());

//        m_saveScreenShotAction->setEnabled(true);
//    }
//    else
//    {
//        m_saveScreenShotAction->setEnabled(false);
//        m_saveActivatedXMLAction->setEnabled(false);
//        m_saveAllXMLAction->setEnabled(false);
//    }

}

//---------------------------------------------------------------------------

void uProbeX::open_VLM_File()
{

    QString fileName = QFileDialog::getOpenFileName(this,
                                                    "Open Visible Light Microscope Workspace", ".",
                                                    "VLM (*.tiff *.tif *.sws)", nullptr, FILE_DIALOG_OPTIONS);

    // Dialog returns a nullptr string if user press cancel.
    if (fileName.isNull() || fileName.isEmpty()) return;

    QString filePath = QFileInfo(fileName).canonicalFilePath();


    QString fileSuffix = QFileInfo(fileName).suffix();
    
    if(true == checkSameFileWindow(filePath))
        return;

    make_VLM_Window(filePath, true);

}

//---------------------------------------------------------------------------

void uProbeX::updateRecentMapsWorkspaces()
{
    _menu_recent_workspace->clear();

    QStringList recentPaths = Preferences::inst()->getValue(STR_RECENT_MAPS_WORKSPACES).toStringList();
    foreach(QString path, recentPaths)
    {
        QAction* action = _menu_recent_workspace->addAction(path);
        connect(action, &QAction::triggered, this, &uProbeX::openRecentMapsWorkspace);
    }
}

//---------------------------------------------------------------------------

void uProbeX::openMapsWorkspaceA()
{

    QString dirName = QFileDialog::getExistingDirectory(this, "Open Maps workspace", ".", FILE_DIALOG_OPTIONS | QFileDialog::ShowDirsOnly);

    openMapsWorkspace(dirName);

}

//---------------------------------------------------------------------------

void uProbeX::openRecentMapsWorkspace()
{
    QAction* act = qobject_cast<QAction*>(sender());
    if (act == nullptr)
    {
        return;
    }
    QVariant v = act->text();
    openMapsWorkspace(v.toString());
}

//---------------------------------------------------------------------------

void uProbeX::openMapsWorkspace(QString dirName)
{

    // Dialog returns a nullptr string if user press cancel.
    if (dirName.isNull() || dirName.isEmpty()) return;

    QDir dir(dirName);
    dir.mkdir("img.dat");
    dir.mkdir("output");
    QString ss1 = QString("output") + QDir::separator() + QString::fromStdString(STR_FIT_SPEC_DIR);
    dir.mkdir(ss1);
    ss1 = QString("output") + QDir::separator() + QString::fromStdString(STR_INT_SPEC_DIR);
    dir.mkdir(ss1);
    ss1 = QString("output") + QDir::separator() + QString::fromStdString(STR_FIT_PARAM_DIR);
    dir.mkdir(ss1);

    QStringList recentPaths = Preferences::inst()->getValue(STR_RECENT_MAPS_WORKSPACES).toStringList();
    recentPaths.removeAll(dirName);
    recentPaths.prepend(dirName);
    while (recentPaths.size() > 20)
    {
        recentPaths.removeLast();
    }
    
    Preferences::inst()->setValue(STR_RECENT_MAPS_WORKSPACES, recentPaths);
    Preferences::inst()->save();
    // Deferred: when we got here from openRecentMapsWorkspace(), the QAction
    // that emitted triggered() is owned by _menu_recent_workspace, and
    // updateRecentMapsWorkspaces() starts with clear(), which deletes it while
    // QMenu is still holding that pointer to finish the emission.
    QTimer::singleShot(0, this, &uProbeX::updateRecentMapsWorkspaces);

    MapsWorkspaceController* mapsWorkspaceController = new MapsWorkspaceController(this);
    connect(mapsWorkspaceController, &MapsWorkspaceController::controllerClosed, this, &uProbeX::mapsControllerClosed);
    _mapsWorkspaceControllers.append(mapsWorkspaceController);

    mapsWorkspaceController->setWorkingDir(dirName);
    setBatchActionsEnabled(true);
    updateRoiDialogActionEnabled();

}

//---------------------------------------------------------------------------

void uProbeX::open_HDF_File()
{

    QString fileName = QFileDialog::getOpenFileName(this,
                                                    "Open HDF5", ".",
                                                    "H5 (*.h5 *.h5*)", nullptr, FILE_DIALOG_OPTIONS);

    // Dialog returns a nullptr string if user press cancel.
    if (fileName.isNull() || fileName.isEmpty()) return;

    QString filePath = QFileInfo(fileName).canonicalFilePath();

    make_HDF_Window(filePath);

}

//---------------------------------------------------------------------------

void uProbeX::saveScreenShot()
{

    if(m_mdiArea->activeSubWindow() != nullptr)
    {
        SubWindow* w = dynamic_cast<SubWindow*>(m_mdiArea->activeSubWindow());
        if (w == nullptr) return;
        QUuid id = w->getUuid();

        if(m_subWindows.contains(id))
        {
            // The dynamic_cast returns null for a non-image subwindow (an MDA_Widget is
            // a plain QWidget), and typeid on a null pointer throws std::bad_typeid out
            // of this QAction slot -> std::terminate. Save Screen Shot is always enabled
            // (every setEnabled call for it is commented out), so an MDA window plus this
            // menu item killed the application.
            VLM_Widget* widget = qobject_cast<VLM_Widget*>(w->widget());

            if(widget != nullptr)
            {
                widget->saveScreenShot();
            }
            else
            {
                QMessageBox::critical(this, tr("Warning"),
                                      tr("Not VLM Window Activated\n\n"));
            }
        }
    }

}

//---------------------------------------------------------------------------

void uProbeX::saveActivatedXML()
{

    if(m_mdiArea->activeSubWindow() != nullptr)
    {
        SubWindow* w = dynamic_cast<SubWindow*>(m_mdiArea->activeSubWindow());
        if (w == nullptr) return;
        VLM_Widget* widget = qobject_cast<VLM_Widget*>(w->widget());
        if (widget == nullptr)
        {
            return;
        }
        if (saveActivatedXmlRequired())
        {
            QUuid id = w->getUuid();

            if (m_subWindows.contains(id))
            {
                QMessageBox msgBox;
                msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
                msgBox.setDefaultButton(QMessageBox::No);
                msgBox.setIcon(QMessageBox::Question);
                msgBox.setText("Do you want to save the activated VLM workspace?");
                int ret = msgBox.exec();

                if (ret == QMessageBox::Yes)
                {
                    widget->saveXMLCoordinateInfo();
                }
            }
        }
        widget->cleanUpTemoraryXMLFiles();
    }

}

//---------------------------------------------------------------------------

void uProbeX::saveAllXMLA()
{
    saveAllXML(true);
}

//---------------------------------------------------------------------------

void uProbeX::saveAllXML(bool verifyWithUser)
{
    return;
    int ret;

    if (saveAllXMLRequired() == false) {
        return;
    }

    if (verifyWithUser) {
        QMessageBox msgBox;
        msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
        msgBox.setDefaultButton(QMessageBox::No);
        msgBox.setIcon(QMessageBox::Question);
        msgBox.setText("Do you want to save all VLM workspace?");

        ret = msgBox.exec();
    } else {
        ret = QMessageBox::Yes;
    }

    if (ret == QMessageBox::Yes)
    {
        VLM_Widget* widget = nullptr;

        for(SubWindow* con : m_subWindows.values())
        {
            widget = qobject_cast<VLM_Widget*>(con->widget());
            if(widget != nullptr)
            {
                widget->saveXMLCoordinateInfo();
            }
        }
    }
}

//---------------------------------------------------------------------------

bool uProbeX::saveAllXMLRequired()
{
return false;
    VLM_Widget* widget = nullptr;

    for(SubWindow* con : m_subWindows.values())
    {
        widget = qobject_cast<VLM_Widget*>(con->widget());
        if(widget != nullptr)
        {
            bool saveRequired = widget->verifySaveIsRequired();
            if (saveRequired)
            {
                return true;
            }
        }
    }

    return false;
}

//---------------------------------------------------------------------------

bool uProbeX::saveActivatedXmlRequired()
{
    return false;
    SubWindow* w = dynamic_cast<SubWindow*>(m_mdiArea->activeSubWindow());
    if (w != nullptr) {
        VLM_Widget* widget = qobject_cast<VLM_Widget*>(w->widget());
        if(widget != nullptr)
        {
            return widget->verifySaveIsRequired();
        }
    }
    return false;
}

//---------------------------------------------------------------------------

void uProbeX::upgradeV9Rois()
{
    QString dirName = QFileDialog::getExistingDirectory(this, "Open Maps workspace", ".", FILE_DIALOG_OPTIONS | QFileDialog::ShowDirsOnly);
    // Cancelling returns an empty string, and QDir("") is the process working
    // directory - the dialog's Convert button would mkdir and rename in there.
    if (dirName.isEmpty())
    {
        return;
    }
    _upgradeRoiDialog.setConvertFunc(ConverFuncs::v9_V10);
    _upgradeRoiDialog.setDirectory(QDir(dirName));
    _upgradeRoiDialog.show();    
}

//---------------------------------------------------------------------------

void uProbeX::convertRoisToMca()
{
    QString dirName = QFileDialog::getExistingDirectory(this, "Open Maps workspace", ".", FILE_DIALOG_OPTIONS | QFileDialog::ShowDirsOnly);
    // Cancelling returns an empty string; QDir("") is the working directory.
    if (dirName.isEmpty())
    {
        return;
    }
    _upgradeRoiDialog.setConvertFunc(ConverFuncs::V10_MCA);
    _upgradeRoiDialog.setDirectory(QDir(dirName));
    _upgradeRoiDialog.show();    
}

//---------------------------------------------------------------------------
/*
void uProbeX::savePreferencesXMLData()
{
    QString fileName = QFileDialog::getSaveFileName(this,
                                                    "Save XML Preferences", ".",
                                                    tr("XML (*.xml *.XML)"), nullptr, FILE_DIALOG_OPTIONS);

    if (!fileName.endsWith(".xml") || fileName.endsWith(".XML")) {
        fileName += ".xml";
    }

    QFile file(fileName);

    if (!file.open(QIODevice::WriteOnly))
    {
        QMessageBox::warning(nullptr, "Read only", "The file is in read only mode");
    }

    QXmlStreamWriter xmlWriter(&file);
    xmlWriter.setAutoFormatting(true);
    xmlWriter.setAutoFormattingIndent(true);

    xmlWriter.writeStartDocument();

    m_preferences.getEnvironmentInfo(&xmlWriter, PREFERENCES_XML_SECTION_NAME);

    xmlWriter.writeEndDocument();
}

//---------------------------------------------------------------------------

void uProbeX::loadPreferencesXMLData()
{
    QString fileName = QFileDialog::getOpenFileName(this,
                                                    "Open XML Preferences", ".",
                                                    tr("XML (*.xml *.XML)"), nullptr, FILE_DIALOG_OPTIONS);

    // Dialog returns a nullptr string if user press cancel.
    if (fileName.isNull() || fileName.isEmpty()) return;

    QString filePath = QFileInfo(fileName).canonicalFilePath();

    // Verify preferences stored in dataset

    bool envDifferentInDataset = m_preferences.verifyIsPreferencesDifferentInXml(fileName, PREFERENCES_XML_SECTION_NAME);
    if (envDifferentInDataset)
    {
        QMessageBox msgBox;
        msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
        msgBox.setDefaultButton(QMessageBox::No);
        msgBox.setIcon(QMessageBox::Question);
        msgBox.setText("Would you like to load in the preferences from xml file?");

        int ret = msgBox.exec();

        if (ret == QMessageBox::Yes)
        {
            m_preferences.loadThePreferencesIntoEnvironmentXml(fileName, PREFERENCES_XML_SECTION_NAME);
        }
    }
    else
    {
        QMessageBox::information(nullptr, "Preferences Loaded", "Preferences loaded currently are the same as in preferences file.");
    }
}

//---------------------------------------------------------------------------

void uProbeX::performAutoSave()
{
    VLM_Widget* widget = nullptr;

    for(SubWindow* con : m_subWindows.values())
    {
        // This one was a live crash, not just UB: the dynamic_cast yields null for an
        // MDA_Widget subwindow and typeid(*w) then threw std::bad_typeid out of the
        // auto-save timer slot. Having an MDA window open with auto-save on was enough.
        widget = qobject_cast<VLM_Widget*>(con->widget());
        if(widget != nullptr)
        {
            widget->saveTemporaryXMLCoordinateInfo();
        }
    }
}

//---------------------------------------------------------------------------

void uProbeX::cleanUpAutoSafeData() {
    VLM_Widget* widget = nullptr;

    for(SubWindow* con : m_subWindows.values())
    {
        widget = qobject_cast<VLM_Widget*>(con->widget());
        if (widget != nullptr)
        {
            widget->cleanUpTemoraryXMLFiles();
        }
    }
}
*/
//---------------------------------------------------------------------------

void uProbeX::showAbout()
{
    gstar::Splash splashAbout(this, Qt::Popup, "uProbeX", true);
    // Show and add message
    splashAbout.setWindowModality(Qt::ApplicationModal);
    splashAbout.clear();
    splashAbout.appendMessage(tr("Created by"));
    splashAbout.appendMessage(tr("Software Services Group"));
    splashAbout.appendMessage(tr("Advanced Photon Source"));
    splashAbout.appendMessage(tr("Argonne National Laboratory"));
    splashAbout.appendMessage(tr(""));
    splashAbout.appendMessage(tr("Copyright (c) 2014"));
    splashAbout.appendMessage(tr("UChicago Argonne, LLC"));
    splashAbout.appendMessage(tr(""));
    splashAbout.appendMessage(tr("Credits"));
    splashAbout.appendMessage(tr("Arthur Glowacki"));
    splashAbout.appendMessage(tr("Dariusz Jarosz"));
    splashAbout.appendMessage(tr("Nicholas Schwarz"));
    splashAbout.appendMessage(tr("Ke Yue"));
    splashAbout.exec();
}

//---------------------------------------------------------------------------

void uProbeX::showPreferences()
{

    QList<gstar::AbstractImageWidget*> widgetList;
    for(SubWindow* con : m_subWindows.values())
    {
        VLM_Widget* widget = qobject_cast<VLM_Widget*>(con->widget());
        if(widget != nullptr)
        {
            widgetList.append(widget);
        }
    }

    // Show preferences dialog with current settings
    PreferencesDialog dialog(widgetList, this, Qt::Dialog);

    // Update with current settings
    if (dialog.exec() == QDialog::Accepted)
    {
        processPreferencesUpdate();
    }

}

//---------------------------------------------------------------------------

void uProbeX::processPreferencesUpdate()
{
    QString title = Preferences::inst()->getValue(STR_PRF_WindowTitle).toString();
    if(title.isEmpty())
        title = "uProbeX";
    setWindowTitle(title);

    adjustDisplaySettings();

    //adjustAutoSaveSettings();

    updateContextMenus();

    updatePreference();
}

//---------------------------------------------------------------------------

void uProbeX::subWindowClosed(SubWindow* subWindow)
{

    if (subWindow == nullptr) return;

    QUuid id = subWindow->getUuid();

    auto i = m_subWindows.find(id);
    if (i == m_subWindows.end())
        return;

    saveActivatedXML();

    // Found the controller to close.
    auto absWinCon = i.value();
    if (absWinCon == nullptr)
        return;

    m_subWindows.erase(i);
    updateRoiDialogActionEnabled();

    // deleteLater(), not delete. We are called from SubWindow::closeEvent() by way
    // of windowClosing(), so a plain delete here frees the window while its own
    // closeEvent() is still on the stack and Qt's close handling returns into it.
    // That is why the delete below it was commented out - but dropping it only
    // traded the crash for a leak. QMdiSubWindow is hidden rather than deleted when
    // closed (WA_DeleteOnClose is not set on these), so the window stayed alive as
    // a hidden child of m_mdiArea, now unreachable from m_subWindows and therefore
    // skipped by the delete loop in ~uProbeX. With it went its content widget and
    // whatever that holds, so an analyzed dataset kept its HDF5 file open for the
    // rest of the session even though ~uProbeX exists to close those.
    absWinCon->deleteLater();

}

//---------------------------------------------------------------------------

void uProbeX::updatePreference()
{

    VLM_Widget* widget = nullptr;

    for(SubWindow* con : m_subWindows.values())
    {
        widget = qobject_cast<VLM_Widget*>(con->widget());
        if(widget != nullptr)
        {
            widget->preferenceChanged();
        }
    }

}

//---------------------------------------------------------------------------

void uProbeX::updateContextMenus()
{

    VLM_Widget* widget = nullptr;

    for(SubWindow* con : m_subWindows.values())
    {
        widget = qobject_cast<VLM_Widget*>(con->widget());
        if(widget != nullptr)
        {
            widget->updateContextMenus();
        }
    }

}

//---------------------------------------------------------------------------
