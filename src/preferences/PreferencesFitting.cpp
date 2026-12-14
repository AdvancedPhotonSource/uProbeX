/*-----------------------------------------------------------------------------
 * Copyright (c) 2025, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#include <preferences/PreferencesFitting.h>
#include <preferences/Preferences.h>

#include <QLabel>
#include <QFormLayout>
#include <QMessageBox>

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

void PreferencesFitting::apply_startup_preference()
{
    if (false == is_available())
    {
        return;
    }
    quantification::models::set_use_xraylib(
        Preferences::inst()->getValue(STR_PRF_USE_XRAYLIB).toBool());
}

//---------------------------------------------------------------------------

bool PreferencesFitting::xraylib_active()
{
    return quantification::models::use_xraylib();
}

//---------------------------------------------------------------------------

PreferencesFitting::PreferencesFitting(QWidget* parent) : QWidget(parent)
{

    QFont font;
    font.setBold(true);
    font.setWeight(QFont::Thin);

    QLabel* lblSource = new QLabel("X-ray data source:");
    lblSource->setFont(font);

    _cb_xray_data_source = new QComboBox();
    _cb_xray_data_source->insertItem(SOURCE_REFERENCE_TABLES, "reference tables (xrf_library.csv + henke.xdr)");
    _cb_xray_data_source->insertItem(SOURCE_XRAYLIB, "xraylib");
    _cb_xray_data_source->setCurrentIndex(
        Preferences::inst()->getValue(STR_PRF_USE_XRAYLIB).toBool() ? SOURCE_XRAYLIB : SOURCE_REFERENCE_TABLES);

    QLabel* lblSourceHelp = new QLabel(
        "Where every x-ray property comes from: line energies, fluorescence and line\n"
        "yields, edge energies, jump factors, density, atomic weight, absorption and\n"
        "line intensity ratios. The two sources are never mixed.\n\n"
        "reference tables is the historic behaviour and keeps existing results\n"
        "unchanged. Properties are read from reference/xrf_library.csv and absorption\n"
        "from the reference/henke.xdr f1/f2 tables. Branching ratios are one energy\n"
        "independent number per line.\n\n"
        "xraylib reads neither reference file. Branching ratios then come from\n"
        "CS_FluorLine_Kissel and depend on the incident energy: they fold in subshell\n"
        "photoionisation, Coster-Kronig transfer and cascade, so ratios across subshells\n"
        "(Lb1/La1, for example) are correct and lines whose subshell the beam cannot\n"
        "ionise drop to exactly zero. Any BRANCHING_RATIO_ADJUSTMENT overrides still\n"
        "apply on top, so review them before switching or you will double correct.\n\n"
        "Changing this takes effect on the next start of uProbeX, because it decides how\n"
        "the element table is filled when the program loads.");
    lblSourceHelp->setWordWrap(true);

    QFormLayout* mainLayout = new QFormLayout();
    mainLayout->addRow(lblSource, _cb_xray_data_source);
    mainLayout->addRow(lblSourceHelp);

    setLayout(mainLayout);

}

//---------------------------------------------------------------------------

PreferencesFitting::~PreferencesFitting()
{

}

//---------------------------------------------------------------------------

void PreferencesFitting::acceptChanges()
{
    const bool want_xraylib = (_cb_xray_data_source->currentIndex() == SOURCE_XRAYLIB);

    Preferences::inst()->setValue(STR_PRF_USE_XRAYLIB, want_xraylib);

    // Compare against the live switch, not the stored preference, so the notice is
    // shown exactly when the running session differs from what was just chosen --
    // including the case where a previous accept already stored the new value but
    // the user has not restarted yet.
    if (want_xraylib != xraylib_active())
    {
        QMessageBox::information(this, "Restart required",
            want_xraylib
                ? "uProbeX will read x-ray properties from xraylib the next time it starts.\n\n"
                  "The element table is filled once at startup and the two sources cannot be "
                  "mixed, so this session keeps using reference/xrf_library.csv."
                : "uProbeX will read x-ray properties from reference/xrf_library.csv and "
                  "reference/henke.xdr the next time it starts.\n\n"
                  "The element table is filled once at startup and the two sources cannot be "
                  "mixed, so this session keeps using xraylib.");
    }
}

//---------------------------------------------------------------------------
