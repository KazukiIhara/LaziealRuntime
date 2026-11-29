#include "LGF/GameObject.h"
#include "LGF/Graphics/Graphics3D.h"
#include "LGF/Graphics/PointLight.h"
#include "LGF/Graphics/Sprite.h"

#include <algorithm>
#include <atomic>
#include <cmath>

using namespace LGF;

namespace {

	// レベルの入れ替えや別のWorldでも、古いハンドルが新しい個体を指さないようにする。
	std::atomic_uint64_t g_nextGeneration{ 1u };

}

ColliderWorldComponent::ColliderWorldComponent(const Collision::CollisionTagList& tags)
	: world_(std::make_shared<Collision::ColliderWorld>()) {
	world_->RegisterTags(tags);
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

ObjectHandle GameObjectWorld::Add(std::string id, std::string name, bool enabled) {
	const bool append = freeSlots_.empty();
	if (id.empty() || handles_.contains(id) || (append && slots_.size() >= ObjectHandle::InvalidIndex)) {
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

	Slot slot{ std::move(object), handle.generation };
	if (append) {
		try {
			slots_.push_back(std::move(slot));
		} catch (...) {
			handles_.erase(entry);
			throw;
		}
	} else {
		slots_[handle.index] = std::move(slot);
		freeSlots_.pop_back();
	}
	return handle;
}

bool GameObjectWorld::Remove(ObjectHandle handle) {
	const GameObject* object = Get(handle);
	if (!object) {
		return false;
	}
	freeSlots_.push_back(handle.index);
	handles_.erase(object->GetId());
	Slot& slot = slots_[handle.index];
	RemoveCollider(slot);
	slot.object.reset();
	return true;
}

ObjectHandle GameObjectWorld::Find(std::string_view id) const {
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

const Collision::ColliderWorld* GameObjectWorld::GetColliderWorld(std::string_view objectId) const {
	const GameObject* object = Get(Find(objectId));
	const auto* world = object ? object->GetComponent<ColliderWorldComponent>() : nullptr;
	return world ? world->world_.get() : nullptr;
}

void GameObjectWorld::RemoveCollider(Slot& slot) {
	if (slot.collider) {
		if (auto world = slot.collider->world.lock()) {
			world->Remove(slot.collider->handle);
		}
		slot.collider.reset();
	}
}

void GameObjectWorld::SyncColliders() {
	for (std::size_t index = 0u; index < slots_.size(); ++index) {
		Slot& slot = slots_[index];
		if (!slot.object) {
			continue;
		}
		const GameObject& object = *slot.object;
		const Transform3D* transform = object.GetComponent<Transform3D>();
		const Collider3D* collider = object.GetComponent<Collider3D>();
		if (!transform || !collider) {
			RemoveCollider(slot);
			continue;
		}
		const GameObject* owner = Get(Find(collider->worldId));
		const auto* component = owner ? owner->GetComponent<ColliderWorldComponent>() : nullptr;
		auto* world = component ? component->world_.get() : nullptr;
		if (!world) {
			RemoveCollider(slot);
			continue;
		}
		if (slot.collider && slot.collider->world.lock().get() != world) {
			RemoveCollider(slot);
		}
		const bool enabled = object.IsEnabled() && owner->IsEnabled();
		const Collision::ColliderShape shape = collider->GetWorldShape(*transform);
		if (!slot.collider) {
			ColliderBinding binding{ .world = component->world_, .tag = collider->tag, .targetTags = collider->targetTags };
			binding.handle = world->Add(shape, {
				.tag = binding.tag,
				.targetTags = binding.targetTags,
				.objectHandle = { static_cast<uint32_t>(index), slot.generation },
				.enabled = enabled,
			});
			if (binding.handle.IsValid()) {
				slot.collider = std::move(binding);
			}
			continue;
		}
		ColliderBinding& binding = *slot.collider;
		bool valid = true;
		if (binding.tag != collider->tag) {
			valid = world->SetTag(binding.handle, collider->tag);
			if (valid) {
				binding.tag = collider->tag;
			}
		}
		if (binding.targetTags != collider->targetTags) {
			if (world->SetTargetTags(binding.handle, collider->targetTags)) {
				binding.targetTags = collider->targetTags;
			} else {
				valid = false;
			}
		}
		world->SetShape(binding.handle, shape);
		world->SetEnabled(binding.handle, valid && enabled);
	}
}

void GameObjectWorld::StepCollisions() {
	SyncColliders();
	for (const Slot& slot : slots_) {
		const auto* world = slot.object ? slot.object->GetComponent<ColliderWorldComponent>() : nullptr;
		if (world && world->world_) {
			world->world_->Step();
		}
	}
}

Collision::ColliderHandle GameObjectWorld::GetColliderHandle(ObjectHandle handle) const {
	if (Get(handle)) {
		const auto& collider = slots_[handle.index].collider;
		if (collider && !collider->world.expired()) {
			return collider->handle;
		}
	}
	return {};
}

Collision::ColliderEvents GameObjectWorld::GetCollisionEvents(ObjectHandle handle) const {
	if (!Get(handle) || !slots_[handle.index].collider) {
		return {};
	}
	const ColliderBinding& binding = *slots_[handle.index].collider;
	const auto world = binding.world.lock();
	return world ? world->GetEvents(binding.handle) : Collision::ColliderEvents{};
}

void GameObjectWorld::SetSceneLights() const {
	for (const Slot& slot : slots_) {
		if (!slot.object || !slot.object->IsEnabled()) {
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
}

void GameObjectWorld::Draw3D() const {
	for (const Slot& slot : slots_) {
		if (!slot.object || !slot.object->IsEnabled()) {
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
	for (const Slot& slot : slots_) {
		if (!slot.object || !slot.object->IsEnabled()) {
			continue;
		}
		const GameObject& object = *slot.object;
		const Transform2D* transform2D = object.GetComponent<Transform2D>();
		const SpriteRenderer* spriteRenderer = object.GetComponent<SpriteRenderer>();
		if (transform2D && spriteRenderer && spriteRenderer->texture.IsValid()) {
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
	}
}
