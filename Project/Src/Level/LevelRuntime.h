#pragma once

#include "LGF/Level.h"
#include "LGF/GameObject.h"

namespace LGF::Detail {

	std::filesystem::path ResolveLevelPath(const std::filesystem::path& fileName);
	Font2D LoadLevelFont();

	struct LevelRuntime {
		LevelData data;
		GameObjectWorld objects;
		ObjectHandle legacyUI;
		bool isDrawnThisFrame{};
	};

}
