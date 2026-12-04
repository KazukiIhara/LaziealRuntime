#include "UILayoutEditor.h"

#include "EditorWidgets.h"

#include <LGF/Graphics/Graphics2D.h>
#include <LGF/Graphics/Texture.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <iterator>
#include <utility>
#include <vector>

#include <imgui.h>
#include <ImGuizmo.h>

using namespace LGF;
using namespace LevelEditorWidgets;

namespace {

	constexpr const char* kElementTypes[]{ "Canvas", "Panel", "Label", "Image", "Button" };

	bool CanHaveChildren(UIElementType type) {
		return type == UIElementType::Canvas || type == UIElementType::Panel;
	}

	Texture LoadImageTexture(const std::filesystem::path& directory, std::string_view reference) {
		const auto path = std::filesystem::absolute(directory / PathFromText(reference)).lexically_normal();
		return Texture(path, TextureLoadDesc::Color());
	}

}

UILayout2D UILayoutEditor::CreateNewLayout() {
	return { .elements = { { .id = "Canvas", .type = UIElementType::Canvas } } };
}

void UILayoutEditor::NewLayout() {
	Open(CreateNewLayout());
	selectedIndex_ = 0u;
}

void UILayoutEditor::Open(UILayout2D layout) {
	SetSavedLayout(std::move(layout));
	selectedIndex_.reset();
}

const UILayout2D& UILayoutEditor::GetLayout() const {
	return layout_;
}

void UILayoutEditor::SetSavedLayout(UILayout2D layout) {
	layout_ = std::move(layout);
	rebuildPreview_ = true;
}

bool UILayoutEditor::Draw(const Font2D& font, const std::filesystem::path& directory, const TexturePicker& pickTexture, const std::function<void()>& drawPreviewToolbar) {
	bool changed = false;
	if (ImGui::BeginTable("UI layout", 3, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
		ImGui::TableSetupColumn("Hierarchy", ImGuiTableColumnFlags_WidthFixed, 220.0f);
		ImGui::TableSetupColumn("Preview", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableSetupColumn("Inspector", ImGuiTableColumnFlags_WidthFixed, 290.0f);
		ImGui::TableNextColumn();
		if (ImGui::BeginChild("Hierarchy")) {
			changed = DrawElementList();
			rebuildPreview_ |= changed;
		}
		ImGui::EndChild();
		ImGui::TableNextColumn();
		constexpr ImGuiWindowFlags previewFlags = ImGuiWindowFlags_NoBackground |
			ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
		if (ImGui::BeginChild("Preview", {}, ImGuiChildFlags_None, previewFlags)) {
			drawPreviewToolbar();
			changed |= DrawPreview(font, directory);
		}
		ImGui::EndChild();
		ImGui::TableNextColumn();
		if (ImGui::BeginChild("UI inspector")) {
			const bool inspectorChanged = DrawInspector(directory, pickTexture);
			rebuildPreview_ |= inspectorChanged;
			changed |= inspectorChanged;
		}
		ImGui::EndChild();
		ImGui::EndTable();
	}
	return changed;
}

const UILayoutElement2D* UILayoutEditor::FindElement(std::string_view id) const {
	const auto iterator = std::ranges::find(layout_.elements, id, &UILayoutElement2D::id);
	return iterator == layout_.elements.end() ? nullptr : &*iterator;
}

bool UILayoutEditor::HasAncestor(const UILayoutElement2D& element, std::string_view id) const {
	for (auto* parent = FindElement(element.parentId); parent; parent = FindElement(parent->parentId)) {
		if (parent->id == id) {
			return true;
		}
	}
	return false;
}

void UILayoutEditor::AddElement(UIElementType type) {
	const std::string prefix = kElementTypes[static_cast<std::size_t>(type)];
	UILayoutElement2D element{ .id = prefix, .type = type };
	for (std::size_t suffix = 2u; FindElement(element.id); ++suffix) {
		element.id = prefix + std::to_string(suffix);
	}
	if (type != UIElementType::Canvas) {
		const auto firstCanvas = std::ranges::find(layout_.elements, UIElementType::Canvas, &UILayoutElement2D::type);
		if (firstCanvas == layout_.elements.end()) {
			AddElement(UIElementType::Canvas);
		}
		const auto& selected = layout_.elements[selectedIndex_.value_or(0u)];
		element.parentId = CanHaveChildren(selected.type) ? selected.id : selected.parentId;
		element.transform.position = { 16.0f, 16.0f };
		element.transform.size = { 144.0f, 52.0f };
		if (type == UIElementType::Panel) {
			element.transform.size = { 280.0f, 170.0f };
			element.color = UIPanelDesc{}.color;
		} else if (type == UIElementType::Button) {
			element.text = "Button";
			element.color = UIButtonStyle{}.normalColor;
		} else if (type == UIElementType::Label) {
			element.text = "Label";
		}
	}
	layout_.elements.push_back(std::move(element));
	selectedIndex_ = layout_.elements.size() - 1u;
}

void UILayoutEditor::DrawHierarchy(std::string_view parentId) {
	for (std::size_t index = 0u; index < layout_.elements.size(); ++index) {
		const auto& element = layout_.elements[index];
		if (element.parentId != parentId) {
			continue;
		}
		const bool hasChildren = std::ranges::find(layout_.elements, element.id, &UILayoutElement2D::parentId) != layout_.elements.end();
		ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen;
		flags |= hasChildren ? 0 : ImGuiTreeNodeFlags_Leaf;
		flags |= selectedIndex_ == index ? ImGuiTreeNodeFlags_Selected : 0;
		const bool open = ImGui::TreeNodeEx(&element, flags, "%s [%s]", element.id.c_str(), kElementTypes[static_cast<std::size_t>(element.type)]);
		if (ImGui::IsItemClicked()) {
			selectedIndex_ = index;
		}
		if (open) {
			if (hasChildren) {
				DrawHierarchy(element.id);
			}
			ImGui::TreePop();
		}
	}
}

bool UILayoutEditor::DrawElementList() {
	bool changed = false;
	ImGui::SeparatorText("Hierarchy");
	if (ImGui::Button("Add...")) {
		ImGui::OpenPopup("Add element");
	}
	if (ImGui::BeginPopup("Add element")) {
		for (std::size_t index = 0u; index < std::size(kElementTypes); ++index) {
			if (ImGui::MenuItem(kElementTypes[index])) {
				AddElement(static_cast<UIElementType>(index));
				changed = true;
			}
		}
		ImGui::EndPopup();
	}
	DrawHierarchy({});
	return changed;
}

bool UILayoutEditor::DrawInspector(const std::filesystem::path& directory, const TexturePicker& pickTexture) {
	ImGui::SeparatorText("Inspector");
	bool changed = EditVector2("Layout size", layout_.size, 1.0f, 1.0f, 8192.0f);
	if (!selectedIndex_) {
		return changed;
	}

	ImGui::SeparatorText("Properties");
	auto& element = layout_.elements[*selectedIndex_];
	std::string id = element.id;
	if (EditText("Id", id) && !id.empty() && !FindElement(id)) {
		for (auto& child : layout_.elements) {
			if (child.parentId == element.id) {
				child.parentId = id;
			}
		}
		element.id = std::move(id);
		changed = true;
	}
	if (element.type != UIElementType::Canvas && ImGui::BeginCombo("Parent", element.parentId.c_str())) {
		for (const auto& parent : layout_.elements) {
			if (&parent != &element && CanHaveChildren(parent.type) && !HasAncestor(parent, element.id) &&
				ImGui::Selectable(parent.id.c_str(), element.parentId == parent.id)) {
				element.parentId = parent.id;
				changed = true;
			}
		}
		ImGui::EndCombo();
	}

	changed |= ImGui::Checkbox("Visible", &element.isVisible);
	changed |= ImGui::Checkbox("Enabled", &element.isEnabled);
	const char* positionLabel = element.type == UIElementType::Canvas ? "Offset" : "Position";
	changed |= EditVector2(positionLabel, element.transform.position);
	if (element.type == UIElementType::Image) {
		changed |= DrawImageSettings(element, directory, pickTexture);
	} else {
		changed |= EditVector2("Size", element.transform.size, 1.0f, 0.0f, 8192.0f);
	}
	changed |= EditVector2("ParentAnchor", element.transform.parentAnchor, 0.01f, 0.0f, 1.0f);
	changed |= EditVector2("SelfAnchor", element.transform.selfAnchor, 0.01f, 0.0f, 1.0f);
	if (element.type == UIElementType::Label || element.type == UIElementType::Button) {
		changed |= EditText("Text", element.text);
	}
	if (element.type != UIElementType::Canvas) {
		float color[]{ element.color.x, element.color.y, element.color.z, element.color.w };
		if (ImGui::ColorEdit4("Color", color)) {
			element.color = { color[0], color[1], color[2], color[3] };
			changed = true;
		}
	}
	if (ImGui::Button("Remove subtree")) {
		const std::string removedId = element.id;
		std::vector<std::string> removedIds{ removedId };
		for (const auto& candidate : layout_.elements) {
			if (HasAncestor(candidate, removedId)) {
				removedIds.push_back(candidate.id);
			}
		}
		std::erase_if(layout_.elements, [&](const auto& candidate) {
			return std::ranges::find(removedIds, candidate.id) != removedIds.end();
		});
		selectedIndex_.reset();
		changed = true;
	}
	return changed;
}

bool UILayoutEditor::DrawImageSettings(UILayoutElement2D& element, const std::filesystem::path& directory, const TexturePicker& pickTexture) {
	bool changed = ImGui::Checkbox("Lock texture aspect ratio", &element.keepTextureAspectRatio);
	Vector2 size = element.transform.size;
	if (EditVector2("Size", size)) {
		if (element.keepTextureAspectRatio) {
			if (const auto textureSize = GetTextureSize(directory, element.texturePath)) {
				// 編集した軸を基準に、もう一方の長さを求める。
				if (size.x != element.transform.size.x) {
					size.y = size.x * (textureSize->y / textureSize->x);
				} else {
					size.x = size.y * (textureSize->x / textureSize->y);
				}
			}
		}
		if (std::isfinite(size.x) && std::isfinite(size.y)) {
			size = { std::max(0.0f, size.x), std::max(0.0f, size.y) };
			changed |= size != element.transform.size;
			element.transform.size = size;
		}
	}

	bool fitToTexture = EditText("Texture", element.texturePath);
	changed |= fitToTexture;
	if (ImGui::Button("Browse texture...")) {
		if (const auto path = pickTexture()) {
			const auto texturePath = GetPathText(*path);
			changed |= texturePath != element.texturePath;
			element.texturePath = texturePath;
			fitToTexture = true;
		}
	}
	ImGui::BeginDisabled(element.texturePath.empty());
	fitToTexture |= ImGui::Button("Fit to texture size");
	ImGui::EndDisabled();
	if (fitToTexture) {
		if (const auto textureSize = GetTextureSize(directory, element.texturePath)) {
			changed |= *textureSize != element.transform.size;
			element.transform.size = *textureSize;
		}
	}
	return changed;
}

std::optional<Vector2> UILayoutEditor::GetTextureSize(const std::filesystem::path& directory, std::string_view reference) {
	if (reference.empty()) {
		return std::nullopt;
	}
	try {
		const Texture texture = LoadImageTexture(directory, reference);
		const auto width = texture.GetWidth();
		const auto height = texture.GetHeight();
		if (width > 0u && height > 0u) {
			return Vector2{ static_cast<float>(width), static_cast<float>(height) };
		}
	} catch (const std::exception& error) {
		previewError_ = std::string(reference) + ": " + error.what();
	}
	return std::nullopt;
}

void UILayoutEditor::RebuildPreview(const Font2D& font, const std::filesystem::path& directory) {
	rebuildPreview_ = false;
	previewError_.clear();
	try {
		preview_ = CreateUIWorld2D(layout_, font, [&](std::string_view reference) {
			try {
				return LoadImageTexture(directory, reference);
			} catch (const std::exception& error) {
				previewError_ = std::string(reference) + ": " + error.what();
				return Texture{};
			}
		});
		previewValid_ = true;
	} catch (const std::exception& error) {
		previewValid_ = false;
		previewError_ = error.what();
	}
}

bool UILayoutEditor::DrawPreview(const Font2D& font, const std::filesystem::path& directory) {
	if (rebuildPreview_) {
		RebuildPreview(font, directory);
	}
	ImGui::Checkbox("Test buttons", &testButtons_);
	if (!previewError_.empty()) {
		ImGui::TextWrapped("%s", previewError_.c_str());
	}
	if (!previewValid_) {
		return false;
	}

	const ImVec2 available = ImGui::GetContentRegionAvail();
	const float scale = std::min(available.x / layout_.size.x, available.y / layout_.size.y);
	if (!std::isfinite(scale) || scale <= 0.0f) {
		return false;
	}
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	const ImVec2 size(layout_.size.x * scale, layout_.size.y * scale);
	if (!Graphics2D::SetDrawingViewport({ { origin.x, origin.y }, { size.x, size.y } }, layout_.size)) {
		return false;
	}
	ImGui::Dummy(size);
	const ImVec2 end(origin.x + size.x, origin.y + size.y);
	const ImVec2 mouse = ImGui::GetMousePos();
	const bool hovered = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(origin, end);
	const UIWorldInput input{
		.cursorPosition = { (mouse.x - origin.x) / scale, (mouse.y - origin.y) / scale },
		.isCursorPressed = testButtons_ && ImGui::IsMouseDown(ImGuiMouseButton_Left),
		.isCursorEnabled = testButtons_ && hovered,
	};
	preview_.world.Update(input, layout_.size);
	ImDrawList* drawList = ImGui::GetWindowDrawList();
	drawList->AddRect(origin, end, IM_COL32(85, 100, 120, 255));
	bool changed = false;
	if (!testButtons_ && selectedIndex_) {
		const UIHandle handle = preview_.handles[*selectedIndex_];
		if (auto rect = preview_.world.GetScreenRect(handle)) {
			drawList->PushClipRect(origin, end, true);
			auto& element = layout_.elements[*selectedIndex_];
			if (DrawGizmo(drawList, origin, size, *rect, element)) {
				// ギズモで動かした座標は、編集中のデータと表示中のUIWorldの両方に反映する。
				preview_.world.SetTransform(handle, element.transform);
				preview_.world.Update(input, layout_.size);
				rect = preview_.world.GetScreenRect(handle);
				changed = true;
			}
			if (rect) {
				DrawSelection(drawList, origin, scale, *rect);
			}
			drawList->PopClipRect();
		}
	}
	Rect2D{ {}, layout_.size }.Draw(Vector4{ 0.025f, 0.035f, 0.055f, 1.0f });
	preview_.world.Draw();
	return changed;
}

void UILayoutEditor::DrawSelection(ImDrawList* drawList, const ImVec2& origin, float scale, const Rect2D& rect) const {
	const ImVec2 minimum(origin.x + rect.leftTop.x * scale, origin.y + rect.leftTop.y * scale);
	const ImVec2 maximum(minimum.x + rect.size.x * scale, minimum.y + rect.size.y * scale);
	drawList->AddRect(minimum, maximum, IM_COL32(255, 196, 92, 255));
}

bool UILayoutEditor::DrawGizmo(ImDrawList* drawList, const ImVec2& origin, const ImVec2& size, const Rect2D& rect, UILayoutElement2D& element) {
	// レイアウトの下向きYをギズモ座標の上向きYに変換する。
	constexpr float view[] = {
		1.0f, 0.0f, 0.0f, 0.0f,
		0.0f, 1.0f, 0.0f, 0.0f,
		0.0f, 0.0f, 1.0f, 0.0f,
		0.0f, 0.0f, 1.0f, 1.0f,
	};
	const float projection[] = {
		2.0f / layout_.size.x, 0.0f, 0.0f, 0.0f,
		0.0f, 2.0f / layout_.size.y, 0.0f, 0.0f,
		0.0f, 0.0f, 0.5f, 0.0f,
		-1.0f, 1.0f, 0.0f, 1.0f,
	};
	const Vector2 selfAnchor = rect.leftTop + rect.size * element.transform.selfAnchor;
	float matrix[] = {
		1.0f, 0.0f, 0.0f, 0.0f,
		0.0f, 1.0f, 0.0f, 0.0f,
		0.0f, 0.0f, 1.0f, 0.0f,
		selfAnchor.x, -selfAnchor.y, 0.0f, 1.0f,
	};
	ImGuizmo::SetDrawlist(drawList);
	ImGuizmo::SetRect(origin.x, origin.y, size.x, size.y);
	ImGuizmo::SetOrthographic(true);
	ImGuizmo::SetAxisMask(false, false, true);
	ImGuizmo::PushID(element.id.c_str());
	const bool moved = ImGuizmo::Manipulate(view, projection, ImGuizmo::TRANSLATE, ImGuizmo::WORLD, matrix);
	if (moved) {
		element.transform.position += Vector2{ matrix[12] - selfAnchor.x, -matrix[13] - selfAnchor.y };
	}
	ImGuizmo::PopID();
	return moved;
}
