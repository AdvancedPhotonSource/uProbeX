/*-----------------------------------------------------------------------------
 * Copyright (c) 2026, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#include "mvc/ElementStatisticsModel.h"
#include <QFile>
#include <QMap>
#include <QSet>
#include <QTextStream>
#include <algorithm>
#include <cmath>
#include <limits>

//---------------------------------------------------------------------------

// Column order written by write_row() in XRF-Maps src/core/element_statistics.cpp:
// dataset,detector,analysis,roi,element,normalizer,valid_pixels,sum,mean,stddev,min,max
namespace
{
    const int COL_DATASET = 0;
    const int COL_DETECTOR = 1;
    const int COL_ANALYSIS = 2;
    const int COL_ROI = 3;
    const int COL_ELEMENT = 4;
    const int COL_NORMALIZER = 5;
    const int COL_VALID_PIXELS = 6;
    const int COL_SUM = 7;
    const int COL_MEAN = 8;
    const int COL_STDDEV = 9;
    const int COL_MIN = 10;
    const int COL_MAX = 11;
    const int COL_COUNT = 12;
}

//---------------------------------------------------------------------------

QStringList ElementStatisticsModel::splitCsvLine(const QString& line)
{
    QStringList fields;
    QString field;
    bool in_quotes = false;

    for (int i = 0; i < line.size(); i++)
    {
        const QChar character = line.at(i);
        if (in_quotes)
        {
            if (character == '\"')
            {
                // A doubled quote inside a quoted field is a literal quote. This is
                // what csv_escape() emits, so it has to be undone here.
                if (i + 1 < line.size() && line.at(i + 1) == '\"')
                {
                    field += '\"';
                    i++;
                }
                else
                {
                    in_quotes = false;
                }
            }
            else
            {
                field += character;
            }
        }
        else if (character == '\"')
        {
            in_quotes = true;
        }
        else if (character == ',')
        {
            fields.push_back(field);
            field.clear();
        }
        else
        {
            field += character;
        }
    }
    fields.push_back(field);

    return fields;
}

//---------------------------------------------------------------------------

void ElementStatisticsModel::clear()
{
    _rows.clear();
}

//---------------------------------------------------------------------------

bool ElementStatisticsModel::append(const QString& path, const QString& workspace, QString& error)
{
    // Deliberately does not clear: the caller loads one csv per workspace and
    // the rows accumulate into a single comparable set.
    const int rows_before = _rows.size();

    QFile file(path);
    if (false == file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        error = QString("Could not open %1: %2").arg(path, file.errorString());
        return false;
    }

    QTextStream stream(&file);
    // The units are not a column; they are announced by a '#' comment that starts
    // each section of the file, so they have to be tracked while scanning.
    QString units;
    quint64 malformed = 0;

    while (false == stream.atEnd())
    {
        const QString line = stream.readLine().trimmed();
        if (line.isEmpty())
        {
            continue;
        }

        if (line.startsWith('#'))
        {
            units = line.mid(1).trimmed();
            continue;
        }

        // The per-section header repeats, so it cannot just be skipped once.
        if (line.startsWith("dataset,detector,"))
        {
            continue;
        }

        const QStringList fields = splitCsvLine(line);
        if (fields.size() != COL_COUNT)
        {
            malformed++;
            continue;
        }

        ElementStatisticsRow row;
        row.workspace = workspace;
        row.units = units;
        row.dataset = fields.at(COL_DATASET);
        row.analysis = fields.at(COL_ANALYSIS);
        row.roi = fields.at(COL_ROI);
        row.element = fields.at(COL_ELEMENT);
        row.normalizer = fields.at(COL_NORMALIZER);

        bool ok = true;
        bool field_ok = false;

        row.detector = fields.at(COL_DETECTOR).toInt(&field_ok);
        ok = ok && field_ok;
        row.valid_pixels = fields.at(COL_VALID_PIXELS).toULongLong(&field_ok);
        ok = ok && field_ok;
        row.sum = fields.at(COL_SUM).toDouble(&field_ok);
        ok = ok && field_ok;
        row.mean = fields.at(COL_MEAN).toDouble(&field_ok);
        ok = ok && field_ok;
        row.stddev = fields.at(COL_STDDEV).toDouble(&field_ok);
        ok = ok && field_ok;
        row.minimum = fields.at(COL_MIN).toDouble(&field_ok);
        ok = ok && field_ok;
        row.maximum = fields.at(COL_MAX).toDouble(&field_ok);
        ok = ok && field_ok;

        if (false == ok || row.element.isEmpty())
        {
            malformed++;
            continue;
        }

        _rows.push_back(row);
    }

    if (_rows.size() == rows_before)
    {
        error = QString("No statistics rows could be read from %1").arg(path);
        if (malformed > 0)
        {
            error += QString(" (%1 line(s) were not in the expected format)").arg(malformed);
        }
        return false;
    }

    return true;
}

//---------------------------------------------------------------------------

namespace
{
    // Stable, sorted, de-duplicated. Empty values are dropped: an empty normalizer
    // is how the counts/s rows say "not normalized", and it should not become a
    // blank entry in a combo box.
    QStringList distinct(const QVector<ElementStatisticsRow>& rows,
                         QString ElementStatisticsRow::* member)
    {
        QSet<QString> seen;
        for (const ElementStatisticsRow& row : rows)
        {
            const QString& value = row.*member;
            if (false == value.isEmpty())
            {
                seen.insert(value);
            }
        }
        QStringList values(seen.begin(), seen.end());
        values.sort();
        return values;
    }
}

//---------------------------------------------------------------------------

QStringList ElementStatisticsModel::units() const
{
    return distinct(_rows, &ElementStatisticsRow::units);
}

//---------------------------------------------------------------------------

QStringList ElementStatisticsModel::workspaces() const
{
    return distinct(_rows, &ElementStatisticsRow::workspace);
}

//---------------------------------------------------------------------------

QStringList ElementStatisticsModel::datasets() const
{
    return distinct(_rows, &ElementStatisticsRow::dataset);
}

//---------------------------------------------------------------------------

QStringList ElementStatisticsModel::analyses() const
{
    return distinct(_rows, &ElementStatisticsRow::analysis);
}

//---------------------------------------------------------------------------

QStringList ElementStatisticsModel::rois() const
{
    return distinct(_rows, &ElementStatisticsRow::roi);
}

//---------------------------------------------------------------------------

QStringList ElementStatisticsModel::elements() const
{
    return distinct(_rows, &ElementStatisticsRow::element);
}

//---------------------------------------------------------------------------

QStringList ElementStatisticsModel::normalizers(const QString& units) const
{
    QSet<QString> seen;
    for (const ElementStatisticsRow& row : _rows)
    {
        if (false == units.isEmpty() && row.units != units)
        {
            continue;
        }
        if (false == row.normalizer.isEmpty())
        {
            seen.insert(row.normalizer);
        }
    }
    QStringList values(seen.begin(), seen.end());
    values.sort();
    return values;
}

//---------------------------------------------------------------------------

QList<int> ElementStatisticsModel::detectors() const
{
    QSet<int> seen;
    for (const ElementStatisticsRow& row : _rows)
    {
        seen.insert(row.detector);
    }
    QList<int> values(seen.begin(), seen.end());
    std::sort(values.begin(), values.end());
    return values;
}

//---------------------------------------------------------------------------

QVector<ElementStatisticsRow> ElementStatisticsModel::filtered(const QString& units,
                                                               const QString& analysis,
                                                               const QString& roi,
                                                               const QString& normalizer,
                                                               int detector) const
{
    QVector<ElementStatisticsRow> matches;
    for (const ElementStatisticsRow& row : _rows)
    {
        if (false == units.isEmpty() && row.units != units) continue;
        if (false == analysis.isEmpty() && row.analysis != analysis) continue;
        if (false == roi.isEmpty() && row.roi != roi) continue;
        // The counts/s rows carry no normalizer, so constraining on one has to be
        // skipped for them rather than filtering every row away.
        if (false == normalizer.isEmpty() && row.normalizer != normalizer) continue;
        if (detector >= 0 && row.detector != detector) continue;
        matches.push_back(row);
    }
    return matches;
}

//---------------------------------------------------------------------------

ElementStatisticsRow ElementStatisticsModel::aggregate(const QVector<ElementStatisticsRow>& rows)
{
    if (rows.isEmpty())
    {
        return ElementStatisticsRow();
    }
    if (rows.size() == 1)
    {
        return rows.first();
    }

    // Carry the non statistical fields over from the first row; the caller has
    // already grouped by whatever it cares about, so the rest only differ in
    // the dimension being collapsed.
    ElementStatisticsRow combined = rows.first();

    double total_count = 0.0;
    double total_sum = 0.0;
    double total_square_sum = 0.0;
    double minimum = std::numeric_limits<double>::infinity();
    double maximum = -std::numeric_limits<double>::infinity();

    for (const ElementStatisticsRow& row : rows)
    {
        const double count = static_cast<double>(row.valid_pixels);
        if (count <= 0.0)
        {
            continue;
        }
        total_count += count;
        total_sum += row.sum;
        // sum of squares recovered from the population variance:
        // sigma^2 = E[x^2] - mu^2  =>  sum(x^2) = n * (sigma^2 + mu^2)
        total_square_sum += count * ((row.stddev * row.stddev) + (row.mean * row.mean));
        minimum = std::min(minimum, row.minimum);
        maximum = std::max(maximum, row.maximum);
    }

    if (total_count <= 0.0)
    {
        return rows.first();
    }

    const double mean = total_sum / total_count;
    // Clamped at zero: with the squares reconstructed from rounded csv text the
    // subtraction can land a hair below it.
    const double variance = std::max(0.0, (total_square_sum / total_count) - (mean * mean));

    combined.valid_pixels = static_cast<quint64>(total_count);
    combined.sum = total_sum;
    combined.mean = mean;
    combined.stddev = std::sqrt(variance);
    combined.minimum = minimum;
    combined.maximum = maximum;

    return combined;
}

//---------------------------------------------------------------------------

double ElementStatisticsModel::value(const ElementStatisticsRow& row, ElementStatistic statistic)
{
    switch (statistic)
    {
    case ElementStatistic::Mean:
        return row.mean;
    case ElementStatistic::Sum:
        return row.sum;
    case ElementStatistic::StdDev:
        return row.stddev;
    case ElementStatistic::Minimum:
        return row.minimum;
    case ElementStatistic::Maximum:
        return row.maximum;
    case ElementStatistic::ValidPixels:
        return static_cast<double>(row.valid_pixels);
    }
    return 0.0;
}

//---------------------------------------------------------------------------

QString ElementStatisticsModel::statisticName(ElementStatistic statistic)
{
    switch (statistic)
    {
    case ElementStatistic::Mean:
        return "mean";
    case ElementStatistic::Sum:
        return "sum";
    case ElementStatistic::StdDev:
        return "stddev";
    case ElementStatistic::Minimum:
        return "min";
    case ElementStatistic::Maximum:
        return "max";
    case ElementStatistic::ValidPixels:
        return "valid pixels";
    }
    return "mean";
}

//---------------------------------------------------------------------------
