/*-----------------------------------------------------------------------------
 * Copyright (c) 2026, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#ifndef ELEMENT_STATISTICS_WIDGET_H
#define ELEMENT_STATISTICS_WIDGET_H

//---------------------------------------------------------------------------

#include <QWidget>
#include <QThread>
#include <QComboBox>
#include <QCheckBox>
#include <QLineEdit>
#include <QListView>
#include <QProgressBar>
#include <QPushButton>
#include <QSet>
#include <QStandardItemModel>
#include <QTabWidget>
#include <QTableWidget>
#include <QLabel>
#include <QtCharts/QChart>
#include <QtCharts/QChartView>
#include <QtCharts/QBarSeries>
#include <QtCharts/QBarSet>
#include <QtCharts/QBarCategoryAxis>
#include <QtCharts/QValueAxis>
#include <QtCharts/QLogValueAxis>
#include <atomic>
#include <memory>
#include <string>
#include <vector>
#include <data_struct/analysis_job.h>
#include "mvc/ElementStatisticsModel.h"

//---------------------------------------------------------------------------

/**
 * @brief Runs the XRF-Maps generate_element_statistics() export over one or
 * more workspaces and plots the resulting element_statistics.csv files
 * together.
 *
 * The same sample is often measured across several beamtimes, each with its
 * own workspace directory, so the widget keeps a list of workspaces rather
 * than a single one. Each is exported separately - generate_element_statistics()
 * always writes to <workspace>/element_statistics.csv, so one call per
 * workspace is the only way to avoid clobbering - and the csv files are then
 * loaded into one model and plotted side by side.
 *
 * The chart puts elements on the x axis and draws one bar set per workspace or
 * per dataset, selectable with Group by. Units, analysis type, ROI, normalizer
 * and detector narrow the rows to one comparable slice, because the csv holds
 * every combination of those at once.
 */
class ElementStatisticsWidget : public QWidget
{

   Q_OBJECT

public:

   /**
    * Constructor.
    */
   ElementStatisticsWidget(QWidget* parent = nullptr);

   /**
    * Destructor.
    */
   ~ElementStatisticsWidget();

   /**
    * @brief Point the widget at the workspace the Files dock is showing. This
    * becomes the primary workspace and resets the workspace list to just it.
    * Re-pointable, unlike BatchRoiFitWidget's constructor-only directory,
    * because the owning MapsWorkspaceFilesWidget keeps one instance across
    * model changes.
    */
   void setDir(std::string directory);

   /**
    * @brief Set the analyzed files whose datasets should be included for the
    * primary workspace. Names arrive as they appear in the file tab
    * (scan_001.h50, scan_001.h5) and are reduced to dataset names here.
    * Workspaces added afterwards have no such selection and use every dataset
    * found in their img.dat.
    */
   void updateFileList(const QStringList& file_list);

signals:

    // Emitted from the worker thread after each workspace, delivered as a
    // queued event so the progress bar is only touched on the GUI thread.
    // qulonglong rather than size_t because a queued connection needs a type
    // Qt has a metatype for.
    void workspaceProgress(qulonglong done, qulonglong total);

public slots:

    void runProcessing();

    /** Plot the element_statistics.csv already sitting in each workspace. */
    void loadExisting();

    void onAddWorkspace();

    void onRemoveWorkspace();

    /** Stop before the next workspace starts. */
    void onCancel();

    void onClose();

protected slots:

    /**
     * @brief Reached from the worker's own finished() signal, on the GUI
     * thread. The outcome is picked up from _generated_count rather than
     * carried on a signal, so that _worker stays non-null until the thread has
     * really stopped and stopProcessing() always has something to wait on.
     */
    void onProcessingFinished();

    void onWorkspaceProgress(qulonglong done, qulonglong total);

    /** Any of the filter combo boxes changed. */
    void onFilterChanged();

    /** An element was checked or unchecked in the element list. */
    void onElementCheckChanged();

    void onCheckAllElements();

    void onUncheckAllElements();

protected:

   // Page indices into _tabs.
   enum Tab { TAB_GENERATE = 0, TAB_RESULTS = 1 };

   // What one bar set stands for.
   enum GroupBy { GROUP_WORKSPACE = 0, GROUP_DATASET = 1 };

   /**
    * @brief Create layout
    */
   void createLayout();

   /**
    * @brief Reads the detector line edit and builds one Analysis_Job per
    * workspace. GUI thread only.
    */
   bool buildAnalysisJobs();

   /**
    * @brief Sets the cancel flag and waits for the worker to finish before the
    * widget dies underneath it. A workspace already being exported cannot be
    * interrupted - generate_element_statistics() takes no progress callback -
    * so this can block for as long as one workspace takes. Called from the
    * destructor.
    */
   void stopProcessing();

   /** Parse every workspace's csv into _stats and refresh the whole view. */
   bool loadStatistics();

   /** Repopulate the filter combo boxes from _stats, preserving selections. */
   void refreshFilters();

   /**
    * @brief Repopulate the element list from the elements present in _stats.
    * Elements the user had unchecked stay unchecked when they are still there,
    * so reloading or adding a workspace does not bring hidden elements back;
    * anything new comes in checked. Caller must hold _updating_filters.
    */
   void refreshElementList();

   /** Check or uncheck every element, then redraw once. */
   void setAllElementsChecked(bool checked);

   /** The elements currently checked. */
   QSet<QString> selectedElements() const;

   /** Rebuild the chart and the table from _stats and the current filters. */
   void refreshView();

   void refreshChart(const QVector<ElementStatisticsRow>& rows, ElementStatistic statistic);

   void refreshTable(const QVector<ElementStatisticsRow>& rows);

   /** Redraw the workspace list view and the dataset list caption. */
   void refreshWorkspaceList();

   void setRunning(bool running);

   /** <workspace>/element_statistics.csv */
   static QString csvPathFor(const QString& workspace_dir);

   /**
    * @brief Display names for _workspaces, one per entry. Normally the
    * directory's own name; when two workspaces share it, the parent directory
    * is prefixed so the legend stays unambiguous.
    */
   QStringList workspaceLabels() const;

   /** The statistic currently picked in _cb_statistic. */
   ElementStatistic selectedStatistic() const;

   GroupBy selectedGroupBy() const;

   // Primary workspace, the one the Files dock is showing. Always _workspaces
   // front() unless the user removed it.
   std::string _directory;

   // Every workspace to export and plot, as absolute paths ending in a
   // separator.
   QStringList _workspaces;

   // Datasets selected in the file tab. Apply to the primary workspace only.
   QStringList _dataset_names;

   QTabWidget* _tabs;

   // --- run controls ---

   QLineEdit* _le_detectors;

   QListView* _workspace_list_view;

   std::unique_ptr<QStandardItemModel> _workspace_list_model;

   QPushButton* _btn_add_workspace;

   QPushButton* _btn_remove_workspace;

   QLabel* _lbl_datasets;

   QListView* _file_list_view;

   std::unique_ptr<QStandardItemModel> _file_list_model;

   QPushButton* _btn_run;

   QPushButton* _btn_load;

   QPushButton* _btn_cancel;

   QPushButton* _btn_close;

   QProgressBar* _progress;

   QLabel* _lbl_status;

   // --- filters ---

   QComboBox* _cb_group_by;

   QComboBox* _cb_units;

   QComboBox* _cb_analysis;

   QComboBox* _cb_roi;

   QComboBox* _cb_normalizer;

   QComboBox* _cb_detector;

   QComboBox* _cb_statistic;

   QCheckBox* _ck_log10;

   // Which elements to plot. Filled from the loaded rows, so it only offers
   // elements that are really there. Everything is checked by default - the
   // list narrows a crowded x axis, it is not a required step.
   QListView* _element_list_view;

   std::unique_ptr<QStandardItemModel> _element_list_model;

   QPushButton* _btn_elements_all;

   QPushButton* _btn_elements_none;

   // --- results ---

   QChart* _chart;

   QChartView* _chart_view;

   // Created once, added to _chart once, and reused for the life of the
   // widget. Both y axes stay added and the Log10 box only toggles which is
   // visible: adding and removing axes makes QtCharts orphan their label items
   // in the chart scene, where they keep painting over the replacement.
   // _chart owns all three.
   QBarCategoryAxis* _axis_x;

   QValueAxis* _axis_y;

   QLogValueAxis* _axis_y_log;

   bool _log_axis_attached;

   QTableWidget* _table;

   ElementStatisticsModel _stats;

   // True while refreshFilters() is rewriting the combo boxes, so their
   // currentIndexChanged does not kick off a redraw per item.
   bool _updating_filters;

   // Written by the GUI thread, read by the worker between workspaces.
   std::atomic<bool> _canceled;

   // Number of workspaces exported successfully. Written by the worker thread,
   // read by onProcessingFinished() after the thread has stopped.
   std::atomic<int> _generated_count;

   // Non-null exactly while a generation is running.
   QThread* _worker;

   // Owned here rather than on runProcessing()'s stack because the worker
   // thread outlives that call. One entry per workspace, same order.
   std::vector<std::unique_ptr<data_struct::Analysis_Job<double>>> _analysis_jobs;
};

//---------------------------------------------------------------------------

#endif

//---------------------------------------------------------------------------
