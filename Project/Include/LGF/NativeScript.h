#pragma once

#include "LGF/Collision/ColliderWorld.h"

#include <concepts>
#include <filesystem>
#include <memory>
#include <string_view>

namespace LGF {

	class GameObject;
	class GameObjectWorld;
	class LevelPlayer;

	struct NativeScriptContext {
		GameObjectWorld& world;
		ObjectHandle owner;
		LevelPlayer* levelPlayer = nullptr;

		GameObject* GetObject() const;
		bool RequestLevelChange(const std::filesystem::path& fileName) const;
		bool RequestLevelReload() const;
	};

	class NativeScript {
	public:
		virtual ~NativeScript() = default;

		virtual void Initialize(const NativeScriptContext&) {}
		virtual void Start(const NativeScriptContext&) {}
		virtual void Update(const NativeScriptContext&, float) {}
		virtual void OnCollisionEnter(const NativeScriptContext&, const Collision::ColliderCollision&) {}
		virtual void OnCollisionStay(const NativeScriptContext&, const Collision::ColliderCollision&) {}
		virtual void OnCollisionExit(const NativeScriptContext&, const Collision::ColliderCollision&) {}
	};

	using NativeScriptFactory = std::unique_ptr<NativeScript>(*)();

	bool RegisterNativeScript(std::string_view scriptId, NativeScriptFactory factory);

	template <std::derived_from<NativeScript> T>
	bool RegisterNativeScript(std::string_view scriptId) {
		return RegisterNativeScript(scriptId, []() -> std::unique_ptr<NativeScript> {
			return std::make_unique<T>();
		});
	}

}
