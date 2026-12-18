/*-----------------------------------------------------------------------------
 * Copyright (c) 2019, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#include <mvc/ImageSegROIDialog.h>


#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QGridLayout>
#include "preferences/Preferences.h"
#include "core/Hdf5Mutex.h"
#include "core/str_defines.h"
#include "mvc/SpectraWidgetSettingsDialog.h"

#ifdef _BUILD_WITH_OPENCV
#include <opencv2/core/eigen.hpp>
#endif

//---------------------------------------------------------------------------

constexpr int TAB_KMEANS = 0;
constexpr int TAB_MANUAL = 2;

constexpr int ACTION_ADD = 0;
constexpr int ACTION_ERASE = 1;
constexpr int ACTION_ADD_POLY = 2;
constexpr int ACTION_ERASE_POLY = 3;

constexpr int IDX_KMEANS = 0;
constexpr int IDX_RATIO = 1;

//---------------------------------------------------------------------------

ImageSegRoiDialog::ImageSegRoiDialog() : QDialog()
{

	onFirst = true;
	_model = nullptr;
	_selected_colormap = nullptr;

	_color_map.insert({ 0, QColor(Qt::red) });
	_color_map.insert({ 1, QColor(Qt::green) });
	_color_map.insert({ 2, QColor(Qt::blue) });
	_color_map.insert({ 3, QColor(Qt::yellow) });
	_color_map.insert({ 4, QColor(Qt::magenta) });
	_color_map.insert({ 5, QColor(Qt::white) });
	_color_map.insert({ 6, QColor(Qt::gray) });
	_color_map.insert({ 7, QColor(Qt::cyan) });
	_color_map.insert({ 8, QColor(Qt::darkGray) });
	_color_map.insert({ 9, QColor(Qt::darkGreen) });
	_color_map.insert({ 10, QColor(Qt::darkMagenta) });
	_color_map.insert({ 11, QColor(Qt::darkBlue) });
	_color_map.insert({ 12, QColor(Qt::darkRed) });
	_color_map.insert({ 13, QColor(Qt::darkYellow) });
	_color_map.insert({ 14, QColor(Qt::darkCyan) });
	_color_map.insert({ 15, QColor(Qt::black) });
	
	_layout_map[STR_KMEANS] = _createKMeansLayout();
	_layout_map[STR_RATIO] = _createRatioLayout();
	_layout_map[STR_MANUAL] = _createManualLayout();
	_layout_map[STR_PLOT_OPTIONS] = _createPlotOptionsLayout();
	_next_color = 0;
    createLayout();
	updateCustomCursor(1);

}

//---------------------------------------------------------------------------

ImageSegRoiDialog::~ImageSegRoiDialog()
{

}

//---------------------------------------------------------------------------

QColor ImageSegRoiDialog::_color_at(int idx) const
{
	if (_color_map.empty())
	{
		return QColor(Qt::red);
	}
	const int size = static_cast<int>(_color_map.size());
	// idx can arrive negative only through a programming error, but wrap defensively rather than
	// hand std::map::at a key it does not have.
	int wrapped = idx % size;
	if (wrapped < 0)
	{
		wrapped += size;
	}
	return _color_map.at(wrapped);
}

//---------------------------------------------------------------------------

void ImageSegRoiDialog::setImageData(std::unordered_map<std::string, data_struct::ArrayXXr<float>>& img_data)
{

	_img_list_model->clear();
	_img_data.clear();

	std::vector<std::string> element_lines;
	std::vector<std::string> scalers_to_add_first;
	std::vector<std::string> final_counts_to_add_before_scalers;
	gen_insert_order_lists(element_lines, scalers_to_add_first, final_counts_to_add_before_scalers);

	// insert in z order
	for (std::string el_name : element_lines)
	{
		if (img_data.count(el_name) > 0)
		{
			_img_data[QString(el_name.c_str())] = img_data.at(el_name);
			QStandardItem* item0 = new QStandardItem(false);
			item0->setCheckable(true);
			item0->setCheckState(Qt::Unchecked);
			item0->setText(QString(el_name.c_str()));
			_img_list_model->appendRow(item0);

			if (_image_size.isEmpty())
			{
				_image_size = QSize(img_data.at(el_name).cols(), img_data.at(el_name).rows());
			}
			img_data.erase(el_name);
		}

	}
	/*
	//add leftovers ( pile ups )
	for (auto& itr : element_counts_not_added)
	{
		// if it is not in the final add then add it
		if (std::find(final_counts_to_add_before_scalers.begin(), final_counts_to_add_before_scalers.end(), itr.first) == final_counts_to_add_before_scalers.end())
		{
			QString val = QString(itr.first.c_str());
			m_imageViewWidget->addLabel(val);
		}
	}
	*/
	// add end of element list that are not elements
	for (auto& itr : final_counts_to_add_before_scalers)
	{
		if (img_data.count(itr) > 0)
		{
			_img_data[QString(itr.c_str())] = img_data.at(itr);
			QStandardItem* item0 = new QStandardItem(false);
			item0->setCheckable(true);
			item0->setCheckState(Qt::Unchecked);
			item0->setText(QString(itr.c_str()));
			_img_list_model->appendRow(item0);

			img_data.erase(itr);
		}
	}

	// add scalers in certain order
	for (auto& itr : scalers_to_add_first)
	{
		if (img_data.count(itr) > 0)
		{
			_img_data[QString(itr.c_str())] = img_data.at(itr);
			QStandardItem* item0 = new QStandardItem(false);
			item0->setCheckable(true);
			item0->setCheckState(Qt::Unchecked);
			item0->setText(QString(itr.c_str()));
			_img_list_model->appendRow(item0);

			img_data.erase(itr);
		}
	}

	// add rest of scalers
	for (auto& itr : img_data)
	{
		_img_data[QString(itr.first.c_str())] = img_data.at(itr.first);
		QStandardItem* item0 = new QStandardItem(false);
		item0->setCheckable(true);
		item0->setCheckState(Qt::Unchecked);
		item0->setText(QString(itr.first.c_str()));
		_img_list_model->appendRow(item0);
	}


	/* // any order
	for (auto& itr : img_data)
	{
		//_img_data[QString(itr.first.c_str())] = itr.second;
		QStandardItem* item0 = new QStandardItem(false);
		item0->setCheckable(true);
		item0->setCheckState(Qt::Unchecked);
		item0->setText(QString(itr.first.c_str()));
		_img_list_model->appendRow(item0);
	}
	*/
}

//---------------------------------------------------------------------------

QWidget* ImageSegRoiDialog::_createKMeansLayout()
{
	QVBoxLayout* layout = new QVBoxLayout();

	QLabel* label = new QLabel("Number of Features:");
	_km_nfeatures = new QLineEdit();
	_km_nfeatures->setValidator(new QIntValidator(0, 10, this));
	_km_nfeatures->setText("2");

	QHBoxLayout* hlayout = new QHBoxLayout();
	hlayout->addWidget(label);
	hlayout->addWidget(_km_nfeatures);
	layout->addItem(hlayout);

	label = new QLabel("Term Criteria:");
	_km_TermCriteria = new QComboBox();
	_km_TermCriteria->addItem("COUNT");
	_km_TermCriteria->addItem("EPS"); 
	_km_TermCriteria->addItem("COUNT + EPS");
	_km_TermCriteria->setCurrentIndex(2); // default to EPS

	hlayout = new QHBoxLayout();
	hlayout->addWidget(label);
	hlayout->addWidget(_km_TermCriteria);
	layout->addItem(hlayout);

	label = new QLabel("Centers:");
	_km_Centers = new QComboBox();
	_km_Centers->addItem("Random");
	_km_Centers->addItem("PP");
	_km_Centers->setCurrentIndex(0); // default to Random

	hlayout = new QHBoxLayout();
	hlayout->addWidget(label);
	hlayout->addWidget(_km_Centers);
	layout->addItem(hlayout);
	
	label = new QLabel("Attempts:");
	_km_attempts = new QLineEdit();
	_km_attempts->setValidator(new QIntValidator(0, 100, this));
	_km_attempts->setText("3");

	hlayout = new QHBoxLayout();
	hlayout->addWidget(label);
	hlayout->addWidget(_km_attempts);
	layout->addItem(hlayout);

	label = new QLabel("MAX_Iter");
	_km_le_MAX_ITER = new QLineEdit();
	_km_le_MAX_ITER->setValidator(new QIntValidator(0, 10000, this));
	_km_le_MAX_ITER->setText("10");

	hlayout = new QHBoxLayout();
	hlayout->addWidget(label);
	hlayout->addWidget(_km_le_MAX_ITER);
	layout->addItem(hlayout);

	label = new QLabel("Epsilon");
	_km_le_epsilon = new QLineEdit();
	_km_le_epsilon->setValidator(new QDoubleValidator());
	_km_le_epsilon->setText("1.0");

	hlayout = new QHBoxLayout();
	hlayout->addWidget(label);
	hlayout->addWidget(_km_le_epsilon);
	layout->addItem(hlayout);
	
	_runBtn = new QPushButton("Run");
	connect(_runBtn, &QPushButton::pressed, this, &ImageSegRoiDialog::onRun);
	layout->addWidget(_runBtn);

	QWidget* widget = new QWidget();
	widget->setLayout(layout);
	return widget;
}

//---------------------------------------------------------------------------

QWidget* ImageSegRoiDialog::_createRatioLayout()
{
	QVBoxLayout* layout = new QVBoxLayout();
	
	QLabel* label = new QLabel("Grid Ratio%:");
	_rat_percent = new QLineEdit();
	_rat_percent->setText("30");

	QHBoxLayout* hlayout = new QHBoxLayout();
	hlayout->addWidget(label);
	hlayout->addWidget(_rat_percent);
	layout->addItem(hlayout);

	label = new QLabel("Ratio to measurement:");
	_rat_measurement = new QLabel();
	_rat_measurement->setText("0.0");

	hlayout = new QHBoxLayout();
	hlayout->addWidget(label);
	hlayout->addWidget(_rat_measurement);
	layout->addItem(hlayout);

	_runBtn3 = new QPushButton("Run");
	connect(_runBtn3, &QPushButton::pressed, this, &ImageSegRoiDialog::onRun);
	layout->addWidget(_runBtn3);

	QWidget* widget = new QWidget();
	widget->setLayout(layout);
	return widget;
}

//---------------------------------------------------------------------------

QWidget* ImageSegRoiDialog::_createManualLayout()
{
	QHBoxLayout* hlayout;
	QVBoxLayout* layout = new QVBoxLayout();

	//_cb_selected_roi = new QComboBox();
	_manual_btn_add_roi = new QPushButton("New ROI");
	connect(_manual_btn_add_roi, &QPushButton::pressed, this, &ImageSegRoiDialog::onNewROI);

	_manual_invert_roi = new QPushButton("Invert Selection");
	connect(_manual_invert_roi, &QPushButton::pressed, this, &ImageSegRoiDialog::onInvertROI);


	hlayout = new QHBoxLayout();
	//hlayout->addWidget(new QLabel("Selected ROI"));
	//hlayout->addWidget(_cb_selected_roi);
	hlayout->addWidget(_manual_btn_add_roi);
	layout->addItem(hlayout);


	_manual_cb_action = new QComboBox();
	_manual_cb_action->addItem("Brush Add");
	_manual_cb_action->addItem("Brush Erase");
	_manual_cb_action->addItem("Polygon Add");
	_manual_cb_action->addItem("Polygon Erase");
	connect(_manual_cb_action, &QComboBox::currentTextChanged, this, &ImageSegRoiDialog::manualActionChanged);

	hlayout = new QHBoxLayout();
	hlayout->addWidget(new QLabel("Action:"));
	hlayout->addWidget(_manual_cb_action);
	layout->addItem(hlayout);

	_manual_sp_brush_size = new QSpinBox();
	_manual_sp_brush_size->setRange(1, 100);
	_manual_sp_brush_size->setSingleStep(1.0);
	_manual_sp_brush_size->setValue(1);
	connect(_manual_sp_brush_size, qOverload<int>(&QSpinBox::valueChanged), this, &ImageSegRoiDialog::updateCustomCursor);

	hlayout = new QHBoxLayout();
	hlayout->addWidget(new QLabel("Brush Size"));
	hlayout->addWidget(_manual_sp_brush_size);
	layout->addItem(hlayout);

	layout->addWidget(_manual_invert_roi);

	QWidget* widget = new QWidget();
	widget->setLayout(layout);
	return widget;
}

//---------------------------------------------------------------------------

QWidget* ImageSegRoiDialog::_createPlotOptionsLayout()
{
	QVBoxLayout* layout = new QVBoxLayout();

	_plot_ck_model_nnls = new QCheckBox("Model Per Pixel NNLS");
	_plot_ck_model_matrix = new QCheckBox("Model Per Pixel Matrix");
	_plot_ck_model_svd = new QCheckBox("Model Per Pixel SVD");
	
	layout->addWidget(_plot_ck_model_nnls);
	layout->addWidget(_plot_ck_model_matrix);
	layout->addWidget(_plot_ck_model_svd);

	QWidget* widget = new QWidget();
	widget->setLayout(layout);
	return widget;
}

//---------------------------------------------------------------------------

void ImageSegRoiDialog::createLayout()
{
	_techTabs = new QTabWidget();
	_techTabs->addTab(_layout_map[STR_KMEANS], STR_KMEANS);
	_techTabs->addTab(_layout_map[STR_RATIO], STR_RATIO);
	_techTabs->addTab(_layout_map[STR_MANUAL], STR_MANUAL);
	_techTabs->addTab(_layout_map[STR_PLOT_OPTIONS], STR_PLOT_OPTIONS);
	_techTabs->setEnabled(false);
	connect(_techTabs, &QTabWidget::currentChanged, this, &ImageSegRoiDialog::onTabChanged);

	_acceptBtn = new QPushButton("Accept");
	_plotBtn = new QPushButton("Plot");
	//_acceptBtn->setEnabled(false);
	_cancelBtn = new QPushButton("Cancel");
	connect(_acceptBtn, &QPushButton::pressed, this, &ImageSegRoiDialog::onAccept);
	connect(_plotBtn, &QPushButton::pressed, this, &ImageSegRoiDialog::onPlot);
	connect(_cancelBtn, &QPushButton::pressed, this, &ImageSegRoiDialog::onClose);

	_img_list_model = std::make_unique<QStandardItemModel>();
	_img_names_view = new QListView();
	_img_names_view->setModel(_img_list_model.get());
	_img_names_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
	_img_names_view->setSelectionMode(QAbstractItemView::ExtendedSelection);

	connect(_img_list_model.get(), &QStandardItemModel::itemChanged, this, &ImageSegRoiDialog::onImgSelection);

	_int_img_widget = new ImageSegWidget();
	_int_img_widget->setActionMode(gstar::DRAW_ACTION_MODES::OFF);
	// connect redraw for contrast
	connect(_int_img_widget, &ImageSegWidget::callRedraw, this, &ImageSegRoiDialog::onRedraw);

	_spectra_widget = new SpectraWidget();
	_spectra_widget->setSettingsBtnVisible(true);
	_spectra_widget->setResetBtnVisible(false);
	connect(_spectra_widget, &SpectraWidget::onSettingsDialog, this, &ImageSegRoiDialog::onPlotSettings);


	QVBoxLayout* mainLayout = new QVBoxLayout;
	QHBoxLayout* subLayout = new QHBoxLayout;
	QVBoxLayout *leftLayout = new QVBoxLayout;
	QHBoxLayout* optionLayout = new QHBoxLayout;
	QHBoxLayout* buttonLayout = new QHBoxLayout;

	_chk_normalize_sum = new QCheckBox("Normalize before summing");
	connect(_chk_normalize_sum, &QCheckBox::stateChanged, this, &ImageSegRoiDialog::onNormalizeChanged);

	optionLayout->addWidget(_chk_normalize_sum);

	buttonLayout->addWidget(_acceptBtn);
	buttonLayout->addWidget(_plotBtn);
	buttonLayout->addWidget(_cancelBtn);
	
	leftLayout->addWidget(_img_names_view);
	leftLayout->addItem(optionLayout);
	leftLayout->addWidget(_techTabs);
	leftLayout->addItem(buttonLayout);

	subLayout->addItem(leftLayout);

	_tab_widget = new QTabWidget(this);
	_tab_widget->addTab(_int_img_widget, QIcon(), "Image");
	_tab_widget->addTab(_spectra_widget, QIcon(), "Spectra");

	subLayout->addWidget(_tab_widget);
	
	_pb_pixels = new QProgressBar();
	_pb_rois = new QProgressBar();

	mainLayout->addItem(subLayout);
	mainLayout->addWidget(_pb_pixels);	
	mainLayout->addWidget(_pb_rois);	
	
	setLayout(mainLayout);

	setWindowTitle("ROI Image Segmentation");
}

//---------------------------------------------------------------------------

void ImageSegRoiDialog::setModel(std::shared_ptr<MapsH5Model> model)
{

	_model = model;

}

//---------------------------------------------------------------------------

void ImageSegRoiDialog::_run_kmeans()
{
	ArrayXXr<float> int_img;
	if (false == _get_img(int_img, _chk_normalize_sum->isChecked()))
	{
		// Nothing checked: int_img is 0x0 and the cv::Mat below would wrap a null pointer.
		QMessageBox::information(nullptr, "ImageSegROIDialog", "Select at least one image first.");
		return;
	}

	cv::KmeansFlags flags = cv::KMEANS_RANDOM_CENTERS;
	cv::TermCriteria crit;
	if (_km_TermCriteria->currentIndex() == 0)
	{
		crit.type = cv::TermCriteria::COUNT;
	}
	else if (_km_TermCriteria->currentIndex() == 1)
	{
		crit.type = cv::TermCriteria::EPS;
	}
	else if (_km_TermCriteria->currentIndex() == 2)
	{
		crit.type = cv::TermCriteria::COUNT | cv::TermCriteria::EPS;
	}
	crit.maxCount = _km_le_MAX_ITER->text().toInt();
	crit.epsilon = _km_le_epsilon->text().toDouble();
	int clusterCount = _km_nfeatures->text().toInt();
	int attempts = _km_attempts->text().toInt();

	if (_km_Centers->currentIndex() == 0)
	{
		flags = cv::KMEANS_RANDOM_CENTERS;
	}
	else if (_km_Centers->currentIndex() == 1)
	{
		flags = cv::KMEANS_PP_CENTERS;
	}

	cv::Mat labels, centers;
	
	cv::Mat data(int_img.rows() * int_img.cols(), 1, CV_32FC1, int_img.data());
	try
	{
		double compactness = cv::kmeans(data, clusterCount, labels, crit, attempts, flags, centers);
	}
	catch (std::exception& e)
	{
		QMessageBox::critical(nullptr, "ImageSegROIDialog Error", e.what());
		_acceptBtn->setEnabled(true);
		return;
	}
	cv::Mat new_labels = labels.reshape(1, int_img.rows());
	

	for (int i = 0; i < clusterCount; i++)
	{
		QColor color_data = _color_at(i);
		_next_color++;
		gstar::RoiMaskGraphicsItem* roi = new gstar::RoiMaskGraphicsItem(new_labels, i, color_data);
		_int_img_widget->addRoiMask(roi);
	}
}

//---------------------------------------------------------------------------

void ImageSegRoiDialog::_run_ratios()
{
	try
	{

		ArrayXXr<float> int_img;
		if (false == _get_img(int_img, _chk_normalize_sum->isChecked()))
		{
			throw std::invalid_argument("Select at least one image first.");
		}
		float perc = _rat_percent->text().toFloat();
		logI<<" height :"<<int_img.rows()<< "pheight: " <<int_img.rows() * perc <<" width : "<<int_img.cols()<<" pwidth : "<<int_img.cols() * perc<<"\n";


		if (perc <= 10.0f || perc > 50.0f)
		{
			throw std::invalid_argument("Percentage must be between 10 and 50.");
		}

		int max_idx = 0;
		// Get dimensions of the input array
		const int rows = static_cast<int>(int_img.rows());
		const int cols = static_cast<int>(int_img.cols());

		// Calculate the number of divisions along each axis using floor
		// e.g., 20% -> floor(100/20) = 5 divisions per axis
		// e.g., 30% -> floor(100/30) = 3 divisions per axis
		const int numDivisions = static_cast<int>(std::floor(100.0f / perc));

		if (numDivisions < 1)
		{
			throw std::invalid_argument("Percentage too large, results in less than 1 division.");
		}

		// Calculate the pixel size of each block along rows and cols
		// Using integer division to get block boundaries
		const int rowBlockSize = rows / numDivisions;
		const int colBlockSize = cols / numDivisions;

		if (rowBlockSize < 1 || colBlockSize < 1)
		{
			throw std::invalid_argument(
				"Image too small for the given percentage. "
				"Block size would be less than 1 pixel.");
		}

		// Create output cv::Mat with integer type to hold mask indices
		// Initialize to the last valid mask index to handle remainder pixels
		// (pixels that fall outside the even grid due to integer division)
		const int totalMasks = numDivisions * numDivisions;
		cv::Mat maskMat(rows, cols, CV_32S, cv::Scalar(totalMasks - 1));

		// Iterate over each block and assign the appropriate mask index
		for (int rowBlock = 0; rowBlock < numDivisions; ++rowBlock)
		{
			// Calculate pixel boundaries for this row block
			const int rowStart = rowBlock * rowBlockSize;
			const int rowEnd   = (rowBlock == numDivisions - 1) ? rows : rowStart + rowBlockSize;

			for (int colBlock = 0; colBlock < numDivisions; ++colBlock)
			{
				// Calculate pixel boundaries for this col block
				const int colStart = colBlock * colBlockSize;
				const int colEnd   = (colBlock == numDivisions - 1) ? cols : colStart + colBlockSize;

				// Calculate the mask index for this block (row-major ordering)
				const int maskIndex = rowBlock * numDivisions + colBlock;

				// Create a region of interest (ROI) for this block and fill with mask index
				cv::Mat roi = maskMat(cv::Range(rowStart, rowEnd), cv::Range(colStart, colEnd));
				roi.setTo(cv::Scalar(maskIndex));
				max_idx = std::max(max_idx, maskIndex);
			}
		}
	


		int totalROIs= max_idx +1;
		for (int i = 0; i < totalROIs; i++)
		{
			QColor color_data = _color_at(i);
			_next_color++;
			gstar::RoiMaskGraphicsItem* roi = new gstar::RoiMaskGraphicsItem(maskMat, i, color_data);
			_int_img_widget->addRoiMask(roi);
		}
		
	}
	catch(const std::exception& e)
	{
		logE << e.what() << '\n';
	}	
}

//---------------------------------------------------------------------------

void ImageSegRoiDialog::onRun()
{
	if (_int_img_widget->getROIsCount() > 0)
	{
		QMessageBox msgBox;
		msgBox.setText("Clear Current ROI's?");
		msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
		msgBox.setDefaultButton(QMessageBox::No);
		int ret = msgBox.exec();
		switch (ret) 
		{
			case QMessageBox::Yes:
				_int_img_widget->clearAllRoiMasks();
				break;
			default:
				break;
		}
	}

	#ifdef _BUILD_WITH_OPENCV
	if(_techTabs->currentIndex() == IDX_KMEANS) // KMEANS
	{
		_run_kmeans();	
	}
	else if(_techTabs->currentIndex() == IDX_RATIO) // Ratio
	{
		_run_ratios();
	
	}
	#endif
	_acceptBtn->setEnabled(true);
}

//---------------------------------------------------------------------------

void ImageSegRoiDialog::onAccept()
{
	// emit list of roi's
	emit onNewROIs(_int_img_widget->getAllROIs());
	close();
}

//---------------------------------------------------------------------------

void ImageSegRoiDialog::onPlot()
{	
	std::vector<gstar::RoiMaskGraphicsItem*> rois = _int_img_widget->getAllROIs();
	// Every ROI below is read under the HDF5 mutex - one lock per ROI, and one
	// per pixel in the model spectra path. A running per pixel or batch fit owns
	// that mutex for its whole duration, so decline rather than freeze the GUI.
	if (hdf5::busy_for_gui_thread())
	{
		logW << "HDF5 is busy with a running fit, can not plot ROI spectra right now\n";
		return;
	}
	if (_model != nullptr)
    {
		_tab_widget->setCurrentIndex(1);
		// Honor the current Y-axis preference (linear vs log10) rather than
		// whatever it was when this dialog was first constructed.
		_spectra_widget->set_log10(Preferences::inst()->getValue(STR_PFR_LOG_10).toBool());
		_spectra_widget->clearAllSpectra();
		data_struct::Params_Override<double>* po = _model->getParamOverride();
        if(po == nullptr)
        {
            return;
        }
		data_struct::Fit_Parameters<double> fit_params = po->fit_params;
		ArrayDr energy(0); 
		ArrayDr ev(0); 
		int i =	0;
		_pb_rois->setRange(0,rois.size()*2);
		_pb_rois->setValue(i);
		for(auto &itr : rois)
		{
			std::vector<std::pair<int, int>> pixel_list;
			itr->to_roi_vec(pixel_list);
			if (pixel_list.empty())
			{
				continue;
			}
			data_struct::Spectra<double> int_spectra;
			std::unordered_map<std::string, double> scaler_sum_map;
			hdf5::Lock hdf5_lock(hdf5::mutex());
			if (io::file::HDF5_IO::inst()->load_integrated_spectra_analyzed_h5_roi(_model->getFilePath().toStdString(), pixel_list, &int_spectra, scaler_sum_map))
			{
				if(ev.size() == 0)
				{
					data_struct::Range energy_range;
					energy_range.min = 0;
					energy_range.max = int_spectra.size() - 1;
					energy = ArrayDr::LinSpaced(energy_range.count(), energy_range.min, energy_range.max);
					ev = fit_params[STR_ENERGY_OFFSET].value + energy * fit_params[STR_ENERGY_SLOPE].value + pow(energy, 2.0) * fit_params[STR_ENERGY_QUADRATIC].value;
				}

				struct Map_ROI roi(itr->getName().toStdString(), itr->getColor(), itr->alphaValue(), pixel_list, _model->getDatasetName().toStdString(),  int_spectra, scaler_sum_map);

				_model->appendMapRoi(itr->getName().toStdString(), roi);
				QColor color = itr->getColor();
				_spectra_widget->append_spectra(itr->getName(), &int_spectra, &ev, &color);

				QStringList fittings;				
				if( _plot_ck_model_matrix->isChecked() )
				{
					fittings.push_back(QString(STR_FIT_GAUSS_MATRIX.c_str()));
				}
				if( _plot_ck_model_nnls->isChecked() )
				{
					fittings.push_back(QString(STR_FIT_NNLS.c_str()));
				}
				if( _plot_ck_model_svd->isChecked() )
				{
					fittings.push_back(QString(STR_FIT_SVD.c_str()));
				}
				for(auto f_itr : fittings)
				{
					QColor color = Qt::darkBlue;
					if(f_itr == QString(STR_FIT_NNLS.c_str()))
					{
						color = Qt::darkGreen;
					}
					else if (f_itr == QString(STR_FIT_SVD.c_str()))
					{
						color = Qt::magenta;
					}
					// create per pixel fitted spec for this roi and add it to spec widget
					ArrayDr roi_fitted_int_spec(int_spectra.size());
					roi_fitted_int_spec.setZero();
					_model_custom_spectra(f_itr.toStdString(), roi.pixel_list, &roi_fitted_int_spec);
					if(roi_fitted_int_spec.size() > 0 && roi_fitted_int_spec.maxCoeff() > 0)
					{
						QString fitted_name = QString(roi.name.c_str())+"_"+f_itr;
						_spectra_widget->append_spectra(fitted_name, &roi_fitted_int_spec, &ev, &color);
					}
					else
					{
						logW<<"Failed to model per pixel spectra fitting for roi "<<roi.name<<" "<<f_itr.toStdString()<<"\n";
					}
					i++;
					_pb_rois->setValue(i);
				}
			}
		}
		_pb_rois->setValue(rois.size()*2);
	}
}

//---------------------------------------------------------------------------

void ImageSegRoiDialog::onPlotSettings()
{
	SpectraWidgetSettingsDialog settings_dialog;
	settings_dialog.exec();
	if (settings_dialog.isAccepted())
	{
		_spectra_widget->set_log10(Preferences::inst()->getValue(STR_PFR_LOG_10).toBool());
		_spectra_widget->setBackgroundBlack(Preferences::inst()->getValue(STR_PFR_SPECTRA_BLACK_BG).toBool());
	}
}

//---------------------------------------------------------------------------

void ImageSegRoiDialog::onClose()
{
	clear_all_rois();
	clear_image();
	_techTabs->setEnabled(false);
	onFirst = true;
	close();
}

//---------------------------------------------------------------------------

void ImageSegRoiDialog::onNewROI()
{
	QColor color_data = _color_at(_next_color);
	ArrayXXr<float> int_img;
	if (_get_img(int_img, _chk_normalize_sum->isChecked()))
	{
		gstar::RoiMaskGraphicsItem* roi = new gstar::RoiMaskGraphicsItem(int_img.rows(), int_img.cols(), color_data);
		_int_img_widget->addRoiMask(roi);
		_next_color++;
	}
}

//---------------------------------------------------------------------------

void ImageSegRoiDialog::onInvertROI()
{
	_int_img_widget->invertSelectedRoiMask();
}

//---------------------------------------------------------------------------

void ImageSegRoiDialog::updateCustomCursor(int val)
{
	
	QPixmap pmap(val, val);
	if (_techTabs->currentIndex() == TAB_MANUAL)
	{
		if (_manual_cb_action->currentIndex() == ACTION_ADD)
		{
			_int_img_widget->setRoiBrushSize(val);
			pmap.fill(QColor(Qt::green));
			_int_img_widget->setActionMode(gstar::DRAW_ACTION_MODES::ADD_DRAW);
		}
		else if (_manual_cb_action->currentIndex() == ACTION_ERASE)
		{
			_int_img_widget->setRoiBrushSize(val);
			pmap.fill(QColor(Qt::red));
			_int_img_widget->setActionMode(gstar::DRAW_ACTION_MODES::ERASE_DRAW);
		}
		else if (_manual_cb_action->currentIndex() == ACTION_ADD_POLY)
		{
			_int_img_widget->setRoiBrushSize(0);
			pmap.fill(QColor(Qt::green));
			_int_img_widget->setActionMode(gstar::DRAW_ACTION_MODES::ADD_POLY);
		}
		else if (_manual_cb_action->currentIndex() == ACTION_ERASE_POLY)
		{
			_int_img_widget->setRoiBrushSize(0);
			pmap.fill(QColor(Qt::red));
			_int_img_widget->setActionMode(gstar::DRAW_ACTION_MODES::ERASE_POLY);
		}
	}
	//_int_img_widget->imageViewWidget()->customCursor(QCursor(pmap));
}

//---------------------------------------------------------------------------

void ImageSegRoiDialog::onTabChanged(int tab)
{
	if (tab == TAB_MANUAL)
	{
		int bs = _manual_sp_brush_size->value();
		updateCustomCursor(bs);
	}
	else
	{
		_int_img_widget->imageViewWidget()->clickCursor();
		_int_img_widget->setActionMode(gstar::DRAW_ACTION_MODES::OFF);
	}
}

//---------------------------------------------------------------------------

void ImageSegRoiDialog::manualActionChanged(QString)
{
	int bs = _manual_sp_brush_size->value();
	updateCustomCursor(bs);
}

//---------------------------------------------------------------------------

void ImageSegRoiDialog::clear_all_rois()
{
	//_int_img_widget->clearAllRoiMasks();
	_int_img_widget->deleteAllItems();
	//_cb_selected_roi->clear();
}

//---------------------------------------------------------------------------

void ImageSegRoiDialog::setColorMap(QVector<QRgb>* selected_colormap)
{
	_selected_colormap = selected_colormap;
}

//---------------------------------------------------------------------------

bool ImageSegRoiDialog::_get_img(ArrayXXr<float> &int_img, bool normalize)
{
	Eigen::Index expected_rows = 0;
	Eigen::Index expected_cols = 0;
	bool found_image = false;

	// Eigen's coefficient-wise addition requires identical dimensions, and its
	// min/max reductions are invalid for empty arrays. Validate all selected inputs
	// before touching the output so selection changes cannot terminate the process.
	for (int i = 0; i < _img_list_model->rowCount(); i++)
	{
		QStandardItem* item0 = _img_list_model->item(i);
		if (item0->checkState() == Qt::Checked && _img_data.count(item0->text()) > 0)
		{
			const ArrayXXr<float>& selected_img = _img_data.at(item0->text());
			if (selected_img.rows() == 0 || selected_img.cols() == 0)
			{
				logW << "Cannot segment empty image " << item0->text().toStdString() << "\n";
				return false;
			}
			if (false == found_image)
			{
				expected_rows = selected_img.rows();
				expected_cols = selected_img.cols();
				found_image = true;
			}
			else if (selected_img.rows() != expected_rows || selected_img.cols() != expected_cols)
			{
				logW << "Cannot combine segmentation images with different dimensions\n";
				return false;
			}
		}
	}

	if (false == found_image)
	{
		return false;
	}

	bool first = true;

	if (normalize)
	{
		float highCoef = 0.;
		ArrayXXr<float>* tmp_img;
		// go through and get max and min value  
		for (int i = 0; i < _img_list_model->rowCount(); i++)
		{
			QStandardItem* item0 = _img_list_model->item(i);
			if (item0->checkState() == Qt::Checked && _img_data.count(item0->text()) > 0)
			{
				tmp_img = &_img_data.at(item0->text());
				highCoef = std::max(tmp_img->maxCoeff(), highCoef);
			}
		}

		// go through and normalize before summing
		for (int i = 0; i < _img_list_model->rowCount(); i++)
		{
			QStandardItem* item0 = _img_list_model->item(i);
			if (item0->checkState() == Qt::Checked && _img_data.count(item0->text()) > 0)
			{
				ArrayXXr<float> norm_img = _img_data.at(item0->text());
				float localLow = norm_img.minCoeff();
				float localDiff = norm_img.maxCoeff() - localLow;

				if (localDiff > 0.f)
				{
					norm_img = norm_img.unaryExpr([localLow, localDiff, highCoef](float v) { return ((v - localLow) / localDiff) * highCoef; });
				}
				else
				{
					norm_img.setZero();
				}

				if (first)
				{
					int_img = norm_img;
					first = false;
				}
				else
				{
					int_img += norm_img;
				}
			}
		}
	}
	else
	{
		for (int i = 0; i < _img_list_model->rowCount(); i++)
		{
			QStandardItem* item0 = _img_list_model->item(i);
			if (item0->checkState() == Qt::Checked && _img_data.count(item0->text()) > 0)
			{
				if (first)
				{
					int_img = _img_data.at(item0->text());
					first = false;
				}
				else
				{
					int_img += _img_data.at(item0->text());
				}
			}
		}
	}
	return !first; 
}

//---------------------------------------------------------------------------
/*
std::vector<QImage> ImageSegRoiDialog::_generate_images(int num_images, cv::Mat& mat)
{
	std::vector<QImage> images;
	for (int i = 0; i < num_images; i++)
	{
		QImage image(mat.cols, mat.rows, QImage::Format_ARGB32);
		image.setColorTable(*_selected_colormap);
		images.emplace_back(image);
	}

	for (int row = 0; row < mat.rows; row++)
	{
		for (int col = 0; col < mat.cols; col++)
		{
			//first clamp the data to max min
			int idx = mat.at<int>(row, col);
			byte data = 255;
			images[idx].setPixel(col, row, (uint)data);
		}
	}
	return images;
}

//---------------------------------------------------------------------------

QImage ImageSegRoiDialog::_generate_sum_image(cv::Mat& mat, ArrayXXr<float>& bg_img, uchar alpha)
{

	QImage background = _generate_img(bg_img).convertToFormat(QImage::Format_ARGB32_Premultiplied);
	
	QImage overlay(mat.cols, mat.rows, QImage::Format_ARGB32);

	for (int row = 0; row < mat.rows; row++)
	{
		for (int col = 0; col < mat.cols; col++)
		{
			//first clamp the data to max min
			int color_idx = mat.at<int>(row, col);
			if (color_idx > _color_map.size())
			{
				color_idx = color_idx % _color_map.size();
			}
			QColor color_data = _color_map[color_idx];
			color_data.setAlpha(alpha);

			//QRgb val = background.pixel(col, row);
			//val = color_data.rgba();
			overlay.setPixel(col, row, color_data.rgba());
		}
	}

	QPainter p(&background);
	//p.setCompositionMode(QPainter::CompositionMode_SourceOver);
	p.setCompositionMode(QPainter::CompositionMode_Plus);
	//p.setCompositionMode(QPainter::CompositionMode_Exclusion);
	//p.setCompositionMode(QPainter::CompositionMode_DestinationIn);
	p.drawImage(0, 0, overlay);
	p.end();
	
	return background;
	
}
*/
//---------------------------------------------------------------------------


void ImageSegRoiDialog::onRedraw()
{
	onImgSelection(nullptr);
}

//---------------------------------------------------------------------------

void ImageSegRoiDialog::onNormalizeChanged(int a)
{
	onImgSelection(nullptr);
}

//---------------------------------------------------------------------------

void ImageSegRoiDialog::onImgSelection(QStandardItem* item) 
{
	ArrayXXr<float> int_img;
	bool is_checked = _get_img(int_img, _chk_normalize_sum->isChecked());

	_techTabs->setEnabled(is_checked);

	if (is_checked)
	{
		if (_selected_colormap == nullptr)
		{
			logW << "No colormap set, call setColorMap() before showing this dialog.\n";
			return;
		}
		_int_img_widget->setImageFromArray(int_img, *_selected_colormap, onFirst);
		onFirst = false;
	}
	else if (false == _image_size.isEmpty())
	{
		clear_image();
	}
}

//---------------------------------------------------------------------------

void ImageSegRoiDialog::clear_image()
{
	QImage image(_image_size, QImage::Format_ARGB32_Premultiplied);
	image.fill(QColor(Qt::gray));
	_int_img_widget->setPixMap(QPixmap::fromImage(image.convertToFormat(QImage::Format_RGB32)));
}

//---------------------------------------------------------------------------

void ImageSegRoiDialog::_model_custom_spectra(const std::string& analysis_name, const std::vector<std::pair<int, int>>& pixel_list, ArrayDr* spec)
{
    if(_model != nullptr)
    {
		_pb_pixels->setRange(0, pixel_list.size());
        fitting::models::Range energy_range;
        energy_range.min = 0;
        energy_range.max = spec->size() - 1;
        fitting::models::Gaussian_Model<double> gauss_model;
        const std::map<std::string, data_struct::ArrayXXr<float>>* scalers = _model->getScalers();
        //data_struct::Fit_Parameters<double> fit_params = _model->getFileFitParams();
        //data_struct::Fit_Element_Map_Dict<double> elements_to_model;
        
        data_struct::Params_Override<double>* po = _model->getParamOverride();
        if(po == nullptr)
        {
            return;
        }
        data_struct::Fit_Element_Map_Dict<double> elements_to_model = po->elements_to_fit;
		data_struct::Fit_Parameters<double> fit_params = po->fit_params;

        // elements_to_model starts as a copy of po's dict; its entries are shared_ptrs, so the
        // elements we add below are kept alive by the dict itself and po's entries are left
        // untouched when the dict goes out of scope.

        if(fit_params.size() == 0)
        {
            return;
        }
        if(scalers == nullptr)
        {
            return;
        }
		const data_struct::ArrayXXr<float>* elt_map;
        if(scalers->count(STR_ELT) == 0)
        {
			if(scalers->count(STR_ELT+"1") == 0) // legacy datasets store it as ELT1
			{
            	return;
			}
			else
			{
				elt_map = &scalers->at(STR_ELT+"1");
			}
        }
		else
		{
			elt_map = &scalers->at(STR_ELT);
		}
        
        if(false == fit_params.contains(STR_COHERENT_SCT_AMPLITUDE))
        {
            data_struct::Fit_Param<double> param(STR_COHERENT_SCT_AMPLITUDE, 1.0e-10);
            fit_params.add_parameter(param);
        }
        if(false == fit_params.contains(STR_COMPTON_AMPLITUDE))
        {
            data_struct::Fit_Param<double> param(STR_COMPTON_AMPLITUDE, 1.0e-10);
            fit_params.add_parameter(param);
        }
        data_struct::Fit_Count_Dict<float> fit_counts;
        if(_model->getAnalyzedCounts(analysis_name, fit_counts))
        {
			int i = 0;
			_pb_pixels->setValue(i);
            for(const auto & p_itr: pixel_list)
            {   		
                for(const auto &itr: fit_counts)
                {
                    if(elements_to_model.count(itr.first) == 0)
                    {
                        Element_Info<double>* eptr = Element_Info_Map<double>::inst()->get_element(itr.first);
                        if(eptr != nullptr)
                        {
                            auto em = std::make_shared<data_struct::Fit_Element_Map<double>>(itr.first, eptr);
                            em->init_energy_ratio_for_detector_element(data_struct::Element_Info_Map<double>::inst()->get_element("Si"), false, false); // don't know how to look up the detector element
                            elements_to_model[itr.first] = std::move(em);
                        }
                        else
                        {
                //            logW<<"Skipping "<<itr.first<<" since element info is nullptr\n";
                        }
                    }
                    
                    if(p_itr.first >= 0 && p_itr.second >= 0
                        && itr.second.rows() > p_itr.second && itr.second.cols() > p_itr.first
                        && elt_map->rows() > p_itr.second && elt_map->cols() > p_itr.first)
                    {
                        double value = static_cast<double>(itr.second(p_itr.second, p_itr.first));
                        if(value > 0.0)
                        {
                            // multiply by elt to convert counts/sec to counts
                            double elt = static_cast<double>((*elt_map)(p_itr.second, p_itr.first));
                            value *= elt;
                            value = log10(value);
                            if(false == std::isfinite(value))
                            {
                                value = -1.0;
                                logI<<itr.first<<" = "<<value<<"\n";
                            }
                        }
                        else 
                        {
                            value = -1.0;
                        }
                        
                        if(fit_params.contains(itr.first))
                        {
                            fit_params[itr.first].value = value;
                            //logI<<itr.first<<" : "<<value<<"\n";
                        }
                        else
                        {
                            if(elements_to_model.count(itr.first) > 0)
                            {
                                data_struct::Fit_Param<double> param(itr.first, value);
                                fit_params.add_parameter(param);

                            //logI<<itr.first<<" :: "<<value<<"\n";
                            }
                        }
                    }
                    else
                    {
                        logW<<"Pixel out of range!\n";
                        return;
                    }
                }
                
                /*
                data_struct::Spectra<double> single_spec(spec->size());
                fitting::routines::Matrix_Optimized_Fit_Routine<double> matrix_fit;
                gauss_model.update_fit_params_values(&fit_params);
                matrix_fit.initialize(&gauss_model, &elements_to_model,energy_range);
                matrix_fit.model_spectrum(&gauss_model, &fit_params, &energy_range, &single_spec);
                */

                data_struct::Spectra<double> single_spec = gauss_model.model_spectrum_mp(&fit_params, &elements_to_model, energy_range);
                
                // sum up results
                if(single_spec.size() == spec->size() && single_spec.maxCoeff() > 0.)
                {
                    ArrayDr int_spectra;
                    if(_model->load_pixel_spectra(p_itr, int_spectra))
                    {
                        ArrayDr spectra_background = snip_background<double>((data_struct::Spectra<double>*)&int_spectra,
                            fit_params[STR_ENERGY_OFFSET].value,
                            fit_params[STR_ENERGY_SLOPE].value,
                            fit_params[STR_ENERGY_QUADRATIC].value,
                            fit_params[STR_SNIP_WIDTH].value,
                            energy_range.min,
                            energy_range.max);

                        spectra_background = spectra_background.unaryExpr([](double v) { return (v > 0.0) ? v : 0.0; });
                        // No cast: (ArrayDr)single_spec builds a temporary copy, so the
                        // background was being added to something immediately discarded.
                        single_spec += spectra_background;
                    }
                    else
                    {
                         logW<<"Failed to load per pixel spectra at "<<p_itr.second<<" : "<<p_itr.first<<"\n";
                    } 
                    
                    (*spec) += (ArrayDr)single_spec;
                }
                else
                {
                    logW<<"Skipping "<<p_itr.first<<" : "<<p_itr.second<<" . Size = "<< single_spec.size()<<"\n";
                }
				i++;
				_pb_pixels->setValue(i);
            }
			_pb_pixels->setValue(pixel_list.size());
        }
    }
}


//---------------------------------------------------------------------------
