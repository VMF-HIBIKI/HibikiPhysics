#include "KinematicsDiagnostics.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace HibikiPhysics::detail
{
namespace
{
double Finite(double inValue)
{
	if (!std::isfinite(inValue))
		throw std::overflow_error("Non-finite multibody diagnostic");
	return inValue;
}

void ValidateScales(const std::vector<double> &inScales, std::size_t inSize, const char *inField)
{
	if ((!inScales.empty() && inScales.size() != inSize) ||
		std::any_of(inScales.begin(), inScales.end(), [](double s)
					{ return !std::isfinite(s) || s <= 0; }))
		throw std::invalid_argument(inField);
}

double ScaledEntry(double inValue, double inRowScale, double inColumnScale)
{
	if (inValue == 0 || (inRowScale == 1 && inColumnScale == 1))
		return inValue;
	// Combine binary exponents before rounding the product into double's range.
	int			 valueExponent, rowExponent, columnExponent;
	const double fraction = std::frexp(inValue, &valueExponent) * std::frexp(inRowScale, &rowExponent) * std::frexp(inColumnScale, &columnExponent);
	return Finite(std::scalbn(fraction, valueExponent + rowExponent + columnExponent));
}

double Norm(std::span<const double> inValues)
{
	double norm = 0;
	for (double value : inValues)
		norm = std::hypot(norm, value);
	return Finite(norm);
}

// Columns of the transposed matrix are contiguous original constraint rows.
// The permutation keeps each pivot associated with its original closure row.
void RevealRank(std::span<double> ioMatrix, std::size_t inRows, std::size_t inColumns, double inRelative, KinematicsDiagnostics &ioReport)
{
	std::vector<std::size_t> permutation(inRows);
	std::iota(permutation.begin(), permutation.end(), std::size_t{0});
	for (std::size_t k = 0; k < std::min(inRows, inColumns); ++k)
	{
		auto tail = [&](std::size_t j)
		{ return ioMatrix.subspan(permutation[j] * inColumns + k, inColumns - k); };
		std::size_t best = k;
		double		largest = 0;
		for (std::size_t j = k; j < inRows; ++j)
		{
			const double norm = Norm(tail(j));
			if (norm > largest || (norm == largest && permutation[j] < permutation[best]))
			{
				best = j;
				largest = norm;
			}
		}
		if (k == 0)
			ioReport.mThreshold = std::max(ioReport.mThreshold, Finite(inRelative * largest));
		if (largest <= ioReport.mThreshold)
			break;

		std::swap(permutation[k], permutation[best]);
		ioReport.mPivotMagnitudes.push_back(largest);
		auto		 reflector = tail(k);
		const double sign = std::copysign(1.0, reflector.front());
		for (auto &value : reflector)
			value /= largest;
		reflector.front() += sign;
		const double beta = 1 / std::abs(reflector.front()); // 2 / (v^T v)
		for (std::size_t j = k + 1; j < inRows; ++j)
		{
			auto		 column = tail(j);
			const double projection = Finite(beta * std::inner_product(reflector.begin(), reflector.end(), column.begin(), 0.0));
			for (std::size_t i = 0; i < column.size(); ++i)
				column[i] = Finite(column[i] - reflector[i] * projection);
		}
	}
	ioReport.mRank = ioReport.mPivotMagnitudes.size();
	ioReport.mDependentRowCount = inRows - ioReport.mRank;
	ioReport.mNullity = inColumns - ioReport.mRank;
	const auto split = permutation.begin() + static_cast<std::ptrdiff_t>(ioReport.mRank);
	ioReport.mIndependentRows.assign(permutation.begin(), split);
	ioReport.mDependentRows.assign(split, permutation.end());
	std::sort(ioReport.mDependentRows.begin(), ioReport.mDependentRows.end());
}
} // namespace

KinematicsDiagnostics DiagnoseKinematics(KinematicsResult inResult, const KinematicsDiagnosticOptions &inOptions)
{
	const auto	 m = inResult.mConstraintRowCount;
	const auto	 d = inResult.mTangentSize;
	const double relative = inOptions.mRankRel.value_or(64 * std::numeric_limits<double>::epsilon() * static_cast<double>(std::max({std::size_t{1}, m, d})));
	for (double tolerance : {inOptions.mPositionTolerance, inOptions.mOrientationTolerance, inOptions.mRankAbs, relative})
		if (!std::isfinite(tolerance) || tolerance < 0)
			throw std::invalid_argument("Kinematics tolerances must be finite and nonnegative");
	if (inOptions.mExpectedRegularRank && *inOptions.mExpectedRegularRank > std::min(m, d))
		throw std::invalid_argument("mExpectedRegularRank exceeds matrix dimensions");
	ValidateScales(inOptions.mRowScales, m, "Invalid mRowScales");
	ValidateScales(inOptions.mColumnScales, d, "Invalid mColumnScales");
	KinematicsDiagnostics report;
	report.mResidual = std::move(inResult.mResidual);
	const std::span<const double> residual(report.mResidual);
	for (const auto &rows : inResult.mClosureRows)
	{
		ClosureError error;
		if (rows.mKind != ClosureKind::Orientation)
		{
			error.mPositionNorm = Norm(residual.subspan(rows.mFirst, 3));
			error.mPositionExceeded = *error.mPositionNorm > inOptions.mPositionTolerance;
		}
		if (rows.mKind != ClosureKind::Point)
		{
			error.mOrientationNorm = Norm(residual.subspan(rows.mFirst + rows.mCount - 3, 3));
			error.mOrientationExceeded = *error.mOrientationNorm > inOptions.mOrientationTolerance;
		}
		report.mConsistent = report.mConsistent && !error.mPositionExceeded && !error.mOrientationExceeded;
		report.mClosureErrors.push_back(error);
	}
	for (std::size_t i = 0; i < m; ++i)
		for (std::size_t j = 0; j < d; ++j)
		{
			double		&entry = inResult.mConstraintJacobian[i * d + j];
			const double w = inOptions.mRowScales.empty() ? 1 : inOptions.mRowScales[i];
			const double scale = inOptions.mColumnScales.empty() ? 1 : inOptions.mColumnScales[j];
			entry = ScaledEntry(entry, w, scale);
		}
	report.mThreshold = inOptions.mRankAbs;
	RevealRank(inResult.mConstraintJacobian, m, d, relative, report);
	if (inOptions.mExpectedRegularRank)
		report.mRankDrop = report.mRank < *inOptions.mExpectedRegularRank;
	return report;
}
} // namespace HibikiPhysics::detail
