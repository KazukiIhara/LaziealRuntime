#include "LevelPreview.h"

#include "EditorWidgets.h"

#include <LGF/Graphics/Graphics2D.h>
#include <LGF/WorldLayout.h>

#include <algorithm>
#include <cmath>

#include <imgui.h>

using namespace LGF;
using namespace LevelEditorWidgets;

LevelPreview::LevelPreview() {
	camera_.pitch = 15.0f * Math::DEG_TO_RAD;
	camera_.param.useWindowAspectRatio = false;
}

void LevelPreview::Load(const LevelData& level, const Font2D& font) {
	world_ = {};
	worldContent_.clear();
	worldError_.clear();

	try {
		const WorldLayout layout = LoadWorldLayouts(level.worldLayoutPaths);
		auto content = GetWorldContent(layout);
		world_ = CreateGameObjectWorld(layout, {}, WorldLayoutMode::Preview, &font);
		worldContent_ = std::move(content);
	} catch (const std::exception& error) {
		worldError_ = error.what();
	}
}

void LevelPreview::ResetWorld(std::size_t index, const std::filesystem::path& path, const Font2D& font) {
	if (index >= worldContent_.size()) {
		return;
	}
	try {
		const auto layout = LoadWorldLayout(path);
		const auto content = GetWorldContent(layout).front();
		world_.ReplaceWorld(index, CreateGameObjectWorld(layout, path.parent_path(), WorldLayoutMode::Preview, &font));
		worldContent_[index] = content;
		worldError_.clear();
	} catch (const std::exception& error) {
		worldError_ = GetPathText(path) + ": " + error.what();
	}
}

GameObjectWorld& LevelPreview::GetWorld() {
	return world_;
}

std::vector<LevelPreview::WorldContent> LevelPreview::GetWorldContent(const WorldLayout& layout) {
	std::vector<WorldContent> content(layout.worldCount);
	for (const auto& object : layout.objects) {
		auto& world = content[object.worldIndex];
		for (const auto& component : object.components) {
			world.has3D |= std::holds_alternative<ModelRendererDesc>(component) ||
				std::holds_alternative<PrimitiveRenderer3D>(component);
			world.hasUI |= std::holds_alternative<UILayout2D>(component);
		}
	}
	return content;
}

void LevelPreview::Draw() {
	bool hasWorld3D = false;
	bool hasUI = false;
	for (std::size_t index = 0u; index < worldContent_.size(); ++index) {
		if (world_.IsWorldVisible(index)) {
			hasWorld3D |= worldContent_[index].has3D;
			hasUI |= worldContent_[index].hasUI;
		}
	}
	ImGui::SeparatorText("Level Preview");
	EditVector2("Game size", gameSize_, 1.0f, 64.0f, 8192.0f);
	if (hasUI) {
		ImGui::Checkbox("Test buttons", &testButtons_);
	}
	if (hasWorld3D) {
		ImGui::TextUnformatted("Right drag: orbit   Wheel: zoom");
	}
	if (!worldError_.empty()) {
		ImGui::TextWrapped("%s", worldError_.c_str());
	}
	const ImVec2 available = ImGui::GetContentRegionAvail();
	const float scale = std::min(available.x / gameSize_.x, available.y / gameSize_.y);
	if (!(gameSize_.x > 0.0f && gameSize_.y > 0.0f) || !std::isfinite(scale) || scale <= 0.0f) {
		return;
	}
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	const ImVec2 size(gameSize_.x * scale, gameSize_.y * scale);
	if (!Graphics2D::SetDrawingViewport({ { origin.x, origin.y }, { size.x, size.y } }, gameSize_)) {
		return;
	}
	ImGui::Dummy(size);
	const ImVec2 end(origin.x + size.x, origin.y + size.y);
	const bool hovered = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(origin, end);
	if (hasWorld3D) {
		camera_.param.aspectRatio = gameSize_.x / gameSize_.y;
		LevelEditorPreview::UpdateOrbitCamera(camera_, cameraDistance_, {}, hovered);
		LevelEditorPreview::DrawWorld3D(world_, target_, camera_, gameSize_);
	} else {
		Rect2D{ {}, gameSize_ }.Draw(Vector4{ 0.035f, 0.045f, 0.065f, 1.0f });
	}
	world_.Draw2D();
	const ImVec2 mouse = ImGui::GetMousePos();
	world_.UpdateUI(
		{
			.cursorPosition = { (mouse.x - origin.x) / scale, (mouse.y - origin.y) / scale },
			.isCursorPressed = testButtons_ && ImGui::IsMouseDown(ImGuiMouseButton_Left),
			.isCursorEnabled = testButtons_ && hovered,
		},
		gameSize_);
	world_.DrawUI();
	ImGui::GetWindowDrawList()->AddRect(origin, end, IM_COL32(85, 100, 120, 255));
}
