#pragma once

#include "PreviewRender.h"

#include <LGF/Level.h>
#include <LGF/WorldLayout.h>

class LevelPreview {
public:
	LevelPreview();

	void Load(const LGF::LevelData& level, const LGF::Font2D& font);
	void ResetWorld(std::size_t index, const std::filesystem::path& path, const LGF::Font2D& font);
	LGF::GameObjectWorld& GetWorld();
	void Draw();

private:
	struct WorldContent {
		bool has3D{};
		bool hasUI{};
	};
	static std::vector<WorldContent> GetWorldContent(const LGF::WorldLayout& layout);

	LGF::GameObjectWorld world_;
	std::vector<WorldContent> worldContent_;
	LGF::RenderTargetTexture target_;
	LGF::Camera3D camera_;
	LGF::Vector2 gameSize_{ 1280.0f, 720.0f };
	float cameraDistance_ = 8.5f;
	bool testButtons_{};
	std::string worldError_;
};
