#pragma once

#include "LGF/GameObject.h"

#include <filesystem>
#include <string>
#include <variant>
#include <vector>

namespace LGF {

	struct ModelRendererDesc {
		std::filesystem::path modelPath;
	};

	struct SpriteRendererDesc {
		std::filesystem::path texturePath;
		Vector2 pivot{ 0.5f, 0.5f };
	};

	struct ColliderWorldDesc {
		Collision::CollisionTagList tags;

		bool HasTag(std::string_view tag) const;
	};

	struct NativeScriptDesc {
		std::string scriptId;
	};

	using GameObjectComponentDesc = std::variant<
		Transform3D,
		ModelRendererDesc,
		PrimitiveRenderer3D,
		PointLightComponent,
		ColliderWorldDesc,
		Collider3D,
		Transform2D,
		SpriteRendererDesc,
		NativeScriptDesc,
		Collider2D,
		PrimitiveRenderer2D,
		UILayout2D>;

	enum class WorldLayoutMode { Game, Preview };

	struct GameObjectDesc {
		std::string id;
		std::string name;
		bool isEnabled = true;
		std::vector<GameObjectComponentDesc> components;
		std::size_t worldIndex{};
	};

	struct WorldLayout {
		std::vector<GameObjectDesc> objects;
		/// <summary>World EditorでNativeScriptの割り当て候補として使うID。</summary>
		std::vector<std::string> scriptIds;
		std::size_t worldCount = 1u;
	};

	WorldLayout LoadWorldLayout(const std::filesystem::path& filePath);
	/// <summary>複数の配置を指定順にまとめる。アセットパスはそれぞれのファイルを基準に解決する。</summary>
	WorldLayout LoadWorldLayouts(const std::vector<std::filesystem::path>& filePaths);
	void SaveWorldLayout(const std::filesystem::path& filePath, const WorldLayout& layout);

	/// <summary>配置からWorldを作る。アセットの相対パスはassetDirectoryを基準に解決する。</summary>
	GameObjectWorld CreateGameObjectWorld(const WorldLayout& layout, const std::filesystem::path& assetDirectory, WorldLayoutMode mode = WorldLayoutMode::Game, const Font2D* uiFont = nullptr);

}
