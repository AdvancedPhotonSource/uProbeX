/*-----------------------------------------------------------------------------
 * Copyright (c) 2012, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#ifndef MAPS_WORKSPACE_MODEL_H
#define MAPS_WORKSPACE_MODEL_H

//---------------------------------------------------------------------------

#include <QString>
#include "RawH5Model.h"
#include "MapsH5Model.h"
#include "RAW_Model.h"
#include "VLM_Model.h"
#include "io/file/hl_file_io.h"
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <QDir>
#include <QTimer>

//---------------------------------------------------------------------------

typedef std::function<bool(const QFileInfo fileInfo)> Check_Func_Def;


bool check_raw_mda(QFileInfo fileInfo);

bool check_raw_h5(QFileInfo fileInfo);

bool check_vlm(QFileInfo fileInfo);

bool check_imgdat_h5(QFileInfo fileInfo);

bool check_roi(QFileInfo fileInfo);

bool check_region_link(QFileInfo fileInfo);

/**
 * @brief Model
 */
class MapsWorkspaceModel : public QObject
{

    Q_OBJECT

public:

    /**
    * Constructor
    */
    MapsWorkspaceModel();

    /**
    * Destructor
    */
    ~MapsWorkspaceModel();

    // Returns as soon as the directory scans have been handed to the thread pool.
    // The doneLoading* signals report completion; nothing is loaded yet on return.
    void load(QString filepath);

    void unload();

    //bool is_loaded() {return _is_loaded;}

    QString get_directory_name();

    std::shared_ptr<MapsH5Model> get_MapsH5_Model(QString name);

    // These hand out shared ownership on purpose. The caller can be left holding
    // a model after the GUI thread unloads it (unload_*_Model / clear()), and a
    // raw pointer into the map's unique_ptr dangled the moment that happened.
    std::shared_ptr<RAW_Model> get_RAW_Model(QString name);

    std::shared_ptr<VLM_Model> get_VLM_Model(QString name);

    void unload_H5_Model(QString name);

    void unload_RAW_Model(QString name);

    void unload_VLM_Model(QString name);

    void unload_all_H5_Model();
    
    void unload_all_RAW_Model();

    void unload_all_VLM_Model();

    data_struct::Fit_Parameters<double>* getFitParameters(int idx);

    data_struct::Fit_Element_Map_Dict<double>* getElementToFit(int idx);

    data_struct::Params_Override<double>* getParamOverride(int idx);

    // Shares ownership. Callers that keep the override past the call - a
    // MapsH5Model does - must use this and not the raw pointer above:
    // load_fit_params() reassigns the dict entries, which drops the only
    // owning reference if nobody else took one.
    std::shared_ptr<data_struct::Params_Override<double>> getParamOverridePtr(int idx);

    // These return copies, not references. The directory scans fill the
    // underlying maps from thread pool threads while the GUI is already showing
    // the tabs that earlier scans populated, so handing out a reference let a
    // caller walk a std::map that another thread was still rebalancing.
    std::map<QString, QFileInfo> get_hdf5_file_list();

    std::map<QString, QFileInfo> get_raw_file_list();

    std::map<QString, QFileInfo> get_vlm_file_list();

    std::map<QString, QFileInfo> get_roi_file_list();

    const std::map<QString, int>& get_roi_num_list() { return _roi_count_map; }

    std::vector<QString> get_loaded_raw_names();

    std::vector<QString> get_loaded_h5_names();

    std::vector<QString> get_loaded_vlm_names();

    QStringList get_raw_names_as_qstringlist();

    QStringList get_h5_names_as_qstringlist();

    QStringList get_vlm_names_as_qstringlist();

    QDir get_directory() { return *_dir; }

signals:

    void doneLoadingMDA();

    void doneLoadingRAW();

    void doneLoadingVLM();

    void doneLoadingImgDat();

    void doneLoadingROIS();

    void doneLoading();

    void doneUnloading();

    void newFitParamsFileLoaded(int);

public slots:

    void reload_raw();

    void reload_analyzed();

    void reload_vlm();

    void reload_roi();

    void reload_region_link();

    bool load_fit_params();
    
protected:
    // Timer driven, on the GUI thread: collects whichever load jobs have finished
    // and stops the timer once they all have.
    void _poll_load_jobs();

    // Blocks until every outstanding load job has finished and stops the poll timer.
    // The jobs write into members of this object, so nothing may clear those members
    // or destroy the model until this has returned.
    void _wait_for_load_jobs();

    void _roi_files_to_num();

    void _load_region_links(QString name, std::shared_ptr<MapsH5Model> model);

    //bool _get_filesnames_in_directory(QString sub_dir_name, QList <QString> suffex, map<QString, QFileInfo> *fileinfo_list, Check_Func_Def chk_func);

    std::map<QString, std::shared_ptr<MapsH5Model>> _h5_models;
    std::map<QString, std::shared_ptr<RAW_Model>> _raw_models;
    std::map<QString, std::shared_ptr<VLM_Model>> _vlm_models;

    std::map<int, std::shared_ptr<data_struct::Params_Override<double>>> _fit_params_override_dict;

private:

    QList <QString> _all_h5_suffex;
    QList <QString> _mda_suffex;
    QList <QString> _raw_suffex;
    QList <QString> _vlm_suffex;
    QList <QString> _all_roi_suffex;
    QList <QString> _all_region_links_suffex;

    // Guards all five _*_fileinfo_list maps below. They are written by the
    // merges in _poll_load_jobs() and by the reload_* paths on the GUI thread,
    // and read by get_MapsH5_Model()/get_RAW_Model()/_load_region_links(),
    // which MapsWorkspaceFilesWidget runs on a thread pool thread while later
    // directory scans are still finishing. Hold it only around the map access,
    // never across a file load.
    std::mutex _fileinfo_mutex;

    std::map<QString, QFileInfo> _h5_fileinfo_list;
    std::map<QString, QFileInfo> _raw_fileinfo_list;

    // Scratch targets for the load() jobs. Each pool thread writes only its own
    // map, so the jobs never touch a shared container; _poll_load_jobs() merges
    // them into the lists above under _fileinfo_mutex.
    std::map<QString, QFileInfo> _raw_scan_fileinfo_scratch;
    std::map<QString, QFileInfo> _mda_fileinfo_scratch;
    std::map<QString, QFileInfo> _esrf_fileinfo_scratch;
    std::map<QString, QFileInfo> _vlm_fileinfo_scratch;
    std::map<QString, QFileInfo> _h5_fileinfo_scratch;
    std::map<QString, QFileInfo> _roi_fileinfo_scratch;
    std::map<QString, QFileInfo> _region_links_fileinfo_scratch;

    std::map<QString, QFileInfo> _vlm_fileinfo_list;
    std::map<QString, QFileInfo> _roi_fileinfo_list;
    std::map<QString, QFileInfo> _region_links_fileinfo_list;

    std::map<QString, int> _roi_count_map;

    std::unique_ptr<QDir> _dir;

    // The load jobs still in flight, and the timer that collects them.
    std::map<int, std::future<bool>> _load_job_queue;
    QTimer _load_poll_timer;

    bool _is_vlm_loaded;
    bool _is_raw_loaded;
    bool _is_fit_params_loaded;
    bool _is_imgdat_loaded;
    bool _is_rois_loaded;
};

bool get_filesnames_in_directory(QDir dir, QString sub_dir_name, QList <QString> suffex, std::map<QString, QFileInfo>* fileinfo_list, Check_Func_Def chk_func, bool prepend_sub_dir);

//---------------------------------------------------------------------------

#endif /* MapsWorkspaceModel_H_ */

//---------------------------------------------------------------------------
