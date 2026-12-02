//-----------------------------------------------------------------------------
 // Copyright (c) 2024, UChicago Argonne, LLC
 // See LICENSE file.
 //---------------------------------------------------------------------------

#ifndef ScanQueueTableModel_H
#define ScanQueueTableModel_H

//---------------------------------------------------------------------------

#include <QAbstractTableModel>
#include "mvc/BlueskyPlan.h"
#include <QMimeData>
#include <QIODevice>
#include <QColor>
#include <QDateTime>
#include "preferences/Preferences.h"

//---------------------------------------------------------------------------
//---------------------------------------------------------------------------

class ScanQueueTableModel : public QAbstractTableModel 
{

    Q_OBJECT

public:
    ScanQueueTableModel(QObject* parent = nullptr) : QAbstractTableModel(parent) 
    {
        _headers = "Type";
        _decimalPreci = Preferences::inst()->getValue(STR_PRF_DecimalPrecision).toInt();
        _last_finished_idx = 0;
        _has_running_plan = false;
    }

    //---------------------------------------------------------------------------
    
    int rowCount(const QModelIndex& parent = QModelIndex()) const override 
    {
        return _data.size();
    }

    //---------------------------------------------------------------------------

    int columnCount(const QModelIndex& parent = QModelIndex()) const override 
    {
        if(_data.size() > 0)
        {
            return _data.at(0).parameters.size() + 6; // +1 for scan type, + 5 for results
        }
        return 4; 
    }
  
    //---------------------------------------------------------------------------

    void clear()
    {
        _data.clear();
    }

    //---------------------------------------------------------------------------

    bool item(int row, BlueskyPlan& plan) const
    {
        if (row < 0 || row >= static_cast<int>(_data.size()))
        {
            return false;
        }
        plan = _data[row];
        return true;
    }

    //---------------------------------------------------------------------------

    Qt::DropActions supportedDropActions() const override
    {
        return Qt::MoveAction;
    }

    //---------------------------------------------------------------------------

    bool dropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column, const QModelIndex &parent) override 
    {
        if (action == Qt::IgnoreAction)
        {
            return true;
        }
        if(data != nullptr)
        {
            if( data->hasFormat("application/x-qabstractitemmodeldatalist") )
            {
                QByteArray bytes=data->data("application/x-qabstractitemmodeldatalist");
                QDataStream stream(&bytes,QIODevice::QIODevice::ReadOnly);
                int srow, scol;
                QMap<int,  QVariant> roleDataMap;
                stream >> srow >> scol >> roleDataMap;
                const int source_row = srow - _last_finished_idx;
                const int destination_row = parent.row() - _last_finished_idx;
                if (source_row < 0 || destination_row < 0)
                {
                    return false;
                }
                emit moveScanRow(source_row, destination_row);
            }
            
        }
        return QAbstractTableModel::dropMimeData(data, action, row, 0, parent);
    }

    //---------------------------------------------------------------------------

    bool moveRows(const QModelIndex &srcParent, int srcRow, int count, const QModelIndex &dstParent, int dstChild) override
    {
        /*beginMoveRows(QModelIndex(), srcRow, srcRow + count - 1, QModelIndex(), dstChild);
        for(int i = 0; i<count; ++i) 
        {
            m_data.insert(dstChild + i, m_data[srcRow]);
            int removeIndex = dstChild > srcRow ? srcRow : srcRow+1;
            m_data.removeAt(removeIndex);
        }
        endMoveRows();
        */
        const int source_row = srcParent.row() - _last_finished_idx;
        const int destination_row = dstParent.row() - _last_finished_idx;
        if (source_row < 0 || destination_row < 0)
        {
            return false;
        }
        emit moveScanRow(source_row, destination_row);
        return true;
    }

    //---------------------------------------------------------------------------

    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override 
    {
        if (!index.isValid() || index.row() < 0 || index.row() >= _data.size())
        {
            return QVariant();
        }

        const BlueskyPlan& rowData = _data[index.row()];

        int section = index.column();
        int header_size = _data[0].parameters.size();
        int parms_size = rowData.parameters.size();
        
        if(section < 0 || section > header_size + 5)
        {
            return QVariant();
        }

        if (role == Qt::DisplayRole) 
        {
            if(section == 0)
            {
                return rowData.type;
            }
            else if(section == (header_size + 1))
            {
                return rowData.filename;
            }
            else if(section == (header_size + 2))
            {
                return rowData.result.exit_status;
            }
            else if(section == (header_size + 3))
            {
                if(rowData.result.time_start == 0.0)
                {
                    return " ";
                }
                QDateTime dateTime = QDateTime::fromSecsSinceEpoch(rowData.result.time_start, Qt::UTC);
                return dateTime.toString("yyyy-MM-dd hh:mm:ss");
            }
            else if(section == (header_size + 4))
            {
                if(rowData.result.time_stop == 0.0)
                {
                    return " ";
                }
                QDateTime dateTime = QDateTime::fromSecsSinceEpoch(rowData.result.time_stop, Qt::UTC);
                return dateTime.toString("yyyy-MM-dd hh:mm:ss");
            }
            else if(section == (header_size + 5))
            {
                return rowData.result.msg;
            }
            else
            {
                section = section - 1; // reset to 0 based
                if(section > -1 && section < parms_size)
                {
                    if(rowData.parameters.at(section).kind == BlueskyParamType::Double)
                    {
                        double d1 = rowData.parameters.at(section).default_val.toDouble();
                        return QString::number(d1, 'f', _decimalPreci);
                    }
                    return rowData.parameters.at(section).default_val;
                }
            }
        }
        else if (role == Qt::BackgroundRole)
        {
            if(_data.at(index.row()).result.exit_status.length() > 0)
            {
                return QColor(Qt::darkGray);
            }
            else if(_data.at(index.row()).result.time_start > 0.0)
            {
                return QColor(Qt::darkGreen);
            }
        }
        else if (role == Qt::EditRole)
        {
            section = section - 1;
            if(section >= 0 && section < parms_size)
            {
                return rowData.parameters.at(section).default_val;
            }
        }
        else if (role == Qt::ToolTipRole)
        {
            section = section - 1;
            if(section >= 0 && section < parms_size)
            {
                return rowData.parameters.at(section).name;
            }
        }
        return QVariant();
    }
    
    //---------------------------------------------------------------------------

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override
    {
        // Check this is DisplayRole
        if (role != Qt::DisplayRole) return QVariant();

        // Horizontal headers
        if (orientation == Qt::Horizontal)
        {
            if(section == 0)
            {
                return _headers;
            }
            else if (section > 0)
            {
                if(_data.size() > 0)
                {
                    const BlueskyPlan& rowData = _data[0];
                    int parms_size = rowData.parameters.size();

                    if(section == (parms_size + 1))
                    {
                        return "filename";
                    }
                    else if(section == (parms_size + 2))
                    {
                        return "exit_status";
                    }
                    else if(section == (parms_size + 3))
                    {
                        return "time_start";
                    }
                    else if(section == (parms_size + 4))
                    {
                        return "time_stop";
                    }
                    else if(section == (parms_size + 5))
                    {
                        return "msg";
                    }
                    else if ((section -1) < parms_size ) 
                    {
                        return rowData.parameters.at(section-1).name;
                    }
                }
                return QVariant(" ");
            }
        }

        // Return empty data
        return QVariant();
    }
    
    //---------------------------------------------------------------------------

    Qt::ItemFlags flags(const QModelIndex &index) const override
    {
        if (!index.isValid())
        {
            return Qt::NoItemFlags;
        }
        
        if(index.row() >= 0 && index.row() < (int)_data.size())
        {
            if(_data.at(index.row()).result.exit_status.length() > 0)
            {
                return  Qt::ItemIsEnabled | Qt::ItemIsSelectable;
            }
        }

        // The running plan sits in the row just before the queue and has no
        // exit_status yet, so the check above lets it through. It is not in the
        // server's queue and must not be moved, renamed or removed.
        if(_has_running_plan && index.row() == _last_finished_idx - 1)
        {
            return Qt::ItemIsEnabled | Qt::ItemIsSelectable;
        }

        if(index.column() == 0)
        {
            return Qt::ItemIsEditable | Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled;
        }
        return Qt::ItemIsEditable | Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    }
    
    //---------------------------------------------------------------------------

    void setAllData(std::vector<BlueskyPlan> &finished_plans, std::vector<BlueskyPlan> &queued_plans, BlueskyPlan &running_plan)
    {
        // Everything that converts a view row into a QServer queue position does
        // row - get_finished_idx(). The running plan occupies a row of its own
        // between the finished and queued blocks but is NOT part of the server's
        // "items" queue, so it has to be counted here or every position is off
        // by one while a scan is running.
        _last_finished_idx = finished_plans.size();
        _has_running_plan = (running_plan.type.length() > 0);
        if(_has_running_plan)
        {
            _last_finished_idx++;
        }
        beginResetModel();
        _data.clear();
        for(auto itr : finished_plans)
        {
            _data.push_back(itr);
        }
        if(running_plan.type.length() > 0)
        {
            _data.push_back(running_plan);
        }
        for(auto itr : queued_plans)
        {
            _data.push_back(itr);
        }
        // update filenames prop
        for(auto &itr : _data)
        {
            if(_uuid_to_filename_map.count(itr.uuid) > 0)
            {
                itr.filename = _uuid_to_filename_map.at(itr.uuid);
            }
        }
        endResetModel();
    }

    //---------------------------------------------------------------------------

    bool setData(const QModelIndex& index, const QVariant& value, int role) override
    {
        if (role == Qt::EditRole && index.isValid())
        {
            if( index.row() < _data.size() && index.column() != 0)
            {
                int idx = 1;
                for (auto &itr : _data[index.row()].parameters)
                {
                    if(idx == index.column() && value.toString().length() >0)
                    {
                        // this will be refreshed from qserver
                        if(itr.kind == BlueskyParamType::Bool)
                        {
                            QString sVal = value.toString().toLower();
                            if(sVal == "1" || sVal == "true")
                            {
                                itr.default_val = "True";
                            }
                            else if (sVal == "0" || sVal == "false")
                            {
                                itr.default_val = "False";
                            }
                            else
                            {
                                return false;
                            }
                        }
                        else
                        {
                            itr.default_val = value.toString();
                        }
                        emit planChanged(_data.at(index.row()));
                        return false; // return false to make sure we get this value from qserver 
                    }
                    idx ++;
                }   
            }
        }
        return false;

    }
    
    //---------------------------------------------------------------------------

    void setRunningPlanMetaData(const QString& filename)
    {
        for(auto &itr : _data)
        {
            // find running scan
            if(itr.result.exit_status.length() == 0 && itr.result.time_start > 0.0)
            {
                itr.filename = filename;
                _uuid_to_filename_map[itr.uuid] = filename;
                emit scanFileNameChanged(itr.uuid, filename);
                break;
            }
        }
    }
    //---------------------------------------------------------------------------

    const int get_finished_idx() {return _last_finished_idx;}

    //---------------------------------------------------------------------------

    const std::map<QString, QString>& get_uuid_links() {return  _uuid_to_filename_map;}

    //---------------------------------------------------------------------------

signals:

    void moveScanRow(int, int);

    void planChanged(BlueskyPlan&);  

    void scanFileNameChanged(QString, QString);

private:
    int _last_finished_idx;

    // True when _data holds a running-plan row between the finished and queued
    // blocks. Used by flags() to keep that row out of move/remove/edit.
    bool _has_running_plan;

    std::vector<BlueskyPlan> _data;

    std::map<QString, QString> _uuid_to_filename_map;

    QString _headers;

    int _decimalPreci;
};


//---------------------------------------------------------------------------

#endif /* ScanQueueTableModel.h */

//---------------------------------------------------------------------------
