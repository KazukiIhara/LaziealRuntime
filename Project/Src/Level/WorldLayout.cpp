#include "LGF/WorldLayout.h"

#include "File/JsonFile.h"
#include "LevelRuntime.h"
#include "UI/UILayoutJson.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <limits>
#include <map>
#include <stdexcept>
#include <unordered_set>
#include <type_traits>

using namespace LGF;

namespace {

	using Json = nlohmann::json;
	constexpr int kWorldLayoutVersion = 2;

	void ValidateScriptIds(const std::vector<std::string>& scriptIds) {
		std::unordered_set<std::string_view> uniqueIds;
		for (const auto& id : scriptIds) {
			if (id.empty() || !uniqueIds.insert(id).second) {
				throw std::runtime_error("World layout ScriptIds must be nonempty and unique: " + id);
			}
		}
	}

	float ReadNumber(const Json& value) {
		if (!value.is_number()) {
			throw std::runtime_error("Component values must be numbers.");
		}
		const double number = value.get<double>();
		constexpr double maximum = std::numeric_limits<float>::max();
		if (!std::isfinite(number) || number < -maximum || number > maximum) {
			throw std::runtime_error("Component values must be finite floats.");
		}
		return static_cast<float>(number);
	}

	Vector3 ReadVector3(const Json& value) {
		if (!value.is_array() || value.size() != 3u) {
			throw std::runtime_error("Expected three numbers.");
		}
		return { ReadNumber(value[0]), ReadNumber(value[1]), ReadNumber(value[2]) };
	}

	Vector2 ReadVector2(const Json& value) {
		if (!value.is_array() || value.size() != 2u) {
			throw std::runtime_error("Expected two numbers.");
		}
		return { ReadNumber(value[0]), ReadNumber(value[1]) };
	}

	Vector4 ReadColor(const Json& value) {
		if (!value.is_array() || value.size() != 4u) {
			throw std::runtime_error("Expected four color components.");
		}
		return { ReadNumber(value[0]), ReadNumber(value[1]), ReadNumber(value[2]), ReadNumber(value[3]) };
	}

	std::filesystem::path ReadAssetPath(const Json& value) {
		const std::string path = value.get<std::string>();
		return std::filesystem::path(std::u8string(path.begin(), path.end()));
	}

	std::string WriteAssetPath(const std::filesystem::path& path) {
		const std::u8string text = path.generic_u8string();
		return std::string(reinterpret_cast<const char*>(text.data()), text.size());
	}

	Json WritePrimitiveRenderer3D(const PrimitiveRenderer3D& renderer) {
		const auto& [r, g, b, a] = renderer.color;
		Json value{ { "Type", "PrimitiveRenderer3D" }, { "Color", { r, g, b, a } } };
		std::visit([&](const auto& shape) {
			using T = std::decay_t<decltype(shape)>;
			if constexpr (std::is_same_v<T, Box3D>) {
				value["Shape"] = "Box";
				value["Size"] = { shape.width, shape.height, shape.depth };
			} else if constexpr (std::is_same_v<T, Sphere3D>) {
				value["Shape"] = "Sphere";
				value["Radius"] = shape.radius;
			} else {
				value["Shape"] = "Plane";
				value["Size"] = { shape.width, shape.height };
			}
		}, renderer.shape);
		return value;
	}

	Json WritePrimitiveRenderer2D(const PrimitiveRenderer2D& renderer) {
		const auto& [r, g, b, a] = renderer.color;
		Json value{ { "Type", "PrimitiveRenderer2D" }, { "Color", { r, g, b, a } } };
		if (const auto* rectangle = std::get_if<PrimitiveRenderer2D::Rectangle>(&renderer.shape)) {
			value["Shape"] = "Rectangle";
			value["Size"] = { rectangle->size.x, rectangle->size.y };
		} else {
			value["Shape"] = "Circle";
			value["Radius"] = std::get<PrimitiveRenderer2D::Circle>(renderer.shape).radius;
		}
		return value;
	}

	Json WriteComponent(const GameObjectComponentDesc& component) {
		return std::visit([](const auto& value) -> Json {
			using T = std::decay_t<decltype(value)>;
			if constexpr (std::is_same_v<T, Transform3D>) {
				const auto& [x, y, z, w] = value.rotation;
				return {
					{ "Type", "Transform3D" },
					{ "Position", { value.translation.x, value.translation.y, value.translation.z } },
					{ "Rotation", { x, y, z, w } },
					{ "Scale", { value.scale.x, value.scale.y, value.scale.z } },
				};
			} else if constexpr (std::is_same_v<T, Transform2D>) {
				return {
					{ "Type", "Transform2D" },
					{ "Position", { value.translation.x, value.translation.y } },
					{ "Rotation", value.rotation },
					{ "Scale", { value.scale.x, value.scale.y } },
				};
			} else if constexpr (std::is_same_v<T, ModelRendererDesc>) {
				return { { "Type", "ModelRenderer" }, { "Model", WriteAssetPath(value.modelPath) } };
			} else if constexpr (std::is_same_v<T, PrimitiveRenderer3D>) {
				return WritePrimitiveRenderer3D(value);
			} else if constexpr (std::is_same_v<T, PrimitiveRenderer2D>) {
				return WritePrimitiveRenderer2D(value);
			} else if constexpr (std::is_same_v<T, UILayout2D>) {
				Json layout = Internal::WriteUILayout(value);
				layout["Type"] = "UILayout";
				return layout;
			} else if constexpr (std::is_same_v<T, PointLightComponent>) {
				return {
					{ "Type", "PointLight" },
					{ "Color", { value.color.x, value.color.y, value.color.z } },
					{ "Intensity", value.intensity },
					{ "Range", value.range },
				};
			} else if constexpr (std::is_same_v<T, NativeScriptDesc>) {
				return { { "Type", "NativeScript" }, { "ScriptId", value.scriptId } };
			} else if constexpr (std::is_same_v<T, ColliderWorldDesc>) {
				return { { "Type", "ColliderWorld" }, { "Tags", value.tags } };
			} else if constexpr (std::is_same_v<T, Collider3D>) {
				const bool isBox = value.shape == Collider3D::Shape::Box;
				Json collider{
					{ "Type", "Collider3D" },
					{ "Shape", isBox ? "Box" : "Sphere" },
					{ "CenterOffset", { value.centerOffset.x, value.centerOffset.y, value.centerOffset.z } },
					{ "World", value.worldId },
					{ "Tag", value.tag },
					{ "TargetTags", value.targetTags },
				};
				if (isBox) {
					collider["Size"] = { value.size.x, value.size.y, value.size.z };
				} else {
					collider["Radius"] = value.radius;
				}
				return collider;
			} else if constexpr (std::is_same_v<T, Collider2D>) {
				const bool isBox = value.shape == Collider2D::Shape::Box;
				Json collider{
					{ "Type", "Collider2D" },
					{ "Shape", isBox ? "Box" : "Circle" },
					{ "CenterOffset", { value.centerOffset.x, value.centerOffset.y } },
					{ "World", value.worldId },
					{ "Tag", value.tag },
					{ "TargetTags", value.targetTags },
				};
				if (isBox) {
					collider["Size"] = { value.size.x, value.size.y };
				} else {
					collider["Radius"] = value.radius;
				}
				return collider;
			} else {
				return {
					{ "Type", "SpriteRenderer" },
					{ "Texture", WriteAssetPath(value.texturePath) },
					{ "Pivot", { value.pivot.x, value.pivot.y } },
				};
			}
		}, component);
	}

	Quaternion ReadRotation(const Json& value) {
		if (!value.is_array() || value.size() != 4u) {
			throw std::runtime_error("Rotation must be a quaternion with four numbers.");
		}
		const double x = ReadNumber(value[0]);
		const double y = ReadNumber(value[1]);
		const double z = ReadNumber(value[2]);
		const double w = ReadNumber(value[3]);
		const double length = std::sqrt(x * x + y * y + z * z + w * w);
		if (length == 0.0) {
			throw std::runtime_error("Rotation quaternion must be nonzero.");
		}
		return {
			static_cast<float>(x / length),
			static_cast<float>(y / length),
			static_cast<float>(z / length),
			static_cast<float>(w / length),
		};
	}

	PrimitiveRenderer3D ReadPrimitiveRenderer3D(const Json& value) {
		PrimitiveRenderer3D renderer;
		const std::string shape = value.at("Shape").get<std::string>();
		if (shape == "Box") {
			const Vector3 size = ReadVector3(value.at("Size"));
			renderer.shape.emplace<Box3D>(size.x, size.y, size.z);
		} else if (shape == "Sphere") {
			renderer.shape.emplace<Sphere3D>(ReadNumber(value.at("Radius")));
		} else if (shape == "Plane") {
			const Vector2 size = ReadVector2(value.at("Size"));
			renderer.shape.emplace<Plane3D>(size.x, size.y);
		} else {
			throw std::runtime_error("Unknown primitive shape: " + shape);
		}
		if (value.contains("Color")) {
			renderer.color = ReadColor(value.at("Color"));
		}
		return renderer;
	}

	PrimitiveRenderer2D ReadPrimitiveRenderer2D(const Json& value) {
		PrimitiveRenderer2D renderer;
		const std::string shape = value.at("Shape").get<std::string>();
		if (shape == "Rectangle") {
			renderer.shape = PrimitiveRenderer2D::Rectangle{ .size = ReadVector2(value.at("Size")) };
		} else if (shape == "Circle") {
			renderer.shape = PrimitiveRenderer2D::Circle{ .radius = ReadNumber(value.at("Radius")) };
		} else {
			throw std::runtime_error("Unknown 2D primitive shape: " + shape);
		}
		if (value.contains("Color")) {
			renderer.color = ReadColor(value.at("Color"));
		}
		return renderer;
	}

	Collider3D ReadCollider3D(const Json& value) {
		Collider3D collider;
		const std::string shape = value.at("Shape").get<std::string>();
		if (shape == "Box") {
			collider.size = ReadVector3(value.at("Size"));
		} else if (shape == "Sphere") {
			collider.shape = Collider3D::Shape::Sphere;
			collider.radius = ReadNumber(value.at("Radius"));
		} else {
			throw std::runtime_error("Unknown collider shape: " + shape);
		}
		if (value.contains("CenterOffset")) {
			collider.centerOffset = ReadVector3(value.at("CenterOffset"));
		}
		collider.worldId = value.value("World", std::string{});
		collider.tag = value.value("Tag", collider.tag);
		collider.targetTags = value.value("TargetTags", collider.targetTags);
		return collider;
	}

	Collider2D ReadCollider2D(const Json& value) {
		Collider2D collider;
		const std::string shape = value.at("Shape").get<std::string>();
		if (shape == "Box") {
			collider.size = ReadVector2(value.at("Size"));
		} else if (shape == "Circle") {
			collider.shape = Collider2D::Shape::Circle;
			collider.radius = ReadNumber(value.at("Radius"));
		} else {
			throw std::runtime_error("Unknown Collider2D shape: " + shape);
		}
		if (value.contains("CenterOffset")) {
			collider.centerOffset = ReadVector2(value.at("CenterOffset"));
		}
		collider.worldId = value.value("World", std::string{});
		collider.tag = value.value("Tag", collider.tag);
		collider.targetTags = value.value("TargetTags", collider.targetTags);
		return collider;
	}

	GameObjectComponentDesc ReadComponent(const Json& value) {
		const std::string type = value.at("Type").get<std::string>();
		if (type == "UILayout") {
			return Internal::ReadUILayout(value);
		}
		if (type == "Transform3D") {
			Transform3D transform{};
			if (value.contains("Position")) {
				transform.translation = ReadVector3(value.at("Position"));
			}
			if (value.contains("Rotation")) {
				transform.rotation = ReadRotation(value.at("Rotation"));
			}
			if (value.contains("Scale")) {
				transform.scale = ReadVector3(value.at("Scale"));
			}
			return transform;
		}
		if (type == "ModelRenderer") {
			return ModelRendererDesc{ ReadAssetPath(value.at("Model")) };
		}
		if (type == "PrimitiveRenderer3D") {
			return ReadPrimitiveRenderer3D(value);
		}
		if (type == "PrimitiveRenderer2D") {
			return ReadPrimitiveRenderer2D(value);
		}
		if (type == "PointLight") {
			PointLightComponent light;
			if (value.contains("Color")) {
				light.color = ReadVector3(value.at("Color"));
			}
			if (value.contains("Intensity")) {
				light.intensity = ReadNumber(value.at("Intensity"));
			}
			if (value.contains("Range")) {
				light.range = ReadNumber(value.at("Range"));
			}
			return light;
		}
		if (type == "ColliderWorld") {
			return ColliderWorldDesc{ .tags = value.value("Tags", Collision::CollisionTagList{}) };
		}
		if (type == "NativeScript") {
			return NativeScriptDesc{ .scriptId = value.at("ScriptId").get<std::string>() };
		}
		if (type == "Collider3D") {
			return ReadCollider3D(value);
		}
		if (type == "Collider2D") {
			return ReadCollider2D(value);
		}
		if (type == "Transform2D") {
			Transform2D transform{};
			if (value.contains("Position")) {
				transform.translation = ReadVector2(value.at("Position"));
			}
			if (value.contains("Rotation")) {
				transform.rotation = ReadNumber(value.at("Rotation"));
			}
			if (value.contains("Scale")) {
				transform.scale = ReadVector2(value.at("Scale"));
			}
			return transform;
		}
		if (type == "SpriteRenderer") {
			SpriteRendererDesc renderer{ .texturePath = ReadAssetPath(value.at("Texture")) };
			if (value.contains("Pivot")) {
				renderer.pivot = ReadVector2(value.at("Pivot"));
			}
			return renderer;
		}
		throw std::runtime_error("Unknown GameObject component: " + type);
	}

	bool IsPositive(float value) {
		return std::isfinite(value) && value > 0.0f;
	}

	bool HasPositiveSize(const PrimitiveRenderer3D& renderer) {
		return std::visit([](const auto& shape) {
			using T = std::decay_t<decltype(shape)>;
			if constexpr (std::is_same_v<T, Box3D>) {
				return IsPositive(shape.width) && IsPositive(shape.height) && IsPositive(shape.depth);
			} else if constexpr (std::is_same_v<T, Sphere3D>) {
				return IsPositive(shape.radius);
			} else {
				return IsPositive(shape.width) && IsPositive(shape.height);
			}
		}, renderer.shape);
	}

	bool HasPositiveSize(const PrimitiveRenderer2D& renderer) {
		if (const auto* rectangle = std::get_if<PrimitiveRenderer2D::Rectangle>(&renderer.shape)) {
			return IsPositive(rectangle->size.x) && IsPositive(rectangle->size.y);
		}
		return IsPositive(std::get<PrimitiveRenderer2D::Circle>(renderer.shape).radius);
	}

	void MigrateColliderWorlds(WorldLayout& layout, std::map<std::string, ColliderWorldDesc>& worlds) {
		if (worlds.empty()) {
			return;
		}
		std::map<std::string, std::string> ids;
		for (auto& [name, world] : worlds) {
			std::string id = name;
			for (std::size_t suffix = 2u; std::ranges::find(layout.objects, id, &GameObjectDesc::id) != layout.objects.end(); ++suffix) {
				id = name + std::to_string(suffix);
			}
			ids.emplace(name, id);
			GameObjectDesc owner{ .id = std::move(id), .name = name };
			owner.components.emplace_back(std::move(world));
			layout.objects.push_back(std::move(owner));
		}
		for (auto& object : layout.objects) {
			for (auto& component : object.components) {
				if (auto* collider = std::get_if<Collider3D>(&component)) {
					const auto id = ids.find(collider->worldId);
					if (id != ids.end()) {
						collider->worldId = id->second;
					}
				}
			}
		}
	}

	void ValidateColliderWorld(const std::map<std::string_view, const ColliderWorldDesc*>& worlds,
		const std::string& objectId, const char* componentName, const auto& collider) {
		const auto target = worlds.find(collider.worldId);
		if (target == worlds.end()) {
			throw std::runtime_error(std::string(componentName) + " requires a GameObject with ColliderWorld: " + objectId);
		}
		const auto& targetWorld = *target->second;
		if (!targetWorld.HasTag(collider.tag) ||
			std::ranges::any_of(collider.targetTags, [&](const auto& tag) { return !targetWorld.HasTag(tag); })) {
			throw std::runtime_error(std::string(componentName) + " tags must be registered in ColliderWorld " + collider.worldId + ": " + objectId);
		}
	}

	void ValidateWorldLayout(const WorldLayout& layout) {
		std::unordered_set<std::string_view> ids;
		std::map<std::string_view, const ColliderWorldDesc*> worlds;
		for (const GameObjectDesc& object : layout.objects) {
			if (object.id.empty() || !ids.emplace(object.id).second) {
				throw std::runtime_error("GameObject IDs must be nonempty and unique: " + object.id);
			}
			for (const auto& component : object.components) {
				if (const auto* world = std::get_if<ColliderWorldDesc>(&component)) {
					worlds.emplace(object.id, world);
				}
			}
		}
		for (const GameObjectDesc& object : layout.objects) {
			std::array<bool, std::variant_size_v<GameObjectComponentDesc>> hasComponent{};
			bool hasTransform3D = false;
			bool hasTransform2D = false;
			bool hasModelRenderer = false;
			bool hasPrimitiveRenderer3D = false;
			bool hasPrimitiveRenderer2D = false;
			bool hasPointLight = false;
			bool hasCollider3D = false;
			bool hasCollider2D = false;
			bool hasSpriteRenderer = false;
			for (const GameObjectComponentDesc& component : object.components) {
				if (component.valueless_by_exception()) {
					throw std::runtime_error("Invalid GameObject component: " + object.id);
				}
				if (hasComponent[component.index()]) {
					throw std::runtime_error("Duplicate GameObject component: " + object.id);
				}
				hasComponent[component.index()] = true;
				if (const auto* model = std::get_if<ModelRendererDesc>(&component)) {
					hasModelRenderer = true;
					if (model->modelPath.empty()) {
						throw std::runtime_error("ModelRenderer requires a model path: " + object.id);
					}
				} else if (const auto* primitive = std::get_if<PrimitiveRenderer3D>(&component)) {
					hasPrimitiveRenderer3D = true;
					if (!HasPositiveSize(*primitive)) {
						throw std::runtime_error("PrimitiveRenderer3D dimensions must be positive and finite: " + object.id);
					}
				} else if (const auto* primitive2D = std::get_if<PrimitiveRenderer2D>(&component)) {
					hasPrimitiveRenderer2D = true;
					if (!HasPositiveSize(*primitive2D)) {
						throw std::runtime_error("PrimitiveRenderer2D dimensions must be positive and finite: " + object.id);
					}
				} else if (const auto* light = std::get_if<PointLightComponent>(&component)) {
					hasPointLight = true;
					if (!std::isfinite(light->intensity) || light->intensity < 0.0f || !IsPositive(light->range)) {
						throw std::runtime_error("PointLight requires nonnegative intensity and positive range: " + object.id);
					}
				} else if (const auto* script = std::get_if<NativeScriptDesc>(&component)) {
					if (script->scriptId.empty()) {
						throw std::runtime_error("NativeScript requires a ScriptId: " + object.id);
					}
				} else if (const auto* world = std::get_if<ColliderWorldDesc>(&component)) {
					std::unordered_set<std::string_view> tags{ "Default" };
					for (const auto& tag : world->tags) {
						if (tag.empty() || !tags.emplace(tag).second) {
							throw std::runtime_error("ColliderWorld tags must be nonempty and unique: " + object.id + " / " + tag);
						}
					}
				} else if (const auto* collider = std::get_if<Collider3D>(&component)) {
					hasCollider3D = true;
					const bool validSize = collider->shape == Collider3D::Shape::Box
						? IsPositive(collider->size.x) && IsPositive(collider->size.y) && IsPositive(collider->size.z)
						: collider->shape == Collider3D::Shape::Sphere && IsPositive(collider->radius);
					if (!validSize) {
						throw std::runtime_error("Collider3D dimensions must be positive and finite: " + object.id);
					}
					ValidateColliderWorld(worlds, object.id, "Collider3D", *collider);
				} else if (const auto* collider2D = std::get_if<Collider2D>(&component)) {
					hasCollider2D = true;
					const bool validSize = collider2D->shape == Collider2D::Shape::Box
						? IsPositive(collider2D->size.x) && IsPositive(collider2D->size.y)
						: collider2D->shape == Collider2D::Shape::Circle && IsPositive(collider2D->radius);
					if (!validSize) {
						throw std::runtime_error("Collider2D dimensions must be positive and finite: " + object.id);
					}
					ValidateColliderWorld(worlds, object.id, "Collider2D", *collider2D);
				} else if (const auto* sprite = std::get_if<SpriteRendererDesc>(&component)) {
					hasSpriteRenderer = true;
					if (sprite->texturePath.empty()) {
						throw std::runtime_error("SpriteRenderer requires a texture path: " + object.id);
					}
					const Vector2& pivot = sprite->pivot;
					if (!(pivot.x >= 0.0f && pivot.x <= 1.0f && pivot.y >= 0.0f && pivot.y <= 1.0f)) {
						throw std::runtime_error("SpriteRenderer Pivot must be between zero and one: " + object.id);
					}
				} else if (std::holds_alternative<Transform3D>(component)) {
					hasTransform3D = true;
				} else if (std::holds_alternative<Transform2D>(component)) {
					hasTransform2D = true;
				}
			}

			if (hasModelRenderer && !hasTransform3D) {
				throw std::runtime_error("ModelRenderer requires Transform3D: " + object.id);
			}
			if (hasPrimitiveRenderer3D && !hasTransform3D) {
				throw std::runtime_error("PrimitiveRenderer3D requires Transform3D: " + object.id);
			}
			if (hasPrimitiveRenderer2D && !hasTransform2D) {
				throw std::runtime_error("PrimitiveRenderer2D requires Transform2D: " + object.id);
			}
			if (hasPointLight && !hasTransform3D) {
				throw std::runtime_error("PointLight requires Transform3D: " + object.id);
			}
			if (hasCollider3D && !hasTransform3D) {
				throw std::runtime_error("Collider3D requires Transform3D: " + object.id);
			}
			if (hasCollider2D && !hasTransform2D) {
				throw std::runtime_error("Collider2D requires Transform2D: " + object.id);
			}
			if (hasSpriteRenderer && !hasTransform2D) {
				throw std::runtime_error("SpriteRenderer requires Transform2D: " + object.id);
			}
		}
	}

}

bool ColliderWorldDesc::HasTag(std::string_view tag) const {
	return tag == "Default" || std::ranges::find(tags, tag) != tags.end();
}

WorldLayout LGF::LoadWorldLayout(const std::filesystem::path& filePath) {
	std::ifstream file(filePath, std::ios::binary);
	if (!file) {
		throw std::runtime_error("Failed to open the world layout.");
	}
	const Json root = Json::parse(file);
	if (root.value("Type", std::string("WorldLayout")) != "WorldLayout") {
		throw std::runtime_error("Expected a WorldLayout document.");
	}
	const Json& version = root.at("Version");
	if (!version.is_number_integer() || (version != 1 && version != kWorldLayoutVersion)) {
		throw std::runtime_error("Unsupported world layout version.");
	}
	const Json& objects = root.at("Objects");
	if (!objects.is_array()) {
		throw std::runtime_error("World layout Objects must be an array.");
	}

	WorldLayout layout;
	layout.scriptIds = root.value("ScriptIds", std::vector<std::string>{});
	ValidateScriptIds(layout.scriptIds);
	const bool hasLegacyWorlds = version == 1 && root.contains("ColliderWorlds");
	std::map<std::string, ColliderWorldDesc> legacyWorlds;
	if (hasLegacyWorlds) {
		const Json& worlds = root.at("ColliderWorlds");
		if (!worlds.is_array()) {
			throw std::runtime_error("ColliderWorlds must be an array.");
		}
		for (const Json& world : worlds) {
			const std::string name = world.at("Name").get<std::string>();
			if (name.empty() || !legacyWorlds.emplace(name, ColliderWorldDesc{ .tags = world.value("Tags", Collision::CollisionTagList{}) }).second) {
				throw std::runtime_error("ColliderWorld names must be nonempty and unique: " + name);
			}
		}
	}
	layout.objects.reserve(objects.size());
	for (const Json& value : objects) {
		GameObjectDesc object{
			.id = value.at("Id").get<std::string>(),
			.name = value.value("Name", std::string{}),
			.isEnabled = value.value("Enabled", true),
		};
		const Json& components = value.at("Components");
		if (!components.is_array()) {
			throw std::runtime_error("GameObject Components must be an array: " + object.id);
		}
		for (const Json& component : components) {
			auto description = ReadComponent(component);
			if (auto* collider = std::get_if<Collider3D>(&description);
				collider && version == 1 && !hasLegacyWorlds && !component.contains("World")) {
				// 以前の形式では、Collider3Dはレベル内の共通ワールドに登録されていた。
				collider->worldId = "Default";
				auto& legacyWorld = legacyWorlds[collider->worldId];
				if (!legacyWorld.HasTag(collider->tag)) {
					legacyWorld.tags.push_back(collider->tag);
				}
				for (const auto& tag : collider->targetTags) {
					if (!legacyWorld.HasTag(tag)) {
						legacyWorld.tags.push_back(tag);
					}
				}
			}
			object.components.push_back(std::move(description));
		}
		layout.objects.push_back(std::move(object));
	}
	MigrateColliderWorlds(layout, legacyWorlds);
	ValidateWorldLayout(layout);
	return layout;
}

WorldLayout LGF::LoadWorldLayouts(const std::vector<std::filesystem::path>& filePaths) {
	WorldLayout combined;
	combined.worldCount = filePaths.size();
	std::unordered_set<std::string> objectIds;
	std::unordered_set<std::string> scriptIds;
	for (std::size_t index = 0u; index < filePaths.size(); ++index) {
		const auto& filePath = filePaths[index];
		try {
			auto layout = LoadWorldLayout(filePath);
			const auto directory = std::filesystem::absolute(filePath).parent_path();
			for (auto& id : layout.scriptIds) {
				if (scriptIds.insert(id).second) {
					combined.scriptIds.push_back(std::move(id));
				}
			}
			for (auto& object : layout.objects) {
				if (!objectIds.insert(object.id).second) {
					throw std::runtime_error("Duplicate GameObject ID across World layouts: " + object.id);
				}
				for (auto& component : object.components) {
					if (auto* model = std::get_if<ModelRendererDesc>(&component)) {
						model->modelPath = (directory / model->modelPath).lexically_normal();
					} else if (auto* sprite = std::get_if<SpriteRendererDesc>(&component)) {
						sprite->texturePath = (directory / sprite->texturePath).lexically_normal();
					} else if (auto* ui = std::get_if<UILayout2D>(&component)) {
						for (auto& element : ui->elements) {
							if (!element.texturePath.empty()) {
								const std::u8string texture(element.texturePath.begin(), element.texturePath.end());
								element.texturePath = WriteAssetPath((directory / std::filesystem::path(texture)).lexically_normal());
							}
						}
					}
				}
				object.worldIndex = index;
				combined.objects.push_back(std::move(object));
			}
		} catch (const std::exception& error) {
			throw std::runtime_error(WriteAssetPath(filePath) + ": " + error.what());
		}
	}
	return combined;
}

void LGF::SaveWorldLayout(const std::filesystem::path& filePath, const WorldLayout& layout) {
	ValidateWorldLayout(layout);
	ValidateScriptIds(layout.scriptIds);
	Json objects = Json::array();
	for (const GameObjectDesc& object : layout.objects) {
		Json components = Json::array();
		for (const GameObjectComponentDesc& component : object.components) {
			Json value = WriteComponent(component);
			// 読み込みと同じ数値の制約を適用してからファイルを置き換える。
			ReadComponent(value);
			components.push_back(std::move(value));
		}
		objects.push_back({
			{ "Id", object.id },
			{ "Name", object.name },
			{ "Enabled", object.isEnabled },
			{ "Components", std::move(components) },
		});
	}
	Json root{
		{ "Type", "WorldLayout" },
		{ "Version", kWorldLayoutVersion },
		{ "Objects", std::move(objects) },
	};
	if (!layout.scriptIds.empty()) {
		root["ScriptIds"] = layout.scriptIds;
	}
	Internal::WriteJsonFile(filePath, root.dump(2));
}

GameObjectWorld LGF::CreateGameObjectWorld(const WorldLayout& layout, const std::filesystem::path& assetDirectory, WorldLayoutMode mode, const Font2D* uiFont) {
	ValidateWorldLayout(layout);
	GameObjectWorld world(layout.worldCount);
	std::optional<Font2D> defaultFont;
	for (const GameObjectDesc& desc : layout.objects) {
		GameObject* object = world.Get(world.Add(desc.id, desc.name, desc.isEnabled, desc.worldIndex));
		if (!object) {
			throw std::runtime_error("Failed to add GameObject: " + desc.id);
		}
		for (const GameObjectComponentDesc& component : desc.components) {
			if (const auto* transform3D = std::get_if<Transform3D>(&component)) {
				object->SetComponent(*transform3D);
			} else if (const auto* transform2D = std::get_if<Transform2D>(&component)) {
				object->SetComponent(*transform2D);
			} else if (const auto* renderer = std::get_if<ModelRendererDesc>(&component)) {
				const auto modelPath = (assetDirectory / renderer->modelPath).lexically_normal();
				try {
					Model model(modelPath);
					if (!model.IsValid()) {
						throw std::runtime_error("The model is invalid.");
					}
					object->SetComponent(ModelRenderer{ model });
				} catch (const std::exception& error) {
					throw std::runtime_error("Failed to load the model for " + desc.id + ": " + error.what());
				}
			} else if (const auto* sprite = std::get_if<SpriteRendererDesc>(&component)) {
				const auto texturePath = (assetDirectory / sprite->texturePath).lexically_normal();
				try {
					object->SetComponent(SpriteRenderer{
						.texture = Texture(texturePath, TextureLoadDesc::Color()),
						.pivot = sprite->pivot,
					});
				} catch (const std::exception& error) {
					throw std::runtime_error("Failed to load the sprite for " + desc.id + ": " + error.what());
				}
			} else if (const auto* primitive = std::get_if<PrimitiveRenderer3D>(&component)) {
				object->SetComponent(*primitive);
			} else if (const auto* primitive2D = std::get_if<PrimitiveRenderer2D>(&component)) {
				object->SetComponent(*primitive2D);
			} else if (const auto* ui = std::get_if<UILayout2D>(&component)) {
				try {
					if (!uiFont) {
						defaultFont = Detail::LoadLevelFont();
						uiFont = &*defaultFont;
					}
					object->SetComponent(UILayoutComponent{ *ui, *uiFont, assetDirectory });
				} catch (const std::exception& error) {
					throw std::runtime_error("Failed to load the UI layout for " + desc.id + ": " + error.what());
				}
			} else if (const auto* light = std::get_if<PointLightComponent>(&component)) {
				object->SetComponent(*light);
			} else if (const auto* colliderWorld = std::get_if<ColliderWorldDesc>(&component)) {
				object->SetComponent(ColliderWorldComponent{ colliderWorld->tags });
			} else if (const auto* collider = std::get_if<Collider3D>(&component)) {
				object->SetComponent(*collider);
			} else if (const auto* collider2D = std::get_if<Collider2D>(&component)) {
				object->SetComponent(*collider2D);
			}
		}
	}
	world.SyncColliders();
	if (mode == WorldLayoutMode::Game) {
		for (const auto& object : layout.objects) {
			for (const auto& component : object.components) {
				if (const auto* script = std::get_if<NativeScriptDesc>(&component)) {
					world.AttachNativeScript(world.FindHandle(object.id), script->scriptId);
				}
			}
		}
	}
	return world;
}
