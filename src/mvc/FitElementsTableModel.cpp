/*-----------------------------------------------------------------------------
 * Copyright (c) 2014, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#include "FitElementsTableModel.h"
#include <QMessageBox>
#include <QBrush>
#include <QColor>
#include "preferences/Preferences.h"
// Reuse the element line-family colors so the table matches the spectra plot.
#include "mvc/SpectraWidget.h"

//---------------------------------------------------------------------------

FitElementsTableModel::FitElementsTableModel(std::string detector_element, QObject* parent) : QAbstractItemModel(parent)
{
    // Initialize header data
    m_headers[HEADERS::SYMBOL] = tr("Symbol");
    m_headers[HEADERS::COUNTS] = tr("Counts (10^Cnts)");
    m_headers[HEADERS::RATIO_MULTI] = tr("Multiplier");
    m_headers[HEADERS::RATIO] = tr("Ratio");
    m_headers[HEADERS::WIDTH_MULTI] = tr("Width Multiplier");
    _detector_element = detector_element;
    _is_log10 = Preferences::inst()->getValue(STR_PFR_LOG_10).toBool();
}

//---------------------------------------------------------------------------

FitElementsTableModel::~FitElementsTableModel()
{
    _nodes.clear();
    _row_indicies.clear();

}

//---------------------------------------------------------------------------
/*
void FitElementsTableModel::setFitParams(data_struct::Fit_Parameters fit_params)
{

    _fit_parameters = fit_params;
    _row_indicies.clear();
    _row_indicies = _fit_parameters.names_to_array();

    std::sort(_row_indicies.begin(), _row_indicies.end());

    QModelIndex topLeft = index(0, 0);
    QModelIndex bottomRight = index(_row_indicies.size()-1, NUM_PROPS-1);
    emit dataChanged(topLeft, bottomRight);
    emit layoutChanged();

}

void FitElementsTableModel::setDisplayHeaderMinMax(bool val)
{
    if(val)
    {

    }
    else
    {

    }
}
*/
//---------------------------------------------------------------------------

void FitElementsTableModel::update_counts_log10(bool is_log10)
{
    if(_is_log10 != is_log10)
    {
        _is_log10 = is_log10;
        for (auto& itr : _nodes)
        {
            TreeItem* node = itr.second.get();

            if (is_log10)
            {
                double val = node->itemData[COUNTS].toDouble();
                if (val != 0)
                {
                    node->itemData[COUNTS] = std::log10(val);
                }
                m_headers[HEADERS::COUNTS] = tr("Counts (10^Cnts)");
            }
            else
            {
                double val = node->itemData[COUNTS].toDouble();
                node->itemData[COUNTS] = std::pow(10, val);
                m_headers[HEADERS::COUNTS] = tr("Counts");
            }
        }
        QModelIndex topLeft = index(0, 0);
        QModelIndex bottomRight = index(_row_indicies.size() - 1, NUM_PROPS - 1);
        emit dataChanged(topLeft, bottomRight);
        emit layoutChanged();
    }
}

//---------------------------------------------------------------------------

data_struct::Fit_Element_Map_Dict<double> FitElementsTableModel::getElementsToFit()
{
	data_struct::Fit_Element_Map_Dict<double> elements_to_fit;
	for (auto& itr : _nodes)
	{
		TreeItem* node = itr.second.get();
		const std::shared_ptr<data_struct::Fit_Element_Map<double>>& element = node->element_data;
		elements_to_fit[element->full_name()] = element;
	}
	return elements_to_fit;
}

//---------------------------------------------------------------------------

data_struct::Fit_Parameters<double> FitElementsTableModel::getAsFitParams()
{
    data_struct::Fit_Parameters<double> fit_params;
    for(auto& itr : _nodes)
    {
        TreeItem* node = itr.second.get();
        const std::shared_ptr<data_struct::Fit_Element_Map<double>>& element = node->element_data;
        fit_params.add_parameter(data_struct::Fit_Param<double>(element->full_name(), 1.0e-10, 20.0, node->itemData[1].toDouble(), 0.0005, data_struct::E_Bound_Type::LIMITED_LO_HI));
    }
    return fit_params;
}

//---------------------------------------------------------------------------

void FitElementsTableModel::updateElementValues(data_struct::Fit_Parameters<double>*fit_params)
{

    for(auto& itr : _nodes)
    {
        TreeItem* node = itr.second.get();
        const std::shared_ptr<data_struct::Fit_Element_Map<double>>& element = node->element_data;
        if(fit_params->contains(element->full_name()))
        {
            node->itemData[1] = QVariant(fit_params->at(element->full_name()).value);
        }
    }

}

//---------------------------------------------------------------------------

int FitElementsTableModel::columnCount(const QModelIndex &parent) const
{
    if(parent.isValid())
    {
        return static_cast<TreeItem*>(parent.internalPointer())->itemData.count();
    }

    return NUM_PROPS+1;
}

//---------------------------------------------------------------------------

void FitElementsTableModel::updateFitElements(data_struct::Fit_Element_Map_Dict<double>* elements_to_fit)
{
    // Every TreeItem in _nodes is destroyed below, and the QModelIndexes this
    // model hands out carry a raw TreeItem* in internalPointer(). dataChanged
    // and layoutChanged do not invalidate those, so the attached
    // QItemSelectionModel kept persistent indexes pointing at freed items and
    // getElementByIndex() dereferenced them. A proper reset makes every view
    // and selection model drop what it holds.
    beginResetModel();

    _row_indicies.clear();
    _nodes.clear();

    // A null dict is a clear, not a no-op: callers pass null when the object
    // owning the dict is going away, and leaving the old rows up would keep
    // shared_ptrs and let the user act on a dataset that no longer exists.
    if(elements_to_fit != nullptr)
    {
        for(auto& itr : *elements_to_fit)
        {
            const std::shared_ptr<data_struct::Fit_Element_Map<double>>& element = itr.second;
            if(element == nullptr)
            {
                continue;
            }
            if(data_struct::Element_Info_Map<double>::inst()->contains(element->symbol()))
            {
                int idx = element->Z();
                const std::string el_name = element->full_name();
                int found_L = el_name.find("_L");
                int found_M = el_name.find("_M");
                const data_struct::Element_Info<double>* pileup = element->pileup_element();
                if(found_L > 0)
                {
                    idx += 1000;
                }
                else if(found_M > 0)
                {
                    idx += 2000;
                }
                else if(pileup != nullptr)
                {
                    idx += 3000 + pileup->number;
                }
                _nodes[idx] = std::make_unique<TreeItem>();
                _nodes[idx]->set_root(element);
                _row_indicies.push_back(idx);
            }
            else // custom roi sum
            {
                if(element->full_name() == STR_COMPTON_AMPLITUDE || element->full_name() == STR_COHERENT_SCT_AMPLITUDE)
                {
                    continue;
                }
                int idx = 90000;
                while(_nodes.count(idx) > 0)
                {
                    idx ++;
                }
                _nodes[idx] = std::make_unique<TreeItem>();
                _nodes[idx]->set_root(element);
                _row_indicies.push_back(idx);
            }
        }

        std::sort(_row_indicies.begin(), _row_indicies.end());
    }

    endResetModel();
}

//---------------------------------------------------------------------------

QString FitElementsTableModel::element_at_row(int row)
{
	if (row > 0 && row < _row_indicies.size())
	{
		int nidx = _row_indicies[row];
		TreeItem* node = _nodes[nidx].get();
		if (node != nullptr && node->element_data != nullptr)
		{
			return QString::fromStdString(node->element_data->full_name());
		}
	}
	return QString("");
}

//---------------------------------------------------------------------------

void FitElementsTableModel::appendElement(const std::shared_ptr<data_struct::Fit_Element_Map<double>>& element)
{
    if(element == nullptr)
    {
        return;
    }
    const bool is_known_element = data_struct::Element_Info_Map<double>::inst()->contains(element->symbol());
    // Checked before beginResetModel() so the early out cannot escape the reset.
    if(false == is_known_element)
    {
        if(element->full_name() == STR_COMPTON_AMPLITUDE || element->full_name() == STR_COHERENT_SCT_AMPLITUDE)
        {
            return;
        }
    }
    // The sort below reorders existing rows, so this is a structural change, not
    // a data change. dataChanged + an unpaired layoutChanged() left the
    // selection model holding its old (row, TreeItem*) pair while the rows moved
    // underneath it: selecting an element and then adding one that sorts before
    // it made Delete Element erase the right element from the dict but remove a
    // different row from the table. Same reasoning as updateFitElements().
    beginResetModel();
    if(is_known_element)
    {
        int idx = element->Z();
        const std::string el_name = element->full_name();
        int found_L = el_name.find("_L");
        int found_M = el_name.find("_M");
        const data_struct::Element_Info<double>* pileup = element->pileup_element();
        if(found_L > 0)
        {
            idx += 1000;
        }
        else if(found_M > 0)
        {
            idx += 2000;
        }
        else if(pileup != nullptr)
        {
            idx += 3000 + pileup->number;
        }
		if (_nodes.find(idx) == _nodes.end())
		{
			_nodes[idx] = std::make_unique<TreeItem>();
			_nodes[idx]->set_root(element);
			_row_indicies.push_back(idx);
		}
    }
    else // custom peak
    {
        int idx = 90000;
        while(_nodes.count(idx) > 0)
        {
            idx ++;
        }
        _nodes[idx] = std::make_unique<TreeItem>();
        _nodes[idx]->set_root(element);
        _row_indicies.push_back(idx);
    }
    std::sort(_row_indicies.begin(), _row_indicies.end());

    endResetModel();
}

//---------------------------------------------------------------------------

bool FitElementsTableModel::removeRows(int row, int count, const QModelIndex &parent)
{
	if (parent.isValid())
	{
		row = parent.row();
	}
    if(row < 0)
        return false;
    int rsize = _row_indicies.size();
    if(row < rsize)
    {
        beginRemoveRows(QModelIndex(), row, row);
        int z = _row_indicies[row];
        _row_indicies.erase(_row_indicies.begin()+row);
        _nodes.erase(z);
        endRemoveRows();
		return true;
    }
	return false;
    
    //QModelIndex topLeft = index(row, 0);
    //QModelIndex bottomRight = index(row, NUM_PROPS-1);
    //emit dataChanged(topLeft, bottomRight);
    //emit layoutChanged();

}

//---------------------------------------------------------------------------

void FitElementsTableModel::clearAll()
{

    // Remove all rows
    while (rowCount(QModelIndex()) > 0)
    {
        removeRows(0, 1);
    }

}

//---------------------------------------------------------------------------

QVariant FitElementsTableModel::data(const QModelIndex &index, int role) const
{

    // Mark unused
    Q_UNUSED(role);

    // Check valid index
    if (!index.isValid())
    {
        return QVariant();
    }

    if (role == Qt::DisplayRole || role == Qt::EditRole)
    {
        TreeItem* node = static_cast<TreeItem*>(index.internalPointer());
        if(node)
        {
            if(node->itemData.count() > index.column())
                return node->itemData.at(index.column());
        }
    }
    else if (role == Qt::BackgroundRole)
    {
        // Color the line-family (K/L/M sub-line) rows using the same colors the
        // SpectraWidget uses to draw those element lines, grouped by line family.
        TreeItem* node = static_cast<TreeItem*>(index.internalPointer());
        if (node != nullptr && node->is_line_row)
        {
            switch (node->ptype)
            {
            case data_struct::Element_Param_Type::Kb1_Line:
            case data_struct::Element_Param_Type::Kb2_Line:
                return QBrush(QColor::fromRgb(LINE_KB_R, LINE_KB_G, LINE_KB_B));
            case data_struct::Element_Param_Type::Ka1_Line:
            case data_struct::Element_Param_Type::Ka2_Line:
                return QBrush(QColor::fromRgb(LINE_KA_R, LINE_KA_G, LINE_KA_B));
            // L1
            case data_struct::Element_Param_Type::Lb3_Line:
            case data_struct::Element_Param_Type::Lb4_Line:
            case data_struct::Element_Param_Type::Lg2_Line:
            case data_struct::Element_Param_Type::Lg3_Line:
            case data_struct::Element_Param_Type::Lg4_Line:
                return QBrush(QColor::fromRgb(LINE_L1_R, LINE_L1_G, LINE_L1_B));
            // L2
            case data_struct::Element_Param_Type::Lb1_Line:
            case data_struct::Element_Param_Type::Lg1_Line:
            case data_struct::Element_Param_Type::Ln_Line:
                return QBrush(QColor::fromRgb(LINE_L2_R, LINE_L2_G, LINE_L2_B));
            // L3
            case data_struct::Element_Param_Type::La1_Line:
            case data_struct::Element_Param_Type::La2_Line:
            case data_struct::Element_Param_Type::Lb2_Line:
            case data_struct::Element_Param_Type::Ll_Line:
                return QBrush(QColor::fromRgb(LINE_L3_R, LINE_L3_G, LINE_L3_B));
            // M
            default:
                return QBrush(QColor::fromRgb(LINE_M_R, LINE_M_G, LINE_M_B));
            }
        }
    }
    /*
    // Check valid index
    if (index.row() >= _row_indicies.size() || index.row() < 0)
    {
        return QVariant();
    }

    int row = index.row();

    // Return values for display and edit roles
    if (role == Qt::DisplayRole || role == Qt::EditRole)
    {
        if(index.parent().isValid())
        {
            int Z = _row_indicies[index.parent().row()];
            data_struct::Fit_Element_Map *parentItem = _nodes.at(Z)->element_data;
            return QVariant(parentItem->energy_ratios().at(index.column()).energy );
        }
        else
        {
            int Z = _row_indicies[row];
            data_struct::Fit_Element_Map *childItem = _nodes.at(Z)->element_data;
            // Insert data
            if (index.column() == HEADERS::SYMBOL) return QString(childItem->full_name().c_str());
            else if (index.column() == HEADERS::CENTER) return QVariant(childItem->center());
            else if (index.column() == HEADERS::WIDTH) return QVariant(childItem->width());
            else if (index.column() == HEADERS::WIDTH_MULTI) return QVariant(childItem->width_multi());
            else if (index.column() == HEADERS::COUNTS) return QVariant(-10.0);
            else return QVariant();
        }
    }
*/

    // Return empty data
    return QVariant();

}

//---------------------------------------------------------------------------

Qt::ItemFlags FitElementsTableModel::flags(const QModelIndex &index) const
{

    // Check valid index
    if (!index.isValid())
    {
        return Qt::ItemIsSelectable;
    }

    TreeItem* node = static_cast<TreeItem*>(index.internalPointer());
    if(node->parentItem == nullptr)
    {
        if(index.column() == HEADERS::COUNTS)
            return Qt::ItemIsEnabled | Qt::ItemIsEditable | Qt::ItemIsSelectable;
    }
    else
    {
        //if(index.column() > 0 && node->props_editable)
        if (index.column() == HEADERS::RATIO_MULTI)
            return Qt::ItemIsEnabled | Qt::ItemIsEditable | Qt::ItemIsSelectable;
        if (index.column() == HEADERS::WIDTH_MULTI)
            return Qt::ItemIsEnabled | Qt::ItemIsEditable | Qt::ItemIsSelectable;
    }

    return Qt::ItemIsEnabled | Qt::ItemIsSelectable;
}

//---------------------------------------------------------------------------

QVariant FitElementsTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{

    // Check this is DisplayRole
    if (role != Qt::DisplayRole) return QVariant();

    // Horizontal headers
    if (orientation == Qt::Horizontal)
    {
        if(section > (NUM_PROPS-1))
        {
            return QVariant();
        }
        else
        {
            return m_headers[section];
        }
    }

    // Return empty data
    return QVariant();

}

//---------------------------------------------------------------------------

int FitElementsTableModel::rowCount(const QModelIndex &parent) const
{

    // Mark unused
    if(parent.isValid())
    {
        TreeItem* node = static_cast<TreeItem*>(parent.internalPointer());
        return node->childItems.size();
    }

    // Return number of rows
    return _row_indicies.size();

}

//---------------------------------------------------------------------------

QModelIndex FitElementsTableModel::index(int row, int column, const QModelIndex &parent) const
{
    if (!hasIndex(row, column, parent))
        return QModelIndex();

    if (!parent.isValid())
    {
        int Z = _row_indicies[row];
		if (_nodes.find(Z) != _nodes.end())
		{
			TreeItem *childItem = _nodes.at(Z).get();
			return createIndex(row, column, childItem);
		}
		else
		{
			return QModelIndex();
		}
    }
    else
    {
        TreeItem* node = static_cast<TreeItem*>(parent.internalPointer());
        if(node && node->childItems.size() > row)
        {
            TreeItem* childNode = node->childItems.at(row).get();
            if(childNode)
            {
                return createIndex(row, column, childNode);
            }
        }
    }

    return QModelIndex();
}

//---------------------------------------------------------------------------

bool FitElementsTableModel::getElementByIndex(QModelIndex index, data_struct::Fit_Element_Map<double>** out_element, QString &out_name, bool &is_parent) const
{
    if (index.isValid())
    {
        is_parent = true;
        TreeItem *childItem = static_cast<TreeItem*>(index.internalPointer());
        if( childItem->itemData.size() > 0)
        {
            out_name = childItem->itemData[0].toString();
        }
        while(childItem->parentItem != nullptr)
        {
            childItem = childItem->parentItem;
            is_parent = false;
        }
        *out_element = childItem->element_data.get();
        return true;
    }
    return false;
}

//---------------------------------------------------------------------------

QModelIndex FitElementsTableModel::parent(const QModelIndex &index) const
{
    if (!index.isValid())
        return QModelIndex();

    TreeItem *childItem = static_cast<TreeItem*>(index.internalPointer());
    if(childItem == nullptr)
       return QModelIndex();
    TreeItem *parentItem = childItem->parentItem;

    if (parentItem == nullptr)
        return QModelIndex();

	int row = -1;
	for (auto& itr : _nodes)
	{
		if (itr.second.get() == parentItem)
		{
			for (int j=0; j< _row_indicies.size(); j++)
			{
				if (_row_indicies[j] == itr.first)
				{
					row = j;
					break;
				}
			}
		}

	}
    //int row = childItem->childNumber();
    return createIndex(row, 0, parentItem);
}

//---------------------------------------------------------------------------

bool FitElementsTableModel::setData(const QModelIndex &index,
                                  const QVariant &value,
                                  int role)
{

    // Mark unused
    Q_UNUSED(role);


    // Check for valid index
    if (index.isValid() == false)
    {
        return false;
    }

    TreeItem* node = static_cast<TreeItem*>(index.internalPointer());
    if(node->parentItem == nullptr)
    {
        if(index.column() == HEADERS::COUNTS)
        {
            bool ok = false;
            double dval = value.toDouble(&ok);
            QVariant new_value = value;
            if (false == ok)
            {
                QMessageBox::warning(nullptr, "Could not convert to double", "Could not convert your value to a double.");
                return false;
            }
            if (_is_log10)
            {
                if (dval > 20)
                {
                    QMessageBox::warning(nullptr, "Value too large", "Value is too large and will create NaN/Inf. Use range -10 : 20 .");
                    return false;
                }
                else if (dval < -10)
                {
                    new_value = QVariant(-11);
                }
            }
            else
            {
                if (dval > 1.0e20)
                {
                    QMessageBox::warning(nullptr, "Value too large", "Value is too large and will create NaN/Inf. Use range 1.0e-10 : 1.0e20 .");
                    return false;
                }
                else if (dval < 1.0e-10)
                {
                    new_value = QVariant(0);
                }
            }
            node->itemData[1] = new_value;
        }
    }
    else
    {
        if(index.column() > 0 && node->props_editable)
        {
            if(node->itemData.count() > index.column())
            {
                if (index.column() == RATIO_MULTI)
                {
                    node->itemData[index.column()] = value;
                    if (node->parentItem != nullptr)
                    {
                        if (node->parentItem->element_data != nullptr)
                        {
                            node->parentItem->element_data->set_custom_multiply_ratio(index.row(), value.toDouble());
                            node->parentItem->element_data->init_energy_ratio_for_detector_element(data_struct::Element_Info_Map<double>::inst()->get_element(_detector_element), false, false, _incident_energy());
                            auto ratio_vec = node->parentItem->element_data->energy_ratios();
                            if (index.row() > 0 && index.row() < ratio_vec.size())
                            {
                                node->itemData[RATIO] = QVariant(ratio_vec[index.row()].ratio);
                            }
                            emit (braching_ratio_changed(node->parentItem->element_data.get()));
                        }
                    }
                }
                if (index.column() == WIDTH_MULTI)
                {
                    node->itemData[index.column()] = value;
                    if (node->parentItem != nullptr)
                    {
                        // set all Shell lines to same width
                        for (auto& itr: node->parentItem->childItems)
                        {
                            if(itr != nullptr)
                            {
                                itr->itemData[index.column()] = value;
                            }
                        }
                        if (node->parentItem->element_data != nullptr)
                        {
                            node->parentItem->element_data->set_width_multi(value.toDouble());
                            node->parentItem->element_data->init_energy_ratio_for_detector_element(data_struct::Element_Info_Map<double>::inst()->get_element(_detector_element), false, false, _incident_energy());
                            emit (width_multi_changed(node->parentItem->element_data.get(), node->itemData[SYMBOL].toString()) );
                        }
                    }
                }
            }
        }
    }
    // Emit dataChanged signal
    emit(dataChanged(index, index));

    // Return true
    return true;

}

//---------------------------------------------------------------------------

bool FitElementsTableModel::setHeaderData(int section, Qt::Orientation orientation, const QVariant &value, int role)
{

    // Mark unused
    Q_UNUSED(role);

    // Check for horizontal orientation
    if (orientation != Qt::Horizontal)
    {
        return false;
    }

    // Assign headers
    if (section < NUM_PROPS)
    {
        m_headers[section] = value.toString();
    }
    else
    {
        return false;
    }

    // Return true
    return true;

}

//---------------------------------------------------------------------------





