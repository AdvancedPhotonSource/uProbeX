# XRF-Maps Quantification

How XRF-Maps converts fitted element counts into areal density.

Spectrum fitting gives you **counts**. Quantification turns counts into **areal density in µg/cm²**:

```
density_Z [µg/cm²] = counts_Z_per_sec / ( calib_curve(Z, shell) × beam_intensity )
```

Everything below exists to produce that curve value for **every Z from 1 to 100** — including
elements your standard does not contain. The standard pins sensitivity at a handful of elements;
the physics model supplies the *shape* everywhere else; the optimizer finds the single vertical
scale factor that reconciles them.

Entry point: `perform_quantification()` in `src/core/process_whole.cpp`.

```mermaid
flowchart LR
    A1["Standard<br/>known µg/cm² per element<br/>+ ion chamber readings"] -->|fit cps| A2["Measured sensitivity<br/>e_cal_ratio<br/>a few elements only"]
    B1["Beamline + detector<br/>energy, Be window,<br/>dead layer, chip, airpath"] -->|henke| B2["Modeled sensitivity<br/>six physics factors × p<br/>all Z, all shells"]
    A2 --> OPT["Fit one scalar p<br/>minimize Σ (1 − meas/model)²<br/>nlopt Nelder–Mead"]
    B2 --> OPT
    OPT -->|p| CURVE["Calibration curve<br/>Z = 1 … 100, per shell"]
    UNK["Unknown dataset<br/>fitted counts per pixel"] --> APPLY
    CURVE --> APPLY["Areal density map<br/>counts ÷ (curve × IC at that pixel)"]
```

## 1. Fit the standard and record counts per second

`load_and_fit_quantification_datasets` (`src/core/process_whole.cpp:226`) reads
`maps_standardinfo.txt` for element weights in µg/cm², loads the integrated spectrum from an
`.mca` file or sums it out of the `.mda` volume, and fits it with **every enabled routine
independently** — ROI, NNLS, Fitted (Gauss matrix), SVD — so each routine gets its own
calibration downstream. Counts are then divided by `elapsed_livetime()`
(`src/data_struct/quantification_standard.cpp:137`), so from here on everything is counts per
second.

Four beam-intensity scalers are recorded alongside: `SR_Current`, `US_IC`, `US_FM`, `DS_IC`. Each
produces its own independent calibration, so you can later normalize by whichever monitor you
trust for a given run. A missing `SR_Current` or `US_FM` is forced to 100, matching the old IDL
MAPS behavior.

## 2. Turn the standard into a measured sensitivity

`Detector::update_element_quants` (`src/data_struct/detector.cpp:128`):

```cpp
e_cal        = (weight × ic_quantifier) / counts
e_cal_ratio += 1.0 / e_cal          // = counts / (weight × ic)
```

Units: counts per second, per µg/cm², per unit of beam intensity. Stored on the `Element_Quant`
for that element in a vector indexed by `Z - 1`. There is one such vector per shell, per scaler,
per fit routine. Elements that fit to zero counts contribute `1e-10` instead of dividing by zero.

The `+=` matters: with several standards each contributes a term, and `avg_element_quants`
(`src/data_struct/detector.cpp:211`) afterwards divides each element by the number of standards
that actually contained it. An element present in one standard out of three is not penalized for
the other two.

## 3. Build the physics model of sensitivity

`init_element_quant` (`src/quantification/models/quantification_model.cpp:83`) runs for every Z
from 1 to 100 and for the K, L and M shells, whether or not the standard contains that element.
That is the whole point — it is what lets a standard with eight elements calibrate a map
containing twenty.

| `Element_Quant` field | What it accounts for |
| --- | --- |
| `absorption` | Self-absorption of the incident beam in 1 µg/cm² of the pure element, weighted by the sub-shell jump factor |
| `transmission_Be` | Loss in the detector's beryllium window at the fluorescence line energy |
| `transmission_Ge` | Loss in the germanium (or silicon) dead layer |
| `yield` | Fluorescence yield for the line: `yieldD["k"]` for K, `xrf_abs_yield["la1"]` / `["ma1"]` for L and M |
| `1 - transmission_through_Si_detector` | Fraction actually *stopped* by the active detector chip, i.e. detection efficiency |
| `transmission_through_air` | Loss over the air path between sample and detector, modeled as N 78.08 / O 20.95 / Ar 0.93 |

### The two optical primitives

```
transmission(t, β, λ)    = |exp(−4π · t · β / λ)|
absorption(t, β, λ, s)   = 1 − |exp(−4π · t · s · β / λ)|
```

β is the imaginary part of the refractive index, log-log interpolated out of the Henke f₂ tables
by `Element_Info::calc_beta` (`src/data_struct/element_info.cpp:275`). λ is `1239.852 / E(eV)` in
nm, so every thickness must also be in nm — which is why `update_from_fit_parameters`
(`src/data_struct/detector.cpp:379`) multiplies the Be window, dead layer, chip thickness and
airpath from `maps_fit_parameters_override.txt` by 1000 as it parses them from µm.

### Shell factor

The absorption term needs the fraction of total absorption that goes into the shell being
measured, derived from the absorption-edge jump ratios:

```
K:  s = (J_K − 1) / J_K                             if E₀ > binding_E(K)
L:  s = (J_L3 − 1) / J_L3 / (J_L2 · J_L1)           each factor only if E₀ clears that edge
M:  s = (J_M5 − 1) / J_M5 / (J_M1·J_M2·J_M3·J_M4)
```

β for the self-absorption term is evaluated at `incident_energy + 0.1` keV rather than at the
edge itself, deliberately stepping off the discontinuity so the lookup does not land on an edge.

The thickness used is the thickness of 1 µg/cm² of the pure element, `1 / (ρ × 10) × 1000` nm,
which is what makes the resulting number a sensitivity *per µg/cm²*.

## 4. Fit a single scale factor

The model above gets the *shape* of the sensitivity-versus-Z curve right but knows nothing about
solid angle, amplifier gain, or how an ion chamber reading maps to photons. All of that collapses
into one unknown multiplier:

```
calib_curve_val(Z) = p × absorption × T_Be × T_Ge × yield × (1 − T_chip) × T_air
```

Only `p` is free. It is fitted against the measured sensitivities from stage 2 with a **relative**
residual (`src/fitting/optimizers/nlopt_optimizer.cpp:148`):

```cpp
sum += pow(1.0 - (e_cal_ratio / calib_curve_val), 2.0);
```

Relative rather than absolute, so a trace element with small counts carries the same weight as a
strong one — a sensible choice when a standard spans two orders of magnitude in concentration.

The optimizer is nlopt's `LN_NELDERMEAD` over a single parameter, bounded `1e-10` to `1e20`,
seeded with the averaged scaler value for that monitor
(`src/fitting/optimizers/nlopt_optimizer.cpp:504`, `src/core/process_whole.cpp:514`). It runs once
per (fit routine × scaler × shell). When the standard has no L or M lines at all, those shells
simply reuse the K-shell `p`.

## 5. Evaluate the curve and apply it at read time

`update_calibration_curve` (`src/data_struct/detector.cpp:340`) re-runs the model with the fitted
`p` across all 100 elements and stores the result in `calib_curve_val`. That array is the
calibration curve, written to HDF5 as a 3 × 100 dataset (K, L, M rows) with a matching label
dataset (`src/io/file/hdf5_io.h:8500`):

```
/MAPS/Quantification/Calibration/<routine>/Calibration_Curve_<scaler>
/MAPS/Quantification/Calibration/<routine>/Calibration_Curve_Labels
```

The element maps themselves are stored as **raw fitted counts**. Quantification is applied when
the data is read — by the statistics tool, by the CSV exporter, by the GUI — and always with the
scaler value *at that pixel*, which corrects for beam drift across the scan
(`src/core/element_statistics.cpp:410`, `src/io/file/csv_io.h:568`):

```cpp
value /= calibration * scaler[pixel];
```

Keeping the division out of the stored maps means a recalibration does not require refitting the
dataset.

## Why there are so many curves

Nothing in the pipeline is shared across these axes — each combination gets its own `p` and its
own 100-element curve.

| Axis | Values | Count |
| --- | --- | ---: |
| Fit routine | `ROI`, `NNLS`, `Fitted`, `SVD` | 4 |
| Beam monitor | `SR_Current`, `US_IC`, `US_FM`, `DS_IC` | 4 |
| Shell | `K`, `L`, `M` | 3 |
| Element | Z = 1 … 100 | 100 |

Add detectors on top of that: each detector in `detector_num_arr` carries its own
`fitting_quant_map` and is calibrated independently.

## Things worth knowing before trusting a number

**The non-finite guard pushes results toward zero, not toward infinity.** If any factor produces
inf or NaN, `model_calibrationcurve` sets the curve value to `0.9 × numeric_limits::max()` and
logs all six factors. Because the curve is a divisor, a bad element reads as ≈ 0 µg/cm² rather
than blowing up the map. Quiet, but the warning line names the element and the offending factor.

**Missing scalers degrade silently.** A missing `SR_Current` becomes 100, a missing `US_IC` /
`US_FM` / `DS_IC` becomes 1, and processing continues. The log says "Quantification will be
incorrect", but nothing stops. Check the log before believing absolute concentrations.

**Accuracy away from the standard's elements is model accuracy.** Elements the standard does not
contain are quantified entirely by the modeled shape, anchored by a single scale factor. A
standard that brackets the Z range you care about is worth much more than a standard with many
elements clustered together.

**K and L/M yields are different quantities.** K uses the shell fluorescence yield `yieldD["k"]`;
L and M use absolute line yields `xrf_abs_yield["la1"]` and `["ma1"]`. The inconsistency is
absorbed by fitting `p` separately per shell — which also means an L-shell `p` borrowed from K,
when the standard has no L lines, is on shakier ground than it looks.
