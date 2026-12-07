#include "LGF/GameObject.h"
#include "LGF/Graphics/Circle2D.h"
#include "LGF/Graphics/Graphics3D.h"
#include "LGF/Graphics/PointLight.h"
#include "LGF/Graphics/Sprite.h"
#include "LGF/Window.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <ranges>
#include <stdexcept>

using namespace LGF;

namespace {

	// レベルの入れ替えや別のWorldでも、古いハンドルが新しい個体を指さないようにする。
	std::atomic_uint64_t g_nextGeneration{ 1u };

	auto& GetNativeScriptFactories() {
		static std::map<std::string, NativeScriptFactory, std::less<>> factories;
		return factories;
	}

	Vector2 GetUIScreenSize() {
		const auto size = Window::GetSize();
		return { static_cast<float>(size.width), static_cast<float>(size.height) };
	}

	void DrawPrimitive2D(const PrimitiveRenderer2D& renderer, const Transform2D& transform) {
		const Vector2 scale{ std::abs(transform.scale.x), std::abs(transform.scale.y) };
		if (const auto* rectangle = std::get_if<PrimitiveRenderer2D::Rectangle>(&renderer.shape)) {
			// Spriteと同じ描画経路で、テクスチャなしの矩形を中心から回転させる。
			Sprite sprite;
			sprite.size = rectangle->size * scale;
			sprite.leftTop = transform.translation - sprite.size * 0.5f;
			sprite.rotation = transform.rotation;
			sprite.Draw(renderer.color);
		} else if (const auto* circle = std::get_if<PrimitiveRenderer2D::Circle>(&renderer.shape)) {
			// Collider2Dと同様、大きい方のスケールを半径に適用して円を保つ。
			Circle2D{ transform.translation, circle->radius * std::max(scale.x, scale.y) }.Draw(renderer.color);
		}
	}

}

bool LGF::RegisterNativeScript(std::string_view scriptId, NativeScriptFactory factory) {
	return !scriptId.empty() && factory && GetNativeScriptFactories().emplace(std::string(scriptId), factory).second;
}

GameObject* NativeScriptContext::GetObject() const {
	return world.Get(owner);
}

NativeScriptComponent::NativeScriptComponent(std::unique_ptr<NativeScript> script) :
	script_(std::move(script)) {
}

ColliderWorldComponent::ColliderWorldComponent(const Collision::CollisionTagList& tags)
	: world_(std::make_shared<Collision::ColliderWorld>()) {
	world_->RegisterTags(tags);
}

UILayoutComponent::UILayoutComponent(UILayoutInstance2D instance) :
	instance_(std::move(instance)) {
}

UILayoutComponent::UILayoutComponent(const UILayout2D& layout, const Font2D& font, const std::filesystem::path& assetDirectory) :
	instance_(CreateUIWorld2D(layout, font, [&assetDirectory](std::string_view reference) {
		const std::filesystem::path path(std::u8string(reference.begin(), reference.end()));
		return Texture((assetDirectory / path).lexically_normal(), TextureLoadDesc::Color());
	})) {
}

UIWorld& UILayoutComponent::GetWorld() {
	return instance_.world;
}

const UIWorld& UILayoutComponent::GetWorld() const {
	return instance_.world;
}

UIHandle UILayoutComponent::FindElement(std::string_view id) const {
	return instance_.FindElement(id);
}

Collision::ColliderShape Collider3D::GetWorldShape(const Transform3D& transform) const {
	const Matrix4x4 matrix = Math::MakeAffineMatrix(transform.scale, transform.rotation, transform.translation);
	const Vector3 center = Math::Transform(centerOffset, matrix);
	const Vector3 scale{ std::abs(transform.scale.x), std::abs(transform.scale.y), std::abs(transform.scale.z) };
	if (shape == Shape::Sphere) {
		return Collision::Sphere{ .center = center, .radius = radius * std::max({ scale.x, scale.y, scale.z }) };
	}
	return Collision::OBB{ .center = center, .halfExtents = size * scale * 0.5f, .rotation = transform.rotation };
}

Collision::ColliderShape2D Collider2D::GetWorldShape(const Transform2D& transform) const {
	const Vector2 center = transform.translation +
		Math::Transform(centerOffset * transform.scale, Math::MakeRotateMatrix(transform.rotation));
	const Vector2 scale{ std::abs(transform.scale.x), std::abs(transform.scale.y) };
	if (shape == Shape::Circle) {
		return Collision::Circle2D{ .center = center, .radius = radius * std::max(scale.x, scale.y) };
	}
	return Collision::Box2D{ .center = center, .halfExtents = size * scale * 0.5f, .rotation = transform.rotation };
}

GameObject::GameObject(std::string id, std::string name, bool enabled) :
	id_(std::move(id)),
	name_(std::move(name)),
	isEnabled_(enabled) {
}

const std::string& GameObject::GetId() const {
	return id_;
}

const std::string& GameObject::GetName() const {
	return name_;
}

void GameObject::SetName(std::string name) {
	name_ = std::move(name);
}

bool GameObject::IsEnabled() const {
	return isEnabled_;
}

void GameObject::SetEnabled(bool enabled) {
	isEnabled_ = enabled;
}

GameObjectWorld::GameObjectWorld(std::size_t worldCount) :
	worlds_(std::max<std::size_t>(1u, worldCount)) {
}

ObjectHandle GameObjectWorld::Add(std::string id, std::string name, bool enabled, std::optional<std::size_t> worldIndex) {
	const std::size_t index = worldIndex.value_or(currentWorldIndex_);
	const bool append = freeSlots_.empty();
	if (index >= worlds_.size() || id.empty() || handles_.contains(id) || (append && slots_.size() >= ObjectHandle::InvalidIndex)) {
		return {};
	}

	const uint64_t generation = g_nextGeneration.fetch_add(1u, std::memory_order_relaxed);
	if (generation > std::numeric_limits<uint32_t>::max()) {
		return {};
	}
	auto object = std::unique_ptr<GameObject>(new GameObject(std::move(id), std::move(name), enabled));
	const ObjectHandle handle{
		.index = append ? static_cast<uint32_t>(slots_.size()) : freeSlots_.back(),
		.generation = static_cast<uint32_t>(generation),
	};
	const auto [entry, inserted] = handles_.emplace(object->GetId(), handle);
	if (!inserted) {
		return {};
	}

	Slot slot{ std::move(object), handle.generation, index };
	try {
		drawOrder_.push_back(handle.index);
	} catch (...) {
		handles_.erase(entry);
		throw;
	}
	if (append) {
		try {
			slots_.push_back(std::move(slot));
		} catch (...) {
			handles_.erase(entry);
			drawOrder_.pop_back();
			throw;
		}
	} else {
		slots_[handle.index] = std::move(slot);
		freeSlots_.pop_back();
	}
	drawOrder_.pop_back();
	InsertDrawOrder(handle.index);
	return handle;
}

void GameObjectWorld::InsertDrawOrder(uint32_t slotIndex) {
	const auto position = std::upper_bound(drawOrder_.begin(), drawOrder_.end(), slots_[slotIndex].worldIndex,
		[this](std::size_t worldIndex, uint32_t index) { return worldIndex < slots_[index].worldIndex; });
	drawOrder_.insert(position, slotIndex);
}

bool GameObjectWorld::Remove(ObjectHandle handle) {
	const GameObject* object = Get(handle);
	if (!object) {
		return false;
	}
	if (isUpdatingNativeScripts_) {
		if (std::ranges::find(pendingRemovals_, handle) == pendingRemovals_.end()) {
			pendingRemovals_.push_back(handle);
		}
		return true;
	}
	freeSlots_.push_back(handle.index);
	std::erase(drawOrder_, handle.index);
	handles_.erase(object->GetId());
	Slot& slot = slots_[handle.index];
	RemoveCollider(slot.collider);
	RemoveCollider(slot.collider2D);
	slot.object.reset();
	return true;
}

GameObject* GameObjectWorld::Find(std::string_view id) {
	return Get(FindHandle(id));
}

const GameObject* GameObjectWorld::Find(std::string_view id) const {
	return Get(FindHandle(id));
}

ObjectHandle GameObjectWorld::FindHandle(std::string_view id) const {
	const auto found = handles_.find(id);
	return found != handles_.end() ? found->second : ObjectHandle{};
}

GameObject* GameObjectWorld::Get(ObjectHandle handle) {
	return const_cast<GameObject*>(std::as_const(*this).Get(handle));
}

const GameObject* GameObjectWorld::Get(ObjectHandle handle) const {
	if (!handle.IsValid() || handle.index >= slots_.size()) {
		return nullptr;
	}
	const Slot& slot = slots_[handle.index];
	return slot.generation == handle.generation ? slot.object.get() : nullptr;
}

std::size_t GameObjectWorld::GetObjectCount() const {
	return handles_.size();
}

std::size_t GameObjectWorld::GetWorldCount() const {
	return worlds_.size();
}

bool GameObjectWorld::SetWorldVisible(std::size_t index, bool visible) {
	if (index >= worlds_.size()) {
		return false;
	}
	worlds_[index].isVisible = visible;
	return true;
}

bool GameObjectWorld::IsWorldVisible(std::size_t index) const {
	return index < worlds_.size() && worlds_[index].isVisible;
}

bool GameObjectWorld::SetWorldPaused(std::size_t index, bool paused) {
	if (index >= worlds_.size()) {
		return false;
	}
	worlds_[index].isPaused = paused;
	return true;
}

bool GameObjectWorld::IsWorldPaused(std::size_t index) const {
	return index < worlds_.size() && worlds_[index].isPaused;
}

void GameObjectWorld::SetPaused(bool paused) {
	isPaused_ = paused;
}

bool GameObjectWorld::IsPaused() const {
	return isPaused_;
}

bool GameObjectWorld::CanUpdate(const Slot& slot) const {
	return !isPaused_ && !worlds_[slot.worldIndex].isPaused;
}

void GameObjectWorld::ReplaceWorld(std::size_t index, GameObjectWorld replacement) {
	if (index >= worlds_.size() || isUpdatingNativeScripts_ || replacement.worlds_.size() != 1u) {
		throw std::invalid_argument("Cannot replace the selected World.");
	}
	for (const auto& [id, handle] : replacement.handles_) {
		const auto existing = FindHandle(id);
		if (existing.IsValid() && slots_[existing.index].worldIndex != index) {
			throw std::runtime_error("Duplicate GameObject ID across World layouts: " + id);
		}
	}
	std::vector<ObjectHandle> removals;
	for (const uint32_t slotIndex : drawOrder_) {
		const Slot& slot = slots_[slotIndex];
		if (slot.worldIndex == index) {
			removals.push_back({ slotIndex, slot.generation });
		}
	}
	const std::size_t incomingCount = replacement.GetObjectCount();
	const std::size_t reusedCount = std::min(incomingCount, freeSlots_.size() + removals.size());
	const std::size_t requiredSlots = slots_.size() + incomingCount - reusedCount;
	if (requiredSlots > ObjectHandle::InvalidIndex) {
		throw std::runtime_error("Too many GameObjects.");
	}
	slots_.reserve(requiredSlots);
	drawOrder_.reserve(drawOrder_.size() + incomingCount - removals.size());
	freeSlots_.reserve(freeSlots_.size() + removals.size());
	// 新しいスロットのハンドルで衝突判定を登録し直す。
	for (auto& slot : replacement.slots_) {
		RemoveCollider(slot.collider);
		RemoveCollider(slot.collider2D);
	}
	for (const auto handle : removals) {
		Remove(handle);
	}
	for (const uint32_t incomingIndex : replacement.drawOrder_) {
		Slot& slot = replacement.slots_[incomingIndex];
		auto entry = replacement.handles_.extract(slot.object->GetId());
		const bool append = freeSlots_.empty();
		const uint32_t slotIndex = append ? static_cast<uint32_t>(slots_.size()) : freeSlots_.back();
		entry.mapped() = { slotIndex, slot.generation };
		slot.worldIndex = index;
		if (append) {
			slots_.push_back(std::move(slot));
		} else {
			slots_[slotIndex] = std::move(slot);
			freeSlots_.pop_back();
		}
		handles_.insert(std::move(entry));
		InsertDrawOrder(slotIndex);
	}
}

const Collision::ColliderWorld* GameObjectWorld::GetColliderWorld(std::string_view objectId) const {
	const GameObject* object = Find(objectId);
	const auto* world = object ? object->GetComponent<ColliderWorldComponent>() : nullptr;
	return world ? world->world_.get() : nullptr;
}

void GameObjectWorld::RemoveCollider(std::optional<ColliderBinding>& binding) {
	if (binding) {
		if (auto world = binding->world.lock()) {
			world->Remove(binding->handle);
		}
		binding.reset();
	}
}

template <class Collider, class Transform>
void GameObjectWorld::SyncCollider(std::optional<ColliderBinding>& binding, ObjectHandle handle,
	const GameObject& object, const Collider* collider, const Transform* transform) {
	const GameObject* owner = collider && transform ? Find(collider->worldId) : nullptr;
	const auto* component = owner ? owner->GetComponent<ColliderWorldComponent>() : nullptr;
	auto* world = component ? component->world_.get() : nullptr;
	if (!world) {
		RemoveCollider(binding);
		return;
	}
	if (binding && binding->world.lock().get() != world) {
		RemoveCollider(binding);
	}
	const bool enabled = object.IsEnabled() && owner->IsEnabled();
	const auto shape = collider->GetWorldShape(*transform);
	if (!binding) {
		ColliderBinding next{ .world = component->world_, .tag = collider->tag, .targetTags = collider->targetTags };
		next.handle = world->Add(shape, {
			.tag = next.tag,
			.targetTags = next.targetTags,
			.objectHandle = handle,
			.enabled = enabled,
		});
		if (next.handle.IsValid()) {
			binding = std::move(next);
		}
		return;
	}
	bool valid = true;
	if (binding->tag != collider->tag) {
		valid = world->SetTag(binding->handle, collider->tag);
		if (valid) {
			binding->tag = collider->tag;
		}
	}
	if (binding->targetTags != collider->targetTags) {
		if (world->SetTargetTags(binding->handle, collider->targetTags)) {
			binding->targetTags = collider->targetTags;
		} else {
			valid = false;
		}
	}
	world->SetShape(binding->handle, shape);
	world->SetEnabled(binding->handle, valid && enabled);
}

void GameObjectWorld::SyncColliders() {
	for (std::size_t index = 0u; index < slots_.size(); ++index) {
		Slot& slot = slots_[index];
		if (!slot.object || !CanUpdate(slot)) {
			continue;
		}
		const GameObject& object = *slot.object;
		const ObjectHandle handle{ static_cast<uint32_t>(index), slot.generation };
		SyncCollider(slot.collider, handle, object, object.GetComponent<Collider3D>(), object.GetComponent<Transform3D>());
		SyncCollider(slot.collider2D, handle, object, object.GetComponent<Collider2D>(), object.GetComponent<Transform2D>());
	}
}

void GameObjectWorld::StepCollisions() {
	SyncColliders();
	for (const Slot& slot : slots_) {
		const auto* world = slot.object && CanUpdate(slot) ? slot.object->GetComponent<ColliderWorldComponent>() : nullptr;
		if (world && world->world_) {
			world->world_->Step();
		}
	}
}

Collision::ColliderHandle GameObjectWorld::GetColliderHandle(ObjectHandle handle) const {
	return Get(handle) ? GetBoundColliderHandle(slots_[handle.index].collider) : Collision::ColliderHandle{};
}

Collision::ColliderEvents GameObjectWorld::GetCollisionEvents(ObjectHandle handle) const {
	return Get(handle) ? GetBoundCollisionEvents(slots_[handle.index].collider) : Collision::ColliderEvents{};
}

Collision::ColliderHandle GameObjectWorld::GetColliderHandle2D(ObjectHandle handle) const {
	return Get(handle) ? GetBoundColliderHandle(slots_[handle.index].collider2D) : Collision::ColliderHandle{};
}

Collision::ColliderEvents GameObjectWorld::GetCollisionEvents2D(ObjectHandle handle) const {
	return Get(handle) ? GetBoundCollisionEvents(slots_[handle.index].collider2D) : Collision::ColliderEvents{};
}

Collision::ColliderHandle GameObjectWorld::GetBoundColliderHandle(const std::optional<ColliderBinding>& binding) {
	if (binding && !binding->world.expired()) {
		return binding->handle;
	}
	return {};
}

Collision::ColliderEvents GameObjectWorld::GetBoundCollisionEvents(const std::optional<ColliderBinding>& binding) {
	if (!binding) {
		return {};
	}
	const auto world = binding->world.lock();
	return world ? world->GetEvents(binding->handle) : Collision::ColliderEvents{};
}

void GameObjectWorld::AttachNativeScript(ObjectHandle handle, std::string_view scriptId) {
	GameObject* object = Get(handle);
	if (!object) {
		throw std::invalid_argument("NativeScript requires a valid GameObject.");
	}
	const auto factory = GetNativeScriptFactories().find(scriptId);
	auto script = factory == GetNativeScriptFactories().end() ? nullptr : factory->second();
	if (!script) {
		throw std::runtime_error("NativeScript is not registered or could not be created: " +
			object->GetId() + " / " + std::string(scriptId));
	}
	object->SetComponent(NativeScriptComponent{ std::move(script) });
}

bool GameObjectWorld::IsUpdatingNativeScripts() const {
	return isUpdatingNativeScripts_;
}

void GameObjectWorld::FinishNativeScriptUpdate() {
	isUpdatingNativeScripts_ = false;
	currentWorldIndex_ = 0u;
	for (const auto handle : std::exchange(pendingRemovals_, {})) {
		Remove(handle);
	}
}

void GameObjectWorld::UpdateNativeScripts(float deltaTime, LevelPlayer* levelPlayer) {
	if (isUpdatingNativeScripts_) {
		throw std::logic_error("NativeScript update cannot be nested.");
	}
	std::vector<ObjectHandle> owners;
	for (const auto index : drawOrder_) {
		const Slot& slot = slots_[index];
		if (slot.object && CanUpdate(slot) && slot.object->GetComponent<NativeScriptComponent>()) {
			owners.push_back({ index, slot.generation });
		}
	}

	isUpdatingNativeScripts_ = true;
	try {
		for (const auto owner : owners) {
			if (!CanUpdate(slots_[owner.index])) {
				continue;
			}
			currentWorldIndex_ = slots_[owner.index].worldIndex;
			auto* component = Get(owner)->GetComponent<NativeScriptComponent>();
			if (component && component->script_ && !component->isInitialized_) {
				component->isInitialized_ = true;
				const auto script = component->script_;
				script->Initialize({ *this, owner, levelPlayer });
			}
		}
		for (const auto owner : owners) {
			if (!CanUpdate(slots_[owner.index])) {
				continue;
			}
			currentWorldIndex_ = slots_[owner.index].worldIndex;
			GameObject* object = Get(owner);
			auto* component = object->GetComponent<NativeScriptComponent>();
			if (object->IsEnabled() && component && component->script_ && component->isInitialized_ && !component->isStarted_) {
				component->isStarted_ = true;
				const auto script = component->script_;
				script->Start({ *this, owner, levelPlayer });
			}
		}
		for (const auto owner : owners) {
			if (!CanUpdate(slots_[owner.index])) {
				continue;
			}
			currentWorldIndex_ = slots_[owner.index].worldIndex;
			GameObject* object = Get(owner);
			const auto* component = object->GetComponent<NativeScriptComponent>();
			if (object->IsEnabled() && component && component->isStarted_) {
				const auto script = component->script_;
				script->Update({ *this, owner, levelPlayer }, deltaTime);
			}
		}
		StepCollisions();

		using CollisionCallback = void (NativeScript::*)(const NativeScriptContext&, const Collision::ColliderCollision&);
		struct PendingCollision {
			ObjectHandle owner;
			std::shared_ptr<NativeScript> script;
			Collision::ColliderCollision collision;
			CollisionCallback callback;
		};
		std::vector<PendingCollision> pendingCollisions;
		for (const auto owner : owners) {
			const GameObject* object = Get(owner);
			const auto* component = object->GetComponent<NativeScriptComponent>();
			if (!CanUpdate(slots_[owner.index]) || !object->IsEnabled() || !component || !component->isStarted_) {
				continue;
			}
			const auto append = [&](std::span<const Collision::ColliderCollision> collisions, CollisionCallback callback) {
				for (const auto& collision : collisions) {
					pendingCollisions.push_back({ owner, component->script_, collision, callback });
				}
			};
			for (const auto& events : { GetCollisionEvents(owner), GetCollisionEvents2D(owner) }) {
				append(events.enter, &NativeScript::OnCollisionEnter);
				append(events.stay, &NativeScript::OnCollisionStay);
				append(events.exit, &NativeScript::OnCollisionExit);
			}
		}
		for (const auto& event : pendingCollisions) {
			const GameObject* object = Get(event.owner);
			const auto* component = object->GetComponent<NativeScriptComponent>();
			if (CanUpdate(slots_[event.owner.index]) && object->IsEnabled() && component && component->script_ == event.script) {
				currentWorldIndex_ = slots_[event.owner.index].worldIndex;
				((*event.script).*event.callback)({ *this, event.owner, levelPlayer }, event.collision);
			}
		}
	} catch (...) {
		FinishNativeScriptUpdate();
		throw;
	}
	FinishNativeScriptUpdate();
}

void GameObjectWorld::SetSceneLights() const {
	for (const auto index : drawOrder_) {
		const Slot& slot = slots_[index];
		if (!IsWorldVisible(slot.worldIndex) || !slot.object->IsEnabled()) {
			continue;
		}
		const GameObject& object = *slot.object;
		const Transform3D* transform = object.GetComponent<Transform3D>();
		const PointLightComponent* light = object.GetComponent<PointLightComponent>();
		if (transform && light && light->intensity > 0.0f && light->range > 0.0f) {
			const Vector4 color{ light->color.x, light->color.y, light->color.z, 1.0f };
			if (!Graphics3D::TrySetPointLight({ transform->translation, color, light->intensity, light->range })) {
				break;
			}
		}
	}
}

void GameObjectWorld::Draw() const {
	SetSceneLights();
	Draw3D();
	Draw2D();
	DrawUI();
}

void GameObjectWorld::UpdateUI(const UIWorldInput& input) {
	UpdateUI(input, GetUIScreenSize());
}

void GameObjectWorld::ResolveUILayout(const GameObject& object, UILayoutComponent& layout, const Vector2& screenSize) {
	layout.GetWorld().ResolveLayout(
		screenSize,
		object.GetComponent<Transform2D>(),
		object.GetComponent<Transform3D>());
}

void GameObjectWorld::SyncUITransforms() {
	const Vector2 screenSize = GetUIScreenSize();
	for (auto& slot : slots_) {
		if (auto* layout = slot.object ? slot.object->GetComponent<UILayoutComponent>() : nullptr) {
			ResolveUILayout(*slot.object, *layout, screenSize);
		}
	}
}

void GameObjectWorld::UpdateUI(const UIWorldInput& input, const Vector2& screenSize) {
	UIWorld* hoveredWorld = nullptr;
	UIWorld* capturedWorld = nullptr;
	UIWorld* navigationWorld = nullptr;
	// 描画と逆順に調べ、前面のボタンにカーソル入力を渡す。
	for (const auto index : drawOrder_ | std::views::reverse) {
		auto& slot = slots_[index];
		auto* layout = slot.object ? slot.object->GetComponent<UILayoutComponent>() : nullptr;
		if (!layout) {
			continue;
		}
		auto& world = layout->GetWorld();
		ResolveUILayout(*slot.object, *layout, screenSize);
		if (!CanUpdate(slot) || !IsWorldVisible(slot.worldIndex)) {
			world.SuspendInput(input, slot.object->IsEnabled());
			continue;
		}
		if (!slot.object->IsEnabled()) {
			world.cursorCapturedButton_ = {};
			world.navigationCapturedButton_ = {};
			continue;
		}
		if (!navigationWorld) {
			navigationWorld = &world;
		}
		if (input.isCursorEnabled && !hoveredWorld && world.FindHovered2D(input.cursorPosition).IsValid()) {
			hoveredWorld = &world;
		}
		if (input.isCursorEnabled && input.isCursorPressed && !capturedWorld && world.IsValid(world.cursorCapturedButton_)) {
			capturedWorld = &world;
		}
	}
	const UIWorld* cursorWorld = capturedWorld ? capturedWorld : hoveredWorld;
	for (auto& slot : slots_) {
		if (auto* layout = slot.object ? slot.object->GetComponent<UILayoutComponent>() : nullptr) {
			if (!CanUpdate(slot) || !IsWorldVisible(slot.worldIndex)) {
				continue;
			}
			auto& world = layout->GetWorld();
			UIWorldInput worldInput = input;
			worldInput.isCursorEnabled = &world == cursorWorld;
			if (&world != navigationWorld) {
				worldInput.selectionChange = UISelectionChange::None;
				worldInput.isNavigationPressed = false;
			}
			world.UpdateInput(worldInput, slot.object->IsEnabled());
		}
	}
}

void GameObjectWorld::DrawUI() const {
	for (const auto index : drawOrder_) {
		const Slot& slot = slots_[index];
		if (!IsWorldVisible(slot.worldIndex) || !slot.object->IsEnabled()) {
			continue;
		}
		if (const auto* layout = slot.object->GetComponent<UILayoutComponent>()) {
			layout->GetWorld().Draw();
		}
	}
}

void GameObjectWorld::Draw3D() const {
	for (const auto index : drawOrder_) {
		const Slot& slot = slots_[index];
		if (!IsWorldVisible(slot.worldIndex) || !slot.object->IsEnabled()) {
			continue;
		}
		const GameObject& object = *slot.object;
		const Transform3D* transform = object.GetComponent<Transform3D>();
		if (!transform) {
			continue;
		}
		const ModelRenderer* renderer = object.GetComponent<ModelRenderer>();
		const PrimitiveRenderer3D* primitive = object.GetComponent<PrimitiveRenderer3D>();
		const bool hasModel = renderer && renderer->model.IsValid();
		if (!hasModel && !primitive) {
			continue;
		}
		const Matrix4x4 matrix = Math::MakeAffineMatrix(
			transform->scale,
			transform->rotation,
			transform->translation);
		if (hasModel) {
			renderer->model.Draw(matrix);
		}
		if (primitive) {
			std::visit([&](const auto& shape) { shape.Draw(matrix, primitive->color); }, primitive->shape);
		}
	}
}

void GameObjectWorld::Draw2D() const {
	for (const auto index : drawOrder_) {
		const Slot& slot = slots_[index];
		if (!IsWorldVisible(slot.worldIndex) || !slot.object->IsEnabled()) {
			continue;
		}
		const GameObject& object = *slot.object;
		const Transform2D* transform2D = object.GetComponent<Transform2D>();
		if (!transform2D) {
			continue;
		}
		const SpriteRenderer* spriteRenderer = object.GetComponent<SpriteRenderer>();
		if (spriteRenderer && spriteRenderer->texture.IsValid()) {
			const Vector2 textureSize{
				static_cast<float>(spriteRenderer->texture.GetWidth()),
				static_cast<float>(spriteRenderer->texture.GetHeight()),
			};
			const Vector2 size = textureSize * transform2D->scale;
			Sprite sprite(
				spriteRenderer->texture,
				transform2D->translation - size * spriteRenderer->pivot,
				size);
			sprite.rotation = transform2D->rotation;
			sprite.pivot = spriteRenderer->pivot;
			sprite.Draw();
		}
		if (const auto* primitive = object.GetComponent<PrimitiveRenderer2D>()) {
			DrawPrimitive2D(*primitive, *transform2D);
		}
	}
}
