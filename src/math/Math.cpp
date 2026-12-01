#include <HibikiPhysics/Math.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace HibikiPhysics
{
namespace
{
template <std::size_t N>
std::array<double, N> Normalize(std::array<double, N> inValues, const char *inError)
{
	double largest = 0;
	for (double value : inValues)
	{
		if (!std::isfinite(value))
			throw std::invalid_argument(inError);
		largest = std::max(largest, std::abs(value));
	}
	if (largest == 0)
		throw std::invalid_argument(inError);

	// Scale before squaring so both subnormal and very large inputs retain their direction.
	double sum = 0;
	for (double &value : inValues)
	{
		value /= largest;
		sum += value * value;
	}
	const double length = std::sqrt(sum);
	for (double &value : inValues)
		value /= length;
	return inValues;
}
} // namespace

double Vec3::Length() const noexcept
{
	return std::hypot(mX, mY, mZ);
}

Mat3 Mat3::operator+(const Mat3 &inRhs) const noexcept
{
	Mat3 result;
	for (std::size_t i = 0; i < mElements.size(); ++i)
		result.mElements[i] = mElements[i] + inRhs.mElements[i];
	return result;
}

Mat3 Mat3::operator-(const Mat3 &inRhs) const noexcept
{
	Mat3 result;
	for (std::size_t i = 0; i < mElements.size(); ++i)
		result.mElements[i] = mElements[i] - inRhs.mElements[i];
	return result;
}

Mat3 Mat3::operator*(double inScale) const noexcept
{
	Mat3 result;
	for (std::size_t i = 0; i < mElements.size(); ++i)
		result.mElements[i] = mElements[i] * inScale;
	return result;
}

Vec3 Mat3::operator*(Vec3 inVector) const noexcept
{
	return {Vec3{mElements[0], mElements[1], mElements[2]}.Dot(inVector),
			Vec3{mElements[3], mElements[4], mElements[5]}.Dot(inVector),
			Vec3{mElements[6], mElements[7], mElements[8]}.Dot(inVector)};
}

Mat3 Mat3::operator*(const Mat3 &inRhs) const noexcept
{
	return FromColumns(*this * Vec3{inRhs(0, 0), inRhs(1, 0), inRhs(2, 0)},
					   *this * Vec3{inRhs(0, 1), inRhs(1, 1), inRhs(2, 1)},
					   *this * Vec3{inRhs(0, 2), inRhs(1, 2), inRhs(2, 2)});
}

Mat3 Mat3::Transpose() const noexcept
{
	return FromColumns({mElements[0], mElements[1], mElements[2]},
					   {mElements[3], mElements[4], mElements[5]},
					   {mElements[6], mElements[7], mElements[8]});
}

double Mat3::Trace() const noexcept
{
	return mElements[0] + mElements[4] + mElements[8];
}

double Mat3::Determinant() const noexcept
{
	const Vec3 x{mElements[0], mElements[1], mElements[2]};
	const Vec3 y{mElements[3], mElements[4], mElements[5]};
	const Vec3 z{mElements[6], mElements[7], mElements[8]};
	return x.Dot(y.Cross(z));
}

Mat3 Skew(Vec3 inVector) noexcept
{
	const auto [x, y, z] = inVector;
	return {{0, -z, y, z, 0, -x, -y, x, 0}};
}

Mat3 Exp(Vec3 inRotationVector)
{
	const double angle = inRotationVector.Length();
	if (!std::isfinite(angle))
		throw std::invalid_argument("Expected a rotation vector with finite length");
	if (angle <= 1e-4)
	{
		const double t2 = angle * angle;
		const Mat3	 p = Skew(inRotationVector);
		return Mat3::Identity() + (1 - t2 / 6 + t2 * t2 / 120) * p + (0.5 - t2 / 24 + t2 * t2 / 720) * (p * p);
	}
	const Mat3	 k = Skew({inRotationVector.mX / angle, inRotationVector.mY / angle, inRotationVector.mZ / angle});
	const double sineHalf = std::sin(0.5 * angle);
	return Mat3::Identity() + std::sin(angle) * k + (2 * sineHalf * sineHalf) * (k * k);
}

Mat3 ToMat3(const Quat &inRotation) noexcept
{
	return Mat3::FromColumns(inRotation.Rotate({1, 0, 0}), inRotation.Rotate({0, 1, 0}), inRotation.Rotate({0, 0, 1}));
}

Quat ToQuat(const Mat3 &inRotation)
{
	constexpr double tolerance = 1e-12;
	const auto		&r = inRotation;
	if (!std::ranges::all_of(r.mElements, [](double inValue)
							 { return std::isfinite(inValue); }))
		throw std::invalid_argument("Expected a finite rotation matrix");

	const Mat3 error = r.Transpose() * r - Mat3::Identity();
	for (std::size_t i = 0; i < 3; ++i)
		if (!(std::abs(error(i, 0)) + std::abs(error(i, 1)) + std::abs(error(i, 2)) <= tolerance))
			throw std::invalid_argument("Expected an orthogonal rotation matrix");
	if (!(std::abs(r.Determinant() - 1) <= tolerance))
		throw std::invalid_argument("Expected a proper rotation matrix");

	const double	 trace = r.Trace();
	const std::array candidates{1 + trace, 1 + 2 * r(0, 0) - trace, 1 + 2 * r(1, 1) - trace, 1 + 2 * r(2, 2) - trace};
	const auto		 largest = std::ranges::max_element(candidates);
	const double	 component = 0.5 * std::sqrt(*largest);
	const double	 inverse = 0.25 / component;
	switch (largest - candidates.begin())
	{
	case 0:
		return Quat::FromWXYZ({component, (r(2, 1) - r(1, 2)) * inverse, (r(0, 2) - r(2, 0)) * inverse, (r(1, 0) - r(0, 1)) * inverse});
	case 1:
		return Quat::FromWXYZ({(r(2, 1) - r(1, 2)) * inverse, component, (r(0, 1) + r(1, 0)) * inverse, (r(0, 2) + r(2, 0)) * inverse});
	case 2:
		return Quat::FromWXYZ({(r(0, 2) - r(2, 0)) * inverse, (r(0, 1) + r(1, 0)) * inverse, component, (r(1, 2) + r(2, 1)) * inverse});
	default:
		return Quat::FromWXYZ({(r(1, 0) - r(0, 1)) * inverse, (r(0, 2) + r(2, 0)) * inverse, (r(1, 2) + r(2, 1)) * inverse, component});
	}
}

Vec3 Log(const Mat3 &inRotation)
{
	const auto [w, x, y, z] = ToQuat(inRotation).ToWXYZ();
	const std::array vector{x, y, z};
	const double	 pivot = *std::ranges::max_element(vector, {}, [](double inValue)
													   { return std::abs(inValue); });
	const double	 sign = w < 0 || (w == 0 && pivot < 0) ? -1 : 1;
	const double	 length = std::hypot(x, y, z);
	const double	 squared = length * length;
	const double	 scale = length <= 1e-4 ? 2 + squared / 3 + 3 * squared * squared / 20 : 2 * std::atan2(length, std::abs(w)) / length;
	return (sign * scale) * Vec3{x, y, z};
}

Quat Quat::FromXYZW(std::array<double, 4> inComponents)
{
	return Quat(Normalize(inComponents, "Expected finite nonzero quaternion"));
}

Quat Quat::FromWXYZ(std::array<double, 4> inComponents)
{
	const auto [w, x, y, z] = inComponents;
	return FromXYZW({x, y, z, w});
}

Quat Quat::FromAxisAngle(Vec3 inAxis, double inRadians)
{
	if (!std::isfinite(inRadians))
		throw std::invalid_argument("Expected finite angle in radians");
	const auto	 axis = Normalize<3>({inAxis.mX, inAxis.mY, inAxis.mZ}, "Expected finite nonzero rotation axis");
	const double sine = std::sin(0.5 * inRadians);
	return FromXYZW({axis[0] * sine, axis[1] * sine, axis[2] * sine, std::cos(0.5 * inRadians)});
}

Quat Quat::Inverse() const noexcept
{
	const auto [x, y, z, w] = mXYZW;
	return Quat({-x, -y, -z, w});
}

Quat Quat::operator*(const Quat &inRhs) const
{
	const auto [ax, ay, az, aw] = mXYZW;
	const auto [bx, by, bz, bw] = inRhs.mXYZW;
	const Vec3 a{ax, ay, az}, b{bx, by, bz};
	const Vec3 v = aw * b + bw * a + a.Cross(b);
	return FromXYZW({v.mX, v.mY, v.mZ, aw * bw - a.Dot(b)});
}

Vec3 Quat::Rotate(Vec3 inVector) const noexcept
{
	const auto [x, y, z, w] = mXYZW;
	// Columns are the rotated local basis vectors expressed in the parent frame.
	const Vec3 basisX{1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y)};
	const Vec3 basisY{2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x)};
	const Vec3 basisZ{2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y)};
	return inVector.mX * basisX + inVector.mY * basisY + inVector.mZ * basisZ;
}

Transform::Transform(Vec3 inPosition, Quat inRotation) : mPosition(inPosition), mRotation(inRotation)
{
	if (!std::isfinite(inPosition.mX) || !std::isfinite(inPosition.mY) || !std::isfinite(inPosition.mZ))
		throw std::invalid_argument("Expected a finite local origin in parent coordinates");
}

Transform Transform::Inverse() const
{
	const Quat inverse = mRotation.Inverse();
	return {inverse.Rotate(-mPosition), inverse};
}

Transform Transform::operator*(const Transform &inRhs) const
{
	return {TransformPoint(inRhs.mPosition), mRotation * inRhs.mRotation};
}
} // namespace HibikiPhysics
