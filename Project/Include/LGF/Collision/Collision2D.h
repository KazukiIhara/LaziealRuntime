#pragma once

#include "LGF/Collision/Collision3D.h"
#include "LGF/Math/Vector2.h"

namespace LGF::Collision {

	/// <summary>XY平面上の円。</summary>
	struct Circle2D {
		Vector2 center{};
		float radius = 0.5f;
	};

	/// <summary>中心、半サイズ、回転角（ラジアン）で表すXY平面上の矩形。</summary>
	struct Box2D {
		Vector2 center{};
		Vector2 halfExtents{ 0.5f, 0.5f };
		float rotation{};
	};

	bool IsValid(const Circle2D& circle);
	bool IsValid(const Box2D& box);

	/// <summary>2D形状の接触を求める。接触点と法線のZは0。</summary>
	std::optional<Contact> Collide(const Circle2D& first, const Circle2D& second);
	std::optional<Contact> Collide(const Circle2D& circle, const Box2D& box);
	std::optional<Contact> Collide(const Box2D& box, const Circle2D& circle);
	std::optional<Contact> Collide(const Box2D& first, const Box2D& second);

}
