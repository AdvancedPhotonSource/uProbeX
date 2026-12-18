/*-----------------------------------------------------------------------------
 * Copyright (c) 2012, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#include <mvc/MapsH5Model.h>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QFont>
#include <QFontMetrics>
#include <tiffio.h>
#include "core/str_defines.h"
#include "core/Hdf5Mutex.h"


const Eigen::Index Counter1 = 0;
const Eigen::Index Counter2 = 1;
const Eigen::Index Counter3 = 2;
const Eigen::Index I7_Y_ds = 3;
const Eigen::Index I8_Y_us_ob = 4;
const Eigen::Index I9_Y_us_ib = 5;
const Eigen::Index I12_Z = 6;
const Eigen::Index I15_X = 7;
const Eigen::Index C1_radial = 8;
const Eigen::Index C2_radial = 9;
const Eigen::Index C3_radial = 10;
const Eigen::Index C4_axial = 11;
const Eigen::Index C5_axial = 12;
const Eigen::Index C6_axial = 13;
const Eigen::Index C7_radial = 14;
const Eigen::Index I3_HKB_us = 15;
const Eigen::Index I4_HKB_ds = 16;
const Eigen::Index I5_VKB_us = 17;
const Eigen::Index I6_VKB_ds = 18;
const Eigen::Index I10_X_us = 19;
const Eigen::Index I11_X_ds = 20;
const Eigen::Index I13_HKB_us = 21;
const Eigen::Index I14_HKB_ds = 22;
const Eigen::Index I1_VKB_us = 23;


/*----------------src/mvc/MapsH5Model.cpp \-----------------------------------------------------------*/

std::mutex MapsH5Model::_mutex;

MapsH5Model::MapsH5Model() : QObject()
{
    _scan_type_as_str = "";
    _filepath = "";
    _is_fully_loaded = false;
    _version = 0.0f;
    _loaded_scalers = false;
    _loaded_quantification = false;
    _loaded_scan = false;
    _loaded_integrated_spectra = false;
    _loaded_counts = false;
    _initialized_by_stream_block = false;
    _requested_rows = 0;
    _requested_cols = 0;

}

//---------------------------------------------------------------------------

MapsH5Model::~MapsH5Model()
{

    clear_analyzed_counts();

}

//---------------------------------------------------------------------------

void MapsH5Model::clear_analyzed_counts()
{
    _analyzed_counts.clear();
}

//---------------------------------------------------------------------------

const std::map<std::string, data_struct::ArrayXXr<float>>* MapsH5Model::getScalers() const 
{
     return &_scalers; 
}

//---------------------------------------------------------------------------

bool MapsH5Model::getAnalyzedCounts(const std::string& analysis_type, data_struct::Fit_Count_Dict<float>& out_counts) const 
{
    std::lock_guard<std::mutex> lock(_mutex);
    out_counts.clear();

    if(analysis_type.length() > 0 && _analyzed_counts.count(analysis_type) > 0)
    {
        for (const auto& itr : *(_analyzed_counts.at(analysis_type)))
        {
            out_counts[itr.first] = itr.second;
        }
        return true;
    }
    return false;
}

//---------------------------------------------------------------------------

bool MapsH5Model::getCountsOrScaler(const std::string& analysis_type, const std::string name, ArrayXXr<float>* out_counts) const 
{
    std::lock_guard<std::mutex> lock(_mutex);

    if(analysis_type.length() > 0 && _analyzed_counts.count(analysis_type) > 0)
    {
        if(_analyzed_counts.at(analysis_type)->count(name) > 0)
        {
            *out_counts = _analyzed_counts.at(analysis_type)->at(name);
            return true;
        }
    }
    if(_scalers.count(name) > 0)
    {
        *out_counts = _scalers.at(name);
        return true;
    }
    return false;
}

//---------------------------------------------------------------------------

bool MapsH5Model::getAnalyzedQuantified(const std::string& analysis_type, const std::string& quant_type, data_struct::Fit_Count_Dict<float>& out_counts)
{
    std::lock_guard<std::mutex> lock(_mutex);
    out_counts.clear();
    std::unordered_map<std::string, Calibration_curve<double> > *calib_map = nullptr;
    if(analysis_type.length() > 0 && quant_type.length() > 0 && _analyzed_counts.count(analysis_type) > 0 && _scalers.count(quant_type) > 0)
    {
        if (analysis_type == STR_FIT_NNLS)
        {
            calib_map = &_quant_map_nnls;
        }
        else if(analysis_type == STR_FIT_GAUSS_MATRIX)
        {
            calib_map = &_quant_map_matrix;
        }
        else
        {
            return false;
        }
        if(calib_map->count(quant_type) > 0)
        {
            // get scaler quant type
            auto calib = calib_map->at(quant_type).calib_curve;
            auto quant_scaler = _scalers.at(quant_type);
            // the calib curve came from the standard's ion chamber counts while the
            // division below uses this dataset's, so correct for the two having run
            // at different amplifier sensitivities
            const float quant_amp_factor = static_cast<float>(amp_norm_factor(quant_type));
            for (const auto& itr : *(_analyzed_counts[analysis_type]))
            {
                if(calib.count(itr.first) > 0)
                {
                    out_counts[itr.first] = itr.second / quant_scaler;
                    out_counts[itr.first] /= (calib.at(itr.first));
                    out_counts[itr.first] *= quant_amp_factor;
                    float min_coef = out_counts.at(itr.first).minCoeff();
                    out_counts[itr.first] = out_counts.at(itr.first).unaryExpr([min_coef](float v) { return std::isfinite(v) ? v : min_coef; });
                }
                else
                {
                    out_counts[itr.first] = itr.second;  
                }
            }
            return true;
        }
        return false;
    }
    return false;
}

//---------------------------------------------------------------------------

std::vector<std::string> MapsH5Model::count_names()
{
    std::lock_guard<std::mutex> lock(_mutex);
    std::vector<std::string> count_names;

    for(auto& itr1 : _analyzed_counts)
    {
        for(auto& itr2 : *(itr1.second)) //fit counts
        {
            count_names.push_back(itr2.first);
        }
        break;//we only want one iteration
    }

    return count_names;
}

//---------------------------------------------------------------------------

std::vector<std::string> MapsH5Model::getAnalyzedTypes()
{
    std::lock_guard<std::mutex> lock(_mutex);
    std::vector<std::string> keys;
    for(auto &itr : _analyzed_counts)
    {
        keys.push_back(itr.first);
    }
    return keys;
}

//---------------------------------------------------------------------------

std::string MapsH5Model::_analysis_enum_to_str(data_struct::Fitting_Routines val)
{
    if(val == data_struct::Fitting_Routines::ROI)
    {
        return "ROI";
    }
    else if(val == data_struct::Fitting_Routines::GAUSS_TAILS)
    {
        return "Parameter Fitting";
    }
    else if(val == data_struct::Fitting_Routines::GAUSS_MATRIX)
    {
        return "Matrix Fitting";
    }
    else if(val == data_struct::Fitting_Routines::SVD)
    {
        return "SVD";
    }
    else if(val == data_struct::Fitting_Routines::NNLS)
    {
        return "NNLS";
    }
    return "";
}

//---------------------------------------------------------------------------

void MapsH5Model::set_fit_parameters_override(std::shared_ptr<data_struct::Params_Override<double>> po)
{
    _params_override = po;
}

//---------------------------------------------------------------------------

void MapsH5Model::initialize_from_stream_block(data_struct::Stream_Block<float>* block)
{
    clear_analyzed_counts();

    _filepath = QString(block->dataset_directory->c_str());
    _datset_name = QString(block->dataset_name->c_str());

    if(block->spectra != nullptr)
    {
        _integrated_spectra.resize(block->spectra->size());
        _integrated_spectra.setZero(block->spectra->size());
        _integrated_spectra.add( block->spectra );
        _loaded_integrated_spectra = true;
        //emit model_int_spec_updated(false);
    }

    for(auto& itr : block->fitting_blocks)
    {
        std::string group_name = _analysis_enum_to_str(itr.first);

        auto xrf_counts_owner = std::make_unique<data_struct::Fit_Count_Dict<float>>();
        data_struct::Fit_Count_Dict<float>* xrf_counts = xrf_counts_owner.get();
        _analyzed_counts.insert( {group_name, std::move(xrf_counts_owner)} );

        for(auto& itr2 : itr.second.fit_counts)
        {
            xrf_counts->emplace(std::pair<std::string,data_struct::ArrayXXr<float>>(itr2.first, data_struct::ArrayXXr<float>() ));
            xrf_counts->at(itr2.first).resize(block->height(), block->width());
            xrf_counts->at(itr2.first).setZero(block->height(), block->width());
            if((block->height() > block->row()) && (block->width() > block->col())) 
            { 
                xrf_counts->at(itr2.first)(block->row(), block->col()) = itr2.second;
            }
        }
    }
    emit model_data_updated();
}

//---------------------------------------------------------------------------

void MapsH5Model::clearAllMapRois()
{
    _map_rois.clear();
}

//---------------------------------------------------------------------------

struct Map_ROI& MapsH5Model::appendMapRoi(const std::string& name, const struct Map_ROI& roi)
{
    Map_ROI& stored = _map_rois[name];
    stored = roi;
    return stored;
}

//---------------------------------------------------------------------------

void MapsH5Model::saveAllRoiMaps(QString savename)
{
    QJsonObject rootJson;

    QJsonArray json_rois;
    for (auto& itr : _map_rois)
    {
        QJsonObject json_roi_object;
        int icolor = int(itr.second.color.rgba());
        json_roi_object[STR_MAP_ROI_NAME.c_str()] = itr.first.c_str();
        json_roi_object[STR_MAP_ROI_COLOR.c_str()] = icolor;
        json_roi_object[STR_MAP_ROI_COLOR_ALPHA.c_str()] = itr.second.color_alpha;

        QJsonArray json_scalers;
        for(auto sitr : itr.second.scaler_sum_map)
        {
            QJsonObject json_scaler;
            json_scaler[sitr.first.c_str()] = sitr.second;
            json_scalers.append(json_scaler);
        }

        json_roi_object[STR_SCALERS.c_str()] = json_scalers;

        // save pixel locations
        QJsonArray json_roi_pixels;
        for (auto& pItr : itr.second.pixel_list)
        {
            QJsonArray pixelPair;
            pixelPair.append(pItr.first);
            pixelPair.append(pItr.second);

            json_roi_pixels.append(pixelPair);
        }
        json_roi_object[STR_MAP_ROI_PIXEL_LOC.c_str()] = json_roi_pixels;

        // save int spectra
        QJsonArray json_arr_specs;

        QJsonObject json_int_spec;

        for (const auto &spec_itr : itr.second.int_spec)
        {
            QJsonArray json_spec;
            for (auto& iItr : spec_itr.second)
            {
                json_spec.append(iItr);
            }
            json_int_spec[STR_MAP_ROI_INT_SPEC_FILENAME.c_str()] = spec_itr.first.c_str();
            json_int_spec[STR_SPECTRA.c_str()] = json_spec;
            json_int_spec[STR_ELT.c_str()] = spec_itr.second.elapsed_livetime();
            json_int_spec[STR_ERT.c_str()] = spec_itr.second.elapsed_realtime();
            json_int_spec[STR_ICR.c_str()] = spec_itr.second.input_counts();
            json_int_spec[STR_OCR.c_str()] = spec_itr.second.output_counts();

            json_arr_specs.append(json_int_spec);
        }
        json_roi_object[STR_MAP_ROI_INT_SPEC.c_str()] = json_arr_specs;
        json_rois.append(json_roi_object);
    }

    rootJson[STR_MAPS_ROIS.c_str()] = json_rois;
    QByteArray save_data = QJsonDocument(rootJson).toJson();

    if (_map_rois.size() > 0)
    {
        QFile saveFile(savename);
        if (!saveFile.open(QIODevice::WriteOnly))
        {
            logW << "Couldn't open save file: " << savename.toStdString();
        }
        else
        {
            saveFile.write(save_data);
            saveFile.close();
        }
    }
}

//---------------------------------------------------------------------------

void MapsH5Model::saveAllRoiMaps()
{
    QDir model_dir = _dir;
    model_dir.cdUp();
    model_dir.cdUp();
    if (false == model_dir.cd(STR_MAPS_ROIS_DIR_NAME.c_str()))
    {
        model_dir.mkdir(STR_MAPS_ROIS_DIR_NAME.c_str());
        model_dir.cd(STR_MAPS_ROIS_DIR_NAME.c_str());
    }
    QFileInfo finfo(_dir.absolutePath());
    QString roi_file_name = model_dir.absolutePath() + QDir::separator() + finfo.baseName() + ".r0i";

    saveAllRoiMaps(roi_file_name);
}

//---------------------------------------------------------------------------

void MapsH5Model::loadAllRoiMaps()
{
    QDir model_dir = _dir;
    model_dir.cdUp();
    model_dir.cdUp();
    if (false == model_dir.cd(STR_MAPS_ROIS_DIR_NAME.c_str()))
    {
        // no rois folder means no rois to load
        return;
    }

    QFileInfo finfo(_dir.absolutePath());
    QString roi_file_name = model_dir.absolutePath() + QDir::separator() + finfo.baseName() + ".r0i";
    load_roi_map(roi_file_name, finfo.fileName());
}

//---------------------------------------------------------------------------

void MapsH5Model::load_roi_map(QString roi_file_name, QString base_filename)
{
    // A per pixel or batch fit owns the HDF5 mutex for its whole run; blocking
    // the GUI thread on it freezes the application for minutes.
    if (hdf5::busy_for_gui_thread())
    {
        logW << "HDF5 is busy with a running fit, skipping roi map load\n";
        return;
    }
    hdf5::Lock hdf5_lock(hdf5::mutex());

    bool resave = false;
    QFile roiFile(roi_file_name);
    if (!roiFile.open(QIODevice::ReadOnly))
    {
        //logW << "Couldn't open save file: " << roi_file_name.toStdString();
        return;
    }

    _map_rois.clear();

    QJsonObject rootJson = QJsonDocument::fromJson(roiFile.readAll()).object();
    roiFile.close();

    if (rootJson.contains(STR_MAPS_ROIS.c_str()) && rootJson[STR_MAPS_ROIS.c_str()].isArray())
    {
        QJsonArray rois = rootJson[STR_MAPS_ROIS.c_str()].toArray();
        for (int i = 0; i < rois.size(); ++i)
        {
            QJsonObject jsonRoi = rois[i].toObject();

            // Per roi: a roi that has an int spec array but no entry for this dataset still
            // needs the hdf5 fallback below, so this must not carry over from the previous roi.
            bool int_spec_loaded = false;
            Map_ROI mroi;
            mroi.name = jsonRoi.value(STR_MAP_ROI_NAME.c_str()).toString().toStdString();
            mroi.color = QColor::fromRgba(QRgb(jsonRoi.value(STR_MAP_ROI_COLOR.c_str()).toInt()));
            mroi.color_alpha = jsonRoi.value(STR_MAP_ROI_COLOR_ALPHA.c_str()).toInt();
            QJsonArray jsonPixels = jsonRoi[STR_MAP_ROI_PIXEL_LOC.c_str()].toArray();
            for (int j = 0; j < jsonPixels.size(); ++j)
            {
                QJsonArray pixelPair = jsonPixels[j].toArray();
                std::pair<int, int> ppair;
                ppair.first = pixelPair[0].toInt();
                ppair.second = pixelPair[1].toInt();
                mroi.pixel_list.push_back(ppair);
            }

            QJsonArray jsonScalers = jsonRoi[STR_SCALERS.c_str()].toArray();
            for (int j = 0; j < jsonScalers.size(); ++j)
            {
                QJsonObject scalerObj = jsonScalers[j].toObject();
                QString key;
                for (auto sitr : scalerObj.keys())
                {
                    key = sitr;
                    break;
                }
                mroi.scaler_sum_map[key.toStdString()] = scalerObj.value(key).toDouble();
            }

            // load array of int spectras
            if (jsonRoi.contains(STR_MAP_ROI_INT_SPEC.c_str()) && jsonRoi[STR_MAP_ROI_INT_SPEC.c_str()].isArray()) // if we have the int spec for this file
            {
                QJsonArray jsonIntSpecArr = jsonRoi[STR_MAP_ROI_INT_SPEC.c_str()].toArray();
                for (int m = 0; m < jsonIntSpecArr.size(); ++m)
                {
                    QJsonObject json_int_spec = jsonIntSpecArr[m].toObject();
                    if (json_int_spec.contains(STR_MAP_ROI_INT_SPEC_FILENAME.c_str()))
                    {
                        QString filename = json_int_spec[STR_MAP_ROI_INT_SPEC_FILENAME.c_str()].toString();
                        std::string stdFilename = filename.toStdString();
                        // if we found our int spectra then load it
                        if (filename == base_filename)
                        {
                            QJsonArray json_spec_arr = json_int_spec[STR_SPECTRA.c_str()].toArray();
                            mroi.int_spec[stdFilename].resize(json_spec_arr.size());
                            for (int n = 0; n < json_spec_arr.size(); ++n)
                            {
                                // toDouble, not toInt: these are summed float counts and are
                                // routinely fractional, and QJsonValue::toInt() yields 0 for
                                // any value that is not exactly integral.
                                mroi.int_spec[stdFilename](n) = json_spec_arr[n].toDouble();
                            }
                            mroi.int_spec[stdFilename].elapsed_livetime(json_int_spec[STR_ELT.c_str()].toDouble());
                            mroi.int_spec[stdFilename].elapsed_realtime(json_int_spec[STR_ERT.c_str()].toDouble());
                            mroi.int_spec[stdFilename].input_counts(json_int_spec[STR_ICR.c_str()].toDouble());
                            mroi.int_spec[stdFilename].output_counts(json_int_spec[STR_OCR.c_str()].toDouble());
                            int_spec_loaded = true;
                        }
                    }
                }
            }

            if (false == int_spec_loaded)
            {
                std::string stdFileName = base_filename.toStdString();
                std::unordered_map<std::string, double> scaler_sum_map;
                // Load into a local and only insert on success: indexing int_spec here would
                // leave behind an empty spectra on failure, which then gets "normalized",
                // plotted, offered in the fit selector and resaved over the real data.
                data_struct::Spectra<double> loaded_spec;
                if (io::file::HDF5_IO::inst()->load_integrated_spectra_analyzed_h5_roi(_dir.absolutePath().toStdString(), mroi.pixel_list, &loaded_spec, scaler_sum_map))
                {
                    mroi.int_spec[stdFileName] = std::move(loaded_spec);
                    QJsonArray jsonIntSpecArr = jsonRoi[STR_MAP_ROI_INT_SPEC.c_str()].toArray();

                    QJsonObject json_int_spec;
                    json_int_spec[STR_MAP_ROI_INT_SPEC_FILENAME.c_str()] = base_filename;

                    QJsonArray json_spec;
                    for (auto& iItr : mroi.int_spec[stdFileName])
                    {
                        json_spec.append(iItr);
                    }
                    json_int_spec[STR_SPECTRA.c_str()] = json_spec;
                    json_int_spec[STR_ELT.c_str()] = mroi.int_spec[stdFileName].elapsed_livetime();
                    json_int_spec[STR_ERT.c_str()] = mroi.int_spec[stdFileName].elapsed_realtime();
                    json_int_spec[STR_ICR.c_str()] = mroi.int_spec[stdFileName].input_counts();
                    json_int_spec[STR_OCR.c_str()] = mroi.int_spec[stdFileName].output_counts();

                    jsonIntSpecArr.append(json_int_spec);
                    jsonRoi[STR_MAP_ROI_INT_SPEC.c_str()] = jsonIntSpecArr;

                    QJsonArray json_scalers;
                    for(auto sitr : scaler_sum_map)
                    {
                        QJsonObject json_scaler;
                        json_scaler[sitr.first.c_str()] = sitr.second;
                        json_scalers.append(json_scaler);
                    }

                    jsonRoi[STR_SCALERS.c_str()] = json_scalers;


                    rois[i] = jsonRoi;
                    resave = true;
                }
                else
                {
                    logW << "Failed to load roi spectra for " << _dir.absolutePath().toStdString() << "\n";
                }
            }
            // this roi was built field by field above, so the normalized spectra the spectra widget
            // plots has to be generated here the way the Map_ROI constructor would have
            mroi.normalize_int_spec_by_elt(base_filename.toStdString());
            _map_rois[mroi.name] = mroi;
            logI<< "Loading roi: "<< mroi.name<<"\n";
        }
        if (resave)
        {
            // save to r0i file
            if (!roiFile.open(QIODevice::WriteOnly))
            {
                logW << "Couldn't open save file: " << roi_file_name.toStdString();
            }
            rootJson[STR_MAPS_ROIS.c_str()] = rois;
            QByteArray save_data = QJsonDocument(rootJson).toJson();
            roiFile.write(save_data);
            roiFile.close();
        }
    }
}

//---------------------------------------------------------------------------

void MapsH5Model::update_from_stream_block(data_struct::Stream_Block<float>* block)
{
    if(block->spectra != nullptr)
    {
        _integrated_spectra.add( block->spectra );
        //wait until the FitSpectraWidget has a thread to update int spec
        //emit model_int_spec_updated(false);
    }

    if(_analyzed_counts.size() < 1)
    {
        initialize_from_stream_block(block);
    }
    else
    {
        for(auto& itr : block->fitting_blocks)
        {
            std::string group_name = _analysis_enum_to_str(itr.first);
            if(_analyzed_counts.count(group_name) > 0)
            {
                data_struct::Fit_Count_Dict<float>* xrf_counts = _analyzed_counts[group_name].get();
                if(xrf_counts != nullptr)
                {
                    for(auto& itr2 : itr.second.fit_counts)
                    {
                        if (xrf_counts->count(itr2.first) < 1)
                        {
                            initialize_from_stream_block(block);
                            break;
                        }
                        if((xrf_counts->at(itr2.first).rows() > block->row()) && (xrf_counts->at(itr2.first).cols() > block->col()))
                        {
                            if (std::isfinite(itr2.second))
                            {
                                std::lock_guard<std::mutex> lock(_mutex);
                                xrf_counts->at(itr2.first)(block->row(), block->col()) = itr2.second;
                            }
                            else
                            {
                                std::lock_guard<std::mutex> lock(_mutex);
                                xrf_counts->at(itr2.first)(block->row(), block->col()) = 0.0;
                            }
                        }
                    }
                }
            }
            else
            {
                initialize_from_stream_block(block);
            }
        }
    }
}

//---------------------------------------------------------------------------

void MapsH5Model::getIntegratedSpectra(data_struct::Spectra<double>& out_spectra)
{
    std::lock_guard<std::mutex> lock(_mutex);
    out_spectra = _integrated_spectra;
}

//---------------------------------------------------------------------------

bool MapsH5Model::load_x_y_motors_only(QString filepath, data_struct::ArrayXXr<float> &x_arr, data_struct::ArrayXXr<float> &y_arr)
{
    if (hdf5::busy_for_gui_thread())
    {
        logW << "HDF5 is busy with a running fit, can not load motors\n";
        return false;
    }
    hdf5::Lock hdf5_lock(hdf5::mutex());
    x_arr.resize(0, 0);
    y_arr.resize(0, 0);

    std::string x_axis_loc_9 = "/MAPS/x_axis";
    std::string x_axis_loc_10 = "/MAPS/Scan/x_axis";
    std::string y_axis_loc_9 = "/MAPS/y_axis";
    std::string y_axis_loc_10 = "/MAPS/Scan/y_axis";
    hid_t file_id, x_id, y_id;
    file_id = H5Fopen(filepath.toStdString().c_str(), H5F_ACC_RDONLY, H5P_DEFAULT);
    if(file_id < 0)
    {
        logW<<"Error opening file "<<filepath.toStdString() << "\n";
        return false;
    }

    x_id = H5Dopen(file_id, x_axis_loc_10.c_str(), H5P_DEFAULT);
    if(x_id < 0)
    {
        logW<<"Error opening"<<x_axis_loc_10.c_str()<<"\n";
        x_id = H5Dopen(file_id, x_axis_loc_9.c_str(), H5P_DEFAULT);
        if(x_id < 0)
        {
            H5Fclose(file_id);
            logW<<"Error opening"<<x_axis_loc_9.c_str()<<"\n";
            return false;
        }
    }

    y_id = H5Dopen(file_id, y_axis_loc_10.c_str(), H5P_DEFAULT);
    if(y_id < 0)
    {
        logW<<"Error opening"<<y_axis_loc_10.c_str()<<"\n";
        y_id = H5Dopen(file_id, y_axis_loc_9.c_str(), H5P_DEFAULT);
        if(y_id < 0)
        {
            H5Dclose(x_id);
            H5Fclose(file_id);
            logW<<"Error opening"<<y_axis_loc_9.c_str()<<"\n";
            return false;
        }
    }

    bool loaded = false;
    if (x_id > -1 && y_id > -1)
    {
        hid_t x_space_id = H5Dget_space(x_id);
        hid_t y_space_id = H5Dget_space(y_id);
        
        hsize_t x_dims_in[2] = { 0,0 };
        hsize_t y_dims_in[2] = { 0,0 };
        int x_dims = x_space_id >= 0 ? H5Sget_simple_extent_ndims(x_space_id) : -1;
        int y_dims = y_space_id >= 0 ? H5Sget_simple_extent_ndims(y_space_id) : -1;
        int xstatus_n = -1;
        int ystatus_n = -1;
        if ((x_dims == 1 || x_dims == 2) && (y_dims == 1 || y_dims == 2))
        {
            xstatus_n = H5Sget_simple_extent_dims(x_space_id, &x_dims_in[0], nullptr);
            ystatus_n = H5Sget_simple_extent_dims(y_space_id, &y_dims_in[0], nullptr);
        }
        if (xstatus_n > -1 && ystatus_n > -1)
        {
            if(x_dims == 1 && y_dims == 1)
            {
                x_arr.resize(1, x_dims_in[0]);
                y_arr.resize(y_dims_in[0],1);
            }
            else if(x_dims == 2 && y_dims == 2)
            {
                x_arr.resize(x_dims_in[0], x_dims_in[1]);
                y_arr.resize(y_dims_in[0], y_dims_in[1]);
            }
            else
            {
                logE<<"Mismatched x/y axis ranks "<<x_dims<<" and "<<y_dims<<"\n";
            }
            if (x_arr.size() > 0 && y_arr.size() > 0)
            {
                const herr_t x_error = H5Dread(x_id, H5T_NATIVE_FLOAT, x_space_id,
                                                x_space_id, H5P_DEFAULT, x_arr.data());
                const herr_t y_error = H5Dread(y_id, H5T_NATIVE_FLOAT, y_space_id,
                                                y_space_id, H5P_DEFAULT, y_arr.data());
                loaded = x_error >= 0 && y_error >= 0;
                if (x_error < 0)
                {
                    logW << "Could not load x_axis\n";
                }
                if (y_error < 0)
                {
                    logW << "Could not load y_axis\n";
                }
            }
        }

        if (x_space_id > -1)
        {
            H5Sclose(x_space_id);
        }
        if (y_space_id > -1)
        {
            H5Sclose(y_space_id);
        }

        H5Dclose(x_id);
        H5Dclose(y_id);

    }

    H5Fclose(file_id);
    if (false == loaded)
    {
        x_arr.resize(0, 0);
        y_arr.resize(0, 0);
    }
    return loaded;
}

//---------------------------------------------------------------------------

bool MapsH5Model::load(QString filepath)
{
    // See load_roi_map(): never block the GUI thread behind a running fit.
    if (hdf5::busy_for_gui_thread())
    {
        logW << "HDF5 is busy with a running fit, can not load " << filepath.toStdString() << "\n";
        return false;
    }
    hdf5::Lock hdf5_lock(hdf5::mutex());

    H5Eset_auto2(H5E_DEFAULT, NULL, NULL);
    std::chrono::time_point<std::chrono::system_clock> start, end;
    start = std::chrono::system_clock::now();
    try
    {
        _filepath = filepath;
        _dir = QDir(filepath);
        _datset_name = QFileInfo(filepath).fileName();

        hid_t    file_id, maps_grp_id, analyzed_grp_id;
        
        file_id = H5Fopen(filepath.toStdString().c_str(), H5F_ACC_RDONLY, H5P_DEFAULT);
        if(file_id < 0)
        {
            logW<<"Error opening file "<<filepath.toStdString() << "\n";
            return false;
        }

        maps_grp_id = H5Gopen(file_id, "/MAPS", H5P_DEFAULT);
        if(maps_grp_id < 0)
        {
            H5Fclose(file_id);
            logW<<"Error opening group /MAPS";
            return false;
        }

        analyzed_grp_id = H5Gopen(maps_grp_id, "XRF_Analyzed", H5P_DEFAULT);
        if (analyzed_grp_id < 0)
        {
            _version = 9.0;
            logI << "/MAPS/XRF_Analyzed not found. Attempting to open V9 layout";
        }
        else
        {
            _version = 10.0;
            H5Gclose(analyzed_grp_id);
        }

        
        if(_version < 10.0)
        {
            _is_fully_loaded = _load_version_9(maps_grp_id);
        }
        else
        {
            _is_fully_loaded = _load_version_10(file_id, maps_grp_id);
        }

        H5Gclose(maps_grp_id);
        
        // close all objects
        if (file_id > 0)
        {
            H5Fflush(file_id, H5F_SCOPE_LOCAL);

            auto close_open_objects = [file_id](unsigned int object_type, auto close_object, const char* object_name)
            {
                const unsigned int local_type = object_type | H5F_OBJ_LOCAL;
                const ssize_t object_count = H5Fget_obj_count(file_id, local_type);
                if (object_count <= 0)
                {
                    return;
                }

                logI << "closing forgotten " << object_name << ": " << object_count << "\n";
                std::vector<hid_t> objects(static_cast<size_t>(object_count));
                const ssize_t returned_count = H5Fget_obj_ids(file_id, local_type,
                                                               objects.size(), objects.data());
                if (returned_count <= 0)
                {
                    return;
                }

                for (ssize_t i = 0; i < returned_count; ++i)
                {
                    close_object(objects[static_cast<size_t>(i)]);
                }
            };

            close_open_objects(H5F_OBJ_DATASET, H5Dclose, "datasets");
            close_open_objects(H5F_OBJ_GROUP, H5Gclose, "groups");
            close_open_objects(H5F_OBJ_DATATYPE, H5Tclose, "datatypes");
            close_open_objects(H5F_OBJ_ATTR, H5Aclose, "attributes");

            const ssize_t obj_cnt = H5Fget_obj_count(file_id, H5F_OBJ_ALL | H5F_OBJ_LOCAL);
            if (obj_cnt > 1) //file is still open
            {
                logI << "**** did not close total objects " << obj_cnt << "\n";
            }


            H5Fclose(file_id);
            file_id = -1;
        }
        else
        {
            logW << " could not close file because none is open" << "\n";
        }
    }
    catch (std::string& s)
    {
        throw s;
    }
    catch (...)
    {
        throw std::string("Failed to open Maps Analyzed dataset!");
    }

    end = std::chrono::system_clock::now();
    std::chrono::duration<double> elapsed_seconds = end - start;
    logI << "load elapsed time: " << elapsed_seconds.count() << "s\n";
       
    return _is_fully_loaded;
}

//------------------------------------------------------------------------------------------------------------------
//-----------------------------------------------Version 10---------------------------------------------------------
//------------------------------------------------------------------------------------------------------------------

bool MapsH5Model::_load_version_9(hid_t maps_grp_id)
{

    _loaded_quantification = _load_quantification_9(maps_grp_id);

    _load_amp_sensitivities(maps_grp_id);

    _loaded_scalers = _load_scalers_9(maps_grp_id);

    _loaded_scan = _load_scan_9(maps_grp_id);

    _loaded_integrated_spectra = _load_integrated_spectra_9(maps_grp_id);

    _loaded_counts = _load_counts_9(maps_grp_id);

    return (_loaded_quantification && _loaded_scalers && _loaded_scan && _loaded_integrated_spectra &&_loaded_counts);

}

//---------------------------------------------------------------------------

bool MapsH5Model::_load_quantification_9_single(hid_t maps_grp_id, std::string path, std::unordered_map<std::string, Calibration_curve<double> >&quant)
{
    hid_t dset_id, channels_dset_id, dspace_id, channels_dspace_id;
    hid_t memoryspace_id, memoryspace_name_id, error;
    hsize_t offset[3] = { 0,0,0 };
    hsize_t count[3] = { 1,1,1 };
    hsize_t offset_name[1] = { 0 };
    hsize_t count_name[1] = { 1 };
    char tmp_name[255] = { 0 };
    hid_t   filetype, memtype, status;
    double values[3] = { 0., 0., 0. };

    dset_id = H5Dopen(maps_grp_id, path.c_str(), H5P_DEFAULT);
    if (dset_id < 0)
    {
        logW << "Error opening group /MAPS/"<<path<<"\n"; 
        return false;
    }
    dspace_id = H5Dget_space(dset_id);

    channels_dset_id = H5Dopen(maps_grp_id, "channel_names", H5P_DEFAULT);
    if (channels_dset_id < 0)
    {
        logW << "Error opening group /MAPS/channel_names\n";    
        H5Sclose(dspace_id);
        H5Dclose(dset_id);
        return false;
    }
    channels_dspace_id = H5Dget_space(channels_dset_id);

    int rank = H5Sget_simple_extent_ndims(dspace_id);
    if (rank != 3)
    {
        logW << path << " rank is not equal to 3, unknown format!\n";
        H5Sclose(channels_dspace_id);
        H5Dclose(channels_dset_id);
        H5Sclose(dspace_id);
        H5Dclose(dset_id);
        return false;
    }
    hsize_t* dims_out = new hsize_t[rank];
    unsigned int status_n = H5Sget_simple_extent_dims(dspace_id, &dims_out[0], nullptr);

    filetype = H5Tcopy(H5T_C_S1);
    H5Tset_size(filetype, 256);
    memtype = H5Tcopy(H5T_C_S1);
    status = H5Tset_size(memtype, 255);

    for (int i = 0; i < 3; i++)
    {
        offset[i] = 0;
        count[i] = dims_out[i];
    }

    count[2] = 1;

    memoryspace_id = H5Screate_simple(3, count, nullptr);
    memoryspace_name_id = H5Screate_simple(1, count_name, nullptr);
    H5Sselect_hyperslab(memoryspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
    H5Sselect_hyperslab(memoryspace_name_id, H5S_SELECT_SET, offset_name, nullptr, count_name, nullptr);

    Calibration_curve<double> sr_current_curve(STR_SR_CURRENT);
    Calibration_curve<double> us_ic_curve(STR_US_IC);
    Calibration_curve<double> ds_ic_curve(STR_DS_IC);

    for (hsize_t el_idx = 0; el_idx < dims_out[2]; el_idx++)
    {
        offset[2] = el_idx;
        offset_name[0] = el_idx;
        memset(&tmp_name[0], 0, 254);
        H5Sselect_hyperslab(channels_dspace_id, H5S_SELECT_SET, offset_name, nullptr, count_name, nullptr);
        error = H5Dread(channels_dset_id, memtype, memoryspace_name_id, channels_dspace_id, H5P_DEFAULT, (void*)&tmp_name[0]);
        std::string el_name = std::string(tmp_name);
        H5Sselect_hyperslab(dspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
        error = H5Dread(dset_id, H5T_NATIVE_DOUBLE, memoryspace_id, dspace_id, H5P_DEFAULT, (void*)&values[0]);
        if (error > -1)
        {
            sr_current_curve.calib_curve[el_name] = values[0];
            us_ic_curve.calib_curve[el_name] = values[1];
            ds_ic_curve.calib_curve[el_name] = values[2];
        }
    }

    quant[STR_SR_CURRENT] = sr_current_curve;
    quant[STR_US_IC] = us_ic_curve;
    quant[STR_DS_IC] = ds_ic_curve;

    delete[]dims_out;

    H5Sclose(memoryspace_name_id);
    H5Sclose(memoryspace_id);
    H5Sclose(channels_dspace_id);
    H5Dclose(channels_dset_id);
    H5Sclose(dspace_id);
    H5Dclose(dset_id);


    return true;
}

//---------------------------------------------------------------------------

bool MapsH5Model::_load_quantification_9(hid_t maps_grp_id)
{
    _load_quantification_9_single(maps_grp_id, QUANT_V9_LOC_MATRIX_STR, _quant_map_matrix);
    _load_quantification_9_single(maps_grp_id, QUANT_V9_LOC_NNLS_STR, _quant_map_nnls);
    _load_quantification_9_single(maps_grp_id, QUANT_V9_LOC_ROI_STR, _quant_map_roi);
    return true;
}

//---------------------------------------------------------------------------

bool MapsH5Model::_load_scalers_9(hid_t maps_grp_id)
{
    hid_t counts_dset_id, channels_dset_id, counts_dspace_id, channels_dspace_id, fit_int_spec_dset_id;
    hid_t memoryspace_id, memoryspace_name_id, error;
    hsize_t offset[3] = { 0,0,0 };
    hsize_t count[3] = { 1,1,1 };
    hsize_t offset_name[1] = { 0 };
    hsize_t count_name[1] = { 1 };
    char tmp_name[255] = { 0 };
    hid_t   filetype, memtype, status;


    counts_dset_id = H5Dopen(maps_grp_id, "scalers", H5P_DEFAULT);
    if (counts_dset_id < 0)
    {
        logW << "Error opening group /MAPS/scalers\n";
        return false;
    }
    counts_dspace_id = H5Dget_space(counts_dset_id);

    channels_dset_id = H5Dopen(maps_grp_id, "scaler_names", H5P_DEFAULT);
    if (channels_dset_id < 0)
    {
        H5Sclose(counts_dspace_id);
        H5Dclose(counts_dset_id);
        logW << "Error opening group /MAPS/scaler_names\n";
        return false;
    }
    channels_dspace_id = H5Dget_space(channels_dset_id);


    int rank = H5Sget_simple_extent_ndims(counts_dspace_id);
    if (rank != 3)
    {
        logW << "Error getting rank for /MAPS/scalers\n";
        H5Sclose(counts_dspace_id);
        H5Dclose(counts_dset_id);
        return false;
    }
    hsize_t* dims_out = new hsize_t[rank];
    unsigned int status_n = H5Sget_simple_extent_dims(counts_dspace_id, &dims_out[0], nullptr);

    filetype = H5Tcopy(H5T_C_S1);
    H5Tset_size(filetype, 256);
    memtype = H5Tcopy(H5T_C_S1);
    status = H5Tset_size(memtype, 255);

    for (int i = 0; i < 3; i++)
    {
        offset[i] = 0;
        count[i] = dims_out[i];
    }

    count[0] = 1;

    memoryspace_id = H5Screate_simple(3, count, nullptr);
    memoryspace_name_id = H5Screate_simple(1, count_name, nullptr);
    H5Sselect_hyperslab(memoryspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
    H5Sselect_hyperslab(memoryspace_name_id, H5S_SELECT_SET, offset_name, nullptr, count_name, nullptr);

    for (hsize_t el_idx = 0; el_idx < dims_out[0]; el_idx++)
    {
        offset[0] = el_idx;
        offset_name[0] = el_idx;
        memset(&tmp_name[0], 0, 254);
        H5Sselect_hyperslab(channels_dspace_id, H5S_SELECT_SET, offset_name, nullptr, count_name, nullptr);
        error = H5Dread(channels_dset_id, memtype, memoryspace_name_id, channels_dspace_id, H5P_DEFAULT, (void*)&tmp_name[0]);
        std::string el_name = std::string(tmp_name);
        // switch v9 names to v10
        if (el_name == STR_SR_CURRENT_V9)
        {
            el_name = STR_SR_CURRENT;
        }
        else if (el_name == STR_US_IC_V9)
        {
            el_name = STR_US_IC;
        }
        else if (el_name == STR_DS_IC_V9)
        {
            el_name = STR_DS_IC;
        }

        _scalers.emplace(std::pair<std::string, data_struct::ArrayXXr<float>>(el_name, data_struct::ArrayXXr<float>()));
        _scalers.at(el_name).resize(count[1], count[2]);

        H5Sselect_hyperslab(counts_dspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
        error = H5Dread(counts_dset_id, H5T_NATIVE_FLOAT, memoryspace_id, counts_dspace_id, H5P_DEFAULT, (void*)(_scalers.at(el_name).data()));
    }

    delete[]dims_out;

    H5Sclose(memoryspace_name_id);
    H5Sclose(memoryspace_id);
    H5Sclose(channels_dspace_id);
    H5Dclose(channels_dset_id);
    H5Sclose(counts_dspace_id);
    H5Dclose(counts_dset_id);

    //nan to 0.f
    for (auto& itr : _scalers)
    {
        itr.second = itr.second.unaryExpr([](float v) { return std::isfinite(v) ? v : 0.0f; });
    }

    return true;
}

//---------------------------------------------------------------------------

bool MapsH5Model::_load_scan_9(hid_t maps_grp_id)
{

    hid_t x_id, y_id;
    std::string x_axis_loc = "x_axis";
    std::string y_axis_loc = "y_axis";

    x_id = H5Dopen(maps_grp_id, x_axis_loc.c_str(), H5P_DEFAULT);
    y_id = H5Dopen(maps_grp_id, y_axis_loc.c_str(), H5P_DEFAULT);

    if (x_id > -1 && y_id > -1)
    {
        hid_t x_space_id = H5Dget_space(x_id);
        hid_t y_space_id = H5Dget_space(y_id);

        hsize_t x_dims_in[2] = { 0,0 };
        hsize_t y_dims_in[2] = { 0,0 };
        int dims = H5Sget_simple_extent_ndims(x_space_id);
        int xstatus_n = H5Sget_simple_extent_dims(x_space_id, &x_dims_in[0], nullptr);
        int ystatus_n = H5Sget_simple_extent_dims(y_space_id, &y_dims_in[0], nullptr);
        if (xstatus_n > -1 && ystatus_n > -1)
        {
            if(dims == 1)
            {
                _x_axis.resize(1, x_dims_in[0]);
                _y_axis.resize(y_dims_in[0],1);
            }
            else if(dims == 2)
            {
                _x_axis.resize(x_dims_in[0], x_dims_in[1]);
                _y_axis.resize(y_dims_in[0],y_dims_in[1]);
            }
            else
            {
                logE<<"Can not load dims size "<<dims<<"\n";
                if (x_space_id > -1)
                {
                    H5Sclose(x_space_id);
                }
                if (y_space_id > -1)
                {
                    H5Sclose(y_space_id);
                }
                if (x_id > -1)
                {
                    H5Dclose(x_id);
                }
                if(y_id > -1)
                {
                    H5Dclose(y_id);
                }
                return false;
            }
            hid_t error = H5Dread(x_id, H5T_NATIVE_FLOAT, x_space_id, x_space_id, H5P_DEFAULT, _x_axis.data());
            if (error > 0)
            {
                logW << "Could not load x_axis\n";
            }
            
            error = H5Dread(y_id, H5T_NATIVE_FLOAT, y_space_id, y_space_id, H5P_DEFAULT, _y_axis.data());
            if (error > 0)
            {
                logW << "Could not load y_axis\n";
            }
        }

        if (x_space_id > -1)
        {
            H5Sclose(x_space_id);
        }
        if (y_space_id > -1)
        {
            H5Sclose(y_space_id);
        }

        H5Dclose(x_id);
        H5Dclose(y_id);

    }

    return true;
}

//---------------------------------------------------------------------------

bool MapsH5Model::_load_integrated_spectra_9(hid_t maps_grp_id)
{
    //   /MAPS/int_spec
    hid_t counts_dset_id, counts_dspace_id;
    hid_t max_chan_spec_id, max_chan_dspace_id;
    hid_t memoryspace_id, error;
    hsize_t offset[1] = {0};
    hsize_t count[1] = {1};
    hsize_t offset2[2] = { 0, 0 };
    hsize_t count2[2] = { 1, 1 };
    hid_t   filetype, memtype, status;

    counts_dset_id = H5Dopen(maps_grp_id, "int_spec", H5P_DEFAULT);
    if(counts_dset_id < 0)
    {
        logW<<"Error opening group /MAPS/int_spec\n";
        return false;
    }
    counts_dspace_id = H5Dget_space(counts_dset_id);

    int rank = H5Sget_simple_extent_ndims(counts_dspace_id);
    if (rank != 1)
    {
        logW<<"Error opening group /MAPS/int_spec\n";
        H5Sclose(counts_dspace_id);
        H5Dclose(counts_dset_id);
        return false;
    }
    hsize_t* dims_out = new hsize_t[rank];
    unsigned int status_n = H5Sget_simple_extent_dims(counts_dspace_id, &dims_out[0], nullptr);

    for (int i=0; i < rank; i++)
    {
       offset[i] = 0;
       count[i] = dims_out[i];
    }

    _integrated_spectra.resize(count[0]);
    memoryspace_id = H5Screate_simple(1, count, nullptr);
    H5Sselect_hyperslab (memoryspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
    H5Sselect_hyperslab (counts_dspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
    error = H5Dread (counts_dset_id, H5T_NATIVE_DOUBLE, memoryspace_id, counts_dspace_id, H5P_DEFAULT, (void*)(_integrated_spectra.data()));

    _integrated_spectra.set_nan_to_near_zero();

    delete []dims_out;
    H5Sclose(memoryspace_id);

    max_chan_spec_id = H5Dopen(maps_grp_id, "max_chan_spec", H5P_DEFAULT);
    if (max_chan_spec_id > -1)
    {
        max_chan_dspace_id = H5Dget_space(max_chan_spec_id);
        rank = H5Sget_simple_extent_ndims(max_chan_dspace_id);
        hsize_t* dims_out = new hsize_t[rank];
        unsigned int status_n = H5Sget_simple_extent_dims(max_chan_dspace_id, &dims_out[0], nullptr);

        for (int i = 0; i < rank; i++)
        {
            offset2[i] = 0;
            count2[i] = dims_out[i];
        }
        count2[0] = 1;

        memoryspace_id = H5Screate_simple(1, &count2[1], nullptr);

        auto fit_int_spec = std::make_shared<ArrayDr>(dims_out[1]);
        H5Sselect_hyperslab(max_chan_dspace_id, H5S_SELECT_SET, offset2, nullptr, count2, nullptr);
        error = H5Dread(max_chan_spec_id, H5T_NATIVE_DOUBLE, memoryspace_id, max_chan_dspace_id, H5P_DEFAULT, (void*)(fit_int_spec->data()));
        if (error > -1)
        {
            *fit_int_spec = fit_int_spec->unaryExpr([](double v) { return std::isfinite(v)? v : 0.0000001f; });
            _max_chan_spec_dict.insert({ "Max_Channels", fit_int_spec });

        }

        offset2[0] = 1;
        fit_int_spec = std::make_shared<ArrayDr>(dims_out[1]);
        H5Sselect_hyperslab(max_chan_dspace_id, H5S_SELECT_SET, offset2, nullptr, count2, nullptr);
        error = H5Dread(max_chan_spec_id, H5T_NATIVE_DOUBLE, memoryspace_id, max_chan_dspace_id, H5P_DEFAULT, (void*)(fit_int_spec->data()));
        if (error > -1)
        {
            _max_chan_spec_dict.insert({ "Max_10_Channels", fit_int_spec });

        }

        offset2[0] = 2;
        fit_int_spec = std::make_shared<ArrayDr>(dims_out[1]);
        H5Sselect_hyperslab(max_chan_dspace_id, H5S_SELECT_SET, offset2, nullptr, count2, nullptr);
        error = H5Dread(max_chan_spec_id, H5T_NATIVE_DOUBLE, memoryspace_id, max_chan_dspace_id, H5P_DEFAULT, (void*)(fit_int_spec->data()));
        if (error > -1)
        {
            _fit_int_spec_dict.insert({ STR_FIT_GAUSS_MATRIX, fit_int_spec });
        }

		offset2[0] = 3;
		fit_int_spec = std::make_shared<ArrayDr>(dims_out[1]);
		H5Sselect_hyperslab(max_chan_dspace_id, H5S_SELECT_SET, offset2, nullptr, count2, nullptr);
		error = H5Dread(max_chan_spec_id, H5T_NATIVE_DOUBLE, memoryspace_id, max_chan_dspace_id, H5P_DEFAULT, (void*)(fit_int_spec->data()));
		if (error > -1)
		{
			_fit_int_spec_dict.insert({ "SVD", fit_int_spec });
		}

		offset2[0] = 4;
		fit_int_spec = std::make_shared<ArrayDr>(dims_out[1]);
		H5Sselect_hyperslab(max_chan_dspace_id, H5S_SELECT_SET, offset2, nullptr, count2, nullptr);
		error = H5Dread(max_chan_spec_id, H5T_NATIVE_DOUBLE, memoryspace_id, max_chan_dspace_id, H5P_DEFAULT, (void*)(fit_int_spec->data()));
		if (error > -1)
		{
			_fit_int_spec_dict.insert({ "Background", fit_int_spec });
		}

        delete[]dims_out;
        H5Sclose(memoryspace_id);
        H5Sclose(max_chan_dspace_id);
        H5Dclose(max_chan_spec_id);
    }

    H5Sclose(counts_dspace_id);
    H5Dclose(counts_dset_id);

    return true;

}

//---------------------------------------------------------------------------

bool MapsH5Model::_load_counts_9(hid_t maps_grp_id)
{
    hid_t analyzed_grp_id;

    std::string analyzed_groups[] = {"XRF_fits", "XRF_roi_plus", "XRF_roi", };

    for( std::string group_name : analyzed_groups )
    {
        _load_analyzed_counts_9(maps_grp_id, group_name);
    }

    return true;
}

//---------------------------------------------------------------------------

bool MapsH5Model::_load_analyzed_counts_9(hid_t analyzed_grp_id, std::string group_name)
{

    hid_t counts_dset_id, channels_dset_id, counts_dspace_id, channels_dspace_id;
    hid_t memoryspace_id, memoryspace_name_id, error;
    hsize_t offset[3] = {0,0,0};
    hsize_t count[3] = {1,1,1};
    hsize_t offset_name[1] = {0};
    hsize_t count_name[1] = {1};
    char tmp_name[255] = {0};
    hid_t   filetype, memtype, status;

    counts_dset_id = H5Dopen(analyzed_grp_id, group_name.c_str(), H5P_DEFAULT);
    if(counts_dset_id < 0)
    {
        logW<<"Error opening group /MAPS/"<<group_name.c_str()<<"\n";
        return false;
    }
    counts_dspace_id = H5Dget_space(counts_dset_id);

    channels_dset_id = H5Dopen(analyzed_grp_id, "channel_names", H5P_DEFAULT);
    if(channels_dset_id < 0)
    {
        H5Sclose(counts_dspace_id);
        H5Dclose(counts_dset_id);
        logW<<"Error opening group /MAPS/"<<group_name.c_str() << "\n";
        return false;
    }
    channels_dspace_id = H5Dget_space(channels_dset_id);

    int rank = H5Sget_simple_extent_ndims(counts_dspace_id);
    if (rank != 3)
    {
        logW<<"Error opening group /MAPS/"<<group_name.c_str() << "\n";
        H5Sclose(counts_dspace_id);
        H5Dclose(counts_dset_id);
        return false;
    }
    hsize_t* dims_out = new hsize_t[rank];
    unsigned int status_n = H5Sget_simple_extent_dims(counts_dspace_id, &dims_out[0], nullptr);

    filetype = H5Tcopy (H5T_C_S1);
    H5Tset_size (filetype, 256);
    memtype = H5Tcopy (H5T_C_S1);
    status = H5Tset_size (memtype, 255);

    for (int i=0; i < 3; i++)
    {
       offset[i] = 0;
       count[i] = dims_out[i];
    }

    count[0] = 1;

    auto xrf_counts_owner = std::make_unique<data_struct::Fit_Count_Dict<float>>();
    data_struct::Fit_Count_Dict<float>* xrf_counts = xrf_counts_owner.get();
    // convert v9 to v10
    if (group_name == STR_FITS_V9)
    {
        group_name = STR_FIT_GAUSS_MATRIX;
    }
    else if (group_name == STR_ROI_PLUS_V9)
    {
        group_name = STR_FIT_NNLS;
    }
    else if (group_name == STR_ROI_V9)
    {
        group_name = STR_FIT_ROI;
    }
    _analyzed_counts.insert( {group_name, std::move(xrf_counts_owner)} );

    memoryspace_id = H5Screate_simple(3, count, nullptr);
    memoryspace_name_id = H5Screate_simple(1, count_name, nullptr);
    H5Sselect_hyperslab (memoryspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
    H5Sselect_hyperslab (memoryspace_name_id, H5S_SELECT_SET, offset_name, nullptr, count_name, nullptr);

    for(hsize_t el_idx=0; el_idx < dims_out[0]; el_idx++)
    {
        offset[0] = el_idx;
        offset_name[0] = el_idx;
        memset(&tmp_name[0], 0, 254);
        H5Sselect_hyperslab (channels_dspace_id, H5S_SELECT_SET, offset_name, nullptr, count_name, nullptr);
        error = H5Dread (channels_dset_id, memtype, memoryspace_name_id, channels_dspace_id, H5P_DEFAULT, (void*)&tmp_name[0]);
        std::string el_name = std::string(tmp_name);
        xrf_counts->emplace(std::pair<std::string,data_struct::ArrayXXr<float>>(el_name, data_struct::ArrayXXr<float>() ));
        xrf_counts->at(el_name).resize(count[1], count[2]);

        H5Sselect_hyperslab (counts_dspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
        error = H5Dread (counts_dset_id, H5T_NATIVE_FLOAT, memoryspace_id, counts_dspace_id, H5P_DEFAULT, (void*)(xrf_counts->at(el_name).data()));
    }

    delete []dims_out;

    H5Sclose(memoryspace_name_id);
    H5Sclose(memoryspace_id);
    H5Sclose(channels_dspace_id);
    H5Dclose(channels_dset_id);
    H5Sclose(counts_dspace_id);
    H5Dclose(counts_dset_id);

    //nan to 0.f
    for(auto& itr : *xrf_counts)
    {
        itr.second = itr.second.unaryExpr([](float v) { return std::isfinite(v)? v : 0.0f; });
    }

    return true;
}

//------------------------------------------------------------------------------------------------------------------
//-----------------------------------------------Version 10---------------------------------------------------------
//------------------------------------------------------------------------------------------------------------------

bool MapsH5Model::_load_version_10(hid_t file_id, hid_t maps_grp_id)
{
    std::chrono::time_point<std::chrono::system_clock> start, end;
    std::chrono::duration<double> elapsed_seconds;
    start = std::chrono::system_clock::now();

    _loaded_quantification = _load_quantification_10(maps_grp_id);

    _load_amp_sensitivities(maps_grp_id);

    end = std::chrono::system_clock::now();
    elapsed_seconds = end - start;
    logI << "load quantification elapsed time: " << elapsed_seconds.count() << "s\n";
    start = std::chrono::system_clock::now();

    _loaded_scalers = _load_scalers_10(maps_grp_id);

    end = std::chrono::system_clock::now();
    elapsed_seconds = end - start;
    logI << "load scalers elapsed time: " << elapsed_seconds.count() << "s\n";
    start = std::chrono::system_clock::now();

    _loaded_scan = _load_scan_10(maps_grp_id);

    end = std::chrono::system_clock::now();
    elapsed_seconds = end - start;
    logI << "load scan info elapsed time: " << elapsed_seconds.count() << "s\n";
    start = std::chrono::system_clock::now();

    _loaded_integrated_spectra = _load_integrated_spectra_10(file_id);

    end = std::chrono::system_clock::now();
    elapsed_seconds = end - start;
    logI << "load int spec elapsed time: " << elapsed_seconds.count() << "s\n";
    start = std::chrono::system_clock::now();

    _loaded_counts = _load_counts_10(maps_grp_id);

    end = std::chrono::system_clock::now();
    elapsed_seconds = end - start;
    logI << "load counts elapsed time: " << elapsed_seconds.count() << "s\n";

    _load_fit_parameters_10(maps_grp_id);

    if(_scan_type_as_str == STR_SCAN_TYPE_TIME_BASED_2D_MAP)
    {
        if(_load_interferometer_10(maps_grp_id))
        {
            // generate elemental maps from interferometer positions.
            _genreate_maps_from_interferometer();
        }
    }

    return (_loaded_quantification && _loaded_scalers && _loaded_scan && _loaded_integrated_spectra &&_loaded_counts);

}

//---------------------------------------------------------------------------

bool MapsH5Model::_load_quantifier(hid_t grp_id, std::string str_quantifier, std::unordered_map<std::string, Calibration_curve<double> >& quant, std::map<std::string, std::unordered_map<std::string, std::shared_ptr<Element_Quant<double>>>>& e_quants)
{

    std::string calib_curve_str = STR_CALIB_CURVE + str_quantifier;
    Calibration_curve<double> calibration(str_quantifier);
    hid_t dspace_id = -1;
    hid_t error = -1;
    hid_t   filetype, memtype, status;
    hsize_t offset[2] = { 0,0 };
    hsize_t count[2] = { 1,1 };
    hsize_t offset_name[2] = { 0, 0 };
    hsize_t count_name[2] = { 1, 1 };
    char tmp_name[255] = { 0 };
    double values[3] = { 0., 0., 0. };

    hid_t dset_id = H5Dopen(grp_id, calib_curve_str.c_str(), H5P_DEFAULT);
    if (dset_id < 0)
    {
        logW << "Error opening datasaet /MAPS/" << calib_curve_str << "\n";
        //return false;
    }
    else
    {
        dspace_id = H5Dget_space(dset_id);
    }

    if (dspace_id < 0)
    {
        logW << "Error opening space /MAPS/" << calib_curve_str << "\n";
        H5Dclose(dset_id);
        return false;
    }


    hid_t channels_dset_id = H5Dopen(grp_id, STR_CALIB_LABELS.c_str(), H5P_DEFAULT);
    if (channels_dset_id < 0)
    {
        H5Sclose(dspace_id);
        H5Dclose(dset_id);
        logW << "Error opening dataset /MAPS/" << STR_CALIB_LABELS << "\n";
        return false;
    }
    hid_t channels_dspace_id = H5Dget_space(channels_dset_id);
    
    if (channels_dspace_id < 0)
    {

        H5Sclose(dspace_id);
        H5Dclose(dset_id);
        H5Dclose(channels_dset_id);
        logW << "Error opening space /MAPS/" << STR_CALIB_LABELS << "\n";
        return false;
    }

    int rank = H5Sget_simple_extent_ndims(dspace_id);
    if (rank != 2)
    {
        logW << str_quantifier << " rank is not equal to 3, unknown format!\n";
        H5Sclose(channels_dspace_id);
        H5Sclose(dspace_id);
        H5Dclose(dset_id);
        H5Dclose(channels_dset_id);
        return false;
    }

    hsize_t* dims_out = new hsize_t[rank];
    unsigned int status_n = H5Sget_simple_extent_dims(dspace_id, &dims_out[0], nullptr);

    filetype = H5Tcopy(H5T_C_S1);
    H5Tset_size(filetype, 256);
    memtype = H5Tcopy(H5T_C_S1);
    status = H5Tset_size(memtype, 255);

    for (int i = 0; i < rank; i++)
    {
        offset[i] = 0;
        count[i] = dims_out[i];
    }

    count[1] = 1;

    hid_t memoryspace_id = H5Screate_simple(rank, count, nullptr);
    hid_t memoryspace_name_id = H5Screate_simple(rank, count_name, nullptr);
    H5Sselect_hyperslab(memoryspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
    H5Sselect_hyperslab(memoryspace_name_id, H5S_SELECT_SET, offset_name, nullptr, count_name, nullptr);

    for (hsize_t el_idx = 0; el_idx < dims_out[1]; el_idx++)
    {
        offset[1] = el_idx;
        offset_name[1] = el_idx;
        memset(&tmp_name[0], 0, 254);
        H5Sselect_hyperslab(channels_dspace_id, H5S_SELECT_SET, offset_name, nullptr, count_name, nullptr);
        error = H5Dread(channels_dset_id, memtype, memoryspace_name_id, channels_dspace_id, H5P_DEFAULT, (void*)&tmp_name[0]);
        std::string el_name = std::string(tmp_name);
        if (dset_id > -1)
        {
            H5Sselect_hyperslab(dspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
            error = H5Dread(dset_id, H5T_NATIVE_DOUBLE, memoryspace_id, dspace_id, H5P_DEFAULT, (void*)&values[0]);
        }
        
        if (error > -1)
        {
            calibration.calib_curve[el_name] = values[0];
            calibration.calib_curve[el_name + "_L"] = values[1];
            calibration.calib_curve[el_name + "_M"] = values[2];
        }
    }

    quant[str_quantifier] = calibration;
    
    count[0] = 1;
    count[1] = 1;
    hid_t memspace_id = H5Screate_simple(1, count, nullptr);

    // try to open quantification values for refitting
    std::string str_element_info = str_quantifier + STR_ELEMENT_INFO_VALUES;
    hid_t qv_id = H5Dopen(grp_id, str_element_info.c_str(), H5P_DEFAULT);
    if (qv_id > -1)
    {
        hid_t qv_dspace = H5Dget_space(qv_id);
        unsigned int status_n = H5Sget_simple_extent_dims(qv_dspace, &dims_out[0], nullptr);
        for (int i = 0; i < dims_out[0]; i++)
        {
            offset[0] = i;
            offset[1] = 7; // get Z first 
            int Z = -1;
            H5Sselect_hyperslab(qv_dspace, H5S_SELECT_SET, offset, nullptr, count, nullptr);
            error = H5Dread(qv_id, H5T_NATIVE_INT, memspace_id, qv_dspace, H5P_DEFAULT, (void*)&Z);
            
            if (Z < 100)
            {
                auto e_quant = std::make_shared<data_struct::Element_Quant<double>>(Z);
                
                offset[1] = 0;
                H5Sselect_hyperslab(qv_dspace, H5S_SELECT_SET, offset, nullptr, count, nullptr);
                error = H5Dread(qv_id, H5T_NATIVE_DOUBLE, memspace_id, qv_dspace, H5P_DEFAULT, (void*)&(e_quant->weight));

                offset[1] = 1;
                H5Sselect_hyperslab(qv_dspace, H5S_SELECT_SET, offset, nullptr, count, nullptr);
                error = H5Dread(qv_id, H5T_NATIVE_DOUBLE, memspace_id, qv_dspace, H5P_DEFAULT, (void*)&(e_quant->absorption));

                offset[1] = 2;
                H5Sselect_hyperslab(qv_dspace, H5S_SELECT_SET, offset, nullptr, count, nullptr);
                error = H5Dread(qv_id, H5T_NATIVE_DOUBLE, memspace_id, qv_dspace, H5P_DEFAULT, (void*)&(e_quant->transmission_Be));

                offset[1] = 3;
                H5Sselect_hyperslab(qv_dspace, H5S_SELECT_SET, offset, nullptr, count, nullptr);
                error = H5Dread(qv_id, H5T_NATIVE_DOUBLE, memspace_id, qv_dspace, H5P_DEFAULT, (void*)&(e_quant->transmission_Ge));

                offset[1] = 4;
                H5Sselect_hyperslab(qv_dspace, H5S_SELECT_SET, offset, nullptr, count, nullptr);
                error = H5Dread(qv_id, H5T_NATIVE_DOUBLE, memspace_id, qv_dspace, H5P_DEFAULT, (void*)&(e_quant->yield));
                
                offset[1] = 5;
                H5Sselect_hyperslab(qv_dspace, H5S_SELECT_SET, offset, nullptr, count, nullptr);
                error = H5Dread(qv_id, H5T_NATIVE_DOUBLE, memspace_id, qv_dspace, H5P_DEFAULT, (void*)&(e_quant->transmission_through_Si_detector));

                offset[1] = 6;
                H5Sselect_hyperslab(qv_dspace, H5S_SELECT_SET, offset, nullptr, count, nullptr);
                error = H5Dread(qv_id, H5T_NATIVE_DOUBLE, memspace_id, qv_dspace, H5P_DEFAULT, (void*)&(e_quant->transmission_through_air));

                offset[1] = 8;
                H5Sselect_hyperslab(qv_dspace, H5S_SELECT_SET, offset, nullptr, count, nullptr);
                error = H5Dread(qv_id, H5T_NATIVE_DOUBLE, memspace_id, qv_dspace, H5P_DEFAULT, (void*)&(e_quant->e_cal_ratio));
                
                offset[1] = 9;
                H5Sselect_hyperslab(qv_dspace, H5S_SELECT_SET, offset, nullptr, count, nullptr);
                error = H5Dread(qv_id, H5T_NATIVE_DOUBLE, memspace_id, qv_dspace, H5P_DEFAULT, (void*)&(e_quant->calib_curve_val));
                
                e_quants[str_quantifier][data_struct::Element_Symbols[Z]] = e_quant;
            }
        }
        H5Sclose(qv_dspace);
        H5Dclose(qv_id);
    }
    

    delete [] dims_out;
    if(memspace_id > -1)
    {
        H5Sclose(memspace_id);
    }

    H5Sclose(memoryspace_name_id);
    H5Sclose(memoryspace_id);
    H5Sclose(channels_dspace_id);
    H5Dclose(channels_dset_id);
    H5Sclose(dspace_id);
    H5Dclose(dset_id);

    return true;
}

//---------------------------------------------------------------------------


bool MapsH5Model::_load_quantification_10_single(hid_t maps_grp_id, std::string path, std::unordered_map<std::string, Calibration_curve<double> >& quant, std::map<std::string, std::unordered_map<std::string, std::shared_ptr<Element_Quant<double>>>>& e_quants)
{
    hid_t grp_id = -1;
    
    grp_id = H5Gopen(maps_grp_id, path.c_str(), H5P_DEFAULT);
    if (grp_id < 0)
    {
        logW << "Error opening group /MAPS/" << path << "\n";
        return false;
    }

    _load_quantifier(grp_id, STR_SR_CURRENT, quant, e_quants);
    _load_quantifier(grp_id, STR_US_IC, quant, e_quants);
    _load_quantifier(grp_id, STR_US_FM, quant, e_quants);
    _load_quantifier(grp_id, STR_DS_IC, quant, e_quants);

    H5Gclose(grp_id);

    return true;
}

//---------------------------------------------------------------------------

bool MapsH5Model::_load_quantification_10(hid_t maps_grp_id)
{
    _load_quantification_10_single(maps_grp_id, QUANT_V10_LOC_MATRIX_STR, _quant_map_matrix, _all_element_quants[STR_FIT_GAUSS_MATRIX]);
    _load_quantification_10_single(maps_grp_id, QUANT_V10_LOC_NNLS_STR, _quant_map_nnls, _all_element_quants[STR_FIT_NNLS]);
    _load_quantification_10_single(maps_grp_id, QUANT_V10_LOC_ROI_STR, _quant_map_roi, _all_element_quants[STR_FIT_ROI]);
    _load_quantification_standard_10(maps_grp_id);
    return true;
}

//---------------------------------------------------------------------------

// Reads one <base><num_name> / <base><unit_name> pair. Both are optional: files
// written before XRF-Maps saved amps simply have neither, and out_num / out_unit are
// left alone. Returns true if either was read.
static bool read_amp_pair(hid_t grp_id, const std::string& num_path, const std::string& unit_path, double& out_num, std::string& out_unit)
{
    bool found = false;

    hid_t dset_id = H5Dopen(grp_id, num_path.c_str(), H5P_DEFAULT);
    if (dset_id > -1)
    {
        hid_t dspace_id = H5Dget_space(dset_id);
        if (dspace_id > -1)
        {
            if (H5Sget_simple_extent_npoints(dspace_id) == 1)
            {
                double tmp_num = -1.0;
                if (H5Dread(dset_id, H5T_NATIVE_DOUBLE, H5S_ALL, H5S_ALL, H5P_DEFAULT, (void*)&tmp_num) > -1)
                {
                    out_num = tmp_num;
                    found = true;
                }
            }
            H5Sclose(dspace_id);
        }
        H5Dclose(dset_id);
    }

    dset_id = H5Dopen(grp_id, unit_path.c_str(), H5P_DEFAULT);
    if (dset_id > -1)
    {
        hid_t dspace_id = H5Dget_space(dset_id);
        if (dspace_id > -1)
        {
            if (H5Sget_simple_extent_npoints(dspace_id) == 1)
            {
                char tmp_char[256] = { 0 };
                hid_t memtype = H5Tcopy(H5T_C_S1);
                H5Tset_size(memtype, sizeof(tmp_char) - 1);
                if (H5Dread(dset_id, memtype, H5S_ALL, H5S_ALL, H5P_DEFAULT, (void*)&tmp_char[0]) > -1)
                {
                    // the stored string is NUL padded to its full width
                    std::string tmp_unit(tmp_char);
                    tmp_unit.erase(std::remove_if(tmp_unit.begin(), tmp_unit.end(), [](unsigned char c) { return std::isspace(c); }), tmp_unit.end());
                    out_unit = tmp_unit;
                    found = true;
                }
                H5Tclose(memtype);
            }
            H5Sclose(dspace_id);
        }
        H5Dclose(dset_id);
    }

    return found;
}

//---------------------------------------------------------------------------

void MapsH5Model::_load_amp_sensitivities(hid_t maps_grp_id)
{
    _dataset_amps.clear();
    _standard_amps.clear();

    read_amp_pair(maps_grp_id, "Scalers/" + STR_US_AMP_NUM, "Scalers/" + STR_US_AMP_UNIT, _dataset_amps.us_num, _dataset_amps.us_unit);
    read_amp_pair(maps_grp_id, "Scalers/" + STR_DS_AMP_NUM, "Scalers/" + STR_DS_AMP_UNIT, _dataset_amps.ds_num, _dataset_amps.ds_unit);

    for (int i = 0; i < 2; i++)
    {
        std::string base = "Quantification/Standard" + std::to_string(i) + "/Scalers/";
        bool got_us = read_amp_pair(maps_grp_id, base + STR_US_AMP_NUM, base + STR_US_AMP_UNIT, _standard_amps.us_num, _standard_amps.us_unit);
        bool got_ds = read_amp_pair(maps_grp_id, base + STR_DS_AMP_NUM, base + STR_DS_AMP_UNIT, _standard_amps.ds_num, _standard_amps.ds_unit);
        if (got_us || got_ds)
        {
            break;
        }
    }
}

//---------------------------------------------------------------------------

double MapsH5Model::amp_norm_factor(const std::string& scaler_name) const
{
    double dataset_apv = -1.0;
    double standard_apv = -1.0;

    if (scaler_name == STR_DS_IC)
    {
        dataset_apv = _dataset_amps.ds_amps_per_volt();
        standard_apv = _standard_amps.ds_amps_per_volt();
    }
    else if (scaler_name == STR_US_IC)
    {
        dataset_apv = _dataset_amps.us_amps_per_volt();
        standard_apv = _standard_amps.us_amps_per_volt();
    }
    else
    {
        // US_FM, SR_Current and Counts do not come through these amplifiers
        return 1.0;
    }

    if (dataset_apv > 0.0 && standard_apv > 0.0)
    {
        return  standard_apv / dataset_apv;
    }
    return 1.0;
}

//---------------------------------------------------------------------------

bool MapsH5Model::_load_quantification_standard_10(hid_t maps_grp_id)
{
    hid_t ns_dset_id = -1, ns_dspace_id = -1;
    hid_t st_dset_id = -1, st_dspace_id = -1;
    hid_t wn_dset_id = -1, wn_dspace_id = -1;
    hid_t w_dset_id = -1, w_dspace_id = -1;
    hsize_t count_name[1] = { 1 };
    hsize_t offset[1] = { 0 };
    hsize_t count[1] = { 1 };
    hid_t memoryspace_name_id = H5Screate_simple(1, count_name, nullptr);
    int num_standards = 0;
    herr_t err;

    hid_t memtype = H5Tcopy(H5T_C_S1);
    hid_t status = H5Tset_size(memtype, 254);

    ns_dset_id = H5Dopen(maps_grp_id, QUANT_V10_NUM_STANDARDS_STR.c_str(), H5P_DEFAULT);
    if (ns_dset_id < 0)
    {
        H5Sclose(memoryspace_name_id);
        logW << "Error opening group /MAPS/" << QUANT_V10_NUM_STANDARDS_STR << "\n";
        return false;
    }
    else
    {
        ns_dspace_id = H5Dget_space(ns_dset_id);
    }
    
    // read number of standards 
    err = H5Dread(ns_dset_id, H5T_NATIVE_INT, ns_dspace_id, ns_dspace_id, H5P_DEFAULT, &num_standards);
    
    if (err == 0)
    {
        // read in each standard
        for (int i = 0; i < num_standards; i++)
        {
            std::string str_std_name = "";
            std::vector<std::string> element_names;
            std::vector<double> element_weights;


            std::string standard_name_str = QUANT_V10_STANDARD_STR + std::to_string(i) + "/" + STR_STANDARD_NAME;
            st_dset_id = H5Dopen(maps_grp_id, standard_name_str.c_str(), H5P_DEFAULT);
            if (st_dset_id < 0)
            {
                logW << "Error opening group /MAPS/" << standard_name_str << "\n";
                continue;
            }
            else
            {
                st_dspace_id = H5Dget_space(st_dset_id);
            }

            if (st_dset_id > -1)
            {
                char c_standard_name[256] = { 0 };
                err = H5Dread(st_dset_id, memtype, memoryspace_name_id, st_dspace_id, H5P_DEFAULT, (void*)&c_standard_name[0]);
                if (err > -1)
                {
                    str_std_name = std::string(c_standard_name);
                }
                H5Sclose(st_dspace_id);
                H5Dclose(st_dset_id);
            }

            // element weight names
            std::string standard_weight_name_str = QUANT_V10_STANDARD_STR + std::to_string(i) + "/" + STR_ELEMENT_WEIGHTS_NAMES;
            wn_dset_id = H5Dopen(maps_grp_id, standard_weight_name_str.c_str(), H5P_DEFAULT);
            if (wn_dset_id < 0)
            {
                logW << "Error opening group /MAPS/" << standard_weight_name_str << "\n";
                continue;
            }
            else
            {
                wn_dspace_id = H5Dget_space(wn_dset_id);
            }

            if (wn_dset_id > -1)
            {                          
                status = H5Sget_simple_extent_dims(wn_dspace_id, &count[0], nullptr);
                memtype = H5Tcopy(H5T_C_S1);
                status = H5Tset_size(memtype, 254);

                int amt = count[0];
                count[0] = 1;
                hid_t memoryspace_id = H5Screate_simple(1, count, nullptr);
                for (int i = 0; i < amt; i++)
                {
                    char name[256] = { 0 };
                    offset[0] = i;
                    H5Sselect_hyperslab(wn_dspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
                    if (0 == H5Dread(wn_dset_id, memtype, memoryspace_id, wn_dspace_id, H5P_DEFAULT, (void*)&name[0]))
                    {
                        element_names.push_back(std::string(name));
                    }
                }

                H5Sclose(memoryspace_id);
                H5Sclose(wn_dspace_id);
                H5Dclose(wn_dset_id);
            }

            // element weights
            std::string standard_weight_str = QUANT_V10_STANDARD_STR + std::to_string(i) + "/" + STR_ELEMENT_WEIGHTS;            
            w_dset_id = H5Dopen(maps_grp_id, standard_weight_str.c_str(), H5P_DEFAULT);
            if (w_dset_id < 0)
            {
                logW << "Error opening group /MAPS/" << standard_weight_str << "\n";
                continue;
            }
            else
            {
                w_dspace_id = H5Dget_space(w_dset_id);
            }

            if (w_dset_id > -1)
            {
                status = H5Sget_simple_extent_dims(w_dspace_id, &count[0], nullptr);                
                int amt = count[0];
                count[0] = 1;
                hid_t memoryspace_id = H5Screate_simple(1, count, nullptr);
                for (int i = 0; i < amt; i++)
                {
                    double val;
                    offset[0] = i;
                    H5Sselect_hyperslab(w_dspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
                    if (0 == H5Dread(w_dset_id, H5T_NATIVE_DOUBLE, memoryspace_id, w_dspace_id, H5P_DEFAULT, (void*)&val))
                    {
                        element_weights.push_back(val);
                    }
                }
                H5Sclose(memoryspace_id);
                H5Sclose(w_dspace_id);
                H5Dclose(w_dset_id);
            }

            if (str_std_name.length() > 0 && element_names.size() == element_weights.size())
            {
                _quant_standards.emplace_back(data_struct::Quantification_Standard<double>(str_std_name, element_names, element_weights, false, false));
            }

        }
    }

    if (ns_dspace_id > -1)
    {
        H5Sclose(ns_dspace_id);
    }
    if (ns_dset_id > -1)
    {
        H5Dclose(ns_dset_id);
    }
    H5Sclose(memoryspace_name_id);

    return true;
}

//---------------------------------------------------------------------------

bool MapsH5Model::_load_scalers_10(hid_t maps_grp_id)
{
    hid_t sub_grp_id, counts_dset_id, channels_dset_id, counts_dspace_id, channels_dspace_id, fit_int_spec_dset_id;
    hid_t memoryspace_id, memoryspace_name_id, error;
    hsize_t offset[3] = { 0,0,0 };
    hsize_t count[3] = { 1,1,1 };
    hsize_t offset_name[1] = { 0 };
    hsize_t count_name[1] = { 1 };
    char tmp_name[255] = { 0 };
    hid_t   filetype, memtype, status;

    sub_grp_id = H5Gopen(maps_grp_id, "Scalers", H5P_DEFAULT);
    if (sub_grp_id < 0)
    {
        logW << "Error opening group /MAPS/Scalers\n";
        return false;
    }

    counts_dset_id = H5Dopen(sub_grp_id, "Values", H5P_DEFAULT);
    if (counts_dset_id < 0)
    {
        H5Gclose(sub_grp_id);
        logW << "Error opening group /MAPS/Scalers/Values\n";
        return false;
    }
    counts_dspace_id = H5Dget_space(counts_dset_id);

    channels_dset_id = H5Dopen(sub_grp_id, "Names", H5P_DEFAULT);
    if (channels_dset_id < 0)
    {
        H5Sclose(counts_dspace_id);
        H5Dclose(counts_dset_id);
        H5Gclose(sub_grp_id);
        logW << "Error opening group /MAPS/Scalers/Names\n";
        return false;
    }
    channels_dspace_id = H5Dget_space(channels_dset_id);


    int rank = H5Sget_simple_extent_ndims(counts_dspace_id);
    if (rank != 3)
    {
        logW << "Error getting rank for /MAPS/Scalers/Values\n";
        H5Sclose(counts_dspace_id);
        H5Dclose(counts_dset_id);
        H5Gclose(sub_grp_id);
        return false;
    }
    hsize_t* dims_out = new hsize_t[rank];
    unsigned int status_n = H5Sget_simple_extent_dims(counts_dspace_id, &dims_out[0], nullptr);

    //memtype = H5Dget_type(channels_dset_id);
    //filetype = H5Tcopy(H5T_C_S1);
    //H5Tset_size(filetype, 256);
    memtype = H5Tcopy(H5T_C_S1);
    status = H5Tset_size(memtype, 254);

    for (int i = 0; i < 3; i++)
    {
        offset[i] = 0;
        count[i] = dims_out[i];
    }

    //count[0] = 1;

    memoryspace_id = H5Screate_simple(3, count, nullptr);
    memoryspace_name_id = H5Screate_simple(1, count_name, nullptr);
    H5Sselect_hyperslab(memoryspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
    H5Sselect_hyperslab(memoryspace_name_id, H5S_SELECT_SET, offset_name, nullptr, count_name, nullptr);

    float *data_arr = new float[dims_out[0] * dims_out[1] * dims_out[2]];
    H5Sselect_hyperslab(counts_dspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
    error = H5Dread(counts_dset_id, H5T_NATIVE_FLOAT, memoryspace_id, counts_dspace_id, H5P_DEFAULT, (void*)(data_arr));
    if (error > -1)
    {
        hsize_t doffset = 0;
        for (hsize_t el_idx = 0; el_idx < dims_out[0]; el_idx++)
        {
            offset[0] = el_idx;
            offset_name[0] = el_idx;
            memset(&tmp_name[0], 0, 254);
            H5Sselect_hyperslab(channels_dspace_id, H5S_SELECT_SET, offset_name, nullptr, count_name, nullptr);
            error = H5Dread(channels_dset_id, memtype, memoryspace_name_id, channels_dspace_id, H5P_DEFAULT, (void*)&tmp_name[0]);
            if (error > -1)
            {
                std::string el_name = std::string(tmp_name);
                _scalers.emplace(std::pair<std::string, data_struct::ArrayXXr<float>>(el_name, data_struct::ArrayXXr<float>()));
                _scalers.at(el_name).resize(count[1], count[2]);
                doffset = (el_idx * count[1] * count[2]);
                memcpy((void*)(_scalers.at(el_name).data()), &data_arr[doffset], count[1] * count[2] * sizeof(float));
                
                //H5Sselect_hyperslab(counts_dspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
                //error = H5Dread(counts_dset_id, H5T_NATIVE_FLOAT, memoryspace_id, counts_dspace_id, H5P_DEFAULT, (void*)(_scalers.at(el_name).data()));
            }
        }
    }
    else
    {
        logW<<"Could not load scalers from hdf5\n";
    }
    delete [] data_arr;
    delete[]dims_out;
    H5Tclose(memtype);
    H5Sclose(memoryspace_name_id);
    H5Sclose(memoryspace_id);
    H5Sclose(channels_dspace_id);
    H5Dclose(channels_dset_id);
    H5Sclose(counts_dspace_id);
    H5Dclose(counts_dset_id);
    H5Gclose(sub_grp_id);

    //nan to 0.f
    for (auto& itr : _scalers)
    {
        itr.second = itr.second.unaryExpr([](float v) { return std::isfinite(v) ? v : 0.0f; });
    }

    return true;
}

//---------------------------------------------------------------------------

bool MapsH5Model::_load_scan_10(hid_t maps_grp_id)
{
    std::string extra_pvs_desc = "Scan/Extra_PVs/Description";
    std::string extra_pvs_name = "Scan/Extra_PVs/Names";
    std::string extra_pvs_unit = "Scan/Extra_PVs/Unit";
    std::string extra_pvs_val = "Scan/Extra_PVs/Values";
    std::string x_axis_loc = "Scan/x_axis";
    std::string y_axis_loc = "Scan/y_axis";
    std::string req_cols_loc = STR_SCAN+"/"+STR_REQUESTED_COLS;
    std::string req_rows_loc = STR_SCAN+"/"+STR_REQUESTED_ROWS;
    std::string scan_type_loc = "Scan/scan_type";
    std::string scan_polarity_pattern_loc = "Scan/"+STR_POLARITY_PATTERN;
    hsize_t offset[1] = { 0, };
    hsize_t count[1] = { 1 };
    hid_t   filetype, memtype, status;
    char tmp_name[255] = {0};
    char tmp_name2[255] = {0};

    hid_t desc_id = H5Dopen(maps_grp_id, extra_pvs_desc.c_str(), H5P_DEFAULT);
    hid_t name_id = H5Dopen(maps_grp_id, extra_pvs_name.c_str(), H5P_DEFAULT);
    hid_t unit_id = H5Dopen(maps_grp_id, extra_pvs_unit.c_str(), H5P_DEFAULT);
    hid_t val_id = H5Dopen(maps_grp_id, extra_pvs_val.c_str(), H5P_DEFAULT);
    hid_t x_id = H5Dopen(maps_grp_id, x_axis_loc.c_str(), H5P_DEFAULT);
    hid_t y_id = H5Dopen(maps_grp_id, y_axis_loc.c_str(), H5P_DEFAULT);
    hid_t scan_type_id = H5Dopen(maps_grp_id, scan_type_loc.c_str(), H5P_DEFAULT);
    hid_t polarity_pattern_id = H5Dopen(maps_grp_id, scan_polarity_pattern_loc.c_str(), H5P_DEFAULT);
    hid_t req_rows_id = H5Dopen(maps_grp_id, req_rows_loc.c_str(), H5P_DEFAULT);
    hid_t req_cols_id = H5Dopen(maps_grp_id, req_cols_loc.c_str(), H5P_DEFAULT);

    filetype = H5Tcopy(H5T_C_S1);
    H5Tset_size(filetype, 256);
    memtype = H5Tcopy(H5T_C_S1);
    status = H5Tset_size(memtype, 255);

    if(scan_type_id > -1)
    {
        hid_t dataspace_id = H5Dget_space(scan_type_id);
        if(dataspace_id > -1)
        {
            hid_t error = H5Dread(scan_type_id, memtype, dataspace_id, dataspace_id, H5P_DEFAULT, (void*)&tmp_name[0]);
            if(error == 0)
            {
                _scan_type_as_str = std::string(tmp_name);
            }
            H5Sclose(dataspace_id);
        }
        H5Dclose(scan_type_id);
    }
    if(req_rows_id > -1)
    {
        hid_t dataspace_id = H5Dget_space(req_rows_id);
        if(dataspace_id > -1)
        {
            hid_t error = H5Dread(req_rows_id, H5T_NATIVE_INT32, dataspace_id, dataspace_id, H5P_DEFAULT, (void*)&_requested_rows);
            if(error != 0)
            {
                _requested_rows = 0;
            }
            H5Sclose(dataspace_id);
        }
        H5Dclose(req_rows_id);
    }
    if(req_cols_id > -1)
    {
        hid_t dataspace_id = H5Dget_space(req_cols_id);
        if(dataspace_id > -1)
        {
            hid_t error = H5Dread(req_cols_id, H5T_NATIVE_INT32, dataspace_id, dataspace_id, H5P_DEFAULT, (void*)&_requested_cols);
            if(error != 0)
            {
                _requested_cols = 0;
            }
            H5Sclose(dataspace_id);
        }
        H5Dclose(req_cols_id);
    }

    if(polarity_pattern_id > -1)
    {
        hid_t dataspace_id = H5Dget_space(polarity_pattern_id);
        if(dataspace_id > -1)
        {
            hid_t error = H5Dread(polarity_pattern_id, memtype, dataspace_id, dataspace_id, H5P_DEFAULT, (void*)&tmp_name2[0]);
            if(error == 0)
            {
                _polarity_pattern_str = std::string(tmp_name2);
            }
            H5Sclose(dataspace_id);
        }
        H5Dclose(polarity_pattern_id);
    }

    if (desc_id > -1 && name_id > -1 && unit_id > -1 && val_id > -1)
    {
        hid_t dataspace_id = H5Dget_space(desc_id);
        int rank = H5Sget_simple_extent_ndims(dataspace_id);
        if (rank == 1)
        {
            hsize_t dims_in[1] = { 0 };
            int status_n = H5Sget_simple_extent_dims(dataspace_id, &dims_in[0], nullptr);
            if (status_n > -1)
            {

                hid_t memoryspace_id = H5Screate_simple(1, count, nullptr);
                for (hsize_t i = 0; i < dims_in[0]; i++)
                {
                    data_struct::Extra_PV epv;
                    offset[0] = i;
                    H5Sselect_hyperslab(dataspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);

                    memset(&tmp_name[0], 0, 254);
                    hid_t error = H5Dread(desc_id, memtype, memoryspace_id, dataspace_id, H5P_DEFAULT, (void*)&tmp_name[0]);
                    epv.description = std::string(tmp_name);

                    
                    memset(&tmp_name[0], 0, 254);
                    error = H5Dread(name_id, memtype, memoryspace_id, dataspace_id, H5P_DEFAULT, (void*)&tmp_name[0]);
                    epv.name = std::string(tmp_name);

                    
                    memset(&tmp_name[0], 0, 254);
                    error = H5Dread(unit_id, memtype, memoryspace_id, dataspace_id, H5P_DEFAULT, (void*)&tmp_name[0]);
                    epv.unit = std::string(tmp_name);

                    
                    memset(&tmp_name[0], 0, 254);
                    error = H5Dread(val_id, memtype, memoryspace_id, dataspace_id, H5P_DEFAULT, (void*)&tmp_name[0]);
                    epv.value = std::string(tmp_name);


                    _scan_info.extra_pvs.push_back(epv);
                }
                if(memoryspace_id > -1)
                {
                    H5Sclose(memoryspace_id);
                }
            }
        }
        if(dataspace_id > -1)
        {
            H5Sclose(dataspace_id);
        }
    }
    if (desc_id > -1)
    {
        H5Dclose(desc_id);
    }
    if (name_id > -1)
    {
        H5Dclose(name_id);
    }
    if (unit_id > -1)
    {
        H5Dclose(unit_id);
    }
    if (val_id > -1)
    {
        H5Dclose(val_id);
    }

    if (x_id > -1 && y_id > -1)
    {
        hid_t x_space_id = H5Dget_space(x_id);
        hid_t y_space_id = H5Dget_space(y_id);
        
        hsize_t x_dims_in[2] = { 0,0 };
        hsize_t y_dims_in[2] = { 0,0 };
        int dims = H5Sget_simple_extent_ndims(x_space_id);
        int xstatus_n = H5Sget_simple_extent_dims(x_space_id, &x_dims_in[0], nullptr);
        int ystatus_n = H5Sget_simple_extent_dims(y_space_id, &y_dims_in[0], nullptr);
        if (xstatus_n > -1 && ystatus_n > -1)
        {
            if(dims == 1)
            {
                _x_axis.resize(1, x_dims_in[0]);
                _y_axis.resize(y_dims_in[0],1);
            }
            else if(dims == 2)
            {
                _x_axis.resize(x_dims_in[0], x_dims_in[1]);
                _y_axis.resize(y_dims_in[0],y_dims_in[1]);
            }
            else
            {
                logE<<"Can not load dims size "<<dims<<"\n";
                if (x_space_id > -1)
                {
                    H5Sclose(x_space_id);
                }
                if (y_space_id > -1)
                {
                    H5Sclose(y_space_id);
                }
                if (x_id > -1)
                {
                    H5Dclose(x_id);
                }
                if(y_id > -1)
                {
                    H5Dclose(y_id);
                }
                return false;
            }
            
            hid_t error = H5Dread(x_id, H5T_NATIVE_FLOAT, x_space_id, x_space_id, H5P_DEFAULT, _x_axis.data());
            if (error > 0)
            {
                logW << "Could not load x_axis\n";
            }
            error = H5Dread(y_id, H5T_NATIVE_FLOAT, y_space_id, y_space_id, H5P_DEFAULT, _y_axis.data());
            if (error > 0)
            {
                logW << "Could not load y_axis\n";
            }
        }

        if (x_space_id > -1)
        {
            H5Sclose(x_space_id);
        }
        if (y_space_id > -1)
        {
            H5Sclose(y_space_id);
        }


    }

    if (x_id > -1)
    {
        H5Dclose(x_id);
    }
    if(y_id > -1)
    {
        H5Dclose(y_id);
    }

    return true;
}

//---------------------------------------------------------------------------

bool MapsH5Model::_load_integrated_spectra_10(hid_t file_id)
{
    hid_t dset_id;
    hid_t memoryspace_id, error;
    hsize_t offset[1] = { 0,};
    hsize_t count[1] = { 1 };

    std::string max_path = "/MAPS/Spectra/" + STR_INT_SPEC + "/" + STR_MAX_CHANNELS_INT_SPEC;
    std::string max_10_path = "/MAPS/Spectra/" + STR_INT_SPEC + "/" + STR_MAX10_INT_SPEC;

    if ( is_polar_xanes_scan() )
    {
        std::string lhcp_path = "/MAPS/Spectra/" + STR_INT_SPEC + "/" + STR_LHCP_SPECTRA;
        dset_id = H5Dopen(file_id, lhcp_path.c_str(), H5P_DEFAULT);
        if (dset_id > -1)
        {
            hid_t dataspace_id = H5Dget_space(dset_id);
            int rank = H5Sget_simple_extent_ndims(dataspace_id);
            if (rank == 1)
            {
                hsize_t dims_in[1] = { 0 };
                int status_n = H5Sget_simple_extent_dims(dataspace_id, &dims_in[0], nullptr);
                if (status_n > -1)
                {
                    for (int i = 0; i < rank; i++)
                    {
                        offset[i] = 0;
                        count[i] = dims_in[i];
                    }

                    _lhcp_integrated_spectra.resize(dims_in[0]);

                    count[0] = dims_in[0];

                    memoryspace_id = H5Screate_simple(1, count, nullptr);
                    H5Sselect_hyperslab(memoryspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
                    H5Sselect_hyperslab(dataspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);

                    error = H5Dread(dset_id, H5T_NATIVE_DOUBLE, memoryspace_id, dataspace_id, H5P_DEFAULT, (void*)&(_lhcp_integrated_spectra)[0]);
                    _lhcp_integrated_spectra.set_nan_to_near_zero();
                    H5Sclose(memoryspace_id);
                }
            }
            H5Sclose(dataspace_id);
            H5Dclose(dset_id);
        }

        std::string rhcp_path = "/MAPS/Spectra/" + STR_INT_SPEC + "/" + STR_RHCP_SPECTRA;
        dset_id = H5Dopen(file_id, rhcp_path.c_str(), H5P_DEFAULT);
        if (dset_id > -1)
        {
            hid_t dataspace_id = H5Dget_space(dset_id);
            int rank = H5Sget_simple_extent_ndims(dataspace_id);
            if (rank == 1)
            {
                hsize_t dims_in[1] = { 0 };
                int status_n = H5Sget_simple_extent_dims(dataspace_id, &dims_in[0], nullptr);
                if (status_n > -1)
                {
                    for (int i = 0; i < rank; i++)
                    {
                        offset[i] = 0;
                        count[i] = dims_in[i];
                    }

                    _rhcp_integrated_spectra.resize(dims_in[0]);

                    count[0] = dims_in[0];

                    memoryspace_id = H5Screate_simple(1, count, nullptr);
                    H5Sselect_hyperslab(memoryspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
                    H5Sselect_hyperslab(dataspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);

                    error = H5Dread(dset_id, H5T_NATIVE_DOUBLE, memoryspace_id, dataspace_id, H5P_DEFAULT, (void*)&(_rhcp_integrated_spectra)[0]);
                    _rhcp_integrated_spectra.set_nan_to_near_zero();
                    H5Sclose(memoryspace_id);
                }
            }
            H5Sclose(dataspace_id);
            H5Dclose(dset_id);
        }
    }
    

    dset_id = H5Dopen(file_id, max_path.c_str(), H5P_DEFAULT);
    if (dset_id > -1)
    {
        hid_t dataspace_id = H5Dget_space(dset_id);
        int rank = H5Sget_simple_extent_ndims(dataspace_id);
        if (rank == 1)
        {
            hsize_t dims_in[1] = { 0 };
            int status_n = H5Sget_simple_extent_dims(dataspace_id, &dims_in[0], nullptr);
            if (status_n > -1)
            {
                for (int i = 0; i < rank; i++)
                {
                    offset[i] = 0;
                    count[i] = dims_in[i];
                }

                auto spectra = std::make_shared<ArrayDr>(dims_in[0]);

                count[0] = dims_in[0];

                memoryspace_id = H5Screate_simple(1, count, nullptr);
                H5Sselect_hyperslab(memoryspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
                H5Sselect_hyperslab(dataspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);

                error = H5Dread(dset_id, H5T_NATIVE_DOUBLE, memoryspace_id, dataspace_id, H5P_DEFAULT, (void*)&(*spectra)[0]);
                if (error > -1)
                {
                    *spectra = spectra->unaryExpr([](double v) { return std::isfinite(v)? v : 0.0000001f; });
                    _max_chan_spec_dict.insert({ "Max_Channels", spectra });

                }
                H5Sclose(memoryspace_id);
            }
        }
        H5Sclose(dataspace_id);
        H5Dclose(dset_id);
    }

    dset_id = H5Dopen(file_id, max_10_path.c_str(), H5P_DEFAULT);
    if (dset_id > -1)
    {
        hid_t dataspace_id = H5Dget_space(dset_id);
        int rank = H5Sget_simple_extent_ndims(dataspace_id);
        if (rank == 1)
        {
            hsize_t dims_in[1] = { 0 };
            int status_n = H5Sget_simple_extent_dims(dataspace_id, &dims_in[0], nullptr);
            if (status_n > -1)
            {
                for (int i = 0; i < rank; i++)
                {
                    offset[i] = 0;
                    count[i] = dims_in[i];
                }

                auto spectra = std::make_shared<ArrayDr>(dims_in[0]);

                count[0] = dims_in[0];

                memoryspace_id = H5Screate_simple(1, count, nullptr);
                H5Sselect_hyperslab(memoryspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
                H5Sselect_hyperslab(dataspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);

                error = H5Dread(dset_id, H5T_NATIVE_DOUBLE, memoryspace_id, dataspace_id, H5P_DEFAULT, (void*)&(*spectra)[0]);
                if (error > -1)
                {
                    _max_chan_spec_dict.insert({ "Max_10_Channels", spectra });

                }
                H5Sclose(memoryspace_id);
            }
        }
        H5Sclose(dataspace_id);
        H5Dclose(dset_id);
    }

    return io::file::HDF5_IO::inst()->load_integrated_spectra_analyzed_h5(_filepath.toStdString(), &_integrated_spectra);

}

//---------------------------------------------------------------------------

bool MapsH5Model::get_copy_lhcp_rhcp_spectra(data_struct::Spectra<double>& out_lhcp_spectra, data_struct::Spectra<double>& out_rhcp_spectra)
{
    out_lhcp_spectra = _lhcp_integrated_spectra;
    out_rhcp_spectra = _rhcp_integrated_spectra;
    return true;
}

//---------------------------------------------------------------------------

bool MapsH5Model::load_pixel_spectra(const std::pair<int, int>& point, ArrayDr& spectra)
{
    // Reached from a click on the map, so this is the easiest way for a user
    // to hit the freeze while a fit runs.
    if (hdf5::busy_for_gui_thread())
    {
        logW << "HDF5 is busy with a running fit, can not load pixel spectra\n";
        return false;
    }
    hdf5::Lock hdf5_lock(hdf5::mutex());

    std::string mca_arr_path_10 = "/MAPS/Spectra/mca_arr";
    std::string mca_arr_path_9 = "/MAPS/mca_arr";

    hid_t file_id = H5Fopen(_filepath.toStdString().c_str(), H5F_ACC_RDONLY, H5P_DEFAULT);
    if(file_id < 0)
    {
        logW<<"Error opening file "<<_filepath.toStdString() << "\n";
        return false;
    }

    hid_t dset_id = H5Dopen(file_id, mca_arr_path_10.c_str(), H5P_DEFAULT);
    if (dset_id < 0)
    {
        dset_id = H5Dopen(file_id, mca_arr_path_9.c_str(), H5P_DEFAULT);
        if (dset_id < 0)
        {
            H5Fclose(file_id);;
            return false;
        }
    }

    bool isReadVal = false;
    hid_t dataspace_id = H5Dget_space(dset_id);
    int rank = H5Sget_simple_extent_ndims(dataspace_id);
    if (rank == 3)
    {
        hsize_t offset[3] = { 0, 0, 0 };
        hsize_t count[3] = { 0, 1, 1 };
        hsize_t dims_in[3] = { 0, 0, 0 };
        int status_n = H5Sget_simple_extent_dims(dataspace_id, &dims_in[0], nullptr);
        if (status_n > -1)
        {
            count[0] = dims_in[0];
            spectra.resize(dims_in[0]);
            if(point.second < dims_in[1] && point.first < dims_in[2])
            {
                offset[1] = point.second;
                offset[2] = point.first;
                hid_t memoryspace_id = H5Screate_simple(3, count, nullptr);
				H5Sselect_hyperslab(dataspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);

				herr_t err = H5Dread(dset_id, H5T_NATIVE_DOUBLE, memoryspace_id, dataspace_id, H5P_DEFAULT, spectra.data());
                if (err > -1)
                {
                    isReadVal = true;
                }
                H5Sclose(memoryspace_id);
            }
            else
            {
                logW<<"Can not load out of bounds. Requested: row "<<point.first<<" , col "<< point.second << " dims = "<<dims_in[1]<<" , "<<dims_in[2]<<"\n"; 
            }
        }
        else
        {
            logW<<"Could not read mca_arr dims.\n";
        }
    }
    else
    {
        logW<<"Rank is "<<rank<<" , should == 3, can not load this.\n";
    }
    H5Sclose(dataspace_id);
    H5Dclose(dset_id);
    H5Fclose(file_id);
    return isReadVal;
}

//---------------------------------------------------------------------------

bool MapsH5Model::_load_counts_10(hid_t maps_grp_id)
{

    hid_t analyzed_grp_id;

    std::string analyzed_groups[] = {"Fitted", "NNLS", "ROI", "SVD"};

    analyzed_grp_id = H5Gopen(maps_grp_id, "XRF_Analyzed", H5P_DEFAULT);
    if(analyzed_grp_id < 0)
    {
        logW<<"Error opening group /MAPS/XRF_Analyzed\n";
        return false;
    }

    bool loaded_any_counts = false;
    for( std::string group_name : analyzed_groups )
    {
        loaded_any_counts = _load_analyzed_counts_10(analyzed_grp_id, group_name)
            || loaded_any_counts;
    }

    H5Gclose(analyzed_grp_id);

    return loaded_any_counts;
}

//---------------------------------------------------------------------------

bool MapsH5Model::_load_analyzed_counts_10(hid_t analyzed_grp_id, std::string group_name)
{

    hid_t sub_grp_id, counts_dset_id, channels_dset_id, counts_dspace_id, channels_dspace_id, fit_int_spec_dset_id;
    hid_t memoryspace_id, memoryspace_name_id, error;
    hsize_t offset[3] = {0,0,0};
    hsize_t count[3] = {1,1,1};
    hsize_t offset_name[1] = {0};
    hsize_t count_name[1] = {1};
    char tmp_name[255] = {0};
    hid_t   filetype, memtype, status;

    sub_grp_id = H5Gopen(analyzed_grp_id, group_name.c_str(), H5P_DEFAULT);
    if(sub_grp_id < 0)
    {
        logW<<"Error opening group /MAPS/XRF_Analyzed/"<<group_name.c_str() << "\n";
        return false;
    }

    counts_dset_id = H5Dopen(sub_grp_id, "Counts_Per_Sec", H5P_DEFAULT);
    if(counts_dset_id < 0)
    {
        H5Gclose(sub_grp_id);
        logW<<"Error opening group /MAPS/XRF_Analyzed/"<<group_name.c_str()<<"/Counts_Per_Sec\n";
        return false;
    }
    counts_dspace_id = H5Dget_space(counts_dset_id);

    channels_dset_id = H5Dopen(sub_grp_id, "Channel_Names", H5P_DEFAULT);
    if(channels_dset_id < 0)
    {
        H5Sclose(counts_dspace_id);
        H5Dclose(counts_dset_id);
        H5Gclose(sub_grp_id);
        logW<<"Error opening group /MAPS/XRF_Analyzed/"<<group_name.c_str()<<"/Channel_Names\n";
        return false;
    }
    channels_dspace_id = H5Dget_space(channels_dset_id);

    
	fit_int_spec_dset_id = H5Dopen(sub_grp_id, STR_FIT_INT_SPEC.c_str(), H5P_DEFAULT);
	if (fit_int_spec_dset_id > -1)
	{
		hid_t dataspace_id = H5Dget_space(fit_int_spec_dset_id);
		int rank = H5Sget_simple_extent_ndims(dataspace_id);
		if (rank == 1)
		{
			hsize_t dims_in[1] = { 0 };
			int status_n = H5Sget_simple_extent_dims(dataspace_id, &dims_in[0], nullptr);
			if (status_n > -1)
			{
				for (int i = 0; i < rank; i++)
				{
					offset[i] = 0;
					count[i] = dims_in[i];
				}

				auto spectra = std::make_shared<ArrayDr>(dims_in[0]);

				count[0] = dims_in[0];

				memoryspace_id = H5Screate_simple(1, count, nullptr);
				H5Sselect_hyperslab(memoryspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
				H5Sselect_hyperslab(dataspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);

				error = H5Dread(fit_int_spec_dset_id, H5T_NATIVE_DOUBLE, memoryspace_id, dataspace_id, H5P_DEFAULT, (void*)&(*spectra)[0]);
                if ( is_polar_xanes_scan() )
                {
                    *spectra = *spectra / 2.0;
                }

				_fit_int_spec_dict.insert({ group_name , spectra });
                H5Sclose(memoryspace_id);
			}
		}
        H5Sclose(dataspace_id);
        H5Dclose(fit_int_spec_dset_id);
	}
	
    fit_int_spec_dset_id = H5Dopen(sub_grp_id, STR_FIT_INT_BACKGROUND.c_str(), H5P_DEFAULT);
	if (fit_int_spec_dset_id > -1)
	{
		hid_t dataspace_id = H5Dget_space(fit_int_spec_dset_id);
		int rank = H5Sget_simple_extent_ndims(dataspace_id);
		if (rank == 1)
		{
			hsize_t dims_in[1] = { 0 };
			int status_n = H5Sget_simple_extent_dims(dataspace_id, &dims_in[0], nullptr);
			if (status_n > -1)
			{
				for (int i = 0; i < rank; i++)
				{
					offset[i] = 0;
					count[i] = dims_in[i];
				}

				auto spectra = std::make_shared<ArrayDr>(dims_in[0]);

				count[0] = dims_in[0];

				memoryspace_id = H5Screate_simple(1, count, nullptr);
				H5Sselect_hyperslab(memoryspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
				H5Sselect_hyperslab(dataspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);

				error = H5Dread(fit_int_spec_dset_id, H5T_NATIVE_DOUBLE, memoryspace_id, dataspace_id, H5P_DEFAULT, (void*)&(*spectra)[0]);
				//_fit_int_spec_dict.insert({ group_name+"_Background" , spectra });
                if ( is_polar_xanes_scan() )
                {
                    *spectra = *spectra / 2.0;
                }
				_fit_int_spec_dict.insert({ "Background" , spectra });
                H5Sclose(memoryspace_id);
			}
		}
        H5Sclose(dataspace_id);
        H5Dclose(fit_int_spec_dset_id);
	}

    int rank = H5Sget_simple_extent_ndims(counts_dspace_id);
    if (rank != 3)
    {
        logW<<"Error getting rank for  /MAPS/XRF_Analyzed/"<<group_name.c_str()<<"/Channel_Names\n";
        H5Sclose(counts_dspace_id);
        H5Dclose(counts_dset_id);
        H5Gclose(sub_grp_id);
        return false;
    }
    hsize_t* dims_out = new hsize_t[rank];
    unsigned int status_n = H5Sget_simple_extent_dims(counts_dspace_id, &dims_out[0], nullptr);

    filetype = H5Tcopy (H5T_C_S1);
    H5Tset_size (filetype, 256);
    memtype = H5Tcopy (H5T_C_S1);
    status = H5Tset_size (memtype, 255);

    for (int i=0; i < 3; i++)
    {
       offset[i] = 0;
       count[i] = dims_out[i];
    }

    //count[0] = 1;

    auto xrf_counts_owner = std::make_unique<data_struct::Fit_Count_Dict<float>>();
    data_struct::Fit_Count_Dict<float> *xrf_counts = xrf_counts_owner.get();
    _analyzed_counts.insert( {group_name, std::move(xrf_counts_owner)} );

    memoryspace_id = H5Screate_simple(3, count, nullptr);
    memoryspace_name_id = H5Screate_simple(1, count_name, nullptr);
    H5Sselect_hyperslab (memoryspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
    H5Sselect_hyperslab (memoryspace_name_id, H5S_SELECT_SET, offset_name, nullptr, count_name, nullptr);

    float *data_arr = new float[dims_out[0] * dims_out[1] * dims_out[2]];
    H5Sselect_hyperslab(counts_dspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
    error = H5Dread(counts_dset_id, H5T_NATIVE_FLOAT, memoryspace_id, counts_dspace_id, H5P_DEFAULT, (void*)(data_arr));
    if(error >-1 )
    {
        hsize_t doffset = 0;
        for(hsize_t el_idx=0; el_idx < dims_out[0]; el_idx++)
        {
            offset[0] = el_idx;
            offset_name[0] = el_idx;
            memset(&tmp_name[0], 0, 254);
            H5Sselect_hyperslab (channels_dspace_id, H5S_SELECT_SET, offset_name, nullptr, count_name, nullptr);
            error = H5Dread (channels_dset_id, memtype, memoryspace_name_id, channels_dspace_id, H5P_DEFAULT, (void*)&tmp_name[0]);
            if(error > -1)
            {
                std::string el_name = std::string(tmp_name);
                xrf_counts->emplace(std::pair<std::string,data_struct::ArrayXXr<float>>(el_name, data_struct::ArrayXXr<float>() ));
                xrf_counts->at(el_name).resize(count[1], count[2]);

                doffset = (el_idx * count[1] * count[2]);
                memcpy((void*)(xrf_counts->at(el_name).data()), &data_arr[doffset], count[1] * count[2] * sizeof(float));
                
                //H5Sselect_hyperslab (counts_dspace_id, H5S_SELECT_SET, offset, nullptr, count, nullptr);
                //error = H5Dread (counts_dset_id, H5T_NATIVE_FLOAT, memoryspace_id, counts_dspace_id, H5P_DEFAULT, (void*)(xrf_counts->at(el_name).data()));
            }
        }
    }
    else
    {
        logW<<"Could not load counts!\n";
    }
    delete []data_arr;
    delete []dims_out;

    H5Sclose(memoryspace_name_id);
    H5Sclose(memoryspace_id);
    H5Sclose(channels_dspace_id);
    H5Dclose(channels_dset_id);
    H5Sclose(counts_dspace_id);
    H5Dclose(counts_dset_id);
    H5Gclose(sub_grp_id);

    //nan to 0.f
    for(auto& itr : *xrf_counts)
    {
        itr.second = itr.second.unaryExpr([](float v) { return std::isfinite(v)? v : 0.0f; });
    }

    return true;
}


//---------------------------------------------------------------------------

bool MapsH5Model::_load_interferometer_10(hid_t maps_grp_id)
{
    bool retval = false;
    std::string vals_str = "/"+STR_MAPS+"/"+STR_SCAN+"/"+STR_INTERFEROMETER+"/"+STR_VALUES;
    hid_t dset_val_id = H5Dopen(maps_grp_id, vals_str.c_str(), H5P_DEFAULT);
    if(dset_val_id > -1)
    {
        hid_t dspace_vals = H5Dget_space(dset_val_id);
        int rank_val = H5Sget_simple_extent_ndims(dspace_vals);
        if (rank_val == 2 )
        {
            hsize_t dims_in[2] = { 0, 0 };
            H5Sget_simple_extent_dims(dspace_vals, &dims_in[0], nullptr);
            _interferometer_arr.resize(dims_in[0], dims_in[1]);
            herr_t status = H5Dread(dset_val_id, H5T_NATIVE_FLOAT, dspace_vals, dspace_vals, H5P_DEFAULT, _interferometer_arr.data());
            if(status > -1)
            {
                retval = true;
            }
        }
        H5Sclose(dspace_vals);
        H5Dclose(dset_val_id);
        return retval;
    }

    return retval;
}

//---------------------------------------------------------------------------

void MapsH5Model::_genreate_maps_from_interferometer()
{

    unsigned int disc_x = 200;
    unsigned int disc_y = 200;
    
    if(_requested_rows > 0)
    {
        disc_y = _requested_rows;
        if( (_interferometer_arr.rows()-1) > disc_y)
        {
            disc_x = (unsigned int)((_interferometer_arr.rows()-1) / disc_y);
        }
        else if(_requested_cols > 0)
        {
            disc_x = _requested_cols - 10;
        }
    }
    // ISN currently saved 24 points
    if(_interferometer_arr.cols() > 22)
    {
        //Eigen::Index x_axis_idx = 7;
        //Eigen::Index y_axis_idx = 3;
    
/*
 
avg_interf = interf_data.groupby('Counter3').mean()[1:]
    triggers = avg_interf.index.values
    if processing_method == 'basic':
        x_pos = avg_interf['I15 (X)'].values/np.cos(-1*np.radians(th))
        y_pos = avg_interf['I7 (Y ds)'].values
    elif processing_method == 'averaging':
        avg_interf = avg_interf - avg_interf.iloc[0]  # subtract the first point to set it as origin
        x1 = avg_interf['I15 (X)'].values
        x2 = avg_interf['I10 (X-us)'].values
        x3 = avg_interf['I11 (X-ds)'].values
        y1 = avg_interf['I7 (Y ds)'].values
        y2 = avg_interf['I8 (Y us-ob)'].values
        y3 = avg_interf['I9 (Y us-ib)'].values
        z = avg_interf['I12 (Z)'].values
        x_avg = (x1 + x2 + x3) / 3
        y_avg = (y1 + y2 + y3) / 3
        x_pos = -np.sqrt(x_avg**2 + z**2)
        y_pos = y_avg
*/
        logI<<"Generating maps using interferometer cols: x axis = interferometer[7], y axis = interferometer[3]\n";
        float min_x = std::numeric_limits<float>::max();
        float max_x = -std::numeric_limits<float>::max();

        float min_y = std::numeric_limits<float>::max();
        float max_y = -std::numeric_limits<float>::max();
        // last row is all 0's , need to fix in xrf_maps
       
        for(Eigen::Index r = 0; r <_interferometer_arr.rows()-1; r++)
        {   
            //basic 
//            float xval = _interferometer_arr(r,x_axis_idx);
//            float yval = _interferometer_arr(r,y_axis_idx);

            float x1 = _interferometer_arr(r, I15_X);
            float x2 = _interferometer_arr(r, I10_X_us);
            float x3 = _interferometer_arr(r, I11_X_ds);
            float y1 = _interferometer_arr(r, I7_Y_ds);
            float y2 = _interferometer_arr(r, I8_Y_us_ob);
            float y3 = _interferometer_arr(r, I9_Y_us_ib);
            float z = _interferometer_arr(r, I12_Z);
            float x_avg = (x1 + x2 + x3) / 3.0f;
            float y_avg = (y1 + y2 + y3) / 3.0f;
            float xval = - std::sqrt(std::pow(x_avg,2.0) + std::pow(z,2.0));
            float yval = y_avg;

            min_x = std::min(min_x, xval);
            max_x = std::max(max_x, xval);

            min_y = std::min(min_y, yval);
            max_y = std::max(max_y, yval);
        }
        //logI<<min_x<<" "<<max_x<<" : "<<min_y<<" "<<max_y<<"\n";
        
        _x_axis.resize(disc_y, disc_x);
        _y_axis.resize(disc_y, disc_x);

        std::map<std::string, data_struct::Fit_Count_Dict<float>> tmp_analyzed_counts;
        std::map<std::string, data_struct::ArrayXXr<float>> tmp_scalers = _scalers;
        // copy _analyzed_counts to tmp_analyzed_counts and resize _analyzed_counts to discretized size
        for(auto& itr: _analyzed_counts)
        {
            tmp_analyzed_counts.emplace(itr.first, data_struct::Fit_Count_Dict<float>());
            for(auto& itr2: *(itr.second))
            {
                tmp_analyzed_counts[itr.first][itr2.first].resize(itr2.second.rows(), itr2.second.cols());
                tmp_analyzed_counts[itr.first][itr2.first] = itr2.second;
                itr2.second.setZero(disc_y, disc_x);
            }
        }
        for(auto& itr: _scalers)
        {
            itr.second.setZero(disc_y, disc_x);
        }

        float total_x = (max_x - min_x);
        float total_y = (max_y - min_y);

        if(total_x == 0.0)
        {
            total_x = 1.0;
        }
        if(total_y == 0.0)
        {
            total_y = 1.0;
        }

        for(Eigen::Index r = 0; r <_interferometer_arr.rows()-1; r++)
        {
            // basic
            //float x_val = _interferometer_arr(r,x_axis_idx);
            //float y_val = _interferometer_arr(r,y_axis_idx);

            // calc
            float x1 = _interferometer_arr(r, I15_X);
            float x2 = _interferometer_arr(r, I10_X_us);
            float x3 = _interferometer_arr(r, I11_X_ds);
            float y1 = _interferometer_arr(r, I7_Y_ds);
            float y2 = _interferometer_arr(r, I8_Y_us_ob);
            float y3 = _interferometer_arr(r, I9_Y_us_ib);
            float z = _interferometer_arr(r, I12_Z);
            float x_avg = (x1 + x2 + x3) / 3.0f;
            float y_avg = (y1 + y2 + y3) / 3.0f;
            float x_val = - std::sqrt(std::pow(x_avg,2.0) + std::pow(z,2.0));
            float y_val = y_avg;

            float x_per = (x_val - min_x) / (total_x);
            unsigned int x_idx = x_per * disc_x;
            float y_per = (y_val - min_y) / (total_y); 
            unsigned int y_idx = y_per * disc_y;
            x_idx = std::clamp(x_idx, (unsigned int)0, (disc_x-1));
            y_idx = std::clamp(y_idx, (unsigned int)0, (disc_y-1));

            _x_axis(y_idx, x_idx) = x_val;
            _y_axis(y_idx, x_idx) = y_val;
            
           // logI<<"  ["<<x_idx << "] : "<<"  ["<< y_idx << "]\n";
            for(auto& itr: _analyzed_counts)
            {
                for(auto& itr2: *(itr.second))
                {
                    itr2.second(y_idx, x_idx) += tmp_analyzed_counts[itr.first][itr2.first](0,r);
                }
            }

            for(auto& itr: _scalers)
            {
                itr.second(y_idx, x_idx) += tmp_scalers[itr.first](0, r);
            }
        }
            
    }
    else
    {
        logW<<"Unknown interferometer layput. Can not generate maps\n";
    }
}

//---------------------------------------------------------------------------

bool MapsH5Model::_load_fit_parameters_10(hid_t maps_grp_id)
{
    std::string param_names_str = "Fit_Parameters_Override/Fit_Parameters_Names";
    std::string param_vals_str = "Fit_Parameters_Override/Fit_Parameters_Values";
    char tmp_name[255] = {0};
    hid_t dset_name_id = H5Dopen(maps_grp_id, param_names_str.c_str(), H5P_DEFAULT);
    hid_t dset_val_id = H5Dopen(maps_grp_id, param_vals_str.c_str(), H5P_DEFAULT);

    if(dset_name_id > -1 && dset_val_id > -1)
    {
        hid_t dspace_names = H5Dget_space(dset_name_id);
        hid_t dspace_vals = H5Dget_space(dset_val_id);

        int rank_name = H5Sget_simple_extent_ndims(dspace_names);
        int rank_val = H5Sget_simple_extent_ndims(dspace_vals);
        if (rank_name == 1 && rank_val == 2 )
        {
            hsize_t offset[1] = { 0 };
            hsize_t count[1] = { 1 };
            hsize_t dims_in[1] = { 0 };

            hsize_t offset2[2] = { 0, 0};
            hsize_t count2[2] = { 1, 4 };
            hsize_t dims_in2[2] = { 0, 0 };
            H5Sget_simple_extent_dims(dspace_names, &dims_in[0], nullptr);
            H5Sget_simple_extent_dims(dspace_vals, &dims_in2[0], nullptr);


            if(dims_in[0] != dims_in2[0])
            {
                logW<<"Fit params names dims do not match values dims: "<<dims_in[0] << " "<<dims_in2[0]<<". Setting it to the min of both.\n";
                size_t minval = std::min(dims_in[0], dims_in2[0]);
                dims_in[0] = minval;
                dims_in2[0] = minval;
            }

            hid_t memoryspace_id = H5Screate_simple(1, count, nullptr);
            hid_t memoryspace_id2 = H5Screate_simple(2, count2, nullptr);
            
            hid_t memtype = H5Tcopy(H5T_C_S1);
            H5Tset_size(memtype, 255);

            for(size_t i = 0; i < dims_in[0]; i++)
            {
                offset[0] = i;
                memset(&tmp_name[0], 0, 254);
                H5Sselect_hyperslab(dspace_names, H5S_SELECT_SET, offset, nullptr, count, nullptr);
                herr_t status = H5Dread(dset_name_id, memtype, memoryspace_id, dspace_names, H5P_DEFAULT, (void*)&tmp_name[0]);

                double fvals[4];
                offset2[0] = i;
                H5Sselect_hyperslab(dspace_vals, H5S_SELECT_SET, offset2, nullptr, count2, nullptr);
                herr_t status2 = H5Dread(dset_val_id, H5T_NATIVE_DOUBLE, memoryspace_id2, dspace_vals, H5P_DEFAULT, (void*)&fvals[0]);
                if (status > -1 && status2 > -1)
                {
                    std::string el_name = std::string(tmp_name);
                    // save fit param
                    data_struct::Fit_Param<double> fp;
                    fp.name = el_name;
                    fp.value = fvals[0];
                    if( std::isfinite(fvals[1]) )
                    {
                        fp.min_val = fvals[1];
                    }
                    if( std::isfinite(fvals[2]) )
                    {
                        fp.max_val = fvals[2];
                    }
                    if( std::isfinite(fvals[3]) )
                    {
                        //fp. = fvals[3];
                    }
                    _file_fit_params.add_parameter(fp);
                }
            }
            H5Sclose(memoryspace_id);
            H5Sclose(memoryspace_id2);
        }
        else
        {
            logW<<"Rank for name should be 1 but is "<<rank_name<<" and rank for values should be 2 but is "<<rank_val<<"\n";
        }
        
        H5Sclose(dspace_names);
        H5Sclose(dspace_vals);

        H5Dclose(dset_name_id);
        H5Dclose(dset_val_id);
        return true;
    }
    return false;
}

//---------------------------------------------------------------------------

bool MapsH5Model::is_polar_xanes_scan()
{
    if(_scan_type_as_str == STR_SCAN_TYPE_POLAR_XANES)
    {
        return true;
    }
    return false;
}

//---------------------------------------------------------------------------

QStringList MapsH5Model::get_calibration_curve_scalers(std::string analysis_type)
{
    QStringList keys;
    if (analysis_type == STR_FIT_GAUSS_MATRIX)
    {
        for (auto& itr : _quant_map_matrix)
        {
            keys.append(itr.first.c_str());
        }
    }
    else if (analysis_type == STR_FIT_NNLS)
    {
        for (auto& itr : _quant_map_nnls)
        {
            keys.append(itr.first.c_str());
        }
   
    }
    else if (analysis_type == STR_FIT_ROI)
    {
        for (auto& itr : _quant_map_roi)
        {
            keys.append(itr.first.c_str());
        }
        
    }

    return keys;
}

//---------------------------------------------------------------------------

Calibration_curve<double>* MapsH5Model::get_calibration_curve(std::string analysis_type, std::string scaler_name)
{
    if (analysis_type == STR_FIT_GAUSS_MATRIX)
    {
        if (_quant_map_matrix.count(scaler_name) > 0)
        {
            return &_quant_map_matrix[scaler_name];
        }
    }
    else if (analysis_type == STR_FIT_NNLS)
    {
        if (_quant_map_nnls.count(scaler_name) > 0)
        {
            return &_quant_map_nnls[scaler_name];
        }
    }
    else if (analysis_type == STR_FIT_ROI)
    {
        if (_quant_map_roi.count(scaler_name) > 0)
        {
            return &_quant_map_roi[scaler_name];
        }
    }

    return nullptr;
}

const std::unordered_map < std::string, std::shared_ptr<Element_Quant<double>>>& MapsH5Model::get_quant_fit_info(std::string analysis_type, std::string scaler_name)
{
    return _all_element_quants[analysis_type][scaler_name];
}

//---------------------------------------------------------------------------

void MapsH5Model::generateNameLists(QString analysis_type, std::vector<std::string> &names)
{

    data_struct::Fit_Count_Dict<float> fit_counts;
    getAnalyzedCounts(analysis_type.toStdString(), fit_counts);
    const std::map<std::string, data_struct::ArrayXXr<float>>* scalers = getScalers();
    if (scalers != nullptr)
    {
        for (auto& itr : *scalers)
        {
            fit_counts.insert(itr);
        }
    }

	std::vector<std::string> element_lines;
	std::vector<std::string> scalers_to_add_first;
	std::vector<std::string> final_counts_to_add_before_scalers;
	gen_insert_order_lists(element_lines, scalers_to_add_first, final_counts_to_add_before_scalers);

    // insert in z order
    for (std::string el_name : element_lines)
    {
        if (fit_counts.count(el_name) > 0)
        {
            names.push_back(el_name);
            fit_counts.erase(el_name);
        }
    }

    // add end of element list that are not elements
    for (auto& itr : final_counts_to_add_before_scalers)
    {
        if (fit_counts.count(itr) > 0)
        {
            names.push_back(itr);
            fit_counts.erase(itr);
        }
    }

    // add scalers in certain order
    for (auto& itr : scalers_to_add_first)
    {
        if (fit_counts.count(itr) > 0)
        {
            names.push_back(itr);
            fit_counts.erase(itr);
        }
    }

    // add rest of scalers
    for (auto& itr : fit_counts)
    {
        names.push_back(itr.first);
    }

}

//---------------------------------------------------------------------------

QPixmap MapsH5Model::gen_pixmap(const GenerateImageProp& props, ArrayXXr<float>& normalized) const
{
    return QPixmap::fromImage(gen_image(props, normalized));
}

//---------------------------------------------------------------------------

int map_render_scale(const GenerateImageProp& props, int data_rows)
{
    // Matches gen_image's own test for whether a colorbar gets drawn at all.
    if (props.show_legend == false || data_rows <= 3)
    {
        return 1;
    }
    // Enough rows that the label text below has room to be read, without blowing up maps that
    // are already large. Deliberately truncating: a map that is already over half the target
    // reads fine as it is and does not need its memory doubled to gain nothing. Capped because
    // the grid view holds one of these per cell.
    const int target_rows = 600;
    int scale = target_rows / data_rows;
    return std::max(1, std::min(8, scale));
}

//---------------------------------------------------------------------------

// Color table slot reserved for the colorbar background. It is forced to black and no
// measurement is ever mapped to it, so the band behind the strip is a fixed color rather than
// whatever the selected colormap happens to hold there. Measurements use the rest of the table.
static const int COLORBAR_BG_IDX = 0;
static const int COLORMAP_FIRST_IDX = COLORBAR_BG_IDX + 1;
static const int COLORMAP_LAST_IDX = 255;

//---------------------------------------------------------------------------

// Appends the colormap strip and its end values to an already upscaled map. The strip is drawn
// here rather than into the data image so it keeps a fixed orientation - max at the top - instead
// of being flipped along with the map by invert_y.
static QImage draw_colorbar(const QImage& map, const QVector<QRgb>& color_table, float counts_min, float counts_max)
{
    if (map.isNull() || map.height() < 1)
    {
        return map;
    }

    const QString max_str = QString::number(counts_max, 'g', 4);
    const QString min_str = QString::number(counts_min, 'g', 4);

    QFont font;
    // Tie the text to the rendered height: the views stretch the pixmap to fit the cell, so a
    // fixed size would come out different on every map.
    font.setPixelSize(std::max(9, std::min(28, (int)(map.height() * 0.055))));
    QFontMetrics metrics(font);

    const int pad = std::max(2, metrics.height() / 4);
    // tightBoundingRect catches glyph overhang that horizontalAdvance leaves out, so the last
    // digit is not shaved off by the right edge of the image.
    const int text_w = std::max(std::max(metrics.horizontalAdvance(max_str), metrics.horizontalAdvance(min_str)),
                                std::max(metrics.tightBoundingRect(max_str).width(), metrics.tightBoundingRect(min_str).width()));

    int strip_w = (int)(map.width() * 0.05);
    strip_w = std::max(3, std::min(strip_w, 40));

    const int strip_x = map.width() + pad;
    const int strip_top = (int)(map.height() * 0.1);
    const int strip_bottom = map.height() - strip_top;
    const int strip_h = strip_bottom - strip_top;
    if (strip_h < 1)
    {
        return map;
    }

    // The reserved slot, not a color borrowed from the middle of the data range.
    QRgb fill = color_table.size() > COLORBAR_BG_IDX ? color_table[COLORBAR_BG_IDX] : qRgb(0, 0, 0);
    QColor fill_color(fill);
    // Rec. 601 luma, matching the foreground pick in ImageViewWidgetCompact::createLayout. The
    // reserved color is black today, so this picks white; left as a computation so the text stays
    // readable if that color is ever changed.
    double luma = 0.299 * fill_color.redF() + 0.587 * fill_color.greenF() + 0.114 * fill_color.blueF();
    QColor text_color = luma > 0.5 ? Qt::black : Qt::white;

    QImage out(strip_x + strip_w + pad + text_w + pad, map.height(), QImage::Format_RGB32);
    out.fill(fill_color);

    QPainter painter(&out);
    painter.drawImage(0, 0, map);

    // Top of the strip is the top of the color table, so the gradient reads the same way round
    // as the numbers beside it regardless of invert_y. Spans the same range the measurements
    // were mapped into, so the strip shows exactly the colors the map can contain.
    const int span = COLORMAP_LAST_IDX - COLORMAP_FIRST_IDX;
    for (int row = 0; row < strip_h; row++)
    {
        int idx = COLORMAP_LAST_IDX - ((row * span) / std::max(1, strip_h - 1));
        idx = std::max(COLORMAP_FIRST_IDX, std::min(COLORMAP_LAST_IDX, idx));
        QRgb c = color_table.size() > idx ? color_table[idx] : qRgb(idx, idx, idx);
        painter.fillRect(QRect(strip_x, strip_top + row, strip_w, 1), QColor(c));
    }

    painter.setFont(font);
    painter.setPen(text_color);

    const int text_x = strip_x + strip_w + pad;
    const int text_h = metrics.height();
    const int max_y = std::max(0, std::min(map.height() - text_h, strip_top - text_h / 2));
    const int min_y = std::max(0, std::min(map.height() - text_h, strip_bottom - text_h / 2));

    painter.drawText(QRect(text_x, max_y, text_w, text_h), Qt::AlignLeft | Qt::AlignVCenter, max_str);
    painter.drawText(QRect(text_x, min_y, text_w, text_h), Qt::AlignLeft | Qt::AlignVCenter, min_str);
    painter.end();

    return out;
}

//---------------------------------------------------------------------------

QImage MapsH5Model::gen_image(const GenerateImageProp& props, ArrayXXr<float>& normalized) const
{

    //std::chrono::time_point<std::chrono::system_clock> start, end;
    //start = std::chrono::system_clock::now();
    if(props.analysis_type.length() < 1 || props.element.length() < 1)
    {
        return QImage();
    }

    bool draw = getCountsOrScaler(props.analysis_type, props.element, &normalized);
    int height = 0;
    int width = 0;

    if (draw && normalized.size() == 0)
    {
        logW << "Cannot render an empty map for " << props.element << "\n";
        return QImage();
    }

    if (draw)
    {
        height = static_cast<int>(normalized.rows());
        width = static_cast<int>(normalized.cols());
        
        if (props.log_color)
        {
            normalized = normalized.log10();
            normalized = normalized.unaryExpr([](float v) { return std::isfinite(v) ? v : 0.0f; });
        }

        // The colorbar and its labels are composed on afterwards, at the upscaled resolution,
        // so this image holds nothing but the measurements - one pixel each.
        const bool draw_colorbar_strip = (props.show_legend && height > 3);
        const int render_scale = map_render_scale(props, height);

        QImage image(width, height, QImage::Format_Indexed8);

        // Every pixel below is written as an 8 bit index, so the table has to cover all 256 of
        // them. A short table leaves the conversion to RGB32 indexing past the end of it.
        QVector<QRgb> color_table;
        if(props.selected_colormap != nullptr && props.selected_colormap->size() == 256)
        {
            // Copied, not referenced: the colormap is shared with every other map on screen and
            // the reserved slot below would otherwise be written into all of them.
            color_table = *props.selected_colormap;
        }
        else
        {
            for (int i = 0; i < 256; i++)
            {
                color_table.append(qRgb(i, i, i));
            }
        }
        // Reserved for the colorbar background. Measurements are mapped into the slots after it.
        color_table[COLORBAR_BG_IDX] = qRgb(0, 0, 0);
        image.setColorTable(color_table);


        // Seeded so the two branches below are not the only thing standing between an unknown
        // contrast_limits string and uninitialized reads, now that the legend labels print them.
        float counts_max = 0.0f;
        float counts_min = 0.0f;
        // Eigen does not check sizes in release, so a scaler saved at a different scan size
        // than the counts would read off the end. MapsElementsWidget's export path already
        // tests this before the same division; gen_pixmap did not.
        const bool normalizer_fits = (props.normalizer != nullptr
                                      && props.normalizer->rows() == normalized.rows()
                                      && props.normalizer->cols() == normalized.cols());
        if (props.normalizer != nullptr && false == normalizer_fits)
        {
            logW << "Scaler is " << props.normalizer->rows() << "x" << props.normalizer->cols()
                 << " but counts are " << normalized.rows() << "x" << normalized.cols()
                 << "; skipping normalization for " << props.element << "\n";
        }

        // show normalized by mass calib curve
        if (normalizer_fits && props.calib_curve != nullptr)
        {
            if (props.calib_curve->calib_curve.count(props.element) > 0)
            {
                double calib_val = props.calib_curve->calib_curve.at(props.element);
                normalized /= (*props.normalizer);
                normalized /= calib_val;
                // the calib curve came from the standard's ion chamber counts while the
                // line above divides by this dataset's; both are amplifier output, so
                // correct for the two having run at different sensitivities
                normalized *= static_cast<float>(amp_norm_factor(props.calib_curve->scaler_name));
                float min_coef = normalized.minCoeff();
                if (std::isfinite(min_coef) == false)
                {
                    min_coef = 0.0f;
                }
                normalized = normalized.unaryExpr([min_coef](float v) { return std::isfinite(v) ? v : min_coef; });
            }
        }
        else if (normalizer_fits)
        {
            // show normalized just by scaler
            normalized /= (*props.normalizer);
            float min_coef = normalized.minCoeff();
            if (std::isfinite(min_coef) == false)
            {
                min_coef = 0.0f;
            }
            normalized = normalized.unaryExpr([min_coef](float v) { return std::isfinite(v) ? v : min_coef; });
        }
        
        if(props.contrast_limits == STR_FULL_IMAGE)
        {
            counts_max = normalized.maxCoeff();
            counts_min = normalized.minCoeff();
            
            if (props.global_contrast)
            {
                // normalize contrast. Both percentages apply to the original
                // span, so capture it before overwriting counts_max.
                const float base = counts_min;
                const float span = counts_max - counts_min;
                counts_max = base + (span * props.contrast_max);
                counts_min = base + (span * props.contrast_min);
            }
            else
            {
                //get user min max from contrast control
                counts_max = props.contrast_max;
                counts_min = props.contrast_min;
            }
        }
        else if (props.contrast_limits == STR_CENTER_2_3_IMAGE 
            || props.contrast_limits == STR_CENTER_1_3_IMAGE
            || props.contrast_limits == STR_CENTER_1_4_IMAGE
            || props.contrast_limits == STR_CENTER_1_6_IMAGE)
        {
            int sub_height = 0;
            int sub_width = 0;
            int center_x = normalized.cols() / 2;
            int center_y = normalized.rows() / 2;

            counts_max = std::numeric_limits<float>::min();
            counts_min = std::numeric_limits<float>::max();
            

            if (props.contrast_limits == STR_CENTER_2_3_IMAGE )
            {
                sub_height = (normalized.rows() / 3 );
                sub_width = (normalized.cols() / 3 );
            }
            else if (props.contrast_limits == STR_CENTER_1_3_IMAGE)
            {
                sub_height = (normalized.rows() / 3 ) / 2;
                sub_width = (normalized.cols() / 3 ) / 2;
            }
            else if (props.contrast_limits == STR_CENTER_1_4_IMAGE)
            {
                sub_height = (normalized.rows() / 4 ) / 2;
                sub_width = (normalized.cols() / 4 ) / 2;
            }
            else if (props.contrast_limits == STR_CENTER_1_6_IMAGE)
            {
                sub_height = (normalized.rows() / 5 ) / 2;
                sub_width = (normalized.cols() / 5 ) / 2;
            }
            for(int r = center_y - sub_height; r < center_y + sub_height; r++)
            {
                for(int c = center_x - sub_width; c < center_x + sub_width; c++)
                {
                    float val = normalized(r,c);
                    counts_max = std::max(val, counts_max);
                    counts_min = std::min(val, counts_min);
                }
            }
        }
        
        //int bpl = image.bytesPerLine();
        //unsigned char *data = new unsigned char[height * bpl];
        
        float max_min = counts_max - counts_min;
        // A flat map - a constant scaler channel, or a contrast range collapsed to a point -
        // would divide by zero here and cast a NaN to unsigned char, which is undefined. Every
        // measurement is the same value in that case, so put them all at the bottom of the scale.
        const bool flat = !(max_min > 0.0f);
        // Measurements never take COLORBAR_BG_IDX, so the colorbar background stays a color that
        // cannot be confused with a reading.
        const float span = (float)(COLORMAP_LAST_IDX - COLORMAP_FIRST_IDX);
        for (int row = 0; row < height; ++row)
        {
            for (int col = 0; col < width; ++col)
            {
                //first clamp the data to max min
                float cnts = normalized(row, col);
                cnts = std::min(counts_max, cnts);
                cnts = std::max(counts_min, cnts);
                //convert to pixel
                unsigned char data = (unsigned char)COLORMAP_FIRST_IDX;
                if (flat == false)
                {
                    data = (unsigned char)(COLORMAP_FIRST_IDX + (((cnts - counts_min) / max_min) * span));
                }
                image.setPixel(col, row, data);
            }
        }
        //memcpy(image.bits(), data, height * bpl);
        //delete [] data;

        if (props.invert_y)
        {
            image = image.mirrored(false, true);
        }

        QImage rgb_image = image.convertToFormat(QImage::Format_RGB32);

        if (render_scale > 1)
        {
            // FastTransformation is nearest neighbour, so each measurement comes out as an exact
            // render_scale x render_scale block of identical pixels. Nothing is interpolated and
            // no bin is blended into its neighbour - there are simply more pixels per bin, which
            // gives the labels below room to be legible. Every scene-position-to-data-index
            // conversion divides by the same factor, via map_render_scale().
            rgb_image = rgb_image.scaled(width * render_scale, height * render_scale, Qt::IgnoreAspectRatio, Qt::FastTransformation);
        }

        if (draw_colorbar_strip)
        {
            // Labelled with the values the color scale actually maps, and composed after the
            // mirror and the RGB conversion so the glyphs are neither flipped nor quantized down
            // to the 256 entry color table.
            rgb_image = draw_colorbar(rgb_image, image.colorTable(), counts_min, counts_max);
        }

        //end = std::chrono::system_clock::now();
        //std::chrono::duration<double> elapsed_seconds = end - start;
        //logI << "=-=-=-=-=-=- Total elapsed time: " << elapsed_seconds.count() << "s =-=-=-=-=-=-=-\n" << std::endl; //endl will flush the print.

        return rgb_image;
    }

    return QImage();
}

//---------------------------------------------------------------------------

void gen_insert_order_list(std::vector<std::string> &all_lines)
{
    std::vector<std::string> scalers_to_add_first;
    std::vector<std::string> final_counts_to_add_before_scalers;
    gen_insert_order_lists(all_lines, scalers_to_add_first, final_counts_to_add_before_scalers);
    for(auto itr : scalers_to_add_first)
    {
        all_lines.push_back(itr);
    }
    for(auto itr : final_counts_to_add_before_scalers)
    {
        all_lines.push_back(itr);
    }
}

//---------------------------------------------------------------------------

void gen_insert_order_lists(std::vector<std::string> &element_lines, std::vector<std::string> &scalers_to_add_first, std::vector<std::string>& final_counts_to_add_before_scalers)
{
    element_lines.clear();
    scalers_to_add_first.clear();
    final_counts_to_add_before_scalers.clear();

    //create save ordered vector by element Z number with K , L, M lines
    for (std::string el_name : data_struct::Element_Symbols)
    {
        element_lines.push_back(el_name);
    }
    for (std::string el_name : data_struct::Element_Symbols)
    {
        element_lines.push_back(el_name + "_L");
    }
    for (std::string el_name : data_struct::Element_Symbols)
    {
        element_lines.push_back(el_name + "_M");
    }

   
    final_counts_to_add_before_scalers.push_back(STR_COHERENT_SCT_AMPLITUDE);
    final_counts_to_add_before_scalers.push_back(STR_COMPTON_AMPLITUDE);
    final_counts_to_add_before_scalers.push_back(STR_SUM_ELASTIC_INELASTIC_AMP);
    final_counts_to_add_before_scalers.push_back(STR_TOTAL_FLUORESCENCE_YIELD);
    final_counts_to_add_before_scalers.push_back(STR_NUM_ITR);
    final_counts_to_add_before_scalers.push_back(STR_RESIDUAL);

    scalers_to_add_first.push_back(STR_SR_CURRENT);
    scalers_to_add_first.push_back(STR_US_IC);
    scalers_to_add_first.push_back(STR_US_FM);
    scalers_to_add_first.push_back(STR_DS_IC);
    scalers_to_add_first.push_back(STR_ELT);
    scalers_to_add_first.push_back(STR_ELAPSED_LIVE_TIME);
    scalers_to_add_first.push_back(STR_ERT);
    scalers_to_add_first.push_back(STR_ELAPSED_REAL_TIME);
    scalers_to_add_first.push_back(STR_INPUT_COUNTS);
    scalers_to_add_first.push_back(STR_ICR);
    scalers_to_add_first.push_back("INCNT");
    scalers_to_add_first.push_back(STR_OUTPUT_COUNTS);
    scalers_to_add_first.push_back(STR_OCR);
    scalers_to_add_first.push_back("OUTCNT");
    scalers_to_add_first.push_back(STR_DEAD_TIME);
    scalers_to_add_first.push_back("abs_cfg");
    scalers_to_add_first.push_back("abs_ic");
    scalers_to_add_first.push_back("H_dpc_cfg");
    scalers_to_add_first.push_back("V_dpc_cfg");
    scalers_to_add_first.push_back("DPC1_IC");
    scalers_to_add_first.push_back("DPC2_IC");
    scalers_to_add_first.push_back("dia1_dpc_cfg");
    scalers_to_add_first.push_back("dia2_dpc_cfg");
    scalers_to_add_first.push_back("CFG_1");
    scalers_to_add_first.push_back(STR_CFG_2);
    scalers_to_add_first.push_back(STR_CFG_3);
    scalers_to_add_first.push_back(STR_CFG_4);
    scalers_to_add_first.push_back(STR_CFG_5);
    scalers_to_add_first.push_back("CFG_6");
    scalers_to_add_first.push_back("CFG_7");
    scalers_to_add_first.push_back("CFG_8");
    scalers_to_add_first.push_back("CFG_9");

}

//---------------------------------------------------------------------------

void MapsH5Model::on_export_image_pressed()
{
    QDir export_model_dir = _dir;
    export_model_dir.cdUp();
    export_model_dir.mkdir("export");
    export_model_dir.cd("export");
    export_model_dir.mkdir(_datset_name);
    export_model_dir.cd(_datset_name);

    //bring up dialog
    if (_export_maps_dialog == nullptr)
    {
        _export_maps_dialog = std::make_unique<ExportMapsDialog>(export_model_dir.absolutePath());
        connect(_export_maps_dialog.get(), &ExportMapsDialog::export_released, this, &MapsH5Model::export_requested);
    }
    else
    {
        // The dialog outlives the dataset, so it has to be re pointed or the export lands in the
        // folder of whichever dataset was open first.
        _export_maps_dialog->set_dir(export_model_dir.absolutePath());
    }
    _export_maps_dialog->show();
}

//---------------------------------------------------------------------------

void MapsH5Model::export_images(bool savePNG, bool saveTIFF, bool saveASCII, const QString &contrast_limits, QVector<QRgb> *selected_colormap, QDir out_dir)
{
    int cur = 0;

    QFileInfo finfo = QFileInfo(_filepath);
    // A batch export points everything at one folder, a single export drops it next to the h5.
    QDir temp_dir = out_dir.exists() ? out_dir : QDir(finfo.absolutePath());
    temp_dir.mkdir(finfo.baseName());
    if (false == temp_dir.cd(finfo.baseName()))
    {
        logE << "Could not create export dir " << temp_dir.absolutePath().toStdString() << QDir::separator().toLatin1() << finfo.baseName().toStdString() << "\n";
        return;
    }

    QDir png_dir = temp_dir;
    QDir tif8_dir = png_dir;
    QDir tiff_dir = png_dir;
    QDir ascii_dir = png_dir;

    if (savePNG)
    {
        png_dir.mkdir("PNG");
        png_dir.cd("PNG");
    }
    if (saveTIFF)
    {
        tif8_dir.mkdir("TIF_8bit");
        tif8_dir.cd("TIF_8bit");
        tiff_dir.mkdir("TIF_32FP");
        tiff_dir.cd("TIF_32FP");
    }


    if (savePNG || saveTIFF)
    {
        std::vector<std::string> normalizers = { STR_DS_IC , STR_US_IC, STR_US_FM, STR_SR_CURRENT, "Counts" };

        std::vector<std::string> analysis_types = getAnalyzedTypes();
        for (auto& a_itr : _analyzed_counts)
        {   
            if (savePNG)
            {
                png_dir.mkdir(QString(a_itr.first.c_str()));
                png_dir.cd(QString(a_itr.first.c_str()));
            }
            if (saveTIFF)
            {
                tif8_dir.mkdir(QString(a_itr.first.c_str()));
                tif8_dir.cd(QString(a_itr.first.c_str()));
                tiff_dir.mkdir(QString(a_itr.first.c_str()));
                tiff_dir.cd(QString(a_itr.first.c_str()));
            }
            for (auto n_itr : normalizers)
            {
                tiff_dir.mkdir(QString(n_itr.c_str()));
                tiff_dir.cd(QString(n_itr.c_str()));

                // Has to be reset per scaler, otherwise a scaler that is missing from the
                // dataset would be normalized by whichever one came before it.
                const data_struct::ArrayXXr<float>* normalizer = nullptr;
                const std::map<std::string, data_struct::ArrayXXr<float>>* scalers = getScalers();
                if (scalers != nullptr && scalers->count(n_itr) > 0)
                {
                    normalizer = &(scalers->at(n_itr));
                }
                else
                {
                    tiff_dir.cdUp();
                    continue;
                }
                Calibration_curve<double>* calib_curve = get_calibration_curve(a_itr.first, n_itr);

                
                // Save 8 bit png and/or tiff
                for (auto& e_itr : *a_itr.second)
                {
                    ArrayXXr<float> normalized;
                    GenerateImageProp props;
                    props.analysis_type = a_itr.first;
                    props.element = e_itr.first;
                    props.log_color = false;
                    props.selected_colormap = selected_colormap;
                    props.normalizer = normalizer;
                    props.calib_curve = calib_curve;
                    props.contrast_limits = contrast_limits;
                    props.show_legend = false;
                    props.invert_y = false;
                    props.global_contrast = true;
                    if (props.global_contrast)
                    {
                        props.contrast_max = 1.0;
                        props.contrast_min =  0.0;
                    }
                    QPixmap pixmap = gen_pixmap(props, normalized);
                    if (savePNG)
                    {
                        std::string save_file_name = a_itr.first + "-" + e_itr.first + ".png";
                        if (false == pixmap.save(QDir::cleanPath(png_dir.absolutePath() + QDir::separator() + QString(save_file_name.c_str())), "PNG"))
                        {
                            logE << "Could not save PNG for " << QDir::cleanPath(png_dir.absolutePath() + QDir::separator() + QString(save_file_name.c_str())).toStdString() << "\n";
                        }
                    }
                    if (saveTIFF)
                    {
                        std::string save_file_name = a_itr.first + "-" + e_itr.first + "_8bit.tif";
                        if (false == pixmap.save(QDir::cleanPath(tif8_dir.absolutePath() + QDir::separator() + QString(save_file_name.c_str())), "TIFF"))
                        {
                            logE << "Could not save 8 bit TIFF for " << QDir::cleanPath(tif8_dir.absolutePath() + QDir::separator() + QString(save_file_name.c_str())).toStdString() << "\n";
                        }
                    }
                }
                tiff_dir.cdUp();
            }
            // save normalized 32 bit float tiff
            if (saveTIFF)
            {
                for (auto n_itr : normalizers)
                {
                    tiff_dir.mkdir(QString(n_itr.c_str()));
                    tiff_dir.cd(QString(n_itr.c_str()));

                    const data_struct::ArrayXXr<float>* normalizer = nullptr;
                    const std::map<std::string, data_struct::ArrayXXr<float>>* scalers = getScalers();
                    if (scalers != nullptr && scalers->count(n_itr) > 0)
                    {
                        normalizer = &(scalers->at(n_itr));
                    }
                    // Dropped rather than used at the wrong size: counts /= (*normalizer)
                    // below is unchecked in release. Every normalizer != nullptr test after
                    // this point then correctly falls through to the un-normalized branch.
                    if (normalizer != nullptr
                        && (normalizer->rows() != _y_axis.rows() || normalizer->cols() != _x_axis.cols()))
                    {
                        logW << "Scaler " << n_itr << " is " << normalizer->rows() << "x" << normalizer->cols()
                             << " but the scan is " << _y_axis.rows() << "x" << _x_axis.cols()
                             << "; exporting without normalization\n";
                        normalizer = nullptr;
                    }
                    Calibration_curve<double>* calib_curve = get_calibration_curve(a_itr.first, n_itr);

                    for (auto& e_itr : *a_itr.second)
                    {
                        std::string save_file_name_fp = a_itr.first + "-" + e_itr.first + "-";
                        TIFF* tif = nullptr;

                        data_struct::ArrayXXr<float> counts = e_itr.second;

                        //out_stream << e_itr.first;
                        if (calib_curve != nullptr && normalizer != nullptr)
                        {
                            if (calib_curve->calib_curve.count(e_itr.first) > 0)
                            {
                                save_file_name_fp += n_itr;

                                float calib_val = static_cast<float>(calib_curve->calib_curve.at(e_itr.first));

                                counts /= (*normalizer);
                                counts /= calib_val;
                                // the calib curve came from the standard's ion chamber
                                // counts while the line above divides by this dataset's,
                                // so correct for differing amplifier sensitivities
                                counts *= static_cast<float>(amp_norm_factor(n_itr));
                            }
                            else
                            {
                                save_file_name_fp += "cts_s";
                            }
                        }
                        else
                        {
                            save_file_name_fp += "cts_s";
                        }

                        save_file_name_fp += ".tif";

                        QString save_path = QDir::cleanPath(tiff_dir.absolutePath() + QDir::separator() + QString(save_file_name_fp.c_str()));
                        if ((tif = TIFFOpen(save_path.toStdString().c_str(), "w")) == NULL)
                        {
                            logE << "Could not open " << save_path.toStdString() << " for writing\n";
                            continue;
                        }

                        TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, e_itr.second.cols());
                        TIFFSetField(tif, TIFFTAG_IMAGELENGTH, e_itr.second.rows());
                        TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 32);
                        TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1);
                        TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, e_itr.second.rows());
                        TIFFSetField(tif, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_IEEEFP);
                        //TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_DEFLATE);
                        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
                        TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
                        //TIFFSetField(tif, TIFFTAG_FILLORDER, FILLORDER_MSB2LSB);

                        // Write the information to the file
                        // need to normaize the data by IC also 
                        TIFFWriteEncodedStrip(tif, 0, counts.data(), 4 * counts.cols() * counts.rows());
                        TIFFClose(tif);
                    }

                    tiff_dir.cdUp();
                }
            }

            if (savePNG)
            {
                png_dir.cdUp();
            }
            if (saveTIFF)
            {
                tif8_dir.cdUp();
                tiff_dir.cdUp();
            }
        }
    }
    if (saveASCII)
    {
        ascii_dir.mkdir("CSV");
        ascii_dir.cd("CSV");

        std::vector<std::string> normalizers = { STR_DS_IC , STR_US_IC, STR_US_FM, STR_SR_CURRENT, "Counts" };

        std::vector<std::string> analysis_types = getAnalyzedTypes();

        //size_t cur = 0;
        //size_t total = analysis_types.size() * x_axis.cols() * y_axis.rows() * normalizers.size();

        for (auto& a_itr : _analyzed_counts)
        {
            QString analysis_name = QString(a_itr.first.c_str());
            ascii_dir.mkdir(analysis_name);
            ascii_dir.cd(analysis_name);

            for (auto n_itr : normalizers)
            {

                ascii_dir.mkdir(QString(n_itr.c_str()));
                ascii_dir.cd(QString(n_itr.c_str()));

                const data_struct::ArrayXXr<float>* normalizer = nullptr;
                const std::map<std::string, data_struct::ArrayXXr<float>>* scalers = getScalers();
                if (scalers != nullptr && scalers->count(n_itr) > 0)
                {
                    normalizer = &(scalers->at(n_itr));
                }
                // The per pixel reads below are (*normalizer)(yidx, xidx) with yidx and xidx
                // bounded by the scan axes, not by the scaler, and Eigen does not range check
                // in release. Drop a scaler that is not the scan's size.
                if (normalizer != nullptr
                    && (normalizer->rows() != _y_axis.rows() || normalizer->cols() != _x_axis.cols()))
                {
                    logW << "Scaler " << n_itr << " is " << normalizer->rows() << "x" << normalizer->cols()
                         << " but the scan is " << _y_axis.rows() << "x" << _x_axis.cols()
                         << "; exporting without normalization\n";
                    normalizer = nullptr;
                }
                Calibration_curve<double>* calib_curve = get_calibration_curve(a_itr.first, n_itr);

                std::string save_file_name = ascii_dir.absolutePath().toStdString() + QDir::separator().toLatin1() + getDatasetName().toStdString();

                std::string sub_save_file = save_file_name + "-" + a_itr.first + "-" + n_itr + ".csv";
                std::ofstream out_stream(sub_save_file);

                logI << save_file_name << "\n";

                if (out_stream.is_open())
                {

                    out_stream << "ascii information for file: " << getDatasetName().toStdString() << "\n";



                    if (a_itr.first == STR_FIT_ROI || n_itr == "Counts")
                    {
                        out_stream << "Analysis " << a_itr.first << " in cts/s \n";
                    }
                    else
                    {
                        out_stream << "Analysis " << a_itr.first << " Normalized by " << n_itr << " ug/cm2 \n";
                    }

                    out_stream << "Y Pixel, X Pixel, Y Position, X Position, ";
                    for (auto& e_itr : *a_itr.second)
                    {
                        out_stream << e_itr.first;
                        if (calib_curve != nullptr && normalizer != nullptr)
                        {
                            if (calib_curve->calib_curve.count(e_itr.first) > 0)
                            {
                                out_stream << " (ug/cm2) ";
                            }
                            else
                            {
                                out_stream << " (cts/s) ";
                            }
                        }
                        else
                        {
                            out_stream << " (cts/s) ";
                        }
                        out_stream << " , ";
                    }
                    out_stream << "\n";

                    for (int yidx = 0; yidx < _y_axis.rows(); yidx++)
                    {
                        for (int xidx = 0; xidx < _x_axis.cols(); xidx++)
                        {

                            out_stream << yidx << " , " << xidx << " , " << _y_axis(yidx,0) << " , " << _x_axis(0,xidx) << " , ";

                            for (auto& e_itr : *a_itr.second)
                            {
                                float calib_val = 1.0;
                                double val = 1.0;
                                float e_val = (e_itr.second)(yidx, xidx);
                                if (a_itr.first == STR_FIT_ROI || n_itr == "Counts")
                                {
                                    val = e_val;
                                }
                                else
                                {
                                    if (calib_curve != nullptr && normalizer != nullptr)
                                    {
                                        if (calib_curve->calib_curve.count(e_itr.first) > 0)
                                        {
                                            calib_val = static_cast<float>(calib_curve->calib_curve.at(e_itr.first));
                                            float n_val = (*normalizer)(yidx, xidx);
                                            // correct for the standard and this dataset
                                            // running at different amplifier sensitivities
                                            val = e_val / n_val / calib_val * amp_norm_factor(n_itr);
                                        }
                                        else
                                        {
                                            val = e_val;
                                        }
                                    }
                                    else
                                    {
                                        val = e_val;
                                    }
                                }
                                out_stream << val << " , ";
                            }
                            cur++;
                            
                            out_stream << "\n";
                        }
                        out_stream << "\n";
                    }

                    out_stream << "\n";
                    // check if there are any ROI's and export them
                    const std::unordered_map<std::string, Map_ROI>& rois = get_map_rois();
                    for (const auto& itr_roi : rois)
                    {
                        out_stream << "ROI: "<<itr_roi.first<<"\n";
                        for (auto& p_itr : itr_roi.second.pixel_list)
                        {
                            int yidx = p_itr.second;
                            int xidx = p_itr.first;
                            if (yidx >= _y_axis.rows() || xidx >= _x_axis.cols()) continue;

                            out_stream << yidx << " , " << xidx << " , " << _y_axis(yidx,0) << " , " << _x_axis(0,xidx) << " , ";

                            for (auto& e_itr : *a_itr.second)
                            {
                                float calib_val = 1.0;
                                double val = 1.0;
                                float e_val = (e_itr.second)(yidx, xidx);
                                if (a_itr.first == STR_FIT_ROI || n_itr == "Counts")
                                {
                                    val = e_val;
                                }
                                else
                                {
                                    if (calib_curve != nullptr && normalizer != nullptr)
                                    {
                                        if (calib_curve->calib_curve.count(e_itr.first) > 0)
                                        {
                                            calib_val = static_cast<float>(calib_curve->calib_curve.at(e_itr.first));
                                            float n_val = (*normalizer)(yidx, xidx);
                                            if(calib_val > 0.0 && n_val > 0.0)
                                            {
                                                // correct for the standard and this dataset
                                                // running at different amplifier sensitivities
                                                val = e_val / n_val / calib_val * amp_norm_factor(n_itr);
                                            }
                                        }
                                        else
                                        {
                                            val = e_val;
                                        }
                                    }
                                    else
                                    {
                                        val = e_val;
                                    }
                                }
                                out_stream << val << " , ";
                            }
                            out_stream << "\n";
                        }    
                        out_stream << "\n";                
                    }
                    out_stream.close();
                }
                else
                {
                    logE << "Could not save file for " << save_file_name << "\n";
                }

                ascii_dir.cdUp();
            }
            ascii_dir.cdUp();
        }
    }
 
}

//---------------------------------------------------------------------------
