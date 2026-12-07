#include "LGF/LevelPlayer.h"

#include "Core/Framework/Framework.h"
#include "LevelRuntime.h"
#include "LGF/Graphics/DebugCamera3D.h"
#include "LGF/Graphics/DirectionalLight.h"
#include "LGF/Scene/SceneManager.h"

#include <Windows.h>
#include <shellapi.h>

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

#pragma comment(lib, "shell32.lib")

using namespace LGF;

namespace {

	std::filesystem::path GetLaunchLevel(const std::filesystem::path& initialLevel) {
		int argumentCount = 0;
		const std::unique_ptr<wchar_t*, decltype(&LocalFree)> arguments(
			CommandLineToArgvW(GetCommandLineW(), &argumentCount), LocalFree);
		if (!arguments) {
			return initialLevel;
		}
		for (int index = 1; index < argumentCount; ++index) {
			if (std::wstring_view(arguments.get()[index]) != L"--level") {
				continue;
			}
			if (index + 1 == argumentCount || arguments.get()[index + 1][0] == L'\0') {
				throw std::runtime_error("--level requires a level file.");
			}
			return arguments.get()[index + 1];
		}
		return initialLevel;
	}

}

struct LevelPlayer::Impl {
	using Manager = SceneManager<std::filesystem::path>;

	class LevelScene final : public Manager::Scene {
	public:
		LevelScene(const InitData& init, LevelPlayer& player) :
			Manager::Scene(init),
			player_(player) {
		}

		void Update() override {
			if (auto* world = GetLevelGameObjectWorld()) {
				world->UpdateNativeScripts(static_cast<float>(System::DeltaTime()), &player_);
			}
		}

		void Draw() const override {
			Detail::GetFramework().DrawLevel();
		}

	private:
		LevelPlayer& player_;
	};

	std::unique_ptr<Manager::Scene> LoadScene(const Manager::InitData& init, LevelPlayer& player) {
		auto scene = std::make_unique<LevelScene>(init, player);
		loadResult = SetLevelData(init.state);
		if (!loadResult) {
			// SceneManagerは生成に失敗した場合、現在のシーンを維持する。
			return {};
		}
		return scene;
	}

	Manager scenes;
	DebugCamera3D camera{ 8.5f };
	DirectionalLight light{ { -0.45f, -1.0f, 0.35f }, Color::White, 2.0f };
	LevelIoResult loadResult;
	std::vector<std::size_t> pendingWorldResets;
	std::optional<Font2D> errorFont;
};

LevelPlayer::LevelPlayer(const std::filesystem::path& initialLevel) :
	impl_(std::make_unique<Impl>()) {
	try {
		ChangeLevel(GetLaunchLevel(initialLevel));
	} catch (const std::exception& error) {
		impl_->loadResult = { .message = error.what() };
	}
}

LevelPlayer::~LevelPlayer() = default;

bool LevelPlayer::ChangeLevel(const std::filesystem::path& fileName) {
	try {
		if (fileName.empty()) {
			impl_->loadResult = { .message = "A level file is required." };
			return false;
		}
		const auto path = Detail::ResolveLevelPath(fileName);
		if (!impl_->scenes.HasScene(path)) {
			// SceneManagerが次回のUpdateで切り替えるときにレベルを読み込む。
			impl_->scenes.RegisterFactory(path, [this](const Impl::Manager::InitData& init) {
				return impl_->LoadScene(init, *this);
			});
		}
		if (!impl_->scenes.Change(path)) {
			return false;
		}
		impl_->pendingWorldResets.clear();
		return true;
	} catch (const std::exception& error) {
		impl_->loadResult = { .message = error.what() };
		return false;
	}
}

bool LevelPlayer::Reload() {
	const auto& current = impl_->scenes.GetCurrentState();
	return current && ChangeLevel(*current);
}

bool LevelPlayer::ResetLevel() {
	return Reload();
}

bool LevelPlayer::ResetWorld(std::size_t index) {
	const auto* level = GetLevelData();
	if (!level || index >= level->worldLayoutPaths.size() || impl_->scenes.IsChangePending()) {
		return false;
	}
	if (std::ranges::find(impl_->pendingWorldResets, index) == impl_->pendingWorldResets.end()) {
		impl_->pendingWorldResets.push_back(index);
	}
	return true;
}

bool LevelPlayer::SetWorldVisible(std::size_t index, bool visible) {
	auto* world = GetLevelGameObjectWorld();
	return world && world->SetWorldVisible(index, visible);
}

bool LevelPlayer::SetWorldPaused(std::size_t index, bool paused) {
	auto* world = GetLevelGameObjectWorld();
	return world && world->SetWorldPaused(index, paused);
}

void LevelPlayer::SetLevelPaused(bool paused) {
	if (auto* world = GetLevelGameObjectWorld()) {
		world->SetPaused(paused);
	}
}

void LevelPlayer::Update() {
	const auto resets = std::exchange(impl_->pendingWorldResets, {});
	if (!resets.empty()) {
		impl_->loadResult = { .succeeded = true };
		for (const auto index : resets) {
			auto result = Detail::GetFramework().ResetLevelWorld(index);
			if (!result && impl_->loadResult) {
				impl_->loadResult = std::move(result);
			}
		}
	}
	// スクリプトがカメラやライトを設定する前に、レベルの既定値を反映する。
	const auto* world = GetLevelGameObjectWorld();
	if (!world || !world->IsPaused()) {
		impl_->camera.Update();
	}
	impl_->camera.SetScene();
	impl_->light.SetScene();
	if (impl_->scenes.IsChangePending() || impl_->scenes.GetCurrentState()) {
		impl_->scenes.Update();
	}
}

void LevelPlayer::Draw() const {
	impl_->scenes.Draw();
	if (!impl_->loadResult.message.empty()) {
		if (!impl_->errorFont) {
			impl_->errorFont = Detail::LoadLevelFont();
		}
		impl_->errorFont->Draw(impl_->loadResult.message, { 20.0f, 20.0f }, { .color = Color::Red });
	}
}

const LevelIoResult& LevelPlayer::GetLoadResult() const {
	return impl_->loadResult;
}

bool NativeScriptContext::RequestLevelChange(const std::filesystem::path& fileName) const {
	return levelPlayer && levelPlayer->ChangeLevel(fileName);
}

bool NativeScriptContext::RequestLevelReload() const {
	return levelPlayer && levelPlayer->Reload();
}
