/*-----------------------------------------------------------------------------
 * Copyright (c) 2021, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#include "gstar/ContrastDialog.h"

using namespace gstar;
//---------------------------------------------------------------------------

ContrastDialog::ContrastDialog(QWidget* parent) : QDialog(parent)
{

	_historgram_widget = new QWidget(this);
	_historgram_widget->setMinimumSize(250, 50);
	_historgram = new HistogramPlot(_historgram_widget);

	_min_max_slider = new MinMaxSlider(false);
	connect(_min_max_slider, &MinMaxSlider::min_max_val_changed, this, &ContrastDialog::min_max_updated);
	QVBoxLayout* layout = new QVBoxLayout();

	QHBoxLayout* hbox = new QHBoxLayout();
	_btn_accept = new QPushButton("Accept");
	// clicked, not pressed: pressed fires on mouse-down with no press/release
	// pairing, so a press-drag-release or a stray double-click re-runs
	// on_accepted(), which drives a full map regeneration before the dialog hides.
	connect(_btn_accept, &QPushButton::clicked, this, &ContrastDialog::on_accepted);
	_btn_cancel = new QPushButton("Cancel");
	connect(_btn_cancel, &QPushButton::clicked, this, &ContrastDialog::on_rejected);
	hbox->addWidget(_btn_accept);
	hbox->addWidget(_btn_cancel);

	layout->addWidget(_historgram_widget);
	layout->addWidget(_min_max_slider);
	layout->addItem(hbox);
	
	setLayout(layout);

	_btn_accept->setAutoDefault(false);
	_btn_cancel->setAutoDefault(false);

}

//---------------------------------------------------------------------------

ContrastDialog::~ContrastDialog()
{

}

//---------------------------------------------------------------------------

void ContrastDialog::set_array(const data_struct::ArrayXXr<float>* arr)
{
	if (arr != nullptr && arr->rows() > 0 && arr->cols() > 0)
	{
		_arr = arr;
		_min_max_slider->setMinMax(_arr->minCoeff(), _arr->maxCoeff());

		data_struct::ArrayTr<float> pts;
		int h = arr->rows();
		int w = arr->cols();
		int t = arr->size();
		pts.resize(t);
		int s = 0;
		for (int i = 0; i < h; i++)
		{
			for (int j = 0; j < w; j++)
			{
				pts(s) = ((*arr)(i, j));
				s++;
			}
		}
		_historgram->updatePoints(pts);
	}
}

//---------------------------------------------------------------------------

void ContrastDialog::min_max_updated(bool redraw)
{
	float minPerc = 0;
	float maxPerc = 1.0;
	float minCoef = 0;
	float maxCoef = 100;
	_min_max_slider->getUserMinMax(minCoef, maxCoef, minPerc, maxPerc);
	_historgram->set_min_max_lines(minCoef, maxCoef);
	_historgram_widget->update();
	emit on_min_max_update(minCoef, maxCoef, minPerc, maxPerc, redraw);
}

//---------------------------------------------------------------------------

void ContrastDialog::on_accepted()
{
	min_max_updated(true);
	QDialog::accept();
}

//---------------------------------------------------------------------------

void ContrastDialog::on_rejected()
{
	QDialog::reject();
}

//---------------------------------------------------------------------------
