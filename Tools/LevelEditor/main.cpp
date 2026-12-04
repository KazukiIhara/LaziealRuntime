#include <Windows.h>
#include <ShlObj.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <LGF/Level.h>
#include <LGF/Runtime.h>
#include <LGF/System.h>

#include <imgui.h>
#include <ImGuizmo.h>
#include <nlohmann/json.hpp>

#include "BuildPlay.h"
#include "EditorWidgets.h"
#include "LevelPreview.h"
#include "UILayoutEditor.h"
#include "WorldEditor.h"

#include <array>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <exception>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <stdexcept>
#include <system_error>
#include <utility>

using namespace LGF;
using namespace LevelEditorWidgets;

namespace {

	struct LaunchOptions {
		std::filesystem::path dataDirectory;
		std::filesystem::path playProject;
		std::filesystem::path playExecutable;
		std::string message;
	};

	LaunchOptions g_launchOptions;
	enum class DocumentKind { Home, UILayout, Level, World };

	LaunchOptions ParseLaunchOptions(int argumentCount, wchar_t* const* arguments) {
		if (!arguments) {
			return { .message = "Could not read the startup arguments. Use Open... to select a UI layout." };
		}
		LaunchOptions options;
		for (int index = 1; index < argumentCount; index += 2) {
			const std::wstring_view option(arguments[index]);
			auto* destination = option == L"--level-data-directory" ? &options.dataDirectory :
				(option == L"--play-project" ? &options.playProject :
					(option == L"--play-executable" ? &options.playExecutable : nullptr));
			if (!destination || !destination->empty() || index + 1 >= argumentCount || arguments[index + 1][0] == L'\0') {
				return { .message = "Invalid startup option: " + GetPathText(arguments[index]) };
			}
			std::error_code error;
			*destination = std::filesystem::absolute(arguments[index + 1], error).lexically_normal();
			if (error) {
				return { .message = "Invalid startup path: " + GetPathText(arguments[index + 1]) };
			}
		}
		auto& directory = options.dataDirectory;
		if (directory.empty()) {
			return options;
		}
		if (directory != directory.root_path() && !directory.has_filename()) {
			directory = directory.parent_path();
		}

		std::error_code error;
		std::filesystem::create_directories(directory, error);
		if (error) {
			options.message = "Could not prepare the level data directory: " + GetPathText(directory) + " (" + error.message() + ")";
			directory.clear();
			return options;
		}
		for (const auto* name : { "UI", "World" }) {
			const auto folder = directory / name;
			std::filesystem::create_directories(folder, error);
			if (error) {
				if (!options.message.empty()) {
					options.message += '\n';
				}
				options.message += "Could not prepare the level data directory: " + GetPathText(folder) + " (" + error.message() + ")";
			}
		}
		return options;
	}

	nlohmann::json ReadDocumentJson(const std::filesystem::path& path) {
		std::ifstream file(path, std::ios::binary);
		if (!file) {
			throw std::runtime_error("Failed to open the JSON file.");
		}
		auto root = nlohmann::json::parse(file);
		if (!root.is_object()) {
			throw std::runtime_error("Expected a JSON object.");
		}
		return root;
	}

	DocumentKind GetDocumentKind(const nlohmann::json& root) {
		if (root.contains("Type")) {
			const std::string type = root.at("Type").get<std::string>();
			if (type == "Level") {
				return DocumentKind::Level;
			}
			if (type == "UILayout2D") {
				return DocumentKind::UILayout;
			}
			if (type == "WorldLayout") {
				return DocumentKind::World;
			}
			throw std::runtime_error("Unknown document Type: " + type);
		}
		// Typeの追加前に作られた配置も開けるようにする。
		if (root.contains("Elements")) {
			return DocumentKind::UILayout;
		}
		if (root.contains("UI") || root.contains("World")) {
			return DocumentKind::Level;
		}
		if (root.contains("Objects")) {
			return DocumentKind::World;
		}
		throw std::runtime_error("Expected a level, UI layout or world layout.");
	}

	class LevelEditorApp {
	public:
		explicit LevelEditorApp(const LaunchOptions& launchOptions) :
			dataDirectory_(launchOptions.dataDirectory),
			playProject_(launchOptions.playProject),
			playExecutable_(launchOptions.playExecutable) {

			LoadFont();
			if (!launchOptions.message.empty()) {
				status_ = launchOptions.message;
			}
			LoadImGuiFont();
		}

		void Draw() {
			buildPlay_.Update();
			bool play = false;
			const auto drawPreviewToolbar = [&] {
				play = DrawPlayControls();
			};
			ImGuizmo::BeginFrame();
			const ImGuiViewport* viewport = ImGui::GetMainViewport();
			ImGui::SetNextWindowPos(viewport->WorkPos);
			ImGui::SetNextWindowSize(viewport->WorkSize);
			constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
				ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground;
			if (ImGui::Begin("Lazieal Level Editor", nullptr, flags)) {
				if (document_ != DocumentKind::Home) {
					DrawToolbar();
				}
				if (document_ == DocumentKind::Home) {
					DrawHome();
				} else if (document_ == DocumentKind::Level) {
					DrawLevel(drawPreviewToolbar);
				} else if (document_ == DocumentKind::World) {
					isDirty_ |= worldEditor_.Draw(
						font_,
						filePath_.parent_path(),
						[this](bool model) { return PickAsset(model ? FileKind::Model : FileKind::Texture); },
						drawPreviewToolbar);
				} else {
					isDirty_ |= uiEditor_.Draw(
						font_,
						filePath_.parent_path(),
						[this] { return PickAsset(FileKind::Texture); },
						drawPreviewToolbar);
				}
			}
			ImGui::End();
			// 再生用レベルは、編集操作がすべて反映された状態から作る。
			if (play) {
				PlayCurrentDocument();
			}
		}

	private:
		enum class DocumentAction { Home, NewUI, NewLevel, NewWorld, Open };
		enum class FileKind { Document, Model, Texture };

		void NewLayout() {
			document_ = DocumentKind::UILayout;
			uiEditor_.NewLayout();
			filePath_.clear();
			isDirty_ = false;
			status_.clear();
		}

		void NewLevel() {
			document_ = DocumentKind::Level;
			level_ = {};
			filePath_.clear();
			isDirty_ = false;
			rebuildLevelPreview_ = true;
			status_.clear();
		}

		void NewWorld() {
			document_ = DocumentKind::World;
			worldEditor_.Open({});
			filePath_.clear();
			isDirty_ = false;
			status_.clear();
		}

		std::optional<std::filesystem::path> PickFile(bool save, FileKind kind = FileKind::Document, std::optional<DocumentKind> expected = {}) {
			using Microsoft::WRL::ComPtr;

			const auto dialogError = [this](HRESULT result) {
				if (result != HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
					status_ = "File dialog error: " + std::to_string(result);
				}
				return std::nullopt;
			};

			ComPtr<IFileDialog> dialog;
			HRESULT result = CoCreateInstance(
				save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog,
				nullptr,
				CLSCTX_INPROC_SERVER,
				IID_PPV_ARGS(dialog.GetAddressOf()));
			if (FAILED(result)) {
				return dialogError(result);
			}

			DWORD options = 0u;
			result = dialog->GetOptions(&options);
			if (SUCCEEDED(result)) {
				result = dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | FOS_PATHMUSTEXIST |
					(save ? FOS_OVERWRITEPROMPT : FOS_FILEMUSTEXIST));
			}
			const wchar_t* label = L"Level data";
			const wchar_t* extensions = L"*.json";
			if (kind == FileKind::Model) {
				label = L"3D models";
				extensions = L"*.glb;*.gltf;*.obj;*.fbx";
			} else if (kind == FileKind::Texture) {
				label = L"Textures";
				extensions = L"*.png;*.bmp;*.jpg;*.dds";
			}
			const COMDLG_FILTERSPEC filters[]{
				{ label, extensions },
				{ L"All files", L"*.*" },
			};
			if (SUCCEEDED(result)) {
				result = dialog->SetFileTypes(static_cast<UINT>(std::size(filters)), filters);
			}
			if (SUCCEEDED(result) && kind == FileKind::Document) {
				result = dialog->SetDefaultExtension(L"json");
			}
			if (SUCCEEDED(result) && save && filePath_.empty()) {
				const wchar_t* name = document_ == DocumentKind::Level ? L"Untitled.level.json" :
					(document_ == DocumentKind::World ? L"Untitled.world.json" : L"Untitled.ui.json");
				result = dialog->SetFileName(name);
			}
			if (FAILED(result)) {
				return dialogError(result);
			}

			auto initialDirectory = dataDirectory_.empty() ? filePath_.parent_path() : dataDirectory_;
			if (!dataDirectory_.empty() && kind == FileKind::Document && (expected || (save && filePath_.empty()))) {
				const DocumentKind mode = expected.value_or(document_);
				if (mode == DocumentKind::UILayout || mode == DocumentKind::World) {
					const auto folder = dataDirectory_ / (mode == DocumentKind::UILayout ? "UI" : "World");
					std::error_code error;
					if (std::filesystem::is_directory(folder, error)) {
						initialDirectory = folder;
					}
				}
			}
			if (!initialDirectory.empty()) {
				ComPtr<IShellItem> folder;
				result = SHCreateItemFromParsingName(initialDirectory.c_str(), nullptr, IID_PPV_ARGS(folder.GetAddressOf()));
				if (SUCCEEDED(result)) {
					// ダイアログの履歴より、起動時に指定されたフォルダを優先する。
					result = dialog->SetFolder(folder.Get());
				}
				if (FAILED(result)) {
					status_ = "Could not open the initial folder: " + GetPathText(initialDirectory);
				}
			}

			result = dialog->Show(GetActiveWindow());
			if (FAILED(result)) {
				return dialogError(result);
			}
			ComPtr<IShellItem> item;
			result = dialog->GetResult(item.GetAddressOf());
			if (FAILED(result)) {
				return dialogError(result);
			}
			PWSTR selectedPath = nullptr;
			result = item->GetDisplayName(SIGDN_FILESYSPATH, &selectedPath);
			const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(selectedPath, CoTaskMemFree);
			if (FAILED(result)) {
				return dialogError(result);
			}
			return std::filesystem::path(path.get());
		}

		void Open(const std::filesystem::path& path, std::optional<DocumentKind> expected = {}) {
			try {
				const DocumentKind kind = GetDocumentKind(ReadDocumentJson(path));
				if (expected && *expected != kind) {
					throw std::runtime_error("Choose a JSON file for the selected mode.");
				}
				if (kind == DocumentKind::UILayout) {
					uiEditor_.Open(LoadUILayout2D(path));
				} else if (kind == DocumentKind::Level) {
					const auto result = LoadLevelData(path, level_);
					if (!result) {
						status_ = result.message;
						return;
					}
					rebuildLevelPreview_ = true;
				} else {
					worldEditor_.Open(LoadWorldLayout(path));
				}
				document_ = kind;
				filePath_ = path;
				isDirty_ = false;
				status_.clear();
			} catch (const std::exception& error) {
				status_ = GetPathText(path) + ": " + error.what();
			}
		}

		bool Save(const std::filesystem::path& path) {
			try {
				if (document_ == DocumentKind::Level) {
					const LevelData savedLevel{
						.uiLayoutPath = RebaseReference(level_.uiLayoutPath, path.parent_path()),
						.worldLayoutPath = RebaseReference(level_.worldLayoutPath, path.parent_path()),
					};
					const auto result = SaveLevelData(path, savedLevel);
					if (!result) {
						status_ = result.message;
						return false;
					}
					level_ = savedLevel;
					rebuildLevelPreview_ = true;
				} else if (document_ == DocumentKind::UILayout) {
					UILayout2D savedLayout = CopyUILayout(path.parent_path());
					SaveUILayout2D(path, savedLayout);
					uiEditor_.SetSavedLayout(std::move(savedLayout));
				} else {
					WorldLayout savedLayout = CopyWorldLayout(path.parent_path());
					SaveWorldLayout(path, savedLayout);
					worldEditor_.SetSavedLayout(std::move(savedLayout));
				}
				filePath_ = path;
				isDirty_ = false;
				status_ = "Saved.";
				return true;
			} catch (const std::exception& error) {
				status_ = error.what();
				return false;
			}
		}

		UILayout2D CopyUILayout(const std::filesystem::path& directory) const {
			UILayout2D layout = uiEditor_.GetLayout();
			if (filePath_.parent_path() != directory) {
				RebaseUITextures(layout, directory);
			}
			return layout;
		}

		void RebaseUITextures(UILayout2D& layout, const std::filesystem::path& directory) const {
			for (auto& element : layout.elements) {
				if (!element.texturePath.empty()) {
					element.texturePath = GetPathText(RebaseReference(PathFromText(element.texturePath), directory));
				}
			}
		}

		WorldLayout CopyWorldLayout(const std::filesystem::path& directory) const {
			WorldLayout layout = worldEditor_.GetLayout();
			if (filePath_.parent_path() != directory) {
				for (auto& object : layout.objects) {
					for (auto& component : object.components) {
						if (auto* model = std::get_if<ModelRendererDesc>(&component)) {
							model->modelPath = RebaseReference(model->modelPath, directory);
						} else if (auto* sprite = std::get_if<SpriteRendererDesc>(&component)) {
							sprite->texturePath = RebaseReference(sprite->texturePath, directory);
						} else if (auto* ui = std::get_if<UILayout2D>(&component)) {
							RebaseUITextures(*ui, directory);
						}
					}
				}
			}
			return layout;
		}

		std::filesystem::path ResolveReference(const std::filesystem::path& reference) const {
			return std::filesystem::absolute(filePath_.parent_path() / reference).lexically_normal();
		}

		std::filesystem::path RebaseReference(const std::filesystem::path& reference, const std::filesystem::path& directory) const {
			if (reference.empty()) {
				return {};
			}
			const auto source = ResolveReference(reference);
			const auto relative = source.lexically_relative(directory);
			return relative.empty() ? source : relative;
		}

		std::optional<std::filesystem::path> PickAsset(FileKind kind) {
			const auto path = PickFile(false, kind);
			return path ? std::optional{ RebaseReference(*path, filePath_.parent_path()) } : std::nullopt;
		}

		std::optional<std::filesystem::path> DrawLevelReference(const char* label, std::filesystem::path& reference, bool ui) {
			ImGui::PushID(label);
			const std::string displayedPath = reference.empty() ? "(none)" : GetPathText(reference);
			ImGui::TextWrapped("%s: %s", label, displayedPath.c_str());
			if (ImGui::Button("Choose...")) {
				if (const auto path = PickFile(false, FileKind::Document, ui ? DocumentKind::UILayout : DocumentKind::World)) {
					try {
						if (ui) {
							LoadUILayout2D(*path);
						} else {
							LoadWorldLayout(*path);
						}
						reference = RebaseReference(*path, filePath_.parent_path());
						isDirty_ = true;
						rebuildLevelPreview_ = true;
						status_.clear();
					} catch (const std::exception& error) {
						status_ = GetPathText(*path) + ": " + error.what();
					}
				}
			}
			ImGui::SameLine();
			ImGui::BeginDisabled(reference.empty());
			const bool openReference = ImGui::Button(ui ? "Open in UI Edit" : "Open in World Edit");
			ImGui::SameLine();
			if (ImGui::Button("Clear")) {
				reference.clear();
				isDirty_ = true;
				rebuildLevelPreview_ = true;
			}
			ImGui::EndDisabled();
			ImGui::PopID();
			return openReference ? std::optional{ ResolveReference(reference) } : std::nullopt;
		}

		bool DrawPlayControls() {
			const bool hasProject = !playProject_.empty();
			const bool configured = hasProject && !playExecutable_.empty();
			const bool busy = buildPlay_.IsBuilding() || buildPlay_.IsPlaying();
			ImGui::BeginDisabled(!hasProject || busy);
			const bool build = ImGui::Button("Build");
			ImGui::EndDisabled();
			if (!hasProject && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
				ImGui::SetTooltip("Start the project Level Editor from Visual Studio or set --play-project and --play-executable.");
			}
			if (build) {
				buildPlay_.StartBuild(playProject_);
			}

			ImGui::SameLine();
			const bool buildFailed = buildPlay_.HasBuildFailed();
			ImGui::BeginDisabled(!configured || busy || build || buildFailed);
			const bool play = ImGui::Button("Play");
			ImGui::EndDisabled();
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
				if (!configured) {
					ImGui::SetTooltip("Start the project Level Editor from Visual Studio or set --play-project and --play-executable.");
				} else if (buildFailed) {
					ImGui::SetTooltip("Build successfully before playing.");
				}
			}
			if (buildPlay_.IsPlaying()) {
				ImGui::SameLine();
				if (ImGui::Button("Stop")) {
					buildPlay_.Stop();
				}
			}
			if (!buildPlay_.GetStatus().empty()) {
				ImGui::SameLine();
				ImGui::TextUnformatted(buildPlay_.GetStatus().c_str());
			}
			if (!buildPlay_.GetOutput().empty() && ImGui::CollapsingHeader("Build Output")) {
				if (ImGui::BeginChild("Build log", { 0.0f, 120.0f }, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar)) {
					ImGui::TextUnformatted(buildPlay_.GetOutput().c_str());
				}
				ImGui::EndChild();
			}
			ImGui::Separator();
			return play;
		}

		void PlayCurrentDocument() {
			if (document_ == DocumentKind::Level) {
				const auto path = filePath_.empty() ? PickFile(true) : std::optional{ filePath_ };
				if (path && Save(*path)) {
					buildPlay_.Play(playExecutable_, playProject_.parent_path(), *path);
				}
				return;
			}

			buildPlay_.PlayPreview(playExecutable_, playProject_.parent_path(), [this](const std::filesystem::path& path) {
				SavePlayPreview(path);
			});
		}

		void SavePlayPreview(const std::filesystem::path& path) {
			// UI / World単体の再生用に、編集中の内容を参照する一時レベルを作る。
			const auto directory = path.parent_path();
			LevelData level;
			if (document_ == DocumentKind::World) {
				level.worldLayoutPath = "World.json";
				SaveWorldLayout(directory / level.worldLayoutPath, CopyWorldLayout(directory));
			} else {
				level.uiLayoutPath = "UI.json";
				SaveUILayout2D(directory / level.uiLayoutPath, CopyUILayout(directory));
			}
			const auto result = SaveLevelData(path, level);
			if (!result) {
				throw std::runtime_error(result.message);
			}
		}

		void DrawLevel(const std::function<void()>& drawPreviewToolbar) {
			std::optional<std::filesystem::path> openReference;
			if (ImGui::BeginTable("Level preview", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
				ImGui::TableSetupColumn("References", ImGuiTableColumnFlags_WidthFixed, 305.0f);
				ImGui::TableSetupColumn("Preview", ImGuiTableColumnFlags_WidthStretch);
				ImGui::TableNextColumn();
				if (ImGui::BeginChild("References")) {
					ImGui::SeparatorText("Level references");
					openReference = DrawLevelReference("UI layout", level_.uiLayoutPath, true);
					if (const auto worldReference = DrawLevelReference("World layout", level_.worldLayoutPath, false)) {
						openReference = worldReference;
					}
					ImGui::Spacing();
					if (ImGui::Button("Reload preview")) {
						rebuildLevelPreview_ = true;
					}
				}
				ImGui::EndChild();
				ImGui::TableNextColumn();
				constexpr ImGuiWindowFlags previewFlags = ImGuiWindowFlags_NoBackground |
					ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
				if (ImGui::BeginChild("Combined preview", {}, ImGuiChildFlags_None, previewFlags)) {
					drawPreviewToolbar();
					if (rebuildLevelPreview_) {
						levelPreview_.Load(
							{
								.uiLayoutPath = level_.uiLayoutPath.empty() ? std::filesystem::path{} : ResolveReference(level_.uiLayoutPath),
								.worldLayoutPath = level_.worldLayoutPath.empty() ? std::filesystem::path{} : ResolveReference(level_.worldLayoutPath),
							},
							font_);
						rebuildLevelPreview_ = false;
					}
					levelPreview_.Draw();
				}
				ImGui::EndChild();
				ImGui::EndTable();
			}
			if (openReference) {
				RequestDocumentAction(DocumentAction::Open, *openReference);
			}
		}

		void DrawHomeSection(const char* title, const char* description, DocumentKind kind, DocumentAction create) {
			ImGui::TableNextColumn();
			ImGui::PushID(title);
			ImGui::SeparatorText(title);
			ImGui::TextWrapped("%s", description);
			ImGui::Spacing();
			if (ImGui::Button("Open...")) {
				if (const auto path = PickFile(false, FileKind::Document, kind)) {
					Open(*path, kind);
				}
			}
			ImGui::SameLine();
			if (ImGui::Button("New")) {
				PerformDocumentAction(create, {});
			}
			ImGui::PopID();
		}

		void DrawHome() {
			if (ImGui::BeginTable("Editor modes", 3, ImGuiTableFlags_SizingStretchSame)) {
				DrawHomeSection("UI Edit", "Create or edit the screen UI layout.", DocumentKind::UILayout, DocumentAction::NewUI);
				DrawHomeSection("World Edit", "Place 2D sprites and 3D models.", DocumentKind::World, DocumentAction::NewWorld);
				DrawHomeSection("Level Preview", "Preview the world with its screen UI and edit level references.", DocumentKind::Level, DocumentAction::NewLevel);
				ImGui::EndTable();
			}
			if (!status_.empty()) {
				ImGui::Spacing();
				ImGui::TextWrapped("%s", status_.c_str());
			}
		}

		void LoadImGuiFont() {
			constexpr const char* fontPath = "Assets/Editor/Fonts/MPLUS1/MPLUS1-Regular.ttf";
			ImFontConfig config;
			config.Flags |= ImFontFlags_NoLoadError;
			ImGuiIO& io = ImGui::GetIO();
			if (ImFont* font = io.Fonts->AddFontFromFileTTF(fontPath, 16.0f, &config)) {
				io.FontDefault = font;
			} else {
				if (!status_.empty()) {
					status_ += '\n';
				}
				status_ += std::string("Could not load the editor font: ") + fontPath;
			}
		}

		void LoadFont() {
			std::array<wchar_t, MAX_PATH> windowsDirectory{};
			const UINT length = GetWindowsDirectoryW(windowsDirectory.data(), static_cast<UINT>(windowsDirectory.size()));
			const auto projectFont = dataDirectory_.parent_path() / "Fonts/NotoSansJP/NotoSansJP-wght.ttf";
			if (length == 0u || length >= windowsDirectory.size()) {
				return;
			}
			const auto systemFont = std::filesystem::path(windowsDirectory.data()) / "Fonts/segoeui.ttf";
			try {
				const bool hasProjectFont = !dataDirectory_.empty() && std::filesystem::is_regular_file(projectFont);
				font_ = Font2D(hasProjectFont ? projectFont : systemFont, 22u);
			} catch (const std::exception& error) {
				if (status_.empty()) {
					status_ = error.what();
				}
			}
		}

		void PerformDocumentAction(DocumentAction action, const std::filesystem::path& reference) {
			if (action == DocumentAction::Home) {
				document_ = DocumentKind::Home;
				filePath_.clear();
				isDirty_ = false;
				status_.clear();
			} else if (action == DocumentAction::NewUI) {
				NewLayout();
			} else if (action == DocumentAction::NewLevel) {
				NewLevel();
			} else if (action == DocumentAction::NewWorld) {
				NewWorld();
			} else if (!reference.empty()) {
				Open(reference);
			} else if (const auto path = PickFile(false)) {
				Open(*path);
			}
		}

		void RequestDocumentAction(DocumentAction action, const std::filesystem::path& reference = {}) {
			if (isDirty_) {
				pendingAction_ = action;
				pendingReference_ = reference;
				ImGui::OpenPopup("Unsaved changes");
			} else {
				PerformDocumentAction(action, reference);
			}
		}

		void DrawToolbar() {
			std::optional<DocumentAction> requestedNew;
			if (ImGui::Button("Home")) {
				RequestDocumentAction(DocumentAction::Home);
			}
			if (document_ == DocumentKind::Home) {
				return;
			}
			ImGui::SameLine();
			if (ImGui::Button("New...")) {
				ImGui::OpenPopup("New document");
			}
			if (ImGui::BeginPopup("New document")) {
				if (ImGui::MenuItem("Level")) {
					requestedNew = DocumentAction::NewLevel;
				}
				if (ImGui::MenuItem("UI layout")) {
					requestedNew = DocumentAction::NewUI;
				}
				if (ImGui::MenuItem("World layout")) {
					requestedNew = DocumentAction::NewWorld;
				}
				ImGui::EndPopup();
			}
			if (requestedNew) {
				RequestDocumentAction(*requestedNew);
			}
			ImGui::SameLine();
			if (ImGui::Button("Open...")) {
				RequestDocumentAction(DocumentAction::Open);
			}
			ImGui::SameLine();
			if (ImGui::Button("Save")) {
				if (!filePath_.empty()) {
					Save(filePath_);
				} else if (const auto path = PickFile(true)) {
					Save(*path);
				}
			}
			ImGui::SameLine();
			if (ImGui::Button("Save as...")) {
				if (const auto path = PickFile(true)) {
					Save(*path);
				}
			}
			ImGui::SameLine();
			const char* untitled = document_ == DocumentKind::Level ? "Untitled level" :
				(document_ == DocumentKind::World ? "Untitled world layout" : "Untitled UI layout");
			const std::string title = filePath_.empty() ? untitled : GetPathText(filePath_);
			ImGui::Text("%s%s", title.c_str(), isDirty_ ? " *" : "");
			if (!status_.empty()) {
				ImGui::TextWrapped("%s", status_.c_str());
			}
			if (ImGui::BeginPopupModal("Unsaved changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
				ImGui::TextUnformatted("Discard unsaved changes?");
				if (ImGui::Button("Discard")) {
					ImGui::CloseCurrentPopup();
					PerformDocumentAction(pendingAction_, pendingReference_);
				}
				ImGui::SameLine();
				if (ImGui::Button("Cancel")) {
					ImGui::CloseCurrentPopup();
				}
				ImGui::EndPopup();
			}
		}

		DocumentKind document_ = DocumentKind::Home;
		LevelData level_;
		LevelPreview levelPreview_;
		WorldEditor worldEditor_;
		UILayoutEditor uiEditor_;
		Font2D font_;
		std::filesystem::path dataDirectory_;
		std::filesystem::path playProject_;
		std::filesystem::path playExecutable_;
		std::filesystem::path filePath_;
		BuildPlay buildPlay_;
		std::string status_;
		DocumentAction pendingAction_ = DocumentAction::NewUI;
		std::filesystem::path pendingReference_;
		bool isDirty_{};
		bool rebuildLevelPreview_ = true;
	};

}

void Main() {
	LevelEditorApp editor(g_launchOptions);
	while (System::Update()) {
		editor.Draw();
	}
}

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
	int argumentCount = 0;
	LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &argumentCount);
	// 相対パスは作業ディレクトリを実行ファイルの場所へ切り替える前に解決する。
	g_launchOptions = ParseLaunchOptions(argumentCount, arguments);
	LocalFree(arguments);

	std::array<wchar_t, 32768> executablePath{};
	const DWORD pathLength = GetModuleFileNameW(nullptr, executablePath.data(), static_cast<DWORD>(executablePath.size()));
	if (pathLength == 0u || pathLength >= executablePath.size()) {
		return EXIT_FAILURE;
	}

	const std::filesystem::path executableDirectory = std::filesystem::path(executablePath.data()).parent_path();
	if (!SetCurrentDirectoryW(executableDirectory.c_str())) {
		return EXIT_FAILURE;
	}
	// ファイルダイアログを使うメインスレッドのCOMを初期化する。
	if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
		return EXIT_FAILURE;
	}
	const int exitCode = LGF::Run(Main, executableDirectory / "RuntimeSetting.ini");
	CoUninitialize();
	return exitCode;
}
