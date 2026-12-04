#include "LevelRuntime.h"

#include "Core/Framework/Framework.h"
#include "LGF/WorldLayout.h"

#include <Windows.h>

#include <array>
#include <memory>
#include <stdexcept>
#include <utility>

using namespace LGF;

namespace {

	constexpr std::string_view kDefaultLevelDirectory = "Assets/LevelDatas";

	std::string GetPathText(const std::filesystem::path& path) {
		const auto text = path.generic_u8string();
		return std::string(reinterpret_cast<const char*>(text.data()), text.size());
	}

	std::filesystem::path ResolveReference(const std::filesystem::path& reference, const std::filesystem::path& directory) {
		return reference.empty() ? std::filesystem::path{} : (directory / reference).lexically_normal();
	}

}

std::filesystem::path LGF::Detail::ResolveLevelPath(const std::filesystem::path& fileName) {
	return std::filesystem::absolute(std::filesystem::path(kDefaultLevelDirectory) / fileName).lexically_normal();
}

Font2D LGF::Detail::LoadLevelFont() {
	const std::filesystem::path projectFont = "Assets/Fonts/NotoSansJP/NotoSansJP-wght.ttf";
	if (std::filesystem::is_regular_file(projectFont)) {
		return Font2D(projectFont, 22u);
	}
	std::array<wchar_t, MAX_PATH> windowsDirectory{};
	const UINT length = GetWindowsDirectoryW(windowsDirectory.data(), static_cast<UINT>(windowsDirectory.size()));
	if (length == 0u || length >= windowsDirectory.size()) {
		return {};
	}
	return Font2D(std::filesystem::path(windowsDirectory.data()) / "Fonts/segoeui.ttf", 22u);
}

LevelIoResult Framework::SetLevelData(const std::filesystem::path& fileName) {
	if (level_ && level_->objects.IsUpdatingNativeScripts()) {
		return { .message = "Change the level after updating NativeScripts." };
	}
	try {
		const std::filesystem::path filePath = Detail::ResolveLevelPath(fileName);
		auto nextLevel = std::make_unique<Detail::LevelRuntime>();
		const LevelIoResult result = LoadLevelData(filePath, nextLevel->data);
		if (!result) {
			return result;
		}
		const std::filesystem::path directory = filePath.parent_path();
		LevelData& data = nextLevel->data;
		data.uiLayoutPath = ResolveReference(data.uiLayoutPath, directory);
		data.worldLayoutPath = ResolveReference(data.worldLayoutPath, directory);
		if (!data.worldLayoutPath.empty() && !std::filesystem::is_regular_file(data.worldLayoutPath)) {
			return { .message = "World layout file was not found: " + GetPathText(data.worldLayoutPath) };
		}
		if (!data.worldLayoutPath.empty()) {
			const WorldLayout layout = LoadWorldLayout(data.worldLayoutPath);
			nextLevel->objects = CreateGameObjectWorld(layout, data.worldLayoutPath.parent_path());
		}
		if (!data.uiLayoutPath.empty()) {
			const UILayout2D layout = LoadUILayout2D(data.uiLayoutPath);
			// Level.UIで指定した既存のUIも、World内の画面UIとして扱う。
			std::string id = "LevelUI";
			for (std::size_t suffix = 2u; nextLevel->objects.Find(id); ++suffix) {
				id = "LevelUI" + std::to_string(suffix);
			}
			nextLevel->legacyUI = nextLevel->objects.Add(id);
			auto* object = nextLevel->objects.Get(nextLevel->legacyUI);
			if (!object) {
				throw std::runtime_error("Failed to add GameObject: " + id);
			}
			object->SetComponent(UILayoutComponent{ layout, Detail::LoadLevelFont(), data.uiLayoutPath.parent_path() });
		}
		nextLevel->objects.UpdateUI({ .isCursorEnabled = false });
		level_ = std::move(nextLevel);
		return { .succeeded = true };
	} catch (const std::exception& error) {
		return { .message = GetPathText(fileName) + ": " + error.what() };
	}
}

void Framework::ClearLevelData() {
	if (level_ && level_->objects.IsUpdatingNativeScripts()) {
		throw std::logic_error("Clear the level after updating NativeScripts.");
	}
	level_.reset();
}

const LevelData* Framework::GetLevelData() const {
	return level_ ? &level_->data : nullptr;
}

UIWorld* Framework::GetLevelUIWorld() {
	auto* object = level_ ? level_->objects.Get(level_->legacyUI) : nullptr;
	auto* ui = object ? object->GetComponent<UILayoutComponent>() : nullptr;
	return ui ? &ui->GetWorld() : nullptr;
}

UIHandle Framework::FindLevelUIElement(std::string_view id) const {
	const auto* object = level_ ? level_->objects.Get(level_->legacyUI) : nullptr;
	const auto* ui = object ? object->GetComponent<UILayoutComponent>() : nullptr;
	return ui ? ui->FindElement(id) : UIHandle{};
}

GameObjectWorld* Framework::GetLevelGameObjectWorld() {
	return level_ ? &level_->objects : nullptr;
}
