/*-----------------------------------------------------------------------------
 * Copyright (c) 2025, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#include <preferences/PreferencesFitting.h>
#include <preferences/Preferences.h>

#include <QLabel>
#include <QFormLayout>

// xrf_fp.h is the one XRF-Maps header that may be included without dragging in
// xraylib.h itself, whose K_SHELL and friends are macros that collide with
// data_struct::Electron_Shell.
#include "quantification/models/xrf_fp.h"

//---------------------------------------------------------------------------

bool PreferencesFitting::is_available()
{
#ifdef _BUILD_WITH_XRAYLIB
    return quantification::models::fp_available();
#else
    return false;
#endif
}

//---------------------------------------------------------------------------

void PreferencesFitting::apply_to_xrf_maps()
{
    if (false == is_available())
    {
        return;
    }
    quantification::models::set_use_xraylib_branching(
        Preferences::inst()->getValue(STR_PRF_USE_XRAYLIB_BRANCHING).toBool());
}

//---------------------------------------------------------------------------

PreferencesFitting::PreferencesFitting(QWidget* parent) : QWidget(parent)
{

    QFont font;
    font.setBold(true);
    font.setWeight(QFont::Thin);

    QLabel* lblBranching = new QLabel("Branching ratios:");
    lblBranching->setFont(font);

    _cb_branching_source = new QComboBox();
    _cb_branching_source->insertItem(BRANCHING_CSV, "reference/xrf_library.csv");
    _cb_branching_source->insertItem(BRANCHING_XRAYLIB, "xraylib (CS_FluorLine_Kissel)");
    _cb_branching_source->setCurrentIndex(
        Preferences::inst()->getValue(STR_PRF_USE_XRAYLIB_BRANCHING).toBool() ? BRANCHING_XRAYLIB : BRANCHING_CSV);

    QLabel* lblBranchingHelp = new QLabel(
        "Relative intensity of each K, L and M line against its shell's reference line\n"
        "(ka1, la1, ma1).\n\n"
        "xrf_library.csv holds one energy independent ratio per line, the historic\n"
        "behaviour, and keeps any BRANCHING_RATIO_ADJUSTMENT overrides.\n\n"
        "xraylib folds in subshell photoionisation at the incident energy, Coster-Kronig\n"
        "transfer and cascade, so ratios across subshells (Lb1/La1, for example) are\n"
        "correct and lines whose subshell the beam cannot ionise drop to zero. Lines\n"
        "xraylib has no value for still fall back to the csv.\n\n"
        "Applies to ratios computed after this dialog is accepted; re-fit to see the\n"
        "change in results already on screen.");
    lblBranchingHelp->setWordWrap(true);

    QFormLayout* mainLayout = new QFormLayout();
    mainLayout->addRow(lblBranching, _cb_branching_source);
    mainLayout->addRow(lblBranchingHelp);

    setLayout(mainLayout);

}

//---------------------------------------------------------------------------

PreferencesFitting::~PreferencesFitting()
{

}

//---------------------------------------------------------------------------

void PreferencesFitting::acceptChanges()
{
    Preferences::inst()->setValue(STR_PRF_USE_XRAYLIB_BRANCHING,
                                  _cb_branching_source->currentIndex() == BRANCHING_XRAYLIB);
    apply_to_xrf_maps();
}

//---------------------------------------------------------------------------
