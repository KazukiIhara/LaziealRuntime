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
		for (auto& worldPath : data.worldLayoutPaths) {
			worldPath = (directory / worldPath).lexically_normal();
		}
		const WorldLayout layout = LoadWorldLayouts(data.worldLayoutPaths);
		nextLevel->objects = CreateGameObjectWorld(layout, {});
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

LevelIoResult Framework::ResetLevelWorld(std::size_t index) {
	if (!level_ || index >= level_->data.worldLayoutPaths.size() || level_->objects.IsUpdatingNativeScripts()) {
		return { .message = "Cannot reset the selected World." };
	}
	const auto& path = level_->data.worldLayoutPaths[index];
	try {
		const auto layout = LoadWorldLayout(path);
		level_->objects.ReplaceWorld(index, CreateGameObjectWorld(layout, path.parent_path()));
		level_->objects.SyncColliders();
		return { .succeeded = true };
	} catch (const std::exception& error) {
		return { .message = GetPathText(path) + ": " + error.what() };
	}
}

const LevelData* Framework::GetLevelData() const {
	return level_ ? &level_->data : nullptr;
}

GameObjectWorld* Framework::GetLevelGameObjectWorld() {
	return level_ ? &level_->objects : nullptr;
}
