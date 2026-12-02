/*-----------------------------------------------------------------------------
 * Copyright (c) 2026, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#include "mvc/ElementStatisticsWidget.h"
#include <core/element_statistics.h>
#include <core/Hdf5Mutex.h>
#include <core/defines.h>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMap>
#include <QMessageBox>
#include <QSet>
#include <QSplitter>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <limits>

//---------------------------------------------------------------------------

namespace
{
    const QString STR_UNITS_COUNTS = "counts/s";
    const QString STR_ROI_ALL = "ALL";
    const QString STR_ANY_DETECTOR = "All";

    // Reduces an analyzed filename as shown in the file tab to the dataset name
    // generate_element_statistics() expects. "scan_001.h50" and the averaged
    // "scan_001.h5" both reduce to "scan_001", which is also what the Datasets
    // list shows - one entry per dataset rather than one per detector file.
    // XRF-Maps normalized_dataset_name() strips both suffixes as well, so this
    // is about what the user sees, not about making the lookup work.
    QString datasetNameFor(const QString& file_name)
    {
        const int marker = file_name.lastIndexOf(".h5");
        if (marker < 0)
        {
            return file_name;
        }
        const QString suffix = file_name.mid(marker + 3);
        bool digits_only = true;
        for (const QChar& character : suffix)
        {
            if (false == character.isDigit())
            {
                digits_only = false;
                break;
            }
        }
        if (false == digits_only)
        {
            return file_name;
        }
        return file_name.left(marker);
    }

    QString withTrailingSeparator(QString directory)
    {
        if (false == directory.isEmpty() && directory.back() != QChar(DIR_END_CHAR))
        {
            directory += QChar(DIR_END_CHAR);
        }
        return directory;
    }
}

//---------------------------------------------------------------------------

ElementStatisticsWidget::ElementStatisticsWidget(QWidget* parent) : QWidget(parent)
{
    _updating_filters = false;
    _canceled = false;
    _generated_count = 0;
    _worker = nullptr;

    createLayout();

    // Auto connection: the worker emits this from the generation thread, so the
    // slot is delivered as a queued event and runs on the GUI thread.
    connect(this, &ElementStatisticsWidget::workspaceProgress,
            this, &ElementStatisticsWidget::onWorkspaceProgress);

    setWindowTitle("Element Statistics");
    resize(1100, 800);
}

//---------------------------------------------------------------------------

ElementStatisticsWidget::~ElementStatisticsWidget()
{
    stopProcessing();
    // Both axes stay added to _chart, which owns them, so there is nothing to
    // delete here.
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::createLayout()
{
    // ----- run controls -----

    _le_detectors = new QLineEdit("0,1,2,3,4,5,6");
    _le_detectors->setToolTip("Detectors to export, as a single number, a ',' separated list, or a "
                              "'low:high' range. Use -1 for the averaged file - the one saved "
                              "without a detector number - either on its own or in a list, as in "
                              "-1,0,1,2,3.");

    _workspace_list_model = std::make_unique<QStandardItemModel>();
    _workspace_list_view = new QListView();
    _workspace_list_view->setModel(_workspace_list_model.get());
    _workspace_list_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    _workspace_list_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    _workspace_list_view->setToolTip("Workspaces to export and compare. The same sample measured "
                                     "in several beamtimes can be plotted together.");

    _btn_add_workspace = new QPushButton("Add Workspace...");
    connect(_btn_add_workspace, &QPushButton::released, this, &ElementStatisticsWidget::onAddWorkspace);

    _btn_remove_workspace = new QPushButton("Remove Selected");
    connect(_btn_remove_workspace, &QPushButton::released, this, &ElementStatisticsWidget::onRemoveWorkspace);

    _file_list_model = std::make_unique<QStandardItemModel>();
    _file_list_view = new QListView();
    _file_list_view->setModel(_file_list_model.get());
    _file_list_view->setEditTriggers(QAbstractItemView::NoEditTriggers);

    _lbl_datasets = new QLabel("Datasets");

    _btn_run = new QPushButton("Generate Statistics");
    // Enabled by refreshWorkspaceList() once there is something to run over.
    _btn_run->setEnabled(false);
    connect(_btn_run, &QPushButton::released, this, &ElementStatisticsWidget::runProcessing);

    _btn_load = new QPushButton("Load Existing CSV");
    connect(_btn_load, &QPushButton::released, this, &ElementStatisticsWidget::loadExisting);

    _btn_cancel = new QPushButton("Cancel");
    _btn_cancel->setEnabled(false);
    _btn_cancel->setToolTip("Stop before the next workspace starts. The one being exported "
                            "cannot be interrupted part way.");
    connect(_btn_cancel, &QPushButton::released, this, &ElementStatisticsWidget::onCancel);

    _btn_close = new QPushButton("Close");
    connect(_btn_close, &QPushButton::released, this, &ElementStatisticsWidget::onClose);

    _progress = new QProgressBar();
    // Only up while a generation runs: an idle bar reading 0% looks like a
    // stalled job.
    _progress->setVisible(false);

    _lbl_status = new QLabel("Select datasets and press Generate Statistics.");
    // Wrapped rather than widening the window when the message is long.
    _lbl_status->setWordWrap(true);

    QHBoxLayout* detector_hbox = new QHBoxLayout();
    detector_hbox->addWidget(new QLabel("Detectors  "));
    detector_hbox->addWidget(_le_detectors);

    QHBoxLayout* workspace_btn_hbox = new QHBoxLayout();
    workspace_btn_hbox->addWidget(_btn_add_workspace);
    workspace_btn_hbox->addWidget(_btn_remove_workspace);
    workspace_btn_hbox->addStretch();

    QHBoxLayout* button_hbox = new QHBoxLayout();
    button_hbox->addWidget(_btn_run);
    button_hbox->addWidget(_btn_load);
    button_hbox->addWidget(_btn_cancel);
    button_hbox->addStretch();

    QVBoxLayout* run_layout = new QVBoxLayout();
    run_layout->addItem(detector_hbox);
    run_layout->addWidget(new QLabel("Workspaces"));
    run_layout->addWidget(_workspace_list_view, 2);
    run_layout->addItem(workspace_btn_hbox);
    run_layout->addWidget(_lbl_datasets);
    run_layout->addWidget(_file_list_view, 3);
    run_layout->addItem(button_hbox);

    QWidget* run_page = new QWidget();
    run_page->setLayout(run_layout);

    // ----- filters -----

    _cb_group_by = new QComboBox();
    _cb_group_by->addItem("Workspace", static_cast<int>(GROUP_WORKSPACE));
    _cb_group_by->addItem("Dataset", static_cast<int>(GROUP_DATASET));
    _cb_group_by->setToolTip("What one bar stands for. Grouping by workspace combines that "
                             "workspace's datasets into a single pixel weighted value.");

    _cb_units = new QComboBox();
    _cb_analysis = new QComboBox();
    _cb_roi = new QComboBox();
    _cb_normalizer = new QComboBox();
    _cb_detector = new QComboBox();

    _cb_statistic = new QComboBox();
    _cb_statistic->addItem("mean", static_cast<int>(ElementStatistic::Mean));
    _cb_statistic->addItem("sum", static_cast<int>(ElementStatistic::Sum));
    _cb_statistic->addItem("stddev", static_cast<int>(ElementStatistic::StdDev));
    _cb_statistic->addItem("min", static_cast<int>(ElementStatistic::Minimum));
    _cb_statistic->addItem("max", static_cast<int>(ElementStatistic::Maximum));
    _cb_statistic->addItem("valid pixels", static_cast<int>(ElementStatistic::ValidPixels));

    _ck_log10 = new QCheckBox("Log10 Y");

    QComboBox* const filter_boxes[] = { _cb_group_by, _cb_units, _cb_analysis, _cb_roi,
                                        _cb_normalizer, _cb_detector, _cb_statistic };
    for (QComboBox* box : filter_boxes)
    {
        connect(box, &QComboBox::currentIndexChanged, this, &ElementStatisticsWidget::onFilterChanged);
    }
    connect(_ck_log10, &QCheckBox::toggled, this, &ElementStatisticsWidget::onFilterChanged);

    QHBoxLayout* filter_hbox = new QHBoxLayout();
    filter_hbox->addWidget(new QLabel("Group by"));
    filter_hbox->addWidget(_cb_group_by);
    filter_hbox->addWidget(new QLabel("Units"));
    filter_hbox->addWidget(_cb_units);
    filter_hbox->addWidget(new QLabel("Analysis"));
    filter_hbox->addWidget(_cb_analysis);
    filter_hbox->addWidget(new QLabel("ROI"));
    filter_hbox->addWidget(_cb_roi);
    filter_hbox->addWidget(new QLabel("Normalizer"));
    filter_hbox->addWidget(_cb_normalizer);
    filter_hbox->addWidget(new QLabel("Detector"));
    filter_hbox->addWidget(_cb_detector);
    filter_hbox->addWidget(new QLabel("Statistic"));
    filter_hbox->addWidget(_cb_statistic);
    filter_hbox->addWidget(_ck_log10);
    filter_hbox->addStretch();

    // ----- element selection -----

    _element_list_model = std::make_unique<QStandardItemModel>();
    _element_list_view = new QListView();
    _element_list_view->setModel(_element_list_model.get());
    _element_list_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    _element_list_view->setToolTip("Elements to plot. Every element found in the loaded "
                                   "statistics starts checked; unchecking thins out a crowded "
                                   "x axis without regenerating anything.");
    // itemChanged rather than dataChanged: it carries the item, and it is what
    // a check state toggle on a QStandardItemModel emits.
    connect(_element_list_model.get(), &QStandardItemModel::itemChanged,
            this, &ElementStatisticsWidget::onElementCheckChanged);

    // Both enabled by refreshElementList() once there are elements to check.
    _btn_elements_all = new QPushButton("All");
    _btn_elements_all->setEnabled(false);
    connect(_btn_elements_all, &QPushButton::released, this, &ElementStatisticsWidget::onCheckAllElements);

    _btn_elements_none = new QPushButton("None");
    _btn_elements_none->setEnabled(false);
    connect(_btn_elements_none, &QPushButton::released, this, &ElementStatisticsWidget::onUncheckAllElements);

    QHBoxLayout* element_btn_hbox = new QHBoxLayout();
    element_btn_hbox->setContentsMargins(0, 0, 0, 0);
    element_btn_hbox->addWidget(_btn_elements_all);
    element_btn_hbox->addWidget(_btn_elements_none);

    QVBoxLayout* element_layout = new QVBoxLayout();
    element_layout->setContentsMargins(0, 0, 0, 0);
    element_layout->addWidget(new QLabel("Elements"));
    element_layout->addWidget(_element_list_view, 1);
    element_layout->addItem(element_btn_hbox);

    QWidget* element_panel = new QWidget();
    element_panel->setLayout(element_layout);
    // Element names are short; left free the panel takes width the chart needs.
    element_panel->setMaximumWidth(180);

    // ----- results -----

    _chart = new QChart();
    _chart->setTitle("Element Statistics");
    _chart->legend()->setVisible(true);
    _chart->legend()->setAlignment(Qt::AlignBottom);

    _chart_view = new QChartView(_chart);
    _chart_view->setRenderHint(QPainter::Antialiasing);
    _chart_view->setMinimumHeight(300);

    _axis_x = new QBarCategoryAxis();
    _chart->addAxis(_axis_x, Qt::AlignBottom);

    _axis_y = new QValueAxis();
    _axis_y->setLabelFormat("%.3g");
    _axis_y_log = new QLogValueAxis();
    _axis_y_log->setBase(10.0);
    _axis_y_log->setLabelFormat("%.3g");
    _axis_y_log->setRange(1.0, 10.0);

    // Both y axes are added once and stay added; the Log10 box only changes
    // which one is visible and attached to the series. Calling removeAxis()
    // and addAxis() to swap them instead makes QtCharts build a fresh set of
    // label items each time without discarding the old ones, and the leftovers
    // keep painting - the tick labels come out doubled and smeared after a few
    // toggles.
    _chart->addAxis(_axis_y, Qt::AlignLeft);
    _chart->addAxis(_axis_y_log, Qt::AlignLeft);
    _axis_y_log->setVisible(false);
    _log_axis_attached = false;

    _table = new QTableWidget();
    _table->setColumnCount(13);
    _table->setHorizontalHeaderLabels({ "Workspace", "Dataset", "Detector", "Analysis", "ROI",
                                        "Element", "Normalizer", "Valid Pixels",
                                        "Sum", "Mean", "StdDev", "Min", "Max" });
    _table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    _table->setSelectionBehavior(QAbstractItemView::SelectRows);
    _table->setSortingEnabled(true);
    _table->verticalHeader()->setVisible(false);
    // Left off: stretching Max to fill the width makes the numeric columns look
    // misaligned. resizeColumnsToContents() sizes them after every fill.
    _table->horizontalHeader()->setStretchLastSection(false);
    _table->setMinimumHeight(120);

    QSplitter* splitter = new QSplitter(Qt::Vertical);
    splitter->addWidget(_chart_view);
    splitter->addWidget(_table);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 2);
    // Stretch factors only govern how extra space is handed out on a resize;
    // the initial split comes from the size hints, and the table's is large
    // enough to squeeze the chart down to its minimum. Set it explicitly so the
    // plot gets the larger share from the start.
    splitter->setSizes({ 600, 340 });

    QHBoxLayout* plot_hbox = new QHBoxLayout();
    plot_hbox->addWidget(element_panel, 0);
    plot_hbox->addWidget(splitter, 1);

    QVBoxLayout* result_layout = new QVBoxLayout();
    result_layout->addItem(filter_hbox);
    result_layout->addItem(plot_hbox);

    QWidget* result_page = new QWidget();
    result_page->setLayout(result_layout);

    _tabs = new QTabWidget();
    _tabs->addTab(run_page, "Generate");
    _tabs->addTab(result_page, "Results");
    // Nothing to show until a csv is loaded; refreshView() turns it back on.
    _tabs->setTabEnabled(TAB_RESULTS, false);

    // Status and Close sit below the tabs so they stay reachable from either
    // page - in particular the "loaded N rows" message, which is written while
    // the view switches to the Results tab.
    QHBoxLayout* status_hbox = new QHBoxLayout();
    status_hbox->addWidget(_lbl_status, 1);
    status_hbox->addWidget(_btn_close, 0, Qt::AlignTop);

    QVBoxLayout* layout = new QVBoxLayout();
    layout->addWidget(_tabs, 1);
    layout->addWidget(_progress);
    layout->addItem(status_hbox);

    setLayout(layout);
}

//---------------------------------------------------------------------------

QString ElementStatisticsWidget::csvPathFor(const QString& workspace_dir)
{
    return withTrailingSeparator(workspace_dir) + "element_statistics.csv";
}

//---------------------------------------------------------------------------

QStringList ElementStatisticsWidget::workspaceLabels() const
{
    QStringList labels;
    labels.reserve(_workspaces.size());
    for (const QString& path : _workspaces)
    {
        const QString name = QDir(path).dirName();
        labels.push_back(name.isEmpty() ? path : name);
    }

    // Beamtime directories are routinely called the same thing under different
    // parents, and an ambiguous legend would make the whole comparison
    // useless - so prefix the parent when a name repeats.
    //
    // Duplicates are decided against a snapshot: rewriting labels[0] to
    // "p1/same" in place would stop labels[1] "same" from looking like a
    // duplicate of anything, leaving exactly one of the pair disambiguated.
    const QStringList original = labels;
    for (int i = 0; i < labels.size(); i++)
    {
        bool duplicated = false;
        for (int j = 0; j < original.size(); j++)
        {
            if (i != j && original.at(j) == original.at(i))
            {
                duplicated = true;
                break;
            }
        }
        if (false == duplicated)
        {
            continue;
        }

        QDir directory(_workspaces.at(i));
        const QString name = directory.dirName();
        if (directory.cdUp() && false == directory.dirName().isEmpty())
        {
            labels[i] = directory.dirName() + "/" + name;
        }
        else
        {
            labels[i] = _workspaces.at(i);
        }
    }

    return labels;
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::setDir(std::string directory)
{
    const QString normalized = withTrailingSeparator(QString::fromStdString(directory));

    // Re-pointing at the same workspace must not throw away what is on screen:
    // the owner calls this every time the window is raised.
    if (normalized.toStdString() == _directory)
    {
        return;
    }
    _directory = normalized.toStdString();

    // A different primary workspace means the loaded rows, and the list of
    // workspaces that produced them, no longer describe what is on screen.
    _workspaces.clear();
    if (false == normalized.isEmpty())
    {
        _workspaces.push_back(normalized);
    }

    _stats.clear();
    refreshWorkspaceList();
    refreshFilters();
    refreshView();
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::updateFileList(const QStringList& file_list)
{
    // Several detector files map to one dataset, so de-duplicate before the
    // dataset list goes to XRF-Maps or the user sees it.
    QStringList datasets;
    QSet<QString> seen;
    for (const QString& file_name : file_list)
    {
        const QString dataset = datasetNameFor(file_name);
        if (dataset.isEmpty() || seen.contains(dataset))
        {
            continue;
        }
        seen.insert(dataset);
        datasets.push_back(dataset);
    }
    datasets.sort();

    // The owner calls this every time the window is raised, so an unchanged
    // selection must leave the window exactly as the user left it - in
    // particular the plot they are still reading.
    if (datasets == _dataset_names)
    {
        return;
    }
    _dataset_names = datasets;

    _file_list_model->clear();
    for (const QString& dataset : _dataset_names)
    {
        _file_list_model->appendRow(new QStandardItem(dataset));
    }

    // Whatever is plotted came from the previous selection, so it no longer
    // describes what the window is now pointing at. Dropping it is what keeps
    // the Results tab, the element list and the table from showing the old
    // datasets until the next Generate finishes.
    _stats.clear();
    refreshFilters();
    refreshView();
    // refreshView() has just disabled the Results tab, which lands the user on
    // Generate anyway; say so rather than leaving the last run's message up.
    if (_worker == nullptr)
    {
        _lbl_status->setText("Select datasets and press Generate Statistics.");
    }

    refreshWorkspaceList();
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::refreshWorkspaceList()
{
    const QStringList labels = workspaceLabels();

    _workspace_list_model->clear();
    for (int i = 0; i < _workspaces.size(); i++)
    {
        QStandardItem* item = new QStandardItem(labels.value(i));
        // The label is only the directory name, so show the full path and
        // whether it has anything to export on hover.
        const QString path = _workspaces.at(i);
        QString tip = path;
        if (false == QFileInfo(path + "img.dat").isDir())
        {
            tip += "\n(no img.dat - nothing to generate from)";
        }
        if (QFileInfo(csvPathFor(path)).isFile())
        {
            tip += "\n(element_statistics.csv present)";
        }
        item->setToolTip(tip);
        _workspace_list_model->appendRow(item);
    }

    // Only the primary workspace has a dataset selection behind it; the rest
    // were added here and nothing said which of their datasets to use.
    if (_workspaces.size() > 1)
    {
        const int primary = _workspaces.indexOf(QString::fromStdString(_directory));
        const QString primary_label = primary >= 0 ? labels.value(primary) : QString("primary workspace");
        _lbl_datasets->setText(QString("Datasets (%1 only - other workspaces use all of theirs)")
                                   .arg(primary_label));
    }
    else
    {
        _lbl_datasets->setText("Datasets");
    }

    const bool idle = (_worker == nullptr);
    _btn_run->setEnabled(idle && false == _workspaces.isEmpty());
    _btn_load->setEnabled(idle && false == _workspaces.isEmpty());
    _btn_remove_workspace->setEnabled(idle && _workspaces.size() > 1);

    if (_workspaces.isEmpty())
    {
        _lbl_status->setText("No workspace selected.");
    }
    else if (_stats.isEmpty())
    {
        QString status = QString("%1 workspace(s), %2 dataset(s) selected. Press Generate Statistics.")
                             .arg(_workspaces.size())
                             .arg(_dataset_names.size());
        // Re-running the export can take a while, so say up front when there is
        // already a csv that could just be plotted.
        int existing = 0;
        for (const QString& path : _workspaces)
        {
            if (QFileInfo(csvPathFor(path)).isFile())
            {
                existing++;
            }
        }
        if (existing > 0)
        {
            status += QString("  %1 already has an element_statistics.csv - Load Existing CSV plots it directly.")
                          .arg(existing == _workspaces.size() ? "Each workspace"
                                                              : QString("%1 workspace(s)").arg(existing));
        }
        _lbl_status->setText(status);
    }
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::onAddWorkspace()
{
    const QString start = _workspaces.isEmpty() ? QString() : _workspaces.last();
    const QString chosen = QFileDialog::getExistingDirectory(
        this, "Select a MAPS workspace directory", start);
    if (chosen.isEmpty())
    {
        return;
    }

    const QString normalized = withTrailingSeparator(QDir(chosen).absolutePath());
    if (_workspaces.contains(normalized))
    {
        QMessageBox::information(this, "Already added",
                                 "That workspace is already in the list.");
        return;
    }

    // Nothing to export and nothing to plot: adding it could only produce a
    // confusing empty series later.
    if (false == QFileInfo(normalized + "img.dat").isDir() &&
        false == QFileInfo(csvPathFor(normalized)).isFile())
    {
        QMessageBox::warning(this, "Not a processed workspace",
                             QString("%1 has neither an img.dat folder nor an "
                                     "element_statistics.csv, so there are no analyzed "
                                     "element maps to take statistics from.")
                                 .arg(normalized));
        return;
    }

    _workspaces.push_back(normalized);
    refreshWorkspaceList();
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::onRemoveWorkspace()
{
    const QModelIndexList selected = _workspace_list_view->selectionModel()->selectedRows(0);
    if (selected.isEmpty())
    {
        return;
    }

    // Collect first, then erase from the back: removing by row while iterating
    // would shift the rows still to be removed.
    QList<int> rows;
    for (const QModelIndex& index : selected)
    {
        if (index.isValid())
        {
            rows.push_back(index.row());
        }
    }
    std::sort(rows.begin(), rows.end());
    for (int i = rows.size() - 1; i >= 0; i--)
    {
        const int row = rows.at(i);
        if (row >= 0 && row < _workspaces.size() && _workspaces.size() > 1)
        {
            _workspaces.removeAt(row);
        }
    }

    // The loaded rows still carry the removed workspace, so drop them rather
    // than leaving a series with no workspace behind it.
    _stats.clear();
    refreshWorkspaceList();
    refreshFilters();
    refreshView();
}

//---------------------------------------------------------------------------

ElementStatistic ElementStatisticsWidget::selectedStatistic() const
{
    const int index = _cb_statistic->currentIndex();
    if (index < 0)
    {
        return ElementStatistic::Mean;
    }
    return static_cast<ElementStatistic>(_cb_statistic->itemData(index).toInt());
}

//---------------------------------------------------------------------------

ElementStatisticsWidget::GroupBy ElementStatisticsWidget::selectedGroupBy() const
{
    const int index = _cb_group_by->currentIndex();
    if (index < 0)
    {
        return GROUP_WORKSPACE;
    }
    return static_cast<GroupBy>(_cb_group_by->itemData(index).toInt());
}

//---------------------------------------------------------------------------

bool ElementStatisticsWidget::buildAnalysisJobs()
{
    _analysis_jobs.clear();

    // Parse the detectors once; every workspace is exported with the same set.
    // size_t to match Analysis_Job::detector_num_arr; parsing stays signed so
    // -1 can be told apart from a real detector and anything below it rejected
    // rather than wrapping. -1 is the averaged file - all detectors combined,
    // written with no number appended - and converting it to size_t gives
    // (size_t)-1, which is the sentinel XRF-Maps itself uses for that file.
    std::vector<size_t> detectors;
    const QString dstring = _le_detectors->text().trimmed();
    if (dstring.isEmpty())
    {
        QMessageBox::warning(this, "No detectors listed", "Please enter detectors ',' separated");
        return false;
    }

    bool parsed_ok = true;
    if (dstring.count(",") > 0)
    {
        const QStringList dlist = dstring.split(",");
        for (const QString& str : dlist)
        {
            bool ok = false;
            const int detector = str.trimmed().toInt(&ok);
            if (false == ok || detector < -1)
            {
                parsed_ok = false;
                break;
            }
            detectors.push_back(static_cast<size_t>(detector));
        }
    }
    else if (dstring.count(":") > 0)
    {
        // Ranges stay non-negative: a range that starts at the averaged file
        // has no meaning. -1 is asked for by name, on its own or in a list.
        const QStringList dlist = dstring.split(":");
        bool low_ok = false;
        bool high_ok = false;
        const int low = dlist.size() == 2 ? dlist[0].trimmed().toInt(&low_ok) : 0;
        const int high = dlist.size() == 2 ? dlist[1].trimmed().toInt(&high_ok) : 0;
        if (false == low_ok || false == high_ok || low < 0 || high < low)
        {
            parsed_ok = false;
        }
        else
        {
            for (int i = low; i <= high; i++)
            {
                detectors.push_back(static_cast<size_t>(i));
            }
        }
    }
    else
    {
        bool ok = false;
        const int detector = dstring.toInt(&ok);
        if (false == ok || detector < -1)
        {
            parsed_ok = false;
        }
        else
        {
            detectors.push_back(static_cast<size_t>(detector));
        }
    }

    if (false == parsed_ok || detectors.empty())
    {
        QMessageBox::warning(this, "Bad detectors",
                             "Could not parse detectors. Use a single number, a ',' separated list, "
                             "or a 'low:high' range. -1 is the averaged file, the one saved without "
                             "a detector number, and can be given on its own or in a list.");
        return false;
    }

    for (const QString& workspace : _workspaces)
    {
        auto job = std::make_unique<data_struct::Analysis_Job<double>>();
        job->dataset_directory = workspace.toStdString();
        job->output_dir = workspace.toStdString();
        job->detector_num_arr = detectors;

        // Only the primary workspace has a selection behind it. Leaving
        // dataset_files empty makes generate_element_statistics() discover the
        // datasets from img.dat itself, which is what the added workspaces want
        // and also works where the raw files have been archived.
        job->dataset_files.clear();
        if (workspace.toStdString() == _directory)
        {
            for (const QString& dataset : _dataset_names)
            {
                job->dataset_files.push_back(dataset.toStdString());
            }
        }

        _analysis_jobs.push_back(std::move(job));
    }

    return false == _analysis_jobs.empty();
}

//---------------------------------------------------------------------------

// generate_element_statistics() reads every analyzed file through HDF5 and has
// no progress callback, so this follows the BatchRoiFitWidget pattern: all
// widget state is read first on the GUI thread, the calls run on a worker
// holding the HDF5 lock, and progress comes back as queued signals. Progress is
// per workspace, which is also the only granularity at which the run can be
// stopped.
void ElementStatisticsWidget::runProcessing()
{
    if (_workspaces.isEmpty())
    {
        QMessageBox::warning(this, "No workspace",
                             "Add at least one workspace before generating statistics.");
        return;
    }

    if (_worker != nullptr)
    {
        // Already running. The Run button is disabled while a generation is in
        // flight, but the signal can still arrive from elsewhere.
        return;
    }

    // Parse before disabling anything, so a bad detector string does not leave
    // the window dead.
    if (false == buildAnalysisJobs())
    {
        return;
    }

    _canceled = false;
    _generated_count = 0;
    setRunning(true);

    const int total = static_cast<int>(_analysis_jobs.size());
    _progress->setRange(0, total);
    _progress->setValue(0);
    _lbl_status->setText(QString("Reading analyzed files from %1 workspace(s)...").arg(total));

    // Raw pointers into _analysis_jobs, which outlives the worker: the
    // destructor waits for the thread before the vector is destroyed.
    std::vector<data_struct::Analysis_Job<double>*> jobs;
    jobs.reserve(_analysis_jobs.size());
    for (const auto& job : _analysis_jobs)
    {
        jobs.push_back(job.get());
    }

    ElementStatisticsWidget* self = this;
    _worker = QThread::create([self, jobs]()
    {
        int generated = 0;
        try
        {
            // Held for the whole export: generate_element_statistics() does its
            // own HDF5 IO and cannot take the lock itself. The guard makes GUI
            // thread entry points decline instead of freezing behind it.
            hdf5::Long_Job_Guard hdf5_long_job;
            hdf5::Lock hdf5_lock(hdf5::mutex());

            for (size_t i = 0; i < jobs.size(); i++)
            {
                // Checked between workspaces only. One workspace's export is
                // uninterruptible, so this is the finest cancellation the
                // XRF-Maps API allows.
                if (self->_canceled.load())
                {
                    break;
                }
                if (generate_element_statistics(*jobs.at(i)))
                {
                    generated++;
                }
                emit self->workspaceProgress(static_cast<qulonglong>(i + 1),
                                             static_cast<qulonglong>(jobs.size()));
            }
        }
        catch (...)
        {
            // Nothing may escape QThread::run().
        }
        // Not a signal: the widget is guaranteed alive because
        // ~ElementStatisticsWidget waits for this thread, and leaving the
        // handling on finished() keeps _worker non-null for exactly as long as
        // the thread runs.
        self->_generated_count.store(generated);
    });

    connect(_worker, &QThread::finished, this, &ElementStatisticsWidget::onProcessingFinished);
    _worker->start();
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::onWorkspaceProgress(qulonglong done, qulonglong total)
{
    if (_progress->maximum() != static_cast<int>(total))
    {
        _progress->setRange(0, static_cast<int>(total));
    }
    _progress->setValue(static_cast<int>(done));
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::onProcessingFinished()
{
    if (_worker != nullptr)
    {
        // deleteLater, not delete: this slot is reached from the thread object's
        // own finished() signal.
        _worker->deleteLater();
        _worker = nullptr;
    }

    const int generated = _generated_count.load();
    const int total = static_cast<int>(_analysis_jobs.size());
    _analysis_jobs.clear();
    setRunning(false);

    if (_canceled.load())
    {
        _lbl_status->setText(QString("Canceled after %1 of %2 workspace(s).").arg(generated).arg(total));
        return;
    }

    if (generated == 0)
    {
        _lbl_status->setText("Statistics generation failed.");
        QMessageBox::warning(this, "Statistics failed",
                             "No statistics could be generated for any workspace.\n\n"
                             "Check that each workspace has an img.dat folder holding analyzed "
                             "files for the detectors listed above.");
        return;
    }

    if (generated < total)
    {
        QMessageBox::warning(this, "Some workspaces produced nothing",
                             QString("%1 of %2 workspaces produced statistics. The rest had no "
                                     "analyzed files for the detectors listed above.")
                                 .arg(generated).arg(total));
    }

    loadStatistics();
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::loadExisting()
{
    if (_workspaces.isEmpty())
    {
        QMessageBox::warning(this, "No workspace",
                             "Add at least one workspace before loading statistics.");
        return;
    }

    loadStatistics();
}

//---------------------------------------------------------------------------

bool ElementStatisticsWidget::loadStatistics()
{
    _stats.clear();

    const QStringList labels = workspaceLabels();
    QStringList failures;
    int loaded = 0;

    for (int i = 0; i < _workspaces.size(); i++)
    {
        QString error;
        // Keeps going on a failure: one workspace without a csv should not stop
        // the others from being plotted.
        if (_stats.append(csvPathFor(_workspaces.at(i)), labels.value(i), error))
        {
            loaded++;
        }
        else
        {
            failures.push_back(labels.value(i));
        }
    }

    if (loaded == 0)
    {
        refreshFilters();
        refreshView();
        const QString message = QString("No statistics could be read. Checked %1 workspace(s) for "
                                        "element_statistics.csv.").arg(_workspaces.size());
        _lbl_status->setText(message);
        QMessageBox::warning(this, "Could not load statistics", message);
        return false;
    }

    refreshFilters();
    refreshView();
    // Jump straight to the plot: reaching this point is the whole point of
    // pressing either button.
    _tabs->setCurrentIndex(TAB_RESULTS);

    QString status = QString("Loaded %1 rows from %2 workspace(s).")
                         .arg(_stats.rows().size())
                         .arg(loaded);
    if (false == failures.isEmpty())
    {
        status += QString("  No csv for: %1").arg(failures.join(", "));
    }
    _lbl_status->setText(status);
    return true;
}

//---------------------------------------------------------------------------

namespace
{
    // Refills a combo box, keeping the previous selection when it is still
    // offered and otherwise falling back to `preferred` then to the first item.
    void repopulate(QComboBox* box, const QStringList& values, const QString& preferred)
    {
        const QString previous = box->currentText();
        box->clear();
        box->addItems(values);
        if (values.isEmpty())
        {
            return;
        }

        int index = box->findText(previous);
        if (index < 0 && false == preferred.isEmpty())
        {
            index = box->findText(preferred);
        }
        box->setCurrentIndex(index < 0 ? 0 : index);
    }
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::refreshFilters()
{
    // Guarded so the per-item currentIndexChanged storm below does not redraw
    // the chart once per combo box entry.
    _updating_filters = true;

    refreshElementList();

    repopulate(_cb_units, _stats.units(), STR_UNITS_COUNTS);
    repopulate(_cb_analysis, _stats.analyses(), QString());
    repopulate(_cb_roi, _stats.rois(), STR_ROI_ALL);

    const QString units = _cb_units->currentText();
    const QStringList normalizers = _stats.normalizers(units);
    repopulate(_cb_normalizer, normalizers, QString());
    // The counts/s rows carry no normalizer at all, so there is nothing to pick.
    _cb_normalizer->setEnabled(false == normalizers.isEmpty());

    const QString previous_detector = _cb_detector->currentText();
    _cb_detector->clear();
    _cb_detector->addItem(STR_ANY_DETECTOR, -1);
    for (int detector : _stats.detectors())
    {
        _cb_detector->addItem(QString::number(detector), detector);
    }
    const int detector_index = _cb_detector->findText(previous_detector);
    _cb_detector->setCurrentIndex(detector_index < 0 ? 0 : detector_index);

    // With one workspace there is nothing to group by but the dataset; with
    // several, comparing the workspaces is the reason the user added them.
    if (false == _stats.isEmpty())
    {
        _cb_group_by->setCurrentIndex(_stats.workspaces().size() > 1 ? GROUP_WORKSPACE : GROUP_DATASET);
    }

    _updating_filters = false;
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::refreshElementList()
{
    // Carried across the rebuild so a reload, or a workspace added to the plot,
    // does not quietly put back the elements the user took out.
    QSet<QString> unchecked;
    for (int i = 0; i < _element_list_model->rowCount(); i++)
    {
        const QStandardItem* item = _element_list_model->item(i);
        if (item != nullptr && item->checkState() == Qt::Unchecked)
        {
            unchecked.insert(item->text());
        }
    }

    _element_list_model->clear();
    const QStringList elements = _stats.elements();
    for (const QString& element : elements)
    {
        QStandardItem* item = new QStandardItem(element);
        item->setCheckable(true);
        item->setEditable(false);
        item->setCheckState(unchecked.contains(element) ? Qt::Unchecked : Qt::Checked);
        _element_list_model->appendRow(item);
    }

    const bool has_elements = false == elements.isEmpty();
    _btn_elements_all->setEnabled(has_elements);
    _btn_elements_none->setEnabled(has_elements);
}

//---------------------------------------------------------------------------

QSet<QString> ElementStatisticsWidget::selectedElements() const
{
    QSet<QString> selected;
    for (int i = 0; i < _element_list_model->rowCount(); i++)
    {
        const QStandardItem* item = _element_list_model->item(i);
        if (item != nullptr && item->checkState() == Qt::Checked)
        {
            selected.insert(item->text());
        }
    }
    return selected;
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::setAllElementsChecked(bool checked)
{
    // Guarded so the chart is not rebuilt once per element on the way through.
    _updating_filters = true;
    for (int i = 0; i < _element_list_model->rowCount(); i++)
    {
        QStandardItem* item = _element_list_model->item(i);
        if (item != nullptr)
        {
            item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
        }
    }
    _updating_filters = false;

    refreshView();
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::onCheckAllElements()
{
    setAllElementsChecked(true);
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::onUncheckAllElements()
{
    setAllElementsChecked(false);
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::onElementCheckChanged()
{
    if (_updating_filters)
    {
        return;
    }

    refreshView();
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::onFilterChanged()
{
    if (_updating_filters)
    {
        return;
    }

    // Switching units switches which normalizers exist, so that list has to be
    // rebuilt before the view is filtered.
    _updating_filters = true;
    const QStringList normalizers = _stats.normalizers(_cb_units->currentText());
    repopulate(_cb_normalizer, normalizers, QString());
    _cb_normalizer->setEnabled(false == normalizers.isEmpty());
    _updating_filters = false;

    refreshView();
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::refreshView()
{
    // An empty Results page is just a confusing blank, so the tab only opens
    // once there are rows behind it.
    const bool has_rows = false == _stats.isEmpty();
    _tabs->setTabEnabled(TAB_RESULTS, has_rows);
    if (false == has_rows && _tabs->currentIndex() == TAB_RESULTS)
    {
        _tabs->setCurrentIndex(TAB_GENERATE);
    }

    const QString normalizer = _cb_normalizer->isEnabled() ? _cb_normalizer->currentText() : QString();
    const int detector = _cb_detector->currentIndex() < 0
                             ? -1
                             : _cb_detector->currentData().toInt();

    QVector<ElementStatisticsRow> rows = _stats.filtered(_cb_units->currentText(),
                                                         _cb_analysis->currentText(),
                                                         _cb_roi->currentText(),
                                                         normalizer,
                                                         detector);

    // Applied here rather than in the model's filtered() so the chart and the
    // table always show the same slice. Skipped entirely while everything is
    // checked, which is the normal case.
    const QSet<QString> elements = selectedElements();
    const bool all_elements = elements.size() == _element_list_model->rowCount();
    if (false == all_elements)
    {
        QVector<ElementStatisticsRow> kept;
        kept.reserve(rows.size());
        for (const ElementStatisticsRow& row : rows)
        {
            if (elements.contains(row.element))
            {
                kept.push_back(row);
            }
        }
        rows = kept;
    }

    refreshChart(rows, selectedStatistic());
    refreshTable(rows);

    // refreshChart() cannot tell an empty filter result from an empty load, so
    // say which one this is - an unexplained blank plot after pressing None
    // reads as a bug.
    if (elements.isEmpty() && _element_list_model->rowCount() > 0)
    {
        _chart->setTitle("No elements selected");
    }
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::refreshChart(const QVector<ElementStatisticsRow>& rows,
                                           ElementStatistic statistic)
{
    // Drop the old series, detaching it from the axes first so the axes are
    // left clean for reuse. The axes themselves are never destroyed here - see
    // the comment on _axis_x.
    const QList<QAbstractSeries*> old_series = _chart->series();
    for (QAbstractSeries* old : old_series)
    {
        const QList<QAbstractAxis*> attached = old->attachedAxes();
        for (QAbstractAxis* axis : attached)
        {
            old->detachAxis(axis);
        }
    }
    _chart->removeAllSeries();

    if (rows.isEmpty())
    {
        _axis_x->clear();
        _chart->setTitle("Element Statistics");
        return;
    }

    const GroupBy group_by = selectedGroupBy();
    const bool multiple_workspaces = _stats.workspaces().size() > 1;

    // One bar set per group, one category per element. A group can cover many
    // rows - a whole workspace's datasets, or several detectors - so the rows
    // behind each bar are collected and combined rather than picked from.
    QSet<QString> element_set;
    QSet<QString> group_set;
    QMap<QString, QMap<QString, QVector<ElementStatisticsRow>>> grouped;
    for (const ElementStatisticsRow& row : rows)
    {
        QString key;
        if (group_by == GROUP_WORKSPACE)
        {
            key = row.workspace;
        }
        else
        {
            // Dataset names repeat between beamtimes, so they are only unique
            // once the workspace is part of the label.
            key = multiple_workspaces ? row.workspace + " / " + row.dataset : row.dataset;
        }

        element_set.insert(row.element);
        group_set.insert(key);
        grouped[key][row.element].push_back(row);
    }

    QStringList elements(element_set.begin(), element_set.end());
    elements.sort();
    QStringList groups(group_set.begin(), group_set.end());
    groups.sort();

    const bool log_scale = _ck_log10->isChecked();

    QBarSeries* series = new QBarSeries();
    double maximum = -std::numeric_limits<double>::infinity();
    double minimum = std::numeric_limits<double>::infinity();
    double minimum_positive = std::numeric_limits<double>::infinity();
    for (const QString& group : groups)
    {
        QBarSet* bar_set = new QBarSet(group);
        const QMap<QString, QVector<ElementStatisticsRow>>& elements_for_group = grouped[group];
        for (const QString& element : elements)
        {
            double value = 0.0;
            auto found = elements_for_group.find(element);
            if (found != elements_for_group.end())
            {
                value = ElementStatisticsModel::value(
                    ElementStatisticsModel::aggregate(found.value()), statistic);
            }
            if (false == std::isfinite(value))
            {
                value = 0.0;
            }
            maximum = std::max(maximum, value);
            minimum = std::min(minimum, value);
            if (value > 0.0)
            {
                minimum_positive = std::min(minimum_positive, value);
            }
            // A log axis cannot render a zero or a negative, and QBarSet has no
            // "missing" value, so those bars are clamped just under the axis
            // floor and simply do not show.
            bar_set->append(value);
        }
        series->append(bar_set);
    }
    _chart->addSeries(series);

    _axis_x->clear();
    _axis_x->append(elements);
    // Horizontal reads better, but element names collide once there are many of
    // them, so only rotate when the axis is actually crowded.
    _axis_x->setLabelsAngle(elements.size() > 12 ? -90 : 0);
    series->attachAxis(_axis_x);

    // Units only. The statistic is already named in the chart title, and the
    // rotated axis title gets elided once both are in it.
    const QString units = _cb_units->currentText();
    const QString axis_title = units.isEmpty()
                                   ? ElementStatisticsModel::statisticName(statistic)
                                   : units;

    // Show exactly one y axis. Both stay added to the chart - see createLayout.
    const bool want_log = log_scale && maximum > 0.0;
    _axis_y->setVisible(false == want_log);
    _axis_y_log->setVisible(want_log);
    _log_axis_attached = want_log;

    if (want_log)
    {
        _axis_y_log->setTitleText(axis_title);
        const double floor_value = std::isfinite(minimum_positive) ? minimum_positive : 1.0;
        _axis_y_log->setRange(floor_value * 0.5, maximum * 2.0);
        series->attachAxis(_axis_y_log);
    }
    else
    {
        _axis_y->setTitleText(axis_title);
        if (std::isfinite(maximum) && std::isfinite(minimum))
        {
            // Background subtracted maps can go negative, so the floor is not
            // simply 0 - clamping it there would silently hide those bars.
            const double low = std::min(0.0, minimum);
            const double high = std::max(maximum, 0.0);
            if (high > low)
            {
                _axis_y->setRange(low, high * 1.05);
            }
        }
        series->attachAxis(_axis_y);
    }

    QStringList title_parts;
    title_parts << QString("by %1").arg(group_by == GROUP_WORKSPACE ? "workspace" : "dataset");
    title_parts << _cb_analysis->currentText();
    title_parts << "ROI " + _cb_roi->currentText();
    if (_cb_normalizer->isEnabled() && false == _cb_normalizer->currentText().isEmpty())
    {
        title_parts << "norm " + _cb_normalizer->currentText();
    }
    title_parts << "detector " + _cb_detector->currentText();
    _chart->setTitle(ElementStatisticsModel::statisticName(statistic) + " - " + title_parts.join(", "));
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::refreshTable(const QVector<ElementStatisticsRow>& rows)
{
    // Sorting has to be off while the rows go in, or every insert re-sorts the
    // table and the cells land in the wrong places.
    _table->setSortingEnabled(false);
    _table->clearContents();
    _table->setRowCount(rows.size());

    for (int i = 0; i < rows.size(); i++)
    {
        const ElementStatisticsRow& row = rows.at(i);

        auto text_item = [](const QString& text) {
            return new QTableWidgetItem(text);
        };
        // setData() with the numeric variant rather than a formatted string, so
        // the header click sorts numerically instead of lexically.
        auto number_item = [](double value) {
            QTableWidgetItem* item = new QTableWidgetItem();
            item->setData(Qt::DisplayRole, value);
            return item;
        };

        _table->setItem(i, 0, text_item(row.workspace));
        _table->setItem(i, 1, text_item(row.dataset));
        QTableWidgetItem* detector_item = new QTableWidgetItem();
        detector_item->setData(Qt::DisplayRole, row.detector);
        _table->setItem(i, 2, detector_item);
        _table->setItem(i, 3, text_item(row.analysis));
        _table->setItem(i, 4, text_item(row.roi));
        _table->setItem(i, 5, text_item(row.element));
        _table->setItem(i, 6, text_item(row.normalizer));
        QTableWidgetItem* pixels_item = new QTableWidgetItem();
        pixels_item->setData(Qt::DisplayRole, static_cast<qulonglong>(row.valid_pixels));
        _table->setItem(i, 7, pixels_item);
        _table->setItem(i, 8, number_item(row.sum));
        _table->setItem(i, 9, number_item(row.mean));
        _table->setItem(i, 10, number_item(row.stddev));
        _table->setItem(i, 11, number_item(row.minimum));
        _table->setItem(i, 12, number_item(row.maximum));
    }

    _table->setSortingEnabled(true);
    _table->resizeColumnsToContents();
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::setRunning(bool running)
{
    _le_detectors->setEnabled(false == running);
    _file_list_view->setEnabled(false == running);
    _workspace_list_view->setEnabled(false == running);
    _btn_add_workspace->setEnabled(false == running);
    _btn_cancel->setEnabled(running);
    _progress->setVisible(running);

    // Run / Load / Remove also depend on the workspace list, so let the one
    // place that knows about both decide.
    refreshWorkspaceList();
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::onCancel()
{
    if (_worker == nullptr)
    {
        return;
    }
    _canceled = true;
    _btn_cancel->setEnabled(false);
    _lbl_status->setText("Canceling - finishing the workspace already in progress...");
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::onClose()
{
    // Closing only hides the window. A generation already in flight is left to
    // finish; onProcessingFinished() still runs and updates the hidden widget.
    close();
}

//---------------------------------------------------------------------------

void ElementStatisticsWidget::stopProcessing()
{
    if (_worker == nullptr)
    {
        return;
    }

    // Stops the loop before the next workspace, but the one already running
    // cannot be interrupted - generate_element_statistics() takes no callback -
    // so the destructor has to wait it out rather than return into a freed
    // widget. No processEvents() here: pumping the event loop from a destructor
    // is what the earlier crash fixes removed.
    _canceled = true;
    _worker->wait();
    // onProcessingFinished() will not run - we are most likely inside the
    // destructor - so the thread object is deleted directly once it has stopped.
    delete _worker;
    _worker = nullptr;
}

//---------------------------------------------------------------------------
