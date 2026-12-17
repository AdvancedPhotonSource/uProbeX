/*-----------------------------------------------------------------------------
 * Copyright (c) 2025, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#ifndef PREFERENCESFITTING_H
#define PREFERENCESFITTING_H

//---------------------------------------------------------------------------

#include <QWidget>
#include <QComboBox>

//---------------------------------------------------------------------------

/**
 * @brief Preference page for options that change how spectra are fitted.
 *
 * Only built into the dialog when the linked XRF-Maps provides xraylib; see
 * PreferencesFitting::is_available().
 */
class PreferencesFitting : public QWidget
{

   Q_OBJECT

public:

   /**
    * @brief True when the XRF-Maps that was linked in can supply xraylib backed
    *        x-ray data.
    *
    * Reports the _BUILD_WITH_XRAYLIB flag, which uProbeX's CMakeLists inherits from
    * the XRF-Maps build cache rather than setting on its own, so it tracks the
    * library this binary was configured against. XRF-Maps exposes no runtime query
    * to go with it: data_struct::set_use_xraylib() silently stays off on a library
    * built without xraylib, and probing it here would mean flipping a process wide
    * switch that is only safe to touch at start-up. Use xraylib_active() for the
    * state XRF-Maps actually ended up in.
    */
   static bool is_available();

   /**
    * @brief Push STR_PRF_USE_XRAYLIB into XRF-Maps' process wide switch.
    *
    * Must be called from main() before element information is loaded, and never
    * again: the switch decides whether Element_Info_Map is filled from xraylib or
    * parsed from reference/xrf_library.csv, and XRF-Maps requires that the two
    * sources are never mixed. Flipping it after the table is loaded would leave
    * absorption and branching ratios reading xraylib while the table still held
    * csv values, so the Preferences dialog only stores the choice and asks for a
    * restart.
    *
    * Safe to call on a build without xraylib, where set_use_xraylib warns and
    * leaves the switch off.
    */
   static void apply_startup_preference();

   /**
    * @brief Whether XRF-Maps is actually running on xraylib right now.
    *
    * Reads the live switch rather than the preference, so it stays false when the
    * preference asks for xraylib on a build that has none. main() uses it to pick
    * which element info loader to call.
    */
   static bool xraylib_active();

   PreferencesFitting(QWidget* parent = nullptr);

   ~PreferencesFitting();

   /**
    * @brief Save the widget state to Preferences.
    *
    * Does not apply the change to XRF-Maps -- see apply_startup_preference() --
    * and tells the user a restart is needed when the choice actually changed.
    */
   void acceptChanges();

private:

   enum XrayDataSource { SOURCE_REFERENCE_TABLES = 0, SOURCE_XRAYLIB = 1 };

   QComboBox* _cb_xray_data_source;

};

//---------------------------------------------------------------------------

#endif

//---------------------------------------------------------------------------
