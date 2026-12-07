#pragma once

#include "UILayoutEditor.h"

#include <LGF/Graphics/Camera3D.h>
#include <LGF/Graphics/RenderTargetTexture.h>
#include <LGF/WorldLayout.h>

#include <deque>
#include <functional>
#include <optional>

struct ImVec2;

class WorldEditor {
public:
	using AssetPicker = std::function<std::optional<std::filesystem::path>(bool model)>;

	void Open(LGF::WorldLayout layout);
	const LGF::WorldLayout& GetLayout() const;
	void SetSavedLayout(LGF::WorldLayout layout, bool directoryChanged);
	bool IsDirty() const;
	bool CanUndo() const;
	bool CanRedo() const;
	void Undo();
	void Redo();
	void Draw(const LGF::Font2D& font, const std::filesystem::path& directory, const AssetPicker& pickAsset, const std::function<void()>& drawPreviewToolbar);

private:
	enum class Operation { Move, Rotate, Scale };
	enum class ObjectPreset { ThreeD, TwoD, Empty };
	enum class PreviewMode { ThreeD, TwoD, Both };

	struct HistoryState {
		LGF::WorldLayout layout;
		std::optional<std::size_t> selection;
		std::size_t revision{};
	};

	void ResetHistory();
	void CommitHistory();
	void RestoreHistory(std::deque<HistoryState>& source, std::deque<HistoryState>& destination);
	void AddGameObject(ObjectPreset preset);
	void ShowObjectDimension(PreviewMode mode);
	bool DrawObjectList();
	bool DrawScriptIds();
	bool DrawColliderWorldSettings(const LGF::GameObjectDesc& owner, LGF::ColliderWorldDesc& world);
	bool IsColliderWorldUsed(std::string_view id, const LGF::GameObjectDesc* ignored = nullptr) const;
	bool DrawInspector(const AssetPicker& pickAsset);
	bool DrawAddComponent(LGF::GameObjectDesc& object, const AssetPicker& pickAsset);
	bool DrawUILayout(const LGF::Font2D& font, const std::filesystem::path& directory, const AssetPicker& pickAsset, const std::function<void()>& drawPreviewToolbar);
	bool DrawPreview(const LGF::Font2D& font, const std::filesystem::path& directory);
	bool DrawGizmo(const ImVec2& origin, const ImVec2& size, const LGF::Vector2& logicalSize, LGF::GameObjectDesc& object);
	void RebuildPreview(const LGF::Font2D& font, const std::filesystem::path& directory);
	void SyncObject(const LGF::GameObjectDesc& description);

	LGF::WorldLayout layout_;
	UILayoutEditor uiEditor_;
	LGF::GameObjectWorld preview_;
	LGF::RenderTargetTexture target_;
	LGF::Camera3D camera_;
	LGF::Vector3 cameraTarget_{};
	LGF::Vector2 canvasSize_{ 640.0f, 360.0f };
	float cameraDistance_ = 8.5f;
	std::optional<std::size_t> selected_;
	std::optional<LGF::Vector3> rotationDegrees_;
	HistoryState currentHistory_;
	std::deque<HistoryState> undoHistory_;
	std::deque<HistoryState> redoHistory_;
	std::size_t nextRevision_ = 1u;
	std::size_t savedRevision_{};
	Operation operation_ = Operation::Move;
	PreviewMode previewMode_ = PreviewMode::ThreeD;
	bool isEditingUI_{};
	bool hasPendingEdit_{};
	bool rebuildPreview_ = true;
	std::string previewError_;
};
