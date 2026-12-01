#pragma once

#include <HibikiPhysics/Math.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <optional>

namespace HibikiPhysics::Detail
{
inline constexpr double Epsilon = std::numeric_limits<double>::epsilon();

inline bool IsFinite(Vec3 inVector) noexcept
{
	return std::isfinite(inVector.mX) && std::isfinite(inVector.mY) && std::isfinite(inVector.mZ);
}

inline bool IsFinite(const Mat3 &inMatrix) noexcept
{
	return std::ranges::all_of(inMatrix.mElements, [](double inValue)
							   { return std::isfinite(inValue); });
}

inline double InfinityNorm(Vec3 inVector) noexcept
{
	return std::max({std::abs(inVector.mX), std::abs(inVector.mY), std::abs(inVector.mZ)});
}

inline double InfinityNorm(const Mat3 &inMatrix) noexcept
{
	double norm = 0;
	for (std::size_t row = 0; row < 3; ++row)
		norm = std::max(norm, std::abs(inMatrix(row, 0)) + std::abs(inMatrix(row, 1)) + std::abs(inMatrix(row, 2)));
	return norm;
}

inline double MaxAbs(const Mat3 &inMatrix) noexcept
{
	double largest = 0;
	for (double value : inMatrix.mElements)
		largest = std::max(largest, std::abs(value));
	return largest;
}

inline Vec3 Divide(Vec3 inVector, double inScale) noexcept
{
	return {inVector.mX / inScale, inVector.mY / inScale, inVector.mZ / inScale};
}

inline Mat3 Divide(Mat3 inMatrix, double inScale) noexcept
{
	for (double &value : inMatrix.mElements)
		value /= inScale;
	return inMatrix;
}

inline Vec3 Column(const Mat3 &inMatrix, std::size_t inColumn) noexcept
{
	return {inMatrix(0, inColumn), inMatrix(1, inColumn), inMatrix(2, inColumn)};
}

inline Mat3 SymmetricPart(const Mat3 &inMatrix) noexcept
{
	Mat3 result = inMatrix;
	for (std::size_t row = 0; row < 3; ++row)
		for (std::size_t column = 0; column < row; ++column)
			result(row, column) = result(column, row) = std::midpoint(inMatrix(row, column), inMatrix(column, row));
	return result;
}

inline Mat3 TraceComplement(const Mat3 &inMatrix) noexcept
{
	Mat3 result = -1 * SymmetricPart(inMatrix);
	result(0, 0) = inMatrix(1, 1) + inMatrix(2, 2);
	result(1, 1) = inMatrix(0, 0) + inMatrix(2, 2);
	result(2, 2) = inMatrix(0, 0) + inMatrix(1, 1);
	return result;
}

inline Vec3 SkewVector(const Mat3 &inMatrix) noexcept
{
	return {std::midpoint(inMatrix(2, 1), -inMatrix(1, 2)), std::midpoint(inMatrix(0, 2), -inMatrix(2, 0)),
			std::midpoint(inMatrix(1, 0), -inMatrix(0, 1))};
}

// Callers scale the symmetric matrix before factoring.
inline std::optional<Mat3> Cholesky(const Mat3 &inMatrix) noexcept
{
	Mat3 lower;
	for (std::size_t row = 0; row < 3; ++row)
	{
		for (std::size_t column = 0; column <= row; ++column)
		{
			double pivot = inMatrix(row, column);
			for (std::size_t k = 0; k < column; ++k)
				pivot -= lower(row, k) * lower(column, k);
			if (row == column)
			{
				if (!(pivot > 0) || !std::isfinite(pivot))
					return std::nullopt;
				lower(row, column) = std::sqrt(pivot);
			}
			else
			{
				lower(row, column) = pivot / lower(column, column);
			}
		}
	}
	if (!IsFinite(lower))
		return std::nullopt;
	return lower;
}

inline Vec3 SolveLower(const Mat3 &inLower, Vec3 inRhs) noexcept
{
	const double x = inRhs.mX / inLower(0, 0);
	const double y = (inRhs.mY - inLower(1, 0) * x) / inLower(1, 1);
	const double z = (inRhs.mZ - inLower(2, 0) * x - inLower(2, 1) * y) / inLower(2, 2);
	return {x, y, z};
}

inline Mat3 SolveLower(const Mat3 &inLower, const Mat3 &inRhs) noexcept
{
	return Mat3::FromColumns(SolveLower(inLower, Column(inRhs, 0)), SolveLower(inLower, Column(inRhs, 1)), SolveLower(inLower, Column(inRhs, 2)));
}

inline Vec3 SolveLowerTranspose(const Mat3 &inLower, Vec3 inRhs) noexcept
{
	const double z = inRhs.mZ / inLower(2, 2);
	const double y = (inRhs.mY - inLower(2, 1) * z) / inLower(1, 1);
	const double x = (inRhs.mX - inLower(1, 0) * y - inLower(2, 0) * z) / inLower(0, 0);
	return {x, y, z};
}

struct SymmetricEigen
{
	std::array<double, 3> mValues;
	Mat3				  mVectors;
};

inline bool EigenvalueSignsResolved(const Mat3 &inMatrix) noexcept
{
	// A tiny global off-diagonal norm says little about an equally tiny
	// principal block. Its Gershgorin intervals must resolve the signs.
	for (std::size_t row = 0; row < 3; ++row)
	{
		const double center = inMatrix(row, row);
		const double radius = std::abs(inMatrix(row, (row + 1) % 3)) + std::abs(inMatrix(row, (row + 2) % 3));
		if (center < radius && center >= -radius)
			return false;
	}
	return true;
}

inline std::optional<SymmetricEigen> DiagonalizeSymmetric(Mat3 inMatrix) noexcept
{
	Mat3 vectors = Mat3::Identity();
	for (int sweep = 0; sweep <= 32; ++sweep)
	{
		if (std::numbers::sqrt2 * std::hypot(inMatrix(0, 1), inMatrix(0, 2), inMatrix(1, 2)) <= 8 * Epsilon && EigenvalueSignsResolved(inMatrix))
			return SymmetricEigen{{inMatrix(0, 0), inMatrix(1, 1), inMatrix(2, 2)}, vectors};
		if (sweep == 32)
			break;
		for (std::size_t p = 0; p < 2; ++p)
		{
			for (std::size_t q = p + 1; q < 3; ++q)
			{
				const double off = inMatrix(p, q);
				if (off == 0)
					continue;
				const double	  gap = inMatrix(q, q) - inMatrix(p, p);
				const double	  t = gap == 0 ? 1 : (std::copysign(2.0, gap) * off) / (std::abs(gap) + std::hypot(gap, 2 * off));
				const double	  c = 1 / std::hypot(1., t);
				const double	  s = t * c;
				const std::size_t r = 3 - p - q;
				const double	  rp = inMatrix(r, p), rq = inMatrix(r, q);
				inMatrix(r, p) = inMatrix(p, r) = c * rp - s * rq;
				inMatrix(r, q) = inMatrix(q, r) = s * rp + c * rq;
				inMatrix(p, p) -= t * off;
				inMatrix(q, q) += t * off;
				inMatrix(p, q) = inMatrix(q, p) = 0;
				for (std::size_t row = 0; row < 3; ++row)
				{
					const double vp = vectors(row, p), vq = vectors(row, q);
					vectors(row, p) = c * vp - s * vq;
					vectors(row, q) = s * vp + c * vq;
				}
			}
		}
	}
	return std::nullopt;
}
} // namespace HibikiPhysics::Detail
