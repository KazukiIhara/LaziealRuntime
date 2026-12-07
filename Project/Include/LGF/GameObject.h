#pragma once

#include "LGF/Collision/ColliderWorld.h"
#include "LGF/Graphics/Box3D.h"
#include "LGF/Graphics/Color.h"
#include "LGF/Graphics/Model.h"
#include "LGF/Graphics/Plane3D.h"
#include "LGF/Graphics/Sphere3D.h"
#include "LGF/Graphics/Texture.h"
#include "LGF/Graphics/Transform2D.h"
#include "LGF/Graphics/Transform3D.h"
#include "LGF/NativeScript.h"
#include "LGF/ObjectHandle.h"
#include "LGF/UI/UILayout2D.h"

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace LGF {

	struct ModelRenderer {
		Model model;
	};

	struct PrimitiveRenderer3D {
		std::variant<Box3D, Sphere3D, Plane3D> shape;
		Vector4 color = Color::White;
	};

	/// <summary>Transform2Dの位置を中心に、単色の2D図形を描画する。</summary>
	struct PrimitiveRenderer2D {
		struct Rectangle {
			Vector2 size{ 32.0f, 32.0f };
		};

		struct Circle {
			float radius = 16.0f;
		};

		std::variant<Rectangle, Circle> shape{ Rectangle{} };
		Vector4 color = Color::White;
	};

	struct PointLightComponent {
		Vector3 color{ 1.0f, 1.0f, 1.0f };
		float intensity = 1.0f;
		float range = 10.0f;
	};

	class ColliderWorldComponent {
	public:
		explicit ColliderWorldComponent(const Collision::CollisionTagList& tags = {});
		ColliderWorldComponent(ColliderWorldComponent&&) noexcept = default;
		ColliderWorldComponent& operator=(ColliderWorldComponent&&) noexcept = default;

	private:
		friend class GameObjectWorld;

		std::shared_ptr<Collision::ColliderWorld> world_;
	};

	struct Collider3D {
		enum class Shape { Box, Sphere };

		Shape shape = Shape::Box;
		Vector3 centerOffset{};
		Vector3 size{ 1.0f, 1.0f, 1.0f };
		float radius = 0.5f;
		std::string worldId;
		Collision::CollisionTag tag = "Default";
		Collision::CollisionTagList targetTags;

		Collision::ColliderShape GetWorldShape(const Transform3D& transform) const;
	};

	struct Collider2D {
		enum class Shape { Box, Circle };

		Shape shape = Shape::Box;
		Vector2 centerOffset{};
		Vector2 size{ 32.0f, 32.0f };
		float radius = 16.0f;
		std::string worldId;
		Collision::CollisionTag tag = "Default";
		Collision::CollisionTagList targetTags;

		Collision::ColliderShape2D GetWorldShape(const Transform2D& transform) const;
	};

	struct SpriteRenderer {
		Texture texture;
		/// <summary>Transform2Dの位置に合わせる画像内の基準点。拡縮と回転の中心になる。</summary>
		Vector2 pivot{ 0.5f, 0.5f };
	};

	/// <summary>GameObjectに属するUI。Canvasの配置は持ち主のTransformを基準とする。</summary>
	class UILayoutComponent {
	public:
		explicit UILayoutComponent(UILayoutInstance2D instance);
		UILayoutComponent(const UILayout2D& layout, const Font2D& font, const std::filesystem::path& assetDirectory);

		UIWorld& GetWorld();
		const UIWorld& GetWorld() const;
		UIHandle FindElement(std::string_view id) const;

	private:
		UILayoutInstance2D instance_;
	};

	class NativeScriptComponent {
	public:
		explicit NativeScriptComponent(std::unique_ptr<NativeScript> script);
		NativeScriptComponent(NativeScriptComponent&&) noexcept = default;
		NativeScriptComponent& operator=(NativeScriptComponent&&) noexcept = default;

	private:
		friend class GameObjectWorld;

		std::shared_ptr<NativeScript> script_;
		bool isInitialized_{};
		bool isStarted_{};
	};

	/// <summary>1つのレベルに属するオブジェクト。種類ごとにコンポーネントを1つ持てる。</summary>
	class GameObject {
	public:
		GameObject(const GameObject&) = delete;
		GameObject& operator=(const GameObject&) = delete;

		const std::string& GetId() const;
		const std::string& GetName() const;
		void SetName(std::string name);

		bool IsEnabled() const;
		void SetEnabled(bool enabled);

		template <class T>
		T* GetComponent() {
			auto& component = std::get<std::optional<T>>(components_);
			return component ? &*component : nullptr;
		}

		template <class T>
		const T* GetComponent() const {
			const auto& component = std::get<std::optional<T>>(components_);
			return component ? &*component : nullptr;
		}

		template <class T>
		T& SetComponent(T component) {
			return std::get<std::optional<T>>(components_).emplace(std::move(component));
		}

		template <class T>
		void RemoveComponent() {
			std::get<std::optional<T>>(components_).reset();
		}

	private:
		friend class GameObjectWorld;

		GameObject(std::string id, std::string name, bool enabled);

		std::string id_;
		std::string name_;
		bool isEnabled_ = true;
		std::tuple<
			std::optional<Transform3D>,
			std::optional<ModelRenderer>,
			std::optional<PrimitiveRenderer3D>,
			std::optional<PointLightComponent>,
			std::optional<ColliderWorldComponent>,
			std::optional<Collider3D>,
			std::optional<Transform2D>,
			std::optional<SpriteRenderer>,
			std::optional<Collider2D>,
			std::optional<PrimitiveRenderer2D>,
			std::optional<UILayoutComponent>,
			std::optional<NativeScriptComponent>> components_;
	};

	/// <summary>個体を所有し、ハンドルの解決と描画を行う。</summary>
	class GameObjectWorld {
	public:
		GameObjectWorld() = default;
		explicit GameObjectWorld(std::size_t worldCount);
		GameObjectWorld(GameObjectWorld&&) noexcept = default;
		GameObjectWorld& operator=(GameObjectWorld&&) noexcept = default;

		ObjectHandle Add(std::string id, std::string name = {}, bool enabled = true, std::optional<std::size_t> worldIndex = {});
		bool Remove(ObjectHandle handle);
		GameObject* Find(std::string_view id);
		const GameObject* Find(std::string_view id) const;
		ObjectHandle FindHandle(std::string_view id) const;
		GameObject* Get(ObjectHandle handle);
		const GameObject* Get(ObjectHandle handle) const;
		std::size_t GetObjectCount() const;
		std::size_t GetWorldCount() const;
		bool SetWorldVisible(std::size_t index, bool visible);
		bool IsWorldVisible(std::size_t index) const;
		bool SetWorldPaused(std::size_t index, bool paused);
		bool IsWorldPaused(std::size_t index) const;
		void SetPaused(bool paused);
		bool IsPaused() const;
		void ReplaceWorld(std::size_t index, GameObjectWorld replacement);

		const Collision::ColliderWorld* GetColliderWorld(std::string_view objectId) const;
		/// <summary>Transformの変更を、衝突イベントを更新せずコライダーに反映する。</summary>
		void SyncColliders();
		/// <summary>コライダーを同期して衝突イベントを更新する。</summary>
		void StepCollisions();
		Collision::ColliderHandle GetColliderHandle(ObjectHandle handle) const;
		Collision::ColliderEvents GetCollisionEvents(ObjectHandle handle) const;
		Collision::ColliderHandle GetColliderHandle2D(ObjectHandle handle) const;
		Collision::ColliderEvents GetCollisionEvents2D(ObjectHandle handle) const;

		void AttachNativeScript(ObjectHandle handle, std::string_view scriptId);
		/// <summary>スクリプトの更新、衝突判定、衝突イベントの通知を行う。</summary>
		void UpdateNativeScripts(float deltaTime, LevelPlayer* levelPlayer = nullptr);
		bool IsUpdatingNativeScripts() const;
		/// <summary>UIの配置と入力を更新する。画面上のカーソル入力は前面のボタンを優先する。</summary>
		void UpdateUI(const UIWorldInput& input);
		void UpdateUI(const UIWorldInput& input, const Vector2& screenSize);
		/// <summary>入力を更新せず、持ち主の現在のTransformでUIを配置し直す。</summary>
		void SyncUITransforms();

		/// <summary>有効な点光源をフレームの上限まで追加する。Draw()からも呼ばれる。</summary>
		void SetSceneLights() const;
		void Draw() const;
		void Draw2D() const;
		void Draw3D() const;
		/// <summary>有効なGameObjectのUIを描画する。Draw()からも呼ばれる。</summary>
		void DrawUI() const;

	private:
		struct ColliderBinding {
			std::weak_ptr<Collision::ColliderWorld> world;
			Collision::ColliderHandle handle;
			Collision::CollisionTag tag;
			Collision::CollisionTagList targetTags;
		};

		struct Slot {
			std::unique_ptr<GameObject> object;
			uint32_t generation{};
			std::size_t worldIndex{};
			std::optional<ColliderBinding> collider;
			std::optional<ColliderBinding> collider2D;
		};

		struct WorldState {
			bool isVisible = true;
			bool isPaused{};
		};

		void InsertDrawOrder(uint32_t slotIndex);
		bool CanUpdate(const Slot& slot) const;
		static void RemoveCollider(std::optional<ColliderBinding>& binding);
		template <class Collider, class Transform>
		void SyncCollider(std::optional<ColliderBinding>& binding, ObjectHandle handle,
			const GameObject& object, const Collider* collider, const Transform* transform);
		static Collision::ColliderHandle GetBoundColliderHandle(const std::optional<ColliderBinding>& binding);
		static Collision::ColliderEvents GetBoundCollisionEvents(const std::optional<ColliderBinding>& binding);
		void FinishNativeScriptUpdate();
		static void ResolveUILayout(const GameObject& object, UILayoutComponent& layout, const Vector2& screenSize);

		std::vector<Slot> slots_;
		std::vector<uint32_t> freeSlots_;
		std::vector<uint32_t> drawOrder_;
		std::vector<WorldState> worlds_{ 1u };
		std::map<std::string, ObjectHandle, std::less<>> handles_;
		std::vector<ObjectHandle> pendingRemovals_;
		std::size_t currentWorldIndex_{};
		bool isUpdatingNativeScripts_{};
		bool isPaused_{};
	};

}
