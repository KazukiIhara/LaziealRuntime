#pragma once

#include <LGF/Graphics/Camera3D.h>
#include <LGF/Graphics/RenderTargetTexture.h>
#include <LGF/GameObject.h>

struct ImVec2;

namespace LevelEditorPreview {

	LGF::Matrix4x4 GetViewMatrix(const LGF::Camera3D& camera);
	LGF::Matrix4x4 GetProjectionMatrix(const LGF::Camera3D& camera);
	void UpdateOrbitCamera(LGF::Camera3D& camera, float& distance, const LGF::Vector3& target, bool hovered);
	void DrawWorld3D(const LGF::GameObjectWorld& world, LGF::RenderTargetTexture& target, const LGF::Camera3D& camera, const LGF::Vector2& size);
	void DrawCollider3D(const LGF::Collision::ColliderShape& shape, const LGF::Camera3D& camera, const ImVec2& origin, const ImVec2& size);
	void DrawCollider2D(const LGF::Collision::ColliderShape2D& shape, const ImVec2& origin, const ImVec2& size, float scale);

}
