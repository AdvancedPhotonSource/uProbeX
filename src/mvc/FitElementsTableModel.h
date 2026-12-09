/*-----------------------------------------------------------------------------
 * Copyright (c) 2014, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#ifndef FitElementsTableModel_H_
#define FitElementsTableModel_H_

#include <algorithm>
#include <functional>
#include <memory>
#include <QAbstractTableModel>
#include <QList>
#include <QModelIndex>
#include <QVariant>
#include "data_struct/fit_element_map.h"

//---------------------------------------------------------------------------

/**
 * @brief model to control the solver table
 */
class FitElementsTableModel
: public QAbstractItemModel
{

   Q_OBJECT

public:

   /**
    * Properties corresponding to columns in table.
    */
   enum HEADERS {
      SYMBOL,
      COUNTS,
      RATIO_MULTI,
      RATIO,
      WIDTH_MULTI,
      NUM_PROPS
   };

   /**
    * Constructor
    *
    * @param parent - parent Qt widget
    */
   FitElementsTableModel(std::string detector_element, QObject* parent = 0);

   ~FitElementsTableModel();

   /**
    * @brief Supply the incident beam energy used when recomputing energy ratios.
    *
    * Asked for on each use rather than cached, since the user can edit
    * COHERENT_SCT_ENERGY in the fit parameters table between two edits here. Only
    * consulted when the xraylib branching ratio preference is on; the
    * xrf_library.csv ratios are energy independent.
    */
   void setIncidentEnergyProvider(std::function<double()> provider) { _incident_energy_provider = std::move(provider); }

   //void setDisplayHeaderMinMax(bool val);
   
   data_struct::Fit_Element_Map_Dict<double> getElementsToFit();

   data_struct::Fit_Parameters<double> getAsFitParams();

   void updateFitElements(data_struct::Fit_Element_Map_Dict<double>* elements_to_fit);

   void updateElementValues(data_struct::Fit_Parameters<double>*fit_params);

   bool getElementByIndex(QModelIndex index, data_struct::Fit_Element_Map<double>** out_element, QString &out_name, bool &is_parent) const;

   /**
    * @brief Clear all
    */
   void clearAll();

   /**
    * @brief Reimplemented from QAbstractItemModel. See Qt documentation.
    */
   int columnCount(const QModelIndex &parent) const override;

   /**
   * @brief Get element name at row 
   */
   QString element_at_row(int row);

   /**
    * @brief Reimplemented from QAbstractItemModel. See Qt documentation.
    */
   QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;

   /**
    * @brief Reimplemented from QAbstractItemModel. See Qt documentation.
    */
   Qt::ItemFlags flags(const QModelIndex &index) const override;


   /**
    * @brief Reimplemented from QAbstractItemModel. See Qt documentation.
    */
   QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

   /**
    * @brief Reimplemented from QAbstractItemModel. See Qt documentation.
    */
   /*bool insertRows(int row, int count,
                   const QModelIndex& parent = QModelIndex());*/

   QModelIndex index(int row, int column, const QModelIndex &parent = QModelIndex()) const override;

   QModelIndex parent(const QModelIndex &index) const override;

   /**
    * @brief Reimplemented from QAbstractItemModel. See Qt documentation.
    */
   bool removeRows(int row, int count, const QModelIndex& parent = QModelIndex()) override;

   /**
    * @brief Reimplemented from QAbstractItemModel. See Qt documentation.
    */
   int rowCount(const QModelIndex &parent) const override;

   /**
    * @brief Reimplemented from QAbstractItemModel. See Qt documentation.
    */
   bool setData(const QModelIndex &index, const QVariant &value, int role = Qt::EditRole) override;

   /**
    * @brief Reimplemented from QAbstractItemModel. See Qt documentation.
    */
   bool setHeaderData(int section, Qt::Orientation orientation, const QVariant &value, int role = Qt::EditRole) override;

   void appendElement(const std::shared_ptr<data_struct::Fit_Element_Map<double>>& element);

signals:
   void braching_ratio_changed(data_struct::Fit_Element_Map<double>* element);

   void width_multi_changed(data_struct::Fit_Element_Map<double>* element, const QString&);

public slots:
   void update_counts_log10(bool is_log10);

private:

   class TreeItem
   {
   public:
       explicit TreeItem(TreeItem *parent = nullptr, bool editable = false)
       {
           element_data = nullptr;
           parentItem = parent;
           props_editable = editable;
           is_line_row = false;
           ptype = data_struct::Element_Param_Type::Ka1_Line;
       }
       ~TreeItem()
       {
       }

       void set_root(const std::shared_ptr<data_struct::Fit_Element_Map<double>>& element)
       {
           element_data = element;
           parentItem = nullptr;
           if(element == nullptr)
               return;

           std::string symb = element->full_name();
           //symbol
           itemData.push_back(QVariant(symb.c_str()));
           //count
           itemData.push_back(QVariant(0.0));
           itemData.push_back(QVariant(" "));
           itemData.push_back(QVariant(" "));
           itemData.push_back(QVariant(" "));

           /*
           child = new TreeItem(this);
           child->itemData.push_back(QVariant("Center"));
           child->itemData.push_back(QVariant(element->center()));
           childItems.push_back(child);

           child = new TreeItem(this);
           child->itemData.push_back(QVariant("Width"));
           child->itemData.push_back(QVariant(element->width()));
           child->itemData.push_back(QVariant(element->width_multi()));
           childItems.push_back(child);
           */
           //child = new TreeItem(this, true);
           //child->itemData.push_back(QVariant("Width Multiplier"));
           //child->itemData.push_back(QVariant(element->width_multi()));
           //childItems.append(child);

           std::vector<double> multi_vec = element->energy_ratio_multipliers();
           int i =0;
            for(auto& itr : element->energy_ratios())
            {
                auto child = std::make_unique<TreeItem>(this, true);
                child->ptype = itr.ptype;
                child->is_line_row = true;
                child->itemData.push_back(QVariant(QString(data_struct::Element_Param_Str_Map.at(itr.ptype).c_str())));
                child->itemData.push_back(QVariant(itr.energy));
                child->itemData.push_back(QVariant(multi_vec[i]));
                child->itemData.push_back(QVariant(itr.ratio));
                child->itemData.push_back(QVariant(element->width_multi()));
                childItems.push_back(std::move(child));
                i++;
            }
       }
//       TreeItem *child(int number){ return childItems.value(number); }
//       int childCount() const {return childItems.count();}
//       int columnCount() const {return itemData.count();}
//       QVariant data(int column) const{return itemData.value(column);}
//       bool insertChildren(int position, int count, int columns)
//       {
//           if (position < 0 || position > childItems.size())
//               return false;

//           for (int row = 0; row < count; ++row) {
//               QVector<QVariant> data(columns);
//               TreeItem *item = new TreeItem(data, this);
//               childItems.insert(position, item);
//           }

//           return true;
//       }
//       bool insertColumns(int position, int columns)
//       {
//           if (position < 0 || position > itemData.size())
//                   return false;

//           for (int column = 0; column < columns; ++column)
//               itemData.insert(position, QVariant());

//           foreach (TreeItem *child, childItems)
//               child->insertColumns(position, columns);

//           return true;
//       }
//       TreeItem *parent(){return parentItem;}
//       bool removeChildren(int position, int count)
//       {
//           if (position < 0 || position + count > childItems.size())
//               return false;

//           for (int row = 0; row < count; ++row)
//               delete childItems.takeAt(position);

//           return true;
//       }
//       bool removeColumns(int position, int columns)
//       {
//           if (position < 0 || position + columns > itemData.size())
//                   return false;

//           for (int column = 0; column < columns; ++column)
//               itemData.remove(position);

//           foreach (TreeItem *child, childItems)
//               child->removeColumns(position, columns);

//           return true;
//       }
       int childIndex(TreeItem* t)
       {
            for(int i=0; i< childItems.size(); i++)
            {
                if(childItems[i].get() == t)
                    return i;
            }
            return -1;
       }

       int childNumber() const
       {
           if(parentItem != nullptr)
           {
               if(parentItem->childItems.size() > 1)
               {
                return parentItem->childIndex(const_cast<TreeItem*>(this));
               }
               return -1;
           }
           return -1;
       }
       bool setData(int column, const QVariant &value)
       {
           if (column < 0 || column >= itemData.size())
               return false;

           itemData[column] = value;
           return true;
       }

       // Shared ownership: the element is also referenced by the Fit_Element_Map_Dict
       // the table was populated from, which may be replaced or destroyed independently.
       std::shared_ptr<data_struct::Fit_Element_Map<double>> element_data;
       std::vector<std::unique_ptr<TreeItem>> childItems;
       QVector<QVariant> itemData;
       TreeItem *parentItem;
       bool props_editable;
       // Line family (K/L/M sub-line) this row represents; only meaningful when
       // is_line_row is true (i.e. a child/energy-ratio row, not an element row).
       data_struct::Element_Param_Type ptype;
       bool is_line_row;
   };



   /**
    * @brief Header names
    */
   QString m_headers[HEADERS::NUM_PROPS];

   //used to sort by Z
   std::vector<int> _row_indicies;
   //indexed by Z
   std::map<int, std::unique_ptr<TreeItem>> _nodes;

   std::string _detector_element;

   /// Incident energy in keV, or 0 when no provider has been installed, which falls
   /// the ratios back to xrf_library.csv -- the behaviour before the energy was wired
   /// in, and what the csv path does regardless.
   double _incident_energy() const { return _incident_energy_provider ? _incident_energy_provider() : 0.0; }

   std::function<double()> _incident_energy_provider;

   bool _is_log10;

};

//---------------------------------------------------------------------------

#endif

//---------------------------------------------------------------------------
