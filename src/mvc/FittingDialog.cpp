/*-----------------------------------------------------------------------------
 * Copyright (c) 2020, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#include <mvc/FittingDialog.h>
#include <QApplication>
#include <QGroupBox>
#include <QSplitter>
#include <QScrollBar>
#include <mvc/NumericPrecDelegate.h>
#include <chrono>

using namespace std::chrono_literals;

#define FP_INDEX 0
#define OPT_INDEX 1
#define OUTPUT_INDEX 2

 //---------------------------------------------------------------------------
//---------------------------------------------------------------------------

FittingDialog::FittingDialog(QWidget *parent) : QDialog(parent)
{
    _accepted = false;
    _canceled = false;
    _running = false;
    _custom_background = false;
    // status_callback() compares against this on the very first callback, and
    // runProcessing() feeds it to the progress bar before any fit has set it.
    _total_itr = 0;
    _elements_to_fit = nullptr;
    _param_fit_routine.set_update_coherent_amplitude_on_fit(false);
    _param_fit_routine.set_optimizer(&_nlopt_optimizer);
    _hybrid_fit_routine.set_update_coherent_amplitude_on_fit(false);
    _hybrid_fit_routine.set_optimizer(&_nlopt_optimizer);

/*
void FittingDialog::setOptimizer(QString opt)
{
        _param_fit_routine.set_optimizer(_optimizer);
   
        _is_hybrid_fit = true;
        _hybrid_fit_routine.set_optimizer(_optimizer);
    }
    _optimizer_widget->setOptimizer(opt, _nlopt_optimizer);
}

*/

    ////_model.set_num_threads(std::thread::hardware_concurrency());
    _createLayout();

    // Auto connection: status_callback() emits this from the fitting thread,
    // so it is delivered as a queued event and onStatusUpdate() runs on the
    // GUI thread.
    connect(this, &FittingDialog::statusUpdate, this, &FittingDialog::onStatusUpdate);
}

//---------------------------------------------------------------------------

FittingDialog::~FittingDialog()
{
    // The fitting thread captures `this`. Ask it to stop and wait for it to
    // actually exit before any member it touches is destroyed. ~QObject drops
    // the already posted onFitFinished() event, so plain delete is right here.
    if (_worker != nullptr)
    {
        _canceled = true;
        _worker->wait();
        delete _worker;
        _worker = nullptr;
    }
}

//---------------------------------------------------------------------------

void FittingDialog::_createLayout()
{
    std::vector<std::string> bound_types{ "Not Initialized", "Fixed", "Limited Low High", "Limited Low", "Limited High", "Fit" };

    _progressBarBlocks = new QProgressBar();
    _progressBarBlocks->setRange(0,100);
    _progressBarFiles = new QProgressBar();
    _progressBarFiles->setRange(0, 100);

    ComboBoxDelegate* cbDelegate = new ComboBoxDelegate(bound_types);
    NumericPrecDelegate* npDelegate = new NumericPrecDelegate();

    _fit_params_table_model = std::make_unique<FitParamsTableModel>();
    _fit_params_table_model->setOptimizerSupportsMinMax(true);

    _new_fit_params_table_model = std::make_unique<FitParamsTableModel>();
    _new_fit_params_table_model->setEditable(false);

    _diff_fit_params_table_model = std::make_unique<FitParamsTableModel>();
    _diff_fit_params_table_model->setEditable(false);

    _fit_params_table = new QTableView();
    _fit_params_table->setModel(_fit_params_table_model.get());
    _fit_params_table->sortByColumn(0, Qt::AscendingOrder);
    _fit_params_table->setItemDelegateForColumn(1, npDelegate);
    _fit_params_table->setItemDelegateForColumn(2, cbDelegate);
    _fit_params_table->setItemDelegateForColumn(3, npDelegate);
    _fit_params_table->setItemDelegateForColumn(4, npDelegate);
    _fit_params_table->setItemDelegateForColumn(5, npDelegate);
    _fit_params_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    _fit_params_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    _fit_params_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
            
    _new_fit_params_table = new QTableView();
    _new_fit_params_table->setModel(_new_fit_params_table_model.get());
    _new_fit_params_table->sortByColumn(0, Qt::AscendingOrder);
    _new_fit_params_table->setItemDelegateForColumn(2, cbDelegate);
    _new_fit_params_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    _new_fit_params_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);

    _diff_fit_params_table = new QTableView();
    _diff_fit_params_table->setModel(_diff_fit_params_table_model.get());
    _diff_fit_params_table->sortByColumn(0, Qt::AscendingOrder);
    _diff_fit_params_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    _diff_fit_params_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);


    connect(_new_fit_params_table->verticalScrollBar(), &QAbstractSlider::valueChanged, _fit_params_table->verticalScrollBar(), &QAbstractSlider::setValue);
    connect(_new_fit_params_table->verticalScrollBar(), &QAbstractSlider::valueChanged, _diff_fit_params_table->verticalScrollBar(), &QAbstractSlider::setValue);


    _btn_run = new QPushButton("Run");
    connect(_btn_run, &QPushButton::released, this, &FittingDialog::runProcessing);

    _btn_accept = new QPushButton("Accept");
    connect(_btn_accept, &QPushButton::released, this, &FittingDialog::onAccepted);
    _btn_accept->setEnabled(false);

    _btn_cancel = new QPushButton("Cancel");
    connect(_btn_cancel, &QPushButton::released, this, &FittingDialog::onCancel);

    QHBoxLayout* buttonlayout = new QHBoxLayout();
    buttonlayout->addWidget(_btn_run);
    buttonlayout->addWidget(_btn_accept);
    buttonlayout->addWidget(_btn_cancel);

    _spectra_widget = new SpectraWidget();
    
    QVBoxLayout* vbox_fitp = new QVBoxLayout();

    QHBoxLayout* hbox_btn_update = new QHBoxLayout();
    _btn_update_fitp = new QPushButton();
    _btn_update_fitp->setText("<- Update Selected Values");
    _btn_update_fitp->setMaximumWidth(200);
    connect(_btn_update_fitp, &QPushButton::released, this, &FittingDialog::onUpdateSelected);

    QHBoxLayout* hbox_tables = new QHBoxLayout();
    hbox_tables->addWidget(_fit_params_table);
    hbox_tables->addWidget(_new_fit_params_table);
    hbox_tables->addWidget(_diff_fit_params_table);

    hbox_btn_update->addStretch();
    hbox_btn_update->addWidget(_btn_update_fitp);
    hbox_btn_update->addStretch();

    vbox_fitp->addLayout(hbox_btn_update);
    vbox_fitp->addLayout(hbox_tables);

    QHBoxLayout* hbox_progresss_blocks = new QHBoxLayout();
    hbox_progresss_blocks->addWidget(new QLabel("Current Iteration:"));
    hbox_progresss_blocks->addWidget(_progressBarBlocks);

    _optimizer_widget = new OptimizerOptionsWidget();
    _optimizer_widget->setOptimizer(_nlopt_optimizer);
    
    QVBoxLayout* layout = new QVBoxLayout();

    QWidget* bottomWidget = new QWidget();
    bottomWidget->setLayout(vbox_fitp);


    _le_outcome = new QLineEdit();
    _le_detailed_outcome = new QLineEdit();
    _le_residual = new QLineEdit();
    _le_num_itr = new QLineEdit();

    QGridLayout* glayout = new QGridLayout();
    glayout->setAlignment(Qt::AlignTop);
    glayout->addWidget(new QLabel("Outcome: "), 0, 0, Qt::AlignRight);
    glayout->addWidget(_le_outcome, 0, 1);
    glayout->addWidget(new QLabel("Detailed Outcome: "), 1, 0, Qt::AlignRight);
    glayout->addWidget(_le_detailed_outcome, 1, 1);
    glayout->addWidget(new QLabel("Residual Error: "), 2, 0, Qt::AlignRight);
    glayout->addWidget(_le_residual, 2, 1);
    glayout->addWidget(new QLabel("Number of Iterations: "), 3, 0, Qt::AlignRight);
    glayout->addWidget(_le_num_itr, 3, 1);

    QWidget* ouput_widget = new QWidget();
    ouput_widget->setLayout(glayout);

    _tabWidget = new QTabWidget(this);
    _tabWidget->addTab(bottomWidget, QIcon(), "Fit Parameters");
    _tabWidget->addTab(_optimizer_widget, QIcon(), "Optimizer Options");
    _tabWidget->addTab(ouput_widget, QIcon(), "Output");
  
    QSplitter* splitter = new QSplitter();
    splitter->setOrientation(Qt::Vertical);
    splitter->addWidget(_spectra_widget);
    splitter->setStretchFactor(0, 1);
    splitter->addWidget(_tabWidget);
    
    layout->addWidget(splitter);
    layout->addItem(buttonlayout);
    layout->addItem(hbox_progresss_blocks);

    setGeometry(100, 100, 1920, 1024);

    QScrollArea* scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    scrollArea->setLayout(layout);

    QLayout* l = new QVBoxLayout();
    l->addWidget(scrollArea);
    
    setLayout(l);
}

//---------------------------------------------------------------------------

void FittingDialog::updateFitParams(data_struct::Fit_Parameters<double> out_fit_params, data_struct::Fit_Parameters<double> element_fit_params)
{
    _out_fit_params = out_fit_params;
    _element_fit_params = element_fit_params;

    _fit_params_table_model->setFitParams(out_fit_params);
    //_fit_params_table_model->updateFitParams(&out_fit_params);

	_progressBarBlocks->setValue(0);
	_accepted = false;
	_btn_accept->setEnabled(false);
}

//---------------------------------------------------------------------------

void FittingDialog::setSpectra(data_struct::Spectra<double>* spectra, ArrayDr energy)
{
    _ev = energy;
    if (spectra != nullptr)
    {
        _int_spec = *spectra;
        data_struct::Range energy_range = data_struct::get_energy_range(_int_spec.rows(), &(_out_fit_params));
        _energy_range.min = 0;
        _energy_range.max = _int_spec.size() - 1;

        _spectra_background = snip_background<double>((Spectra<double>*)&_int_spec,
                _out_fit_params[STR_ENERGY_OFFSET].value,
                _out_fit_params[STR_ENERGY_SLOPE].value,
                _out_fit_params[STR_ENERGY_QUADRATIC].value,
                _out_fit_params[STR_SNIP_WIDTH].value,
                energy_range.min,
                energy_range.max);
        
        
        for (int i = 0; i < energy_range.min; i++)
        {
            _int_spec[i] = 0.0;
            _spectra_background[i] = 0.0;
        }
        for (int i = energy_range.max; i < _int_spec.rows(); i++)
        {
            _int_spec[i] = 0.0;
            _spectra_background[i] = 0.0;
        }

        _spectra_widget->append_spectra(DEF_STR_INT_SPECTRA, &_int_spec, &_ev);
        _spectra_widget->append_spectra(DEF_STR_BACK_SPECTRA, &_spectra_background, (data_struct::Spectra<double>*) & _ev);

        _custom_background = false;

        //get original back
        _int_spec = *spectra;
    }
}

//---------------------------------------------------------------------------

void FittingDialog::setCustomBackground(data_struct::Spectra<double>* spectra)
{
    if(spectra != nullptr)
    {
        _custom_background = true;
        _spectra_background = *spectra;
        _spectra_widget->append_spectra(DEF_STR_BACK_SPECTRA, &_spectra_background, (data_struct::Spectra<double>*) & _ev);
    }
}

//---------------------------------------------------------------------------

void FittingDialog::setFitSpectra(data_struct::Spectra<double>* spectra)
{
    _spectra_widget->append_spectra(DEF_STR_FIT_INT_SPECTRA, spectra, &_ev);
}

//---------------------------------------------------------------------------

void FittingDialog::setElementsToFit(data_struct::Fit_Element_Map_Dict<double>* elements_to_fit)
{
    _elements_to_fit = elements_to_fit;
    if (_elements_to_fit != nullptr)
    {
       
        data_struct::Spectra<double> fit_spec = _model.model_spectrum(&_out_fit_params, _elements_to_fit, &_labeled_spectras, _energy_range);        
        _spectra_widget->append_spectra(DEF_STR_FIT_INT_SPECTRA, &fit_spec, &_ev);
    }
}

//---------------------------------------------------------------------------

data_struct::Spectra<double> FittingDialog::get_fit_spectra(std::unordered_map<std::string, ArrayDr>* labeled_spectras)
{
    (*labeled_spectras) = _labeled_spectras;
    return _new_fit_spec;
}

//---------------------------------------------------------------------------

void FittingDialog::setDisplayRange(QString wmin, QString wmax, QString hmin, QString hmax)
{
    _spectra_widget->setDisplayRange(wmin, wmax, hmin, hmax);
}

//---------------------------------------------------------------------------

void FittingDialog::onAccepted()
{
	_accepted = true;
	_btn_accept->setEnabled(false);
	close();
}

//---------------------------------------------------------------------------

void FittingDialog::onCancel()
{
    if (_running)
    {
        _canceled = true;
    }
    else
    {
        close();
    }
}


//---------------------------------------------------------------------------

void FittingDialog::onUpdateSelected()
{
    QModelIndexList selectedRows = _new_fit_params_table->selectionModel()->selectedIndexes();
    
    for (int i = selectedRows.count() - 1; i >= 0; i--)
    {
        _fit_params_table_model->setDataValueForRow(selectedRows[i].row(), _new_fit_params_table_model->getDataValueForRow(selectedRows[i].row()));
    }
    _fit_params_table_model->updateAll();
}

//---------------------------------------------------------------------------

void FittingDialog::runProcessing()
{
    if (_running)
    {
        return;
    }

    if (_elements_to_fit != nullptr && _int_spec.size() > 0)
    {
        _running = true;
        _btn_run->setEnabled(false);

        _tabWidget->setCurrentIndex(OUTPUT_INDEX);
        if (_new_fit_spec.size() > 0)
        {
            setFitSpectra(&_new_fit_spec);
        }

        bool use_weights = _optimizer_widget->useWeights();

        _optimizer_widget->updateOptimizerOptions(_nlopt_optimizer);
        //data_struct::Spectra s1 = _integrated_spectra.sub_spectra(energy_range);

        //Fitting routines
        _out_fit_params = _fit_params_table_model->getFitParams();

        //reset model fit parameters to defaults
        _model.reset_to_default_fit_params();
        //Update fit parameters by override values
        _model.update_fit_params_values(&_out_fit_params);
        _model.update_and_add_fit_params_values_gt_zero(&_element_fit_params);

        _energy_range = data_struct::get_energy_range(_int_spec.rows(), &(_out_fit_params));

        //_model.set_fit_params_preset(fitting::models::Fit_Params_Preset::BATCH_FIT_WITH_TAILS);

        //Initialize the fit routine
        if (_optimizer_widget->isHybrid())
        {
            if(_custom_background)
            {
                _hybrid_fit_routine.initialize(_model, _elements_to_fit, _energy_range, &_spectra_background);
            }
            else
            {
                _hybrid_fit_routine.initialize(_model, _elements_to_fit, _energy_range, nullptr);
            }
        }
        else
        {
            if(_custom_background)
            {
                _param_fit_routine.initialize(_model, _elements_to_fit, _energy_range, &_spectra_background);
            }
            else
            {
                _param_fit_routine.initialize(_model, _elements_to_fit, _energy_range, nullptr);
            }
        }
        // The fit runs on its own thread. It used to run right here, on the GUI
        // thread, with nothing pumping events: the progress bar never
        // repainted, onCancel() could not run so _canceled could never become
        // true and Cancel was dead, and clicks made during the freeze were
        // dispatched afterwards against a re-enabled Run button, replaying the
        // whole fit. status_callback() now only emits, and every widget touch
        // happens in onFitFinished() / onStatusUpdate() on the GUI thread.
        _btn_accept->setEnabled(false);
        _btn_update_fitp->setEnabled(false);
        _fit_failed = false;
        _detailed_outcome.clear();

        const bool is_hybrid = _optimizer_widget->isHybrid();
        FittingDialog* self = this;

        _worker = QThread::create([self, is_hybrid, use_weights]()
        {
            Callback_Func_Status_Def cb_func = std::bind(&FittingDialog::status_callback, self, std::placeholders::_1, std::placeholders::_2);
            try
            {
                if (is_hybrid)
                {
                    self->_outcome = self->_hybrid_fit_routine.fit_spectra_parameters(self->_model, &(self->_int_spec), self->_elements_to_fit, use_weights, self->_new_out_fit_params, &cb_func);
                }
                else
                {
                    self->_outcome = self->_param_fit_routine.fit_spectra_parameters(self->_model, &(self->_int_spec), self->_elements_to_fit, use_weights, self->_new_out_fit_params, &cb_func);
                }
                self->_detailed_outcome = self->_nlopt_optimizer.get_last_detailed_outcome();
            }
            catch (int e)
            {
                // status_callback() throws 20 when the user presses Cancel.
                logI << "Fitting canceled\n";
            }
            catch (const std::exception& e)
            {
                logE << "Fitting failed: " << e.what() << "\n";
                self->_fit_failed = true;
            }
            catch (...)
            {
                // Nothing may escape QThread::run().
                logE << "Fitting failed with an unknown error\n";
                self->_fit_failed = true;
            }
        });

        connect(_worker, &QThread::finished, this, &FittingDialog::onFitFinished);
        _worker->start();
    }
}

//---------------------------------------------------------------------------

void FittingDialog::onFitFinished()
{
    if (_worker != nullptr)
    {
        // deleteLater, not delete: this slot is reached from the thread
        // object's own finished() signal.
        _worker->deleteLater();
        _worker = nullptr;
    }

    if (_fit_failed)
    {
        _le_outcome->setText("Fit failed");
    }
    else if (false == _canceled)
    {
        std::string out_str = optimizer_outcome_to_str(_outcome);
        _le_outcome->setText(QString(out_str.c_str()));
        _le_detailed_outcome->setText(QString(_detailed_outcome.c_str()));

        if (_new_out_fit_params.contains(STR_RESIDUAL))
        {
            auto res_val = _new_out_fit_params.value(STR_RESIDUAL);
            _le_residual->setText(QString::number(res_val));
        }
        if (_new_out_fit_params.contains(STR_NUM_ITR))
        {
            auto itr_val = _new_out_fit_params.value(STR_NUM_ITR);
            _le_num_itr->setText(QString::number(itr_val));
        }
    }

    _applyFitResults();
}

//---------------------------------------------------------------------------

void FittingDialog::_applyFitResults()
{
    {
        if (false == _canceled && false == _fit_failed)
        {

            data_struct::Fit_Parameters<double> diff_out_fit_params;
            for(auto &itr :_out_fit_params)
            {
                if (_new_out_fit_params.contains(itr.first))
                {
                    double dif_val = _new_out_fit_params.at(itr.first).value - itr.second.value;
                    diff_out_fit_params.add_parameter(data_struct::Fit_Param(itr.first, dif_val));
                }
            }

            _diff_fit_params_table_model->setFitParams(diff_out_fit_params);
            _diff_fit_params_table_model->only_keep_these_keys(_out_fit_params);

            _new_fit_params_table_model->setFitParams(_new_out_fit_params);

            //don't want to display element counts, so removing them
            _new_fit_params_table_model->only_keep_these_keys(_out_fit_params);

            _progressBarBlocks->setValue(_total_itr);

            data_struct::Range energy_range_whole;
            energy_range_whole.min = 0;
            energy_range_whole.max = _int_spec.size() - 1;

            _new_fit_spec = _model.model_spectrum(&_new_out_fit_params, _elements_to_fit, &_labeled_spectras, energy_range_whole);

            if (_new_fit_spec.size() == _spectra_background.size())
            {
                _new_fit_spec += _spectra_background;
                /*
                for(auto &itr : _labeled_spectras)
                {
                    itr.second += _spectra_background;
                }
                */
            }
            
            data_struct::Range energy_range = data_struct::get_energy_range(_new_fit_spec.rows(), &(_out_fit_params));
            for (int i = 0; i < energy_range.min; i++)
            {
                _new_fit_spec[i] = 0.0;
                _spectra_background[i] = 0.0;
            }
            for (int i = energy_range.max; i < _new_fit_spec.rows(); i++)
            {
                _new_fit_spec[i] = 0.0;
                _spectra_background[i] = 0.0;
            }


            _spectra_widget->append_spectra(DEF_STR_NEW_FIT_INT_SPECTRA, &_new_fit_spec, &_ev);
        }
        else if (_canceled)
        {
            _le_outcome->setText("Canceled");
        }
        _canceled = false;
        _running = false;
		_btn_accept->setEnabled(true);
        _btn_run->setEnabled(true);
        _btn_update_fitp->setEnabled(true);
    }
}

//---------------------------------------------------------------------------

// Runs on the fitting thread. It must not touch a widget from here, so it only
// emits; statusUpdate is an auto connection to onStatusUpdate(), which Qt
// delivers as a queued event on the GUI thread.
void FittingDialog::status_callback(size_t cur_itr, size_t total_itr)
{
    if (_canceled)
    {
        // Unwinds fit_spectra_parameters(); the worker lambda catches it.
        throw 20;
    }

    emit statusUpdate((qulonglong)cur_itr, (qulonglong)total_itr);
}

//---------------------------------------------------------------------------

void FittingDialog::onStatusUpdate(qulonglong cur_itr, qulonglong total_itr)
{
    if (_total_itr != (size_t)total_itr)
    {
        _total_itr = (size_t)total_itr;
        _progressBarBlocks->setRange(0, (int)_total_itr);
    }

    _progressBarBlocks->setValue((int)cur_itr);
}

// Called by FitSpectraWidget after exec() returns. The fit is on its own
// thread now, so wait on the thread rather than spinning on a flag.
void FittingDialog::waitToFinishRunning()
{
    if (_worker != nullptr)
    {
        _canceled = true;
        _worker->wait();
    }
}

//---------------------------------------------------------------------------
