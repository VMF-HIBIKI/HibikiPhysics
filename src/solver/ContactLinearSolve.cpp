#include "ContactSolverInternal.h"
#include <numeric>
#include <stdexcept>

namespace HibikiPhysics::ContactDetail
{
namespace
{
bool SquareFits(std::size_t n)
{
	return n == 0 || n <= Vector{}.max_size() / n;
}
double ColumnNorm(const Matrix &matrix, std::size_t j)
{
	double norm = 0;
	for (std::size_t i = 0; i < matrix.mSize; ++i)
		norm = std::hypot(norm, matrix(i, j));
	return norm;
}
void RotateColumns(Matrix &matrix, std::size_t p, std::size_t q, double c, double s)
{
	for (std::size_t i = 0; i < matrix.mSize; ++i)
	{
		const double x = matrix(i, p), y = matrix(i, q);
		matrix(i, p) = c * x - s * y;
		matrix(i, q) = s * x + c * y;
	}
}
} // namespace
bool ValidDimension(std::size_t contacts)
{
	return contacts <= (Vector{}.max_size() - 6) / 2 && SquareFits(6 + 2 * contacts);
}
Matrix::Matrix(std::size_t n) : mSize(n)
{
	if (!SquareFits(n))
		throw std::length_error("Contact matrix dimension");
	mValues.resize(n * n);
}
double Norm(const Vector &v)
{
	double norm = 0;
	for (double value : v)
		norm = std::hypot(norm, value);
	return norm;
}
std::optional<Decomposition> Factor(const Matrix &matrix, const ContactSolveOptions &options)
{
	const std::size_t n = matrix.mSize;
	Decomposition	  result{matrix, Matrix(n), Vector(n), std::vector<std::size_t>(n), {}};
	auto			 &cols = result.mColumns;
	auto			 &right = result.mRight;
	auto			 &info = result.mInfo;
	info.mDimension = n;
	double scale = 0;
	for (double value : cols.mValues)
	{
		if (!std::isfinite(value))
			return {};
		scale = std::max(scale, std::abs(value));
	}
	for (std::size_t i = 0; i < n; ++i)
		right(i, i) = 1;
	// Below this scaled norm a squared column norm underflows. Discard such
	// columns in both the factorization and its spectrum.
	const double columnFloor = std::sqrt(std::numeric_limits<double>::min());
	if (scale > 0)
	{
		for (auto &value : cols.mValues)
			value /= scale;
		const double eps = std::numeric_limits<double>::epsilon();
		bool		 converged = false;
		for (std::size_t sweep = 0; sweep < options.mMaxSvdSweeps && !converged; ++sweep)
		{
			converged = true;
			for (std::size_t p = 0; p < n; ++p)
				for (std::size_t q = p + 1; q < n; ++q)
				{
					const double x = ColumnNorm(cols, p), y = ColumnNorm(cols, q);
					if (std::min(x, y) <= columnFloor)
						continue;
					double correlation = 0;
					for (std::size_t i = 0; i < n; ++i)
						correlation += (cols(i, p) / x) * (cols(i, q) / y);
					if (std::abs(correlation) <= 8 * eps)
						continue;
					const double pairScale = std::max(x, y);
					const double xp = x / pairScale, yq = y / pairScale;
					const double tau = (yq - xp) * (yq + xp) / (2 * correlation * xp * yq);
					const double tangent = std::copysign(1.0, tau) / (std::abs(tau) + std::hypot(1.0, tau));
					const double cosine = 1 / std::hypot(1.0, tangent);
					RotateColumns(cols, p, q, cosine, tangent * cosine);
					RotateColumns(right, p, q, cosine, tangent * cosine);
					converged = false;
				}
		}
		if (!converged)
			return {};
	}
	for (std::size_t j = 0; j < n; ++j)
	{
		const double length = ColumnNorm(cols, j);
		if (length <= columnFloor)
			continue;
		result.mSingular[j] = length * scale;
		for (std::size_t i = 0; i < n; ++i)
			cols(i, j) /= length;
	}
	if (!Finite(result.mSingular))
		return {};
	std::iota(result.mOrder.begin(), result.mOrder.end(), std::size_t{0});
	std::ranges::stable_sort(result.mOrder, [&](auto i, auto j)
							 { return result.mSingular[i] > result.mSingular[j]; });
	info.mLargestSingular = n ? result.mSingular[result.mOrder.front()] : 0;
	info.mThreshold = std::max(options.mRankAbsoluteTolerance, info.mLargestSingular * std::max(options.mRankRelativeTolerance, static_cast<double>(n) * std::numeric_limits<double>::epsilon()));
	for (double sigma : result.mSingular)
		if (sigma > info.mThreshold)
		{
			info.mSmallestRetained = info.mRank ? std::min(info.mSmallestRetained, sigma) : sigma;
			++info.mRank;
		}
	return result;
}
Vector Direction(const Decomposition &factors, const Vector &rhs, double damping)
{
	Vector step(rhs.size());
	for (const auto j : factors.mOrder)
	{
		const double sigma = factors.mSingular[j];
		if (sigma == 0 || (damping == 0 && sigma <= factors.mInfo.mThreshold))
			continue;
		double dot = 0;
		for (std::size_t i = 0; i < rhs.size(); ++i)
			dot += factors.mColumns(i, j) * rhs[i];
		const double norm = std::hypot(sigma, std::sqrt(damping));
		const double coefficient = (dot / norm) * (sigma / norm);
		for (std::size_t i = 0; i < rhs.size(); ++i)
			step[i] += coefficient * factors.mRight(i, j);
	}
	return step;
}
double LinearResidual(const Matrix &matrix, const Vector &step, const Vector &rhs, double alpha)
{
	double norm = 0;
	for (std::size_t i = 0; i < rhs.size(); ++i)
	{
		double value = -rhs[i];
		for (std::size_t j = 0; j < step.size(); ++j)
			value += matrix(i, j) * (alpha * step[j]);
		norm = std::hypot(norm, value);
	}
	return norm;
}
} // namespace HibikiPhysics::ContactDetail
