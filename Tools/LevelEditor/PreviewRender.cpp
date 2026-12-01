#include "PreviewRender.h"

#include <LGF/Graphics/DirectionalLight.h>
#include <LGF/Graphics/Graphics3D.h>
#include <LGF/Graphics/Sprite.h>

#include <algorithm>
#include <array>
#include <cmath>

#include <imgui.h>

using namespace LGF;

Matrix4x4 LevelEditorPreview::GetViewMatrix(const Camera3D& camera) {
	return Math::Inverse(Math::MakeAffineMatrix(
		{ 1.0f, 1.0f, 1.0f },
		Math::MakeQuaternion(Vector3{ camera.pitch, camera.yaw, 0.0f }),
		camera.translation));
}

Matrix4x4 LevelEditorPreview::GetProjectionMatrix(const Camera3D& camera) {
	return Math::MakePerspectiveFovMatrix(
		camera.param.fovY, camera.param.aspectRatio, camera.param.nearClip, camera.param.farClip);
}

void LevelEditorPreview::UpdateOrbitCamera(Camera3D& camera, float& distance, const Vector3& target, bool hovered) {
	if (hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Right)) {
		const ImVec2 delta = ImGui::GetIO().MouseDelta;
		camera.yaw -= delta.x * 0.01f;
		camera.pitch = std::clamp(camera.pitch + delta.y * 0.01f, -1.5f, 1.5f);
	}
	if (hovered) {
		distance = std::clamp(distance * std::exp(-ImGui::GetIO().MouseWheel * 0.13f), 0.1f, 500.0f);
	}
	const float cosPitch = std::cos(camera.pitch);
	const Vector3 forward{ std::sin(camera.yaw) * cosPitch, -std::sin(camera.pitch), std::cos(camera.yaw) * cosPitch };
	camera.translation = target - forward * distance;
}

void LevelEditorPreview::DrawWorld3D(const GameObjectWorld& world, RenderTargetTexture& target, const Camera3D& camera, const Vector2& size) {
	if (!target.IsValid()) {
		target = RenderTargetTexture({
			.width = 640u,
			.height = 360u,
			.clearColor = { 0.035f, 0.045f, 0.065f, 1.0f },
		});
	}
	const DirectionalLight light({ -0.45f, -1.0f, 0.35f }, Color::White, 2.0f);
	light.SetScene();
	world.SetSceneLights();
	Graphics3D::BeginRenderPass(target, camera);
	world.Draw3D();
	Graphics3D::EndRenderPass();
	Sprite{ target.GetTexture(), {}, size }.Draw();
}

void LevelEditorPreview::DrawCollider3D(const Collision::ColliderShape& shape, const Camera3D& camera, const ImVec2& origin, const ImVec2& size) {
	const Matrix4x4 view = GetViewMatrix(camera);
	const Matrix4x4 projection = GetProjectionMatrix(camera);
	ImDrawList* drawList = ImGui::GetWindowDrawList();
	const auto project = [&](const Vector3& point) {
		const Vector3 ndc = Math::Transform(point, projection);
		return ImVec2(origin.x + (ndc.x + 1.0f) * size.x * 0.5f,
			origin.y + (1.0f - ndc.y) * size.y * 0.5f);
	};
	const auto drawLine = [&](const Vector3& start, const Vector3& end) {
		Vector3 a = Math::Transform(start, view);
		Vector3 b = Math::Transform(end, view);
		if (a.z > b.z) {
			std::swap(a, b);
		}
		if (b.z < camera.param.nearClip || a.z > camera.param.farClip) {
			return;
		}
		if (a.z < camera.param.nearClip) {
			a += (b - a) * ((camera.param.nearClip - a.z) / (b.z - a.z));
		}
		if (b.z > camera.param.farClip) {
			b = a + (b - a) * ((camera.param.farClip - a.z) / (b.z - a.z));
		}
		drawList->AddLine(project(a), project(b), IM_COL32(96, 230, 155, 255));
	};

	drawList->PushClipRect(origin, { origin.x + size.x, origin.y + size.y }, true);
	if (const auto* box = std::get_if<Collision::OBB>(&shape)) {
		const Matrix4x4 matrix = Math::MakeAffineMatrix(box->halfExtents, box->rotation, box->center);
		std::array<Vector3, 8> corners;
		for (std::size_t index = 0u; index < corners.size(); ++index) {
			corners[index] = Math::Transform({
				(index & 1u) ? 1.0f : -1.0f,
				(index & 2u) ? 1.0f : -1.0f,
				(index & 4u) ? 1.0f : -1.0f,
			}, matrix);
		}
		for (std::size_t index = 0u; index < corners.size(); ++index) {
			for (std::size_t axis = 1u; axis < corners.size(); axis <<= 1u) {
				if ((index & axis) == 0u) {
					drawLine(corners[index], corners[index | axis]);
				}
			}
		}
	} else if (const auto* sphere = std::get_if<Collision::Sphere>(&shape)) {
		constexpr int segments = 48;
		const auto drawCircle = [&](const Vector3& center, const Vector3& axisU, const Vector3& axisV) {
			const Vector3 first = center + axisU;
			Vector3 previous = first;
			for (int segment = 1; segment < segments; ++segment) {
				const float angle = Math::TWO_PI * static_cast<float>(segment) / static_cast<float>(segments);
				const Vector3 current = center + axisU * std::cos(angle) + axisV * std::sin(angle);
				drawLine(previous, current);
				previous = current;
			}
			drawLine(previous, first);
		};

		constexpr int latitudeDivisions = 6;
		for (int index = 1; index < latitudeDivisions; ++index) {
			const float angle = Math::PI * (static_cast<float>(index) / static_cast<float>(latitudeDivisions) - 0.5f);
			const float radius = sphere->radius * std::cos(angle);
			const Vector3 center = sphere->center + Vector3{ 0.0f, sphere->radius * std::sin(angle), 0.0f };
			drawCircle(center, { radius, 0.0f, 0.0f }, { 0.0f, 0.0f, radius });
		}
		constexpr int meridianCircles = 4;
		for (int index = 0; index < meridianCircles; ++index) {
			const float angle = Math::PI * static_cast<float>(index) / static_cast<float>(meridianCircles);
			drawCircle(sphere->center,
				{ sphere->radius * std::cos(angle), 0.0f, sphere->radius * std::sin(angle) },
				{ 0.0f, sphere->radius, 0.0f });
		}
	}
	drawList->PopClipRect();
}

void LevelEditorPreview::DrawCollider2D(const Collision::ColliderShape2D& shape, const ImVec2& origin, const ImVec2& size, float scale) {
	ImDrawList* drawList = ImGui::GetWindowDrawList();
	constexpr ImU32 color = IM_COL32(96, 230, 155, 255);
	const auto project = [&](const Vector2& point) {
		return ImVec2(origin.x + point.x * scale, origin.y + point.y * scale);
	};

	drawList->PushClipRect(origin, { origin.x + size.x, origin.y + size.y }, true);
	if (const auto* box = std::get_if<Collision::Box2D>(&shape)) {
		const auto rotation = Math::MakeRotateMatrix(box->rotation);
		const auto corner = [&](float x, float y) {
			return project(box->center + Math::Transform(Vector2{ x, y } * box->halfExtents, rotation));
		};
		const ImVec2 corners[]{ corner(-1.0f, -1.0f), corner(1.0f, -1.0f), corner(1.0f, 1.0f), corner(-1.0f, 1.0f) };
		drawList->AddPolyline(corners, 4, color, 1.0f, ImDrawFlags_Closed);
	} else if (const auto* circle = std::get_if<Collision::Circle2D>(&shape)) {
		drawList->AddCircle(project(circle->center), circle->radius * scale, color);
	}
	drawList->PopClipRect();
}
