/*-----------------------------------------------------------------------------
 * Copyright (c) 2026, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#ifndef HDF5_MUTEX_H
#define HDF5_MUTEX_H

#include <atomic>
#include <mutex>

#include <QCoreApplication>
#include <QThread>

namespace hdf5
{

// The HDF5 library shipped with uProbeX is built without H5_HAVE_THREADSAFE.
// Use one process-wide recursive mutex at every application entry point into
// HDF5. Recursive locking is required because model loaders call lower-level
// helpers that may also protect their own HDF5 operations.
inline std::recursive_mutex& mutex()
{
    static std::recursive_mutex instance;
    return instance;
}

using Lock = std::lock_guard<std::recursive_mutex>;

// Set while a per pixel or batch ROI fit holds mutex() for the whole duration
// of the fit. Those jobs run XRF-Maps library code that does its own file IO
// and cannot take the lock itself, so the worker has to hold it the entire
// time - which can be many minutes.
inline std::atomic<bool>& long_job_active()
{
    static std::atomic<bool> instance{false};
    return instance;
}

// RAII marker for such a job. Set it alongside taking the lock.
class Long_Job_Guard
{
public:
    Long_Job_Guard() { long_job_active().store(true); }
    ~Long_Job_Guard() { long_job_active().store(false); }
    Long_Job_Guard(const Long_Job_Guard&) = delete;
    Long_Job_Guard& operator=(const Long_Job_Guard&) = delete;
};

// True when the caller is the GUI thread and a long job currently owns the
// mutex. Blocking there would freeze the whole application for the length of
// the fit - no repaint, no Cancel, force quit only - so GUI entry points check
// this and report that HDF5 is busy instead of waiting. Worker threads ignore
// it and block normally, which is what keeps the serialization correct.
inline bool busy_for_gui_thread()
{
    if (false == long_job_active().load())
    {
        return false;
    }
    QCoreApplication* app = QCoreApplication::instance();
    if (app == nullptr)
    {
        return false;
    }
    return QThread::currentThread() == app->thread();
}

}

#endif
