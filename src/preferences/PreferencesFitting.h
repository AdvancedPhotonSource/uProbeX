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
    *        branching ratios. Checks both the build flag inherited from XRF-Maps and
    *        quantification::models::fp_available(), so a uProbeX configured against an
    *        xraylib build but running against a library rebuilt without it still
    *        reports the truth.
    */
   static bool is_available();

   /**
    * @brief Push STR_PRF_USE_XRAYLIB_BRANCHING into XRF-Maps' process wide switch.
    *
    * The switch is read by Fit_Element_Map::init_energy_ratio_for_detector_element(),
    * so this takes effect for every ratio computed after the call. Safe to call on a
    * build without xraylib, where it is a no-op.
    */
   static void apply_to_xrf_maps();

   PreferencesFitting(QWidget* parent = nullptr);

   ~PreferencesFitting();

   /**
    * @brief Save the widget state to Preferences and apply it.
    */
   void acceptChanges();

private:

   enum BranchingSource { BRANCHING_CSV = 0, BRANCHING_XRAYLIB = 1 };

   QComboBox* _cb_branching_source;

};

//---------------------------------------------------------------------------

#endif

//---------------------------------------------------------------------------
