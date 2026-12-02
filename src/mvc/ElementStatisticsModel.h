/*-----------------------------------------------------------------------------
 * Copyright (c) 2026, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#ifndef ELEMENT_STATISTICS_MODEL_H
#define ELEMENT_STATISTICS_MODEL_H

//---------------------------------------------------------------------------

#include <QString>
#include <QStringList>
#include <QVector>

//---------------------------------------------------------------------------

/**
 * @brief One row of element_statistics.csv as written by XRF-Maps
 * generate_element_statistics(). The file holds two sections, one per unit,
 * and the section a row came from is carried on the row itself in `units`.
 */
struct ElementStatisticsRow
{
    // Display label of the workspace the row was read from. The same sample is
    // often measured across several beamtimes, each its own workspace, and
    // dataset names repeat between them - so this is what keeps them apart.
    QString workspace;

    QString dataset;
    int detector = 0;
    QString analysis;
    QString roi;
    QString element;
    // Empty for every counts/s row. One of SR_current / US_IC / DS_IC for the
    // quantified rows.
    QString normalizer;
    QString units;

    quint64 valid_pixels = 0;
    double sum = 0.0;
    double mean = 0.0;
    double stddev = 0.0;
    double minimum = 0.0;
    double maximum = 0.0;
};

//---------------------------------------------------------------------------

/**
 * @brief Which of the per-row statistics to plot. Mirrors the numeric columns
 * of the csv.
 */
enum class ElementStatistic
{
    Mean,
    Sum,
    StdDev,
    Minimum,
    Maximum,
    ValidPixels
};

//---------------------------------------------------------------------------

/**
 * @brief Parses element_statistics.csv and answers the queries the widget
 * needs to drive its filter combo boxes and its chart.
 *
 * This is deliberately a plain value type with no Qt parent and no GUI
 * dependency: ElementStatisticsWidget parses into one of these on the worker
 * thread and then hands it to the GUI thread by value.
 */
class ElementStatisticsModel
{

public:

    ElementStatisticsModel() = default;

    /**
     * @brief Parse `path` and add its rows to whatever is already loaded, so
     * several workspaces can be plotted side by side.
     * @param path       element_statistics.csv to read.
     * @param workspace  label stamped on every row read from this file.
     * @param error      set to a human readable reason when this returns false.
     * @return false when the file could not be opened or held no usable rows.
     *         Rows loaded from earlier calls are left alone either way.
     */
    bool append(const QString& path, const QString& workspace, QString& error);

    void clear();

    bool isEmpty() const { return _rows.isEmpty(); }

    const QVector<ElementStatisticsRow>& rows() const { return _rows; }

    /** Sorted, de-duplicated values present in the loaded rows. */
    QStringList units() const;
    QStringList workspaces() const;
    QStringList datasets() const;
    QStringList analyses() const;
    QStringList rois() const;
    QStringList elements() const;
    QStringList normalizers(const QString& units) const;
    QList<int> detectors() const;

    /**
     * @brief The rows matching every supplied constraint. An empty QString, or
     * a detector of -1, means "do not constrain on this field".
     */
    QVector<ElementStatisticsRow> filtered(const QString& units,
                                           const QString& analysis,
                                           const QString& roi,
                                           const QString& normalizer,
                                           int detector) const;

    /**
     * @brief Combine several rows covering the same element into one.
     *
     * Used when a bar stands for more than one row - a whole workspace's
     * datasets, or several detectors. This is exact rather than an average of
     * averages: each row carries count, sum, mean and a population stddev, so
     * the sum of squares can be recovered as n*(sigma^2 + mu^2), summed, and
     * turned back into a pooled mean and stddev. min/max take the extremes.
     *
     * Returns a default row when `rows` is empty. Fields that are not
     * statistics (dataset, roi, ...) are taken from the first row.
     */
    static ElementStatisticsRow aggregate(const QVector<ElementStatisticsRow>& rows);

    /** Pulls one statistic off a row. */
    static double value(const ElementStatisticsRow& row, ElementStatistic statistic);

    /** Display name of a statistic, as shown in the combo box. */
    static QString statisticName(ElementStatistic statistic);

    /**
     * @brief Splits one csv line into fields, honouring the "" quoting that
     * XRF-Maps csv_escape() applies to names containing a comma or a quote.
     */
    static QStringList splitCsvLine(const QString& line);

private:

    QVector<ElementStatisticsRow> _rows;
};

//---------------------------------------------------------------------------

#endif

//---------------------------------------------------------------------------
