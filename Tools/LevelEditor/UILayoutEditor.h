#pragma once

#include <LGF/UI/UILayout2D.h>

#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

struct ImDrawList;
struct ImVec2;

class UILayoutEditor {
public:
	/// <summary>選んだテクスチャのパスを、編集中のファイルを基準に返す。</summary>
	using TexturePicker = std::function<std::optional<std::filesystem::path>()>;

	static LGF::UILayout2D CreateNewLayout();
	void NewLayout();
	void Open(LGF::UILayout2D layout);
	const LGF::UILayout2D& GetLayout() const;
	void SetSavedLayout(LGF::UILayout2D layout);
	bool Draw(const LGF::Font2D& font, const std::filesystem::path& directory, const TexturePicker& pickTexture, const std::function<void()>& drawPreviewToolbar);

private:
	const LGF::UILayoutElement2D* FindElement(std::string_view id) const;
	bool HasAncestor(const LGF::UILayoutElement2D& element, std::string_view id) const;
	void AddElement(LGF::UIElementType type);
	bool DrawElementList();
	void DrawHierarchy(std::string_view parentId);
	bool DrawInspector(const std::filesystem::path& directory, const TexturePicker& pickTexture);
	bool DrawImageSettings(LGF::UILayoutElement2D& element, const std::filesystem::path& directory, const TexturePicker& pickTexture);
	std::optional<LGF::Vector2> GetTextureSize(const std::filesystem::path& directory, std::string_view reference);
	void RebuildPreview(const LGF::Font2D& font, const std::filesystem::path& directory);
	bool DrawPreview(const LGF::Font2D& font, const std::filesystem::path& directory);
	void DrawSelection(ImDrawList* drawList, const ImVec2& origin, float scale, const LGF::Rect2D& rect) const;
	bool DrawGizmo(ImDrawList* drawList, const ImVec2& origin, const ImVec2& size, const LGF::Rect2D& rect, LGF::UILayoutElement2D& element);

	LGF::UILayout2D layout_;
	LGF::UILayoutInstance2D preview_;
	std::optional<std::size_t> selectedIndex_;
	std::string previewError_;
	bool rebuildPreview_ = true;
	bool previewValid_{};
	bool testButtons_{};
};
