#include "LGF/Collision/Collision2D.h"

#include "LGF/Math/Functions/VectorMath.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace {

	using namespace LGF;
	using namespace LGF::Collision;
	using BoxAxes = std::array<Vector2, 2>;

	bool IsFinite(const Vector2& value) {
		return std::isfinite(value.x) && std::isfinite(value.y);
	}

	BoxAxes GetAxes(const Box2D& box) {
		const float cosine = std::cos(box.rotation);
		const float sine = std::sin(box.rotation);
		return { Vector2{ cosine, sine }, Vector2{ -sine, cosine } };
	}

	Contact MakeContact(const Vector2& point, const Vector2& normal, float depth) {
		return { { point.x, point.y, 0.0f }, { normal.x, normal.y, 0.0f }, depth };
	}

	float ProjectRadius(const Box2D& box, const BoxAxes& axes, const Vector2& axis) {
		return box.halfExtents.x * std::abs(Math::Dot(axes[0], axis)) +
			box.halfExtents.y * std::abs(Math::Dot(axes[1], axis));
	}

	Vector2 SupportPoint(const Box2D& box, const BoxAxes& axes, const Vector2& direction) {
		return box.center +
			axes[0] * std::copysign(box.halfExtents.x, Math::Dot(axes[0], direction)) +
			axes[1] * std::copysign(box.halfExtents.y, Math::Dot(axes[1], direction));
	}

}

namespace LGF::Collision {

	bool IsValid(const Circle2D& circle) {
		return IsFinite(circle.center) && std::isfinite(circle.radius) && circle.radius >= 0.0f;
	}

	bool IsValid(const Box2D& box) {
		return IsFinite(box.center) && IsFinite(box.halfExtents) && std::isfinite(box.rotation) &&
			box.halfExtents.x >= 0.0f && box.halfExtents.y >= 0.0f;
	}

	std::optional<Contact> Collide(const Circle2D& first, const Circle2D& second) {
		if (!IsValid(first) || !IsValid(second)) {
			return std::nullopt;
		}
		const Vector2 delta = second.center - first.center;
		const float distance = std::hypot(delta.x, delta.y);
		const float depth = first.radius + second.radius - distance;
		if (depth < 0.0f) {
			return std::nullopt;
		}
		const Vector2 normal = distance > 0.0f ? delta / distance : Vector2{ 1.0f, 0.0f };
		return MakeContact(first.center + normal * (first.radius - depth * 0.5f), normal, depth);
	}

	std::optional<Contact> Collide(const Circle2D& circle, const Box2D& box) {
		if (!IsValid(circle) || !IsValid(box)) {
			return std::nullopt;
		}
		const BoxAxes axes = GetAxes(box);
		const Vector2 offset = circle.center - box.center;
		const Vector2 localCenter{ Math::Dot(offset, axes[0]), Math::Dot(offset, axes[1]) };
		const Vector2 closest{
			std::clamp(localCenter.x, -box.halfExtents.x, box.halfExtents.x),
			std::clamp(localCenter.y, -box.halfExtents.y, box.halfExtents.y),
		};
		const Vector2 delta = closest - localCenter;
		const float distance = std::hypot(delta.x, delta.y);
		if (distance > circle.radius) {
			return std::nullopt;
		}
		if (distance > 0.0f) {
			const Vector2 normal = axes[0] * (delta.x / distance) + axes[1] * (delta.y / distance);
			return MakeContact(circle.center + normal * distance, normal, circle.radius - distance);
		}

		// 円の中心が矩形の内側にある場合は、一番近い辺を使う。
		const float distanceX = box.halfExtents.x - std::abs(localCenter.x);
		const float distanceY = box.halfExtents.y - std::abs(localCenter.y);
		const bool useXAxis = distanceX <= distanceY;
		const float edgeDistance = useXAxis ? distanceX : distanceY;
		const Vector2 normal = useXAxis
			? axes[0] * std::copysign(1.0f, localCenter.x)
			: axes[1] * std::copysign(1.0f, localCenter.y);
		return MakeContact(circle.center + normal * edgeDistance, normal, circle.radius + edgeDistance);
	}

	std::optional<Contact> Collide(const Box2D& box, const Circle2D& circle) {
		auto contact = Collide(circle, box);
		if (contact) {
			contact->normal *= -1.0f;
		}
		return contact;
	}

	std::optional<Contact> Collide(const Box2D& first, const Box2D& second) {
		if (!IsValid(first) || !IsValid(second)) {
			return std::nullopt;
		}
		const BoxAxes firstAxes = GetAxes(first);
		const BoxAxes secondAxes = GetAxes(second);
		const Vector2 offset = second.center - first.center;
		float minimumDepth = std::numeric_limits<float>::infinity();
		Vector2 normal{};

		// どちらかの矩形の辺に垂直な軸で射影が分離していれば、接触していない。
		for (const Vector2& axis : { firstAxes[0], firstAxes[1], secondAxes[0], secondAxes[1] }) {
			const float distance = Math::Dot(offset, axis);
			const float depth = ProjectRadius(first, firstAxes, axis) + ProjectRadius(second, secondAxes, axis) - std::abs(distance);
			if (depth < 0.0f) {
				return std::nullopt;
			}
			if (depth < minimumDepth) {
				minimumDepth = depth;
				normal = axis * std::copysign(1.0f, distance);
			}
		}
		const Vector2 point = (SupportPoint(first, firstAxes, normal) + SupportPoint(second, secondAxes, -normal)) * 0.5f;
		return MakeContact(point, normal, minimumDepth);
	}

}
