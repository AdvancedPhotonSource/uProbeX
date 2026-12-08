/*-----------------------------------------------------------------------------
 * Copyright (c) 2019, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#include <mvc/PerPixelFitWidget.h>
#include <core/process_whole.h>
#include <core/process_line.h>
#include <core/Hdf5Mutex.h>

//---------------------------------------------------------------------------

PerPixelFitWidget::PerPixelFitWidget(QWidget *parent) : QWidget(parent)
{

    _worker = nullptr;
    _row_mode_incomplete = false;
    createLayout();

}

//---------------------------------------------------------------------------

PerPixelFitWidget::~PerPixelFitWidget()
{

    stopProcessing();

}

//---------------------------------------------------------------------------

void PerPixelFitWidget::createLayout()
{

    _optionsWidget = new PerPixelOptionsWidget();

    connect(_optionsWidget, &PerPixelOptionsWidget::onRunning, this, &PerPixelFitWidget::runProcessing);
    connect(_optionsWidget, &PerPixelOptionsWidget::onStop, this, &PerPixelFitWidget::close);

    QVBoxLayout* layout = new QVBoxLayout();
    layout->addWidget(_optionsWidget);
    
    setLayout(layout);
}

//---------------------------------------------------------------------------

void PerPixelFitWidget::setDir(std::string directory)
{
    _directory = directory;
    if (false == _directory.empty() && _directory.back() != DIR_END_CHAR)
    {
        _directory += DIR_END_CHAR;
    }
}

//---------------------------------------------------------------------------

// The whole body of this used to run on the GUI thread, kept "responsive" by the
// processEvents() inside PerPixelOptionsWidget::status_callback(). That pumped close
// events from inside the fit: closing the workspace during a per pixel fit destroyed
// the MapsWorkspaceFilesWidget that owns this widget, and the fit then kept running
// against freed memory and returned into a freed stack frame. The fit now runs on a
// worker thread, nothing pumps events, and the destructor waits for the thread.
void PerPixelFitWidget::runProcessing()
{
    if (_directory.empty())
    {
        logE << "Cannot run per-pixel fitting without a dataset directory\n";
        return;
    }

    if (_worker != nullptr)
    {
        // Already fitting. The Run button is disabled while a fit is in flight, but
        // the signal can still arrive from elsewhere.
        return;
    }

    // TODO: fix so we can do float
    // Heap allocated and owned by the widget: the worker thread outlives this call.
    _analysis_job = std::make_unique<data_struct::Analysis_Job<double>>();
    _analysis_job->dataset_directory = _directory;
    _analysis_job->output_dir = _analysis_job->dataset_directory;

    // Everything that reads a widget stays here, on the GUI thread.
    // Validate before marking the widget running: updateAnalysisJob() warns and
    // bails on a bad detector string, and starting the worker anyway ran a fit
    // over an empty job and then reported progress against a range never set.
    if (false == _optionsWidget->updateAnalysisJob<double>(*_analysis_job))
    {
        return;
    }
    _optionsWidget->setRunning();

    data_struct::Analysis_Job<double>* analysis_job = _analysis_job.get();
    Callback_Func_Status_Def* status_func = &_optionsWidget->status_callback_func;
    const std::string directory = _directory;
    const bool do_quantification = _optionsWidget->performQuantificationChecked();
    const bool line_mode = _optionsWidget->lineProcessingChecked();

    _row_mode_incomplete = false;
    // Safe to capture: the destructor cancels and joins the thread, so this widget
    // outlives the lambda.
    std::atomic<bool>* row_mode_incomplete = &_row_mode_incomplete;

    _worker = QThread::create([analysis_job, status_func, directory, do_quantification, line_mode, row_mode_incomplete]()
    {
        try
        {
            // The whole fit runs under the lock: process_dataset_files() and
            // friends are XRF-Maps library calls that do their own HDF5 IO and
            // cannot take it themselves. The guard tells GUI thread entry
            // points to decline rather than block for the length of the fit.
            hdf5::Long_Job_Guard hdf5_long_job;
            hdf5::Lock hdf5_lock(hdf5::mutex());
            if (io::file::init_analysis_job_detectors(analysis_job))
            {
                io::file::File_Scan::inst()->populate_netcdf_hdf5_files(directory);

                if (line_mode)
                {
                    // Bounded memory path: one scan row is loaded, fitted and
                    // written at a time, so a dataset larger than RAM still fits.
                    if (false == line_processing::process_dataset_files_line(analysis_job, status_func))
                    {
                        logW << "Row by row processing did not complete for every dataset/detector\n";
                        row_mode_incomplete->store(true);
                    }
                }
                else
                {
                    process_dataset_files(analysis_job, status_func);
                }
                if (do_quantification)
                {
                    perform_quantification(analysis_job, true);
                }
            }
            iterate_datasets_and_update(*analysis_job);
        }
        catch (...)
        {
            // status_callback() throws 20 when the user presses Cancel. Nothing may
            // escape QThread::run() either, so this catch-all stays.
            logI << "Per pixel fitting canceled\n";
        }
    });

    connect(_worker, &QThread::finished, this, &PerPixelFitWidget::onProcessingFinished);
    _worker->start();
}

//---------------------------------------------------------------------------

void PerPixelFitWidget::onProcessingFinished()
{
    emit processed_list_update(_optionsWidget->fileList());
    _optionsWidget->setStoped();

    if (_row_mode_incomplete.exchange(false))
    {
        QMessageBox::warning(this, "Row by row processing incomplete",
            "Row by row processing could not produce output for every dataset and detector. "
            "See the log for which ones failed.\n\n"
            "Spectra stored inside .mda files cannot be read a row at a time. For those datasets, "
            "uncheck 'Process row by row (low memory)' and run again.");
    }

    if (_worker != nullptr)
    {
        // deleteLater, not delete: this slot is reached from the thread object's own
        // finished() signal.
        _worker->deleteLater();
        _worker = nullptr;
    }
    _analysis_job.reset();
}

//---------------------------------------------------------------------------

void PerPixelFitWidget::stopProcessing()
{
    if (_worker == nullptr)
    {
        return;
    }

    _optionsWidget->cancel();
    // No processEvents() here. onProcessingFinished() will not run - we are most
    // likely inside the destructor - so the thread object is deleted directly once
    // it has stopped.
    _worker->wait();
    delete _worker;
    _worker = nullptr;
    _analysis_job.reset();
}

//---------------------------------------------------------------------------
