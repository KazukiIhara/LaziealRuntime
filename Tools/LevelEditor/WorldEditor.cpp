#include "WorldEditor.h"

#include <DirectXMath.h>

#include <LGF/Graphics/Graphics2D.h>
#include <LGF/Graphics/Rect2D.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include <imgui.h>
#include <ImGuizmo.h>

#include "EditorWidgets.h"
#include "PreviewRender.h"

using namespace LGF;
using namespace LevelEditorWidgets;

namespace {

	constexpr Vector2 kRenderSize{ 640.0f, 360.0f };
	constexpr std::size_t kHistoryLimit = 32u;

	template <class T>
	auto FindComponent(auto& object) {
		const auto component = std::ranges::find_if(object.components, [](const auto& value) {
			return std::holds_alternative<T>(value);
		});
		return component == object.components.end() ? nullptr : std::get_if<T>(&*component);
	}

	void ForEachCollider(auto& object, const auto& edit) {
		if (auto* collider = FindComponent<Collider3D>(object)) {
			edit(*collider);
		}
		if (auto* collider = FindComponent<Collider2D>(object)) {
			edit(*collider);
		}
	}

	void EnsureTransform3D(GameObjectDesc& object) {
		if (!FindComponent<Transform3D>(object)) {
			object.components.emplace_back(Transform3D{});
		}
	}

	void EnsureTransform2D(GameObjectDesc& object) {
		if (!FindComponent<Transform2D>(object)) {
			object.components.emplace_back(Transform2D{});
		}
	}

	bool EditVector3(const char* label, Vector3& value, float speed) {
		float components[]{ value.x, value.y, value.z };
		if (!ImGui::DragFloat3(label, components, speed)) {
			return false;
		}
		value = { components[0], components[1], components[2] };
		return true;
	}

	Vector3 GetRotationDegrees(const Quaternion& rotation) {
		// MakeQuaternionの回転順に合わせて、行列からX・Y・Zの角度を求める。
		const Matrix4x4 matrix = Math::MakeRotateMatrix(Math::Normalize(rotation));
		const float cosX = std::hypot(matrix.m[2][0], matrix.m[2][2]);
		const float x = std::atan2(-matrix.m[2][1], cosX);
		if (cosX <= Math::EPSILON) {
			// Xが±90度のときは、Zを0度として同じ姿勢をYで表す。
			return Vector3{ x, std::atan2(-matrix.m[0][2], matrix.m[0][0]), 0.0f } * Math::RAD_TO_DEG;
		}
		return Vector3{
			x,
			std::atan2(matrix.m[2][0], matrix.m[2][2]),
			std::atan2(matrix.m[0][1], matrix.m[1][1]),
		} * Math::RAD_TO_DEG;
	}

	bool EditFloat(const char* label, float& value, float minimum, float speed = 0.05f) {
		float edited = value;
		if (!ImGui::DragFloat(label, &edited, speed) || !std::isfinite(edited)) {
			return false;
		}
		edited = std::max(edited, minimum);
		if (edited == value) {
			return false;
		}
		value = edited;
		return true;
	}

	bool EditColor(Vector4& value) {
		float color[]{ value.x, value.y, value.z, value.w };
		if (!ImGui::ColorEdit4("Color", color)) {
			return false;
		}
		value = { color[0], color[1], color[2], color[3] };
		return true;
	}

	bool EditPrimitiveRenderer3D(PrimitiveRenderer3D& renderer) {
		constexpr const char* shapes[]{ "Box", "Sphere", "Plane" };
		int shape = static_cast<int>(renderer.shape.index());
		bool changed = ImGui::Combo("Shape", &shape, shapes, static_cast<int>(std::size(shapes)));
		if (changed) {
			switch (shape) {
			case 0: renderer.shape.emplace<Box3D>(); break;
			case 1: renderer.shape.emplace<Sphere3D>(); break;
			case 2: renderer.shape.emplace<Plane3D>(); break;
			}
		}
		constexpr float minimumSize = 0.001f;
		if (auto* box = std::get_if<Box3D>(&renderer.shape)) {
			changed |= EditFloat("Width", box->width, minimumSize);
			changed |= EditFloat("Height", box->height, minimumSize);
			changed |= EditFloat("Depth", box->depth, minimumSize);
		} else if (auto* sphere = std::get_if<Sphere3D>(&renderer.shape)) {
			changed |= EditFloat("Radius", sphere->radius, minimumSize);
		} else if (auto* plane = std::get_if<Plane3D>(&renderer.shape)) {
			changed |= EditFloat("Width", plane->width, minimumSize);
			changed |= EditFloat("Height", plane->height, minimumSize);
		}
		changed |= EditColor(renderer.color);
		return changed;
	}

	bool EditPrimitiveRenderer2D(PrimitiveRenderer2D& renderer) {
		constexpr const char* shapes[]{ "Rectangle", "Circle" };
		int shape = static_cast<int>(renderer.shape.index());
		bool changed = ImGui::Combo("Shape", &shape, shapes, static_cast<int>(std::size(shapes)));
		if (changed) {
			if (shape == 0) {
				renderer.shape = PrimitiveRenderer2D::Rectangle{};
			} else {
				renderer.shape = PrimitiveRenderer2D::Circle{};
			}
		}
		constexpr float minimumSize = 0.001f;
		if (auto* rectangle = std::get_if<PrimitiveRenderer2D::Rectangle>(&renderer.shape)) {
			changed |= EditFloat("Width", rectangle->size.x, minimumSize, 1.0f);
			changed |= EditFloat("Height", rectangle->size.y, minimumSize, 1.0f);
		} else if (auto* circle = std::get_if<PrimitiveRenderer2D::Circle>(&renderer.shape)) {
			changed |= EditFloat("Radius", circle->radius, minimumSize, 1.0f);
		}
		changed |= EditColor(renderer.color);
		return changed;
	}

	bool EditColliderWorld(auto& collider, const WorldLayout& layout) {
		bool changed = false;
		if (ImGui::BeginCombo("World", collider.worldId.c_str())) {
			for (const auto& object : layout.objects) {
				const auto* world = FindComponent<ColliderWorldDesc>(object);
				if (!world) {
					continue;
				}
				const bool selected = object.id == collider.worldId;
				if (ImGui::Selectable(object.id.c_str(), selected) && !selected) {
					collider.worldId = object.id;
					if (!world->HasTag(collider.tag)) {
						collider.tag = "Default";
					}
					std::erase_if(collider.targetTags, [&](const auto& tag) { return !world->HasTag(tag); });
					changed = true;
				}
			}
			ImGui::EndCombo();
		}

		return changed;
	}

	bool EditColliderTags(auto& collider, const WorldLayout& layout) {
		bool changed = false;
		const auto owner = std::ranges::find(layout.objects, collider.worldId, &GameObjectDesc::id);
		const auto* world = owner != layout.objects.end() ? FindComponent<ColliderWorldDesc>(*owner) : nullptr;
		if (!world) {
			return changed;
		}
		Collision::CollisionTagList tags{ "Default" };
		tags.insert(tags.end(), world->tags.begin(), world->tags.end());
		if (ImGui::BeginCombo("Tag", collider.tag.c_str())) {
			for (const auto& tag : tags) {
				const bool selected = tag == collider.tag;
				if (ImGui::Selectable(tag.c_str(), selected) && !selected) {
					collider.tag = tag;
					changed = true;
				}
			}
			ImGui::EndCombo();
		}
		const std::string targets = collider.targetTags.empty() ? "(none)" :
			(collider.targetTags.size() == 1u ? collider.targetTags.front() : std::to_string(collider.targetTags.size()) + " selected");
		if (ImGui::BeginCombo("Target Tags", targets.c_str())) {
			for (const auto& target : tags) {
				const bool selected = std::ranges::find(collider.targetTags, target) != collider.targetTags.end();
				if (ImGui::Selectable(target.c_str(), selected, ImGuiSelectableFlags_NoAutoClosePopups)) {
					if (selected) {
						std::erase(collider.targetTags, target);
					} else {
						collider.targetTags.push_back(target);
					}
					changed = true;
				}
			}
			ImGui::EndCombo();
		}
		return changed;
	}

	bool EditCollider3D(Collider3D& collider, const WorldLayout& layout) {
		bool changed = EditColliderWorld(collider, layout);
		constexpr const char* shapes[]{ "Box", "Sphere" };
		int shape = static_cast<int>(collider.shape);
		if (ImGui::Combo("Shape", &shape, shapes, static_cast<int>(std::size(shapes)))) {
			collider.shape = static_cast<Collider3D::Shape>(shape);
			changed = true;
		}
		changed |= EditVector3("Center Offset", collider.centerOffset, 0.02f);
		constexpr float minimumSize = 0.001f;
		if (collider.shape == Collider3D::Shape::Box) {
			changed |= EditFloat("Width", collider.size.x, minimumSize);
			changed |= EditFloat("Height", collider.size.y, minimumSize);
			changed |= EditFloat("Depth", collider.size.z, minimumSize);
		} else {
			changed |= EditFloat("Radius", collider.radius, minimumSize);
		}
		changed |= EditColliderTags(collider, layout);
		return changed;
	}

	bool EditCollider2D(Collider2D& collider, const WorldLayout& layout) {
		bool changed = EditColliderWorld(collider, layout);
		constexpr const char* shapes[]{ "Box", "Circle" };
		int shape = static_cast<int>(collider.shape);
		if (ImGui::Combo("Shape", &shape, shapes, static_cast<int>(std::size(shapes)))) {
			collider.shape = static_cast<Collider2D::Shape>(shape);
			changed = true;
		}
		changed |= EditVector2("Center Offset", collider.centerOffset);
		constexpr float minimumSize = 0.001f;
		if (collider.shape == Collider2D::Shape::Box) {
			changed |= EditFloat("Width", collider.size.x, minimumSize);
			changed |= EditFloat("Height", collider.size.y, minimumSize);
		} else {
			changed |= EditFloat("Radius", collider.radius, minimumSize);
		}
		changed |= EditColliderTags(collider, layout);
		return changed;
	}

	float GetScale(float original, const Matrix4x4& matrix, std::size_t axis) {
		const auto& row = matrix.m[axis];
		return std::copysign(std::hypot(row[0], row[1], row[2]), original);
	}

}

void WorldEditor::Open(WorldLayout layout) {
	layout_ = std::move(layout);
	// 一覧を持たない既存のWorldでも、割り当て済みのIDを再利用できるようにする。
	for (const auto& object : layout_.objects) {
		if (const auto* script = FindComponent<NativeScriptDesc>(object);
			script && std::ranges::find(layout_.scriptIds, script->scriptId) == layout_.scriptIds.end()) {
			layout_.scriptIds.push_back(script->scriptId);
		}
	}
	selected_.reset();
	rotationDegrees_.reset();
	isEditingUI_ = false;
	const bool has3D = layout_.objects.empty() || std::ranges::any_of(layout_.objects, [](const auto& object) {
		return FindComponent<Transform3D>(object) != nullptr;
	});
	previewMode_ = has3D ? PreviewMode::ThreeD : PreviewMode::TwoD;
	operation_ = Operation::Move;
	cameraTarget_ = {};
	cameraDistance_ = 8.5f;
	camera_.yaw = 0.0f;
	camera_.pitch = 18.0f * Math::DEG_TO_RAD;
	camera_.param.useWindowAspectRatio = false;
	camera_.param.aspectRatio = kRenderSize.x / kRenderSize.y;
	rebuildPreview_ = true;
	ResetHistory();
}

const WorldLayout& WorldEditor::GetLayout() const {
	return layout_;
}

void WorldEditor::SetSavedLayout(WorldLayout layout, bool directoryChanged) {
	CommitHistory();
	layout_ = std::move(layout);
	if (directoryChanged) {
		// 相対アセットパスの基準が変わったため、旧ディレクトリを基準にした履歴を破棄する。
		ResetHistory();
	} else {
		currentHistory_.layout = layout_;
		savedRevision_ = currentHistory_.revision;
	}
	if (isEditingUI_) {
		const auto& object = layout_.objects[*selected_];
		uiEditor_.SetSavedLayout(*FindComponent<UILayout2D>(object));
	}
}

void WorldEditor::ResetHistory() {
	currentHistory_ = { layout_, selected_, 0u };
	undoHistory_.clear();
	redoHistory_.clear();
	nextRevision_ = 1u;
	savedRevision_ = 0u;
	hasPendingEdit_ = false;
}

void WorldEditor::CommitHistory() {
	if (!hasPendingEdit_) {
		return;
	}
	HistoryState next{ layout_, selected_, nextRevision_ };
	undoHistory_.push_back(std::move(currentHistory_));
	if (undoHistory_.size() > kHistoryLimit) {
		undoHistory_.pop_front();
	}
	currentHistory_ = std::move(next);
	redoHistory_.clear();
	++nextRevision_;
	hasPendingEdit_ = false;
}

bool WorldEditor::IsDirty() const {
	return hasPendingEdit_ || currentHistory_.revision != savedRevision_;
}

bool WorldEditor::CanUndo() const {
	return hasPendingEdit_ || !undoHistory_.empty();
}

bool WorldEditor::CanRedo() const {
	return !hasPendingEdit_ && !redoHistory_.empty();
}

void WorldEditor::Undo() {
	CommitHistory();
	RestoreHistory(undoHistory_, redoHistory_);
}

void WorldEditor::Redo() {
	if (CanRedo()) {
		RestoreHistory(redoHistory_, undoHistory_);
	}
}

void WorldEditor::RestoreHistory(std::deque<HistoryState>& source, std::deque<HistoryState>& destination) {
	if (source.empty()) {
		return;
	}
	WorldLayout layout = source.back().layout;
	currentHistory_.selection = selected_;
	destination.push_back(std::move(currentHistory_));
	currentHistory_ = std::move(source.back());
	source.pop_back();
	layout_ = std::move(layout);
	selected_ = currentHistory_.selection;
	rotationDegrees_.reset();
	rebuildPreview_ = true;
	if (isEditingUI_) {
		const auto* ui = selected_ ? FindComponent<UILayout2D>(layout_.objects[*selected_]) : nullptr;
		if (ui) {
			uiEditor_.Open(*ui);
		} else {
			isEditingUI_ = false;
		}
	}
}

void WorldEditor::Draw(const Font2D& font, const std::filesystem::path& directory, const AssetPicker& pickAsset, const std::function<void()>& drawPreviewToolbar) {
	if (!hasPendingEdit_) {
		currentHistory_.selection = selected_;
	}

	bool changed = false;
	if (isEditingUI_) {
		changed = DrawUILayout(font, directory, pickAsset, drawPreviewToolbar);
	} else if (ImGui::BeginTable("World layout", 3, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
		ImGui::TableSetupColumn("Objects", ImGuiTableColumnFlags_WidthFixed, 220.0f);
		ImGui::TableSetupColumn("Preview", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableSetupColumn("Inspector", ImGuiTableColumnFlags_WidthFixed, 290.0f);
		ImGui::TableNextColumn();
		if (ImGui::BeginChild("World objects")) {
			changed = DrawScriptIds();
			changed |= DrawObjectList();
		}
		ImGui::EndChild();
		ImGui::TableNextColumn();
		constexpr ImGuiWindowFlags previewFlags = ImGuiWindowFlags_NoBackground |
			ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
		if (ImGui::BeginChild("World preview", {}, ImGuiChildFlags_None, previewFlags)) {
			drawPreviewToolbar();
			changed |= DrawPreview(font, directory);
		}
		ImGui::EndChild();
		ImGui::TableNextColumn();
		if (ImGui::BeginChild("World inspector")) {
			changed |= DrawInspector(pickAsset);
		}
		ImGui::EndChild();
		ImGui::EndTable();
	}
	hasPendingEdit_ |= changed;
	if (!ImGui::IsAnyItemActive() && !ImGuizmo::IsUsingAny()) {
		CommitHistory();
	}
}

bool WorldEditor::DrawUILayout(const Font2D& font, const std::filesystem::path& directory, const AssetPicker& pickAsset, const std::function<void()>& drawPreviewToolbar) {
	if (ImGui::Button("Back to World")) {
		isEditingUI_ = false;
		return false;
	}
	auto& object = layout_.objects[*selected_];
	ImGui::SameLine();
	ImGui::Text("UI Layout / %s", object.id.c_str());
	const bool changed = uiEditor_.Draw(
		font,
		directory,
		[&pickAsset] { return pickAsset(false); },
		drawPreviewToolbar);
	if (changed) {
		*FindComponent<UILayout2D>(object) = uiEditor_.GetLayout();
		rebuildPreview_ = true;
	}
	return changed;
}

void WorldEditor::AddGameObject(ObjectPreset preset) {
	const std::string prefix = "GameObject";
	GameObjectDesc object{ .id = prefix };
	for (std::size_t number = 2u; std::ranges::find(layout_.objects, object.id, &GameObjectDesc::id) != layout_.objects.end(); ++number) {
		object.id = prefix + std::to_string(number);
	}
	object.name = object.id;
	if (preset == ObjectPreset::ThreeD) {
		object.components.emplace_back(Transform3D{});
		ShowObjectDimension(PreviewMode::ThreeD);
	} else if (preset == ObjectPreset::TwoD) {
		object.components.emplace_back(Transform2D{});
		ShowObjectDimension(PreviewMode::TwoD);
	}
	layout_.objects.push_back(std::move(object));
	selected_ = layout_.objects.size() - 1u;
	rotationDegrees_.reset();
	rebuildPreview_ = true;
}

void WorldEditor::ShowObjectDimension(PreviewMode mode) {
	if (previewMode_ != PreviewMode::Both) {
		previewMode_ = mode;
	}
}

bool WorldEditor::DrawObjectList() {
	ImGui::SeparatorText("Objects");
	if (ImGui::Button("Add GameObject")) {
		ImGui::OpenPopup("Add GameObject");
	}
	std::optional<ObjectPreset> preset;
	if (ImGui::BeginPopup("Add GameObject")) {
		if (ImGui::MenuItem("3D")) {
			preset = ObjectPreset::ThreeD;
		}
		if (ImGui::MenuItem("2D")) {
			preset = ObjectPreset::TwoD;
		}
		if (ImGui::MenuItem("Empty")) {
			preset = ObjectPreset::Empty;
		}
		ImGui::EndPopup();
	}
	if (preset) {
		AddGameObject(*preset);
	}
	for (std::size_t index = 0u; index < layout_.objects.size(); ++index) {
		const auto& object = layout_.objects[index];
		ImGui::PushID(static_cast<int>(index));
		const std::string label = object.name.empty() || object.name == object.id ? object.id : object.name + " (" + object.id + ")";
		if (ImGui::Selectable(label.c_str(), selected_ == index)) {
			if (selected_ != index) {
				rotationDegrees_.reset();
			}
			selected_ = index;
			if (FindComponent<Transform3D>(object)) {
				ShowObjectDimension(PreviewMode::ThreeD);
			} else if (FindComponent<Transform2D>(object)) {
				ShowObjectDimension(PreviewMode::TwoD);
			}
		}
		ImGui::PopID();
	}
	return preset.has_value();
}

bool WorldEditor::DrawScriptIds() {
	if (!ImGui::CollapsingHeader("Script IDs", ImGuiTreeNodeFlags_DefaultOpen)) {
		return false;
	}

	bool changed = false;
	const ImGuiStyle& style = ImGui::GetStyle();
	const float removeWidth = ImGui::CalcTextSize("Remove").x + style.FramePadding.x * 2.0f + style.ItemSpacing.x;
	for (std::size_t index = 0u; index < layout_.scriptIds.size(); ++index) {
		ImGui::PushID(static_cast<int>(index));
		auto& id = layout_.scriptIds[index];
		std::string edited = id;
		ImGui::SetNextItemWidth(std::max(1.0f, ImGui::GetContentRegionAvail().x - removeWidth));
		if (EditText("##ScriptId", edited) && !edited.empty() &&
			std::ranges::find(layout_.scriptIds, edited) == layout_.scriptIds.end()) {
			for (auto& object : layout_.objects) {
				if (auto* script = FindComponent<NativeScriptDesc>(object); script && script->scriptId == id) {
					script->scriptId = edited;
				}
			}
			id = std::move(edited);
			changed = true;
		}
		const bool isUsed = std::ranges::any_of(layout_.objects, [&](const auto& object) {
			const auto* script = FindComponent<NativeScriptDesc>(object);
			return script && script->scriptId == id;
		});
		ImGui::SameLine();
		ImGui::BeginDisabled(isUsed);
		const bool remove = ImGui::SmallButton("Remove");
		ImGui::EndDisabled();
		if (isUsed && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
			ImGui::SetTooltip("This Script ID is assigned to a GameObject.");
		}
		ImGui::PopID();
		if (remove) {
			layout_.scriptIds.erase(layout_.scriptIds.begin() + static_cast<std::ptrdiff_t>(index));
			changed = true;
			break;
		}
	}
	if (ImGui::Button("Add Script ID")) {
		const std::string prefix = "NewScript";
		std::string id = prefix;
		for (std::size_t suffix = 2u; std::ranges::find(layout_.scriptIds, id) != layout_.scriptIds.end(); ++suffix) {
			id = prefix + std::to_string(suffix);
		}
		layout_.scriptIds.push_back(std::move(id));
		changed = true;
	}
	return changed;
}

bool WorldEditor::IsColliderWorldUsed(std::string_view id, const GameObjectDesc* ignored) const {
	return std::ranges::any_of(layout_.objects, [&](const auto& object) {
		if (&object == ignored) {
			return false;
		}
		bool isUsed = false;
		ForEachCollider(object, [&](const auto& collider) { isUsed |= collider.worldId == id; });
		return isUsed;
	});
}

bool WorldEditor::DrawColliderWorldSettings(const GameObjectDesc& owner, ColliderWorldDesc& world) {
	constexpr ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth;
	if (!ImGui::TreeNodeEx("Tags", flags)) {
		return false;
	}

	bool changed = false;
	ImGui::TextDisabled("Default");
	const ImGuiStyle& style = ImGui::GetStyle();
	const float removeWidth = ImGui::CalcTextSize("Remove").x + style.FramePadding.x * 2.0f + style.ItemSpacing.x;
	for (std::size_t index = 0u; index < world.tags.size(); ++index) {
		ImGui::PushID(static_cast<int>(index));
		std::string& tag = world.tags[index];
		std::string edited = tag;
		ImGui::SetNextItemWidth(std::max(1.0f, ImGui::GetContentRegionAvail().x - removeWidth));
		if (EditText("##Tag", edited) && !edited.empty() && !world.HasTag(edited)) {
			for (auto& object : layout_.objects) {
				ForEachCollider(object, [&](auto& collider) {
					if (collider.worldId == owner.id) {
						if (collider.tag == tag) {
							collider.tag = edited;
						}
						std::ranges::replace(collider.targetTags, tag, edited);
					}
				});
			}
			tag = std::move(edited);
			changed = true;
		}
		const bool isUsed = std::ranges::any_of(layout_.objects, [&](const auto& object) {
			bool usesTag = false;
			ForEachCollider(object, [&](const auto& collider) {
				usesTag |= collider.worldId == owner.id && (collider.tag == tag ||
					std::ranges::find(collider.targetTags, tag) != collider.targetTags.end());
			});
			return usesTag;
		});
		ImGui::SameLine();
		ImGui::BeginDisabled(isUsed);
		const bool remove = ImGui::SmallButton("Remove");
		ImGui::EndDisabled();
		ImGui::PopID();
		if (remove) {
			world.tags.erase(world.tags.begin() + static_cast<std::ptrdiff_t>(index));
			changed = true;
			break;
		}
	}
	if (ImGui::Button("Add Tag")) {
		const std::string prefix = "Tag";
		std::string tag = prefix;
		for (std::size_t suffix = 2u; world.HasTag(tag); ++suffix) {
			tag = prefix + std::to_string(suffix);
		}
		world.tags.push_back(std::move(tag));
		changed = true;
	}
	ImGui::TreePop();
	return changed;
}

bool WorldEditor::DrawInspector(const AssetPicker& pickAsset) {
	ImGui::SeparatorText("Inspector");
	if (!selected_) {
		return false;
	}

	bool changed = false;
	ImGui::PushID(static_cast<int>(*selected_));
	ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.55f);
	GameObjectDesc& object = layout_.objects[*selected_];
	std::string id = object.id;
	if (EditText("Id", id) && !id.empty() && std::ranges::find(layout_.objects, id, &GameObjectDesc::id) == layout_.objects.end()) {
		if (FindComponent<ColliderWorldDesc>(object)) {
			for (auto& entry : layout_.objects) {
				ForEachCollider(entry, [&](auto& collider) {
					if (collider.worldId == object.id) {
						collider.worldId = id;
					}
				});
			}
		}
		object.id = std::move(id);
		rebuildPreview_ = true;
		changed = true;
	}
	changed |= EditText("Name", object.name);
	changed |= ImGui::Checkbox("Enabled", &object.isEnabled);
	ImGui::Spacing();
	constexpr ImGuiTreeNodeFlags componentFlags = ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_DefaultOpen;
	if (auto* transform = FindComponent<Transform3D>(object); transform && ImGui::TreeNodeEx("Transform3D", componentFlags)) {
		changed |= EditVector3("Position", transform->translation, 0.02f);
		if (!rotationDegrees_) {
			rotationDegrees_ = GetRotationDegrees(transform->rotation);
		}
		Vector3 rotation = *rotationDegrees_;
		if (EditVector3("Rotation (deg)", rotation, 0.5f) &&
			std::isfinite(rotation.x) && std::isfinite(rotation.y) && std::isfinite(rotation.z)) {
			// 入力した角度を保持し、同じ姿勢を表す別の角度に編集中の値が切り替わるのを避ける。
			rotationDegrees_ = rotation;
			transform->rotation = Math::MakeQuaternion(rotation * Math::DEG_TO_RAD);
			changed = true;
		}
		changed |= EditVector3("Scale", transform->scale, 0.01f);
		ImGui::TreePop();
	}
	if (auto* model = FindComponent<ModelRendererDesc>(object); model && ImGui::TreeNodeEx("ModelRenderer", componentFlags)) {
		ImGui::TextWrapped("%s", GetPathText(model->modelPath).c_str());
		if (ImGui::Button("Choose model...")) {
			if (const auto path = pickAsset(true)) {
				model->modelPath = *path;
				rebuildPreview_ = true;
				changed = true;
			}
		}
		ImGui::TreePop();
	}
	if (auto* primitive = FindComponent<PrimitiveRenderer3D>(object); primitive && ImGui::TreeNodeEx("PrimitiveRenderer3D", componentFlags)) {
		changed |= EditPrimitiveRenderer3D(*primitive);
		ImGui::TreePop();
	}
	if (auto* light = FindComponent<PointLightComponent>(object); light && ImGui::TreeNodeEx("PointLight", componentFlags)) {
		float color[]{ light->color.x, light->color.y, light->color.z };
		if (ImGui::ColorEdit3("Color", color)) {
			light->color = { color[0], color[1], color[2] };
			changed = true;
		}
		changed |= EditFloat("Intensity", light->intensity, 0.0f);
		changed |= EditFloat("Range", light->range, 0.001f);
		ImGui::TreePop();
	}
	if (auto* world = FindComponent<ColliderWorldDesc>(object); world && ImGui::TreeNodeEx("ColliderWorld", componentFlags)) {
		const bool settingsChanged = DrawColliderWorldSettings(object, *world);
		ImGui::BeginDisabled(IsColliderWorldUsed(object.id));
		const bool remove = ImGui::Button("Remove ColliderWorld");
		ImGui::EndDisabled();
		if (remove) {
			std::erase_if(object.components, [](const auto& component) { return std::holds_alternative<ColliderWorldDesc>(component); });
		}
		if (settingsChanged || remove) {
			rebuildPreview_ = true;
			changed = true;
		}
		ImGui::TreePop();
	}
	if (auto* collider = FindComponent<Collider3D>(object); collider && ImGui::TreeNodeEx("Collider3D", componentFlags)) {
		changed |= EditCollider3D(*collider, layout_);
		if (ImGui::Button("Remove Collider")) {
			std::erase_if(object.components, [](const auto& component) { return std::holds_alternative<Collider3D>(component); });
			rebuildPreview_ = true;
			changed = true;
		}
		ImGui::TreePop();
	}
	if (auto* transform = FindComponent<Transform2D>(object); transform && ImGui::TreeNodeEx("Transform2D", componentFlags)) {
		changed |= EditVector2("Position", transform->translation);
		changed |= ImGui::DragFloat("Rotation (rad)", &transform->rotation, 0.01f);
		changed |= EditVector2("Scale", transform->scale, 0.01f);
		ImGui::TreePop();
	}
	if (auto* primitive = FindComponent<PrimitiveRenderer2D>(object); primitive && ImGui::TreeNodeEx("PrimitiveRenderer2D", componentFlags)) {
		changed |= EditPrimitiveRenderer2D(*primitive);
		ImGui::TreePop();
	}
	if (auto* collider = FindComponent<Collider2D>(object); collider && ImGui::TreeNodeEx("Collider2D", componentFlags)) {
		changed |= EditCollider2D(*collider, layout_);
		if (ImGui::Button("Remove Collider")) {
			std::erase_if(object.components, [](const auto& component) { return std::holds_alternative<Collider2D>(component); });
			rebuildPreview_ = true;
			changed = true;
		}
		ImGui::TreePop();
	}
	if (auto* sprite = FindComponent<SpriteRendererDesc>(object); sprite && ImGui::TreeNodeEx("SpriteRenderer", componentFlags)) {
		changed |= EditVector2("Pivot", sprite->pivot, 0.01f, 0.0f, 1.0f);
		ImGui::TextWrapped("%s", GetPathText(sprite->texturePath).c_str());
		if (ImGui::Button("Choose texture...")) {
			if (const auto path = pickAsset(false)) {
				sprite->texturePath = *path;
				rebuildPreview_ = true;
				changed = true;
			}
		}
		ImGui::TreePop();
	}
	if (const auto* ui = FindComponent<UILayout2D>(object); ui && ImGui::TreeNodeEx("UI Layout", componentFlags)) {
		if (ImGui::Button("Edit UI")) {
			uiEditor_.Open(*ui);
			isEditingUI_ = true;
		}
		ImGui::SameLine();
		if (ImGui::Button("Remove UI Layout")) {
			std::erase_if(object.components, [](const auto& component) { return std::holds_alternative<UILayout2D>(component); });
			rebuildPreview_ = true;
			changed = true;
		}
		ImGui::TreePop();
	}
	if (auto* script = FindComponent<NativeScriptDesc>(object); script && ImGui::TreeNodeEx("NativeScript", componentFlags)) {
		if (ImGui::BeginCombo("Script ID", script->scriptId.c_str())) {
			for (const auto& candidate : layout_.scriptIds) {
				const bool selected = candidate == script->scriptId;
				if (ImGui::Selectable(candidate.c_str(), selected) && !selected) {
					script->scriptId = candidate;
					changed = true;
				}
			}
			ImGui::EndCombo();
		}
		if (ImGui::Button("Remove NativeScript")) {
			std::erase_if(object.components, [](const auto& component) { return std::holds_alternative<NativeScriptDesc>(component); });
			changed = true;
		}
		ImGui::TreePop();
	}
	ImGui::PopItemWidth();
	ImGui::Spacing();
	if (DrawAddComponent(object, pickAsset)) {
		rebuildPreview_ = true;
		changed = true;
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(FindComponent<ColliderWorldDesc>(object) && IsColliderWorldUsed(object.id, &object));
	const bool removeObject = ImGui::Button("Remove object");
	ImGui::EndDisabled();
	if (removeObject) {
		layout_.objects.erase(layout_.objects.begin() + static_cast<std::ptrdiff_t>(*selected_));
		selected_.reset();
		rotationDegrees_.reset();
		rebuildPreview_ = true;
		changed = true;
	} else if (changed && !rebuildPreview_) {
		SyncObject(object);
	}
	ImGui::PopID();
	return changed;
}

bool WorldEditor::DrawAddComponent(GameObjectDesc& object, const AssetPicker& pickAsset) {
	if (ImGui::Button("Add Component")) {
		ImGui::OpenPopup("Add component");
	}
	if (!ImGui::BeginPopup("Add component")) {
		return false;
	}

	bool added = false;
	if (ImGui::MenuItem("Transform3D", nullptr, false, !FindComponent<Transform3D>(object))) {
		object.components.emplace_back(Transform3D{});
		ShowObjectDimension(PreviewMode::ThreeD);
		added = true;
	}
	if (ImGui::MenuItem("ModelRenderer...", nullptr, false, !FindComponent<ModelRendererDesc>(object))) {
		if (auto path = pickAsset(true)) {
			EnsureTransform3D(object);
			object.components.emplace_back(ModelRendererDesc{ .modelPath = std::move(*path) });
			ShowObjectDimension(PreviewMode::ThreeD);
			added = true;
		}
	}
	if (ImGui::MenuItem("PrimitiveRenderer3D", nullptr, false, !FindComponent<PrimitiveRenderer3D>(object))) {
		EnsureTransform3D(object);
		object.components.emplace_back(PrimitiveRenderer3D{});
		ShowObjectDimension(PreviewMode::ThreeD);
		added = true;
	}
	if (ImGui::MenuItem("PointLight", nullptr, false, !FindComponent<PointLightComponent>(object))) {
		EnsureTransform3D(object);
		object.components.emplace_back(PointLightComponent{});
		ShowObjectDimension(PreviewMode::ThreeD);
		added = true;
	}
	if (ImGui::MenuItem("ColliderWorld", nullptr, false, !FindComponent<ColliderWorldDesc>(object))) {
		object.components.emplace_back(ColliderWorldDesc{});
		added = true;
	}
	const auto owner = std::ranges::find_if(layout_.objects, [](const auto& entry) {
		return FindComponent<ColliderWorldDesc>(entry) != nullptr;
	});
	const bool hasColliderWorld = owner != layout_.objects.end();
	if (ImGui::MenuItem("Collider3D", nullptr, false, hasColliderWorld && !FindComponent<Collider3D>(object))) {
		EnsureTransform3D(object);
		object.components.emplace_back(Collider3D{ .worldId = owner->id });
		ShowObjectDimension(PreviewMode::ThreeD);
		added = true;
	}
	if (!hasColliderWorld && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
		ImGui::SetTooltip("Add ColliderWorld to a GameObject first.");
	}
	if (ImGui::MenuItem("Transform2D", nullptr, false, !FindComponent<Transform2D>(object))) {
		object.components.emplace_back(Transform2D{});
		ShowObjectDimension(PreviewMode::TwoD);
		added = true;
	}
	if (ImGui::MenuItem("Collider2D", nullptr, false, hasColliderWorld && !FindComponent<Collider2D>(object))) {
		EnsureTransform2D(object);
		object.components.emplace_back(Collider2D{ .worldId = owner->id });
		ShowObjectDimension(PreviewMode::TwoD);
		added = true;
	}
	if (!hasColliderWorld && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
		ImGui::SetTooltip("Add ColliderWorld to a GameObject first.");
	}
	if (ImGui::MenuItem("SpriteRenderer...", nullptr, false, !FindComponent<SpriteRendererDesc>(object))) {
		if (auto path = pickAsset(false)) {
			EnsureTransform2D(object);
			object.components.emplace_back(SpriteRendererDesc{ .texturePath = std::move(*path) });
			ShowObjectDimension(PreviewMode::TwoD);
			added = true;
		}
	}
	if (ImGui::MenuItem("PrimitiveRenderer2D", nullptr, false, !FindComponent<PrimitiveRenderer2D>(object))) {
		EnsureTransform2D(object);
		object.components.emplace_back(PrimitiveRenderer2D{});
		ShowObjectDimension(PreviewMode::TwoD);
		added = true;
	}
	if (ImGui::MenuItem("UI Layout", nullptr, false, !FindComponent<UILayout2D>(object))) {
		object.components.emplace_back(UILayoutEditor::CreateNewLayout());
		added = true;
	}
	if (ImGui::BeginMenu("NativeScript", !layout_.scriptIds.empty() && !FindComponent<NativeScriptDesc>(object))) {
		for (const auto& id : layout_.scriptIds) {
			if (ImGui::MenuItem(id.c_str())) {
				object.components.emplace_back(NativeScriptDesc{ .scriptId = id });
				added = true;
				break;
			}
		}
		ImGui::EndMenu();
	}
	if (layout_.scriptIds.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
		ImGui::SetTooltip("Add an ID in Script IDs first.");
	}
	ImGui::EndPopup();
	return added;
}

void WorldEditor::SyncObject(const GameObjectDesc& description) {
	GameObject* object = preview_.Find(description.id);
	if (!object) {
		return;
	}
	object->SetName(description.name);
	object->SetEnabled(description.isEnabled);
	if (const auto* transform = FindComponent<Transform3D>(description)) {
		object->SetComponent(*transform);
	}
	if (const auto* transform = FindComponent<Transform2D>(description)) {
		object->SetComponent(*transform);
	}
	if (auto* renderer = object->GetComponent<SpriteRenderer>()) {
		renderer->pivot = FindComponent<SpriteRendererDesc>(description)->pivot;
	}
	if (const auto* renderer = FindComponent<PrimitiveRenderer3D>(description)) {
		object->SetComponent(*renderer);
	}
	if (const auto* renderer = FindComponent<PrimitiveRenderer2D>(description)) {
		object->SetComponent(*renderer);
	}
	if (const auto* light = FindComponent<PointLightComponent>(description)) {
		object->SetComponent(*light);
	}
	if (const auto* collider = FindComponent<Collider3D>(description)) {
		object->SetComponent(*collider);
	}
	if (const auto* collider = FindComponent<Collider2D>(description)) {
		object->SetComponent(*collider);
	}
}

void WorldEditor::RebuildPreview(const Font2D& font, const std::filesystem::path& directory) {
	rebuildPreview_ = false;
	previewError_.clear();
	try {
		preview_ = CreateGameObjectWorld(layout_, directory, WorldLayoutMode::Preview, &font);
	} catch (const std::exception& error) {
		preview_ = {};
		previewError_ = error.what();
	}
}

bool WorldEditor::DrawPreview(const Font2D& font, const std::filesystem::path& directory) {
	if (rebuildPreview_) {
		RebuildPreview(font, directory);
	}

	if (ImGui::RadioButton("3D", previewMode_ == PreviewMode::ThreeD)) {
		previewMode_ = PreviewMode::ThreeD;
	}
	ImGui::SameLine();
	if (ImGui::RadioButton("2D", previewMode_ == PreviewMode::TwoD)) {
		previewMode_ = PreviewMode::TwoD;
	}
	ImGui::SameLine();
	if (ImGui::RadioButton("Both", previewMode_ == PreviewMode::Both)) {
		previewMode_ = PreviewMode::Both;
	}
	ImGui::SameLine(0.0f, ImGui::GetStyle().ItemSpacing.x * 3.0f);
	if (ImGui::RadioButton("Move", operation_ == Operation::Move)) {
		operation_ = Operation::Move;
	}
	ImGui::SameLine();
	if (ImGui::RadioButton("Rotate", operation_ == Operation::Rotate)) {
		operation_ = Operation::Rotate;
	}
	ImGui::SameLine();
	if (ImGui::RadioButton("Scale", operation_ == Operation::Scale)) {
		operation_ = Operation::Scale;
	}
	const bool draw3D = previewMode_ != PreviewMode::TwoD;
	const bool draw2D = previewMode_ != PreviewMode::ThreeD;
	if (draw3D) {
		if (selected_) {
			if (const auto* transform = FindComponent<Transform3D>(layout_.objects[*selected_])) {
				if (ImGui::Button("Focus selection")) {
					cameraTarget_ = transform->translation;
				}
			}
		}
		ImGui::TextUnformatted("Right drag: orbit   Wheel: zoom");
	}
	if (draw2D) {
		EditVector2("Canvas size", canvasSize_, 1.0f, 16.0f, 8192.0f);
	}
	if (!previewError_.empty()) {
		ImGui::TextWrapped("%s", previewError_.c_str());
		if (ImGui::Button("Retry preview")) {
			rebuildPreview_ = true;
		}
	}

	const Vector2 logicalSize = draw2D ? canvasSize_ : kRenderSize;
	if (!(logicalSize.x > 0.0f && logicalSize.y > 0.0f)) {
		return false;
	}
	const ImVec2 available = ImGui::GetContentRegionAvail();
	const float scale = std::min(available.x / logicalSize.x, available.y / logicalSize.y);
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	const ImVec2 size(logicalSize.x * scale, logicalSize.y * scale);
	if (scale <= 0.0f || !Graphics2D::SetDrawingViewport({ { origin.x, origin.y }, { size.x, size.y } }, logicalSize)) {
		return false;
	}
	ImGui::Dummy(size);
	const ImVec2 end(origin.x + size.x, origin.y + size.y);
	if (draw3D) {
		camera_.param.aspectRatio = logicalSize.x / logicalSize.y;
		LevelEditorPreview::UpdateOrbitCamera(
			camera_,
			cameraDistance_,
			cameraTarget_,
			ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(origin, end) && !ImGuizmo::IsUsing());
	}
	bool changed = false;
	if (selected_) {
		auto& object = layout_.objects[*selected_];
		changed = DrawGizmo(origin, size, logicalSize, object);
		if (changed) {
			SyncObject(object);
		}
		if (draw3D) {
			const auto* transform = FindComponent<Transform3D>(object);
			const auto* collider = FindComponent<Collider3D>(object);
			if (transform && collider) {
				LevelEditorPreview::DrawCollider3D(collider->GetWorldShape(*transform), camera_, origin, size);
			}
		}
		if (draw2D) {
			const auto* transform = FindComponent<Transform2D>(object);
			const auto* collider = FindComponent<Collider2D>(object);
			if (transform && collider) {
				LevelEditorPreview::DrawCollider2D(collider->GetWorldShape(*transform), origin, size, scale);
			}
		}
	}

	if (draw3D) {
		LevelEditorPreview::DrawWorld3D(preview_, target_, camera_, logicalSize);
	} else {
		Rect2D{ {}, logicalSize }.Draw(Vector4{ 0.035f, 0.045f, 0.065f, 1.0f });
	}
	if (draw2D) {
		preview_.Draw2D();
		preview_.UpdateUI({ .isCursorEnabled = false }, logicalSize);
		preview_.DrawUI();
	}
	ImGui::GetWindowDrawList()->AddRect(origin, end, IM_COL32(85, 100, 120, 255));
	return changed;
}

bool WorldEditor::DrawGizmo(const ImVec2& origin, const ImVec2& size, const Vector2& logicalSize, GameObjectDesc& object) {
	Transform3D* transform3D = previewMode_ != PreviewMode::TwoD ? FindComponent<Transform3D>(object) : nullptr;
	Transform2D* transform2D = !transform3D && previewMode_ != PreviewMode::ThreeD ? FindComponent<Transform2D>(object) : nullptr;
	if (!transform3D && !transform2D) {
		return false;
	}

	const Vector3 translation = transform3D ? transform3D->translation :
		Vector3{ transform2D->translation.x, -transform2D->translation.y, 0.0f };
	const Vector3 originalScale = transform3D ? transform3D->scale :
		Vector3{ transform2D->scale.x, transform2D->scale.y, 1.0f };
	const Quaternion rotation = transform3D ? transform3D->rotation :
		Math::MakeQuaternion(Vector3{ 0.0f, 0.0f, -transform2D->rotation });
	const Vector3 scale = operation_ == Operation::Scale
		? Vector3{ std::max(std::abs(originalScale.x), 0.001f),
			std::max(std::abs(originalScale.y), 0.001f), std::max(std::abs(originalScale.z), 0.001f) }
		: Vector3{ 1.0f, 1.0f, 1.0f };
	Matrix4x4 matrix = Math::MakeAffineMatrix(scale, rotation, translation);
	Matrix4x4 view;
	Matrix4x4 projection;
	if (transform3D) {
		view = LevelEditorPreview::GetViewMatrix(camera_);
		if (Math::Transform(translation, view).z <= camera_.param.nearClip && !ImGuizmo::IsUsingAny()) {
			return false;
		}
		projection = LevelEditorPreview::GetProjectionMatrix(camera_);
	} else {
		view = Math::MakeTranslateMatrix({ 0.0f, 0.0f, 1.0f });
		projection = { {
			{ 2.0f / logicalSize.x, 0.0f, 0.0f, 0.0f },
			{ 0.0f, 2.0f / logicalSize.y, 0.0f, 0.0f },
			{ 0.0f, 0.0f, 0.5f, 0.0f },
			{ -1.0f, 1.0f, 0.0f, 1.0f },
		} };
	}
	ImGuizmo::OPERATION action = ImGuizmo::TRANSLATE;
	if (operation_ == Operation::Rotate) {
		action = transform3D ? ImGuizmo::ROTATE : ImGuizmo::ROTATE_Z;
	} else if (operation_ == Operation::Scale) {
		action = transform3D ? ImGuizmo::SCALE : ImGuizmo::SCALE_X | ImGuizmo::SCALE_Y;
	}
	ImGuizmo::SetDrawlist(ImGui::GetWindowDrawList());
	ImGuizmo::SetRect(origin.x, origin.y, size.x, size.y);
	ImGuizmo::SetOrthographic(!transform3D);
	ImGuizmo::SetAxisMask(false, false, !transform3D && operation_ != Operation::Rotate);
	ImGuizmo::PushID(object.id.c_str());
	const bool moved = ImGuizmo::Manipulate(
		&view.m[0][0],
		&projection.m[0][0],
		action,
		operation_ == Operation::Move ? ImGuizmo::WORLD : ImGuizmo::LOCAL,
		&matrix.m[0][0]);
	ImGuizmo::PopID();
	if (!moved) {
		return false;
	}

	if (operation_ == Operation::Move) {
		const auto& row = matrix.m[3];
		if (transform3D) {
			transform3D->translation = { row[0], row[1], row[2] };
		} else {
			transform2D->translation = { row[0], -row[1] };
		}
	} else if (operation_ == Operation::Rotate) {
		if (transform3D) {
			DirectX::XMFLOAT4X4 matrixData;
			std::memcpy(&matrixData, &matrix, sizeof(matrixData));
			DirectX::XMFLOAT4 value;
			DirectX::XMStoreFloat4(&value, DirectX::XMQuaternionRotationMatrix(DirectX::XMLoadFloat4x4(&matrixData)));
			transform3D->rotation = Math::Normalize(Quaternion{ value.x, value.y, value.z, value.w });
			rotationDegrees_.reset();
		} else {
			transform2D->rotation = -std::atan2(matrix.m[0][1], matrix.m[0][0]);
		}
	} else if (transform3D) {
		transform3D->scale = { GetScale(originalScale.x, matrix, 0u), GetScale(originalScale.y, matrix, 1u), GetScale(originalScale.z, matrix, 2u) };
	} else {
		transform2D->scale = { GetScale(originalScale.x, matrix, 0u), GetScale(originalScale.y, matrix, 1u) };
	}
	return true;
}
