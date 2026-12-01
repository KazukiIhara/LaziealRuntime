#include "BuildPlay.h"

#include <ShlObj.h>
#include <wrl/client.h>

#include <array>
#include <chrono>
#include <initializer_list>
#include <stdexcept>
#include <string_view>
#include <system_error>

namespace {

	using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;

	std::wstring QuoteArgument(std::wstring_view argument) {
		std::wstring quoted = L"\"";
		std::size_t slashes = 0u;
		for (const wchar_t character : argument) {
			if (character == L'\\') {
				++slashes;
				continue;
			}
			quoted.append(character == L'"' ? slashes * 2u + 1u : slashes, L'\\');
			quoted.push_back(character);
			slashes = 0u;
		}
		quoted.append(slashes * 2u, L'\\');
		quoted.push_back(L'"');
		return quoted;
	}

	[[noreturn]] void ThrowProcessError(const char* action) {
		throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), action);
	}

	Handle StartProcess(const std::filesystem::path& executable, const std::filesystem::path& directory,
		std::initializer_list<std::wstring_view> arguments, STARTUPINFOW& startup, DWORD flags, bool inheritHandles) {
		std::wstring commandLine = QuoteArgument(executable.native());
		for (const auto argument : arguments) {
			commandLine += L" " + QuoteArgument(argument);
		}
		PROCESS_INFORMATION process{};
		if (!CreateProcessW(executable.c_str(), commandLine.data(), nullptr, nullptr, inheritHandles ? TRUE : FALSE,
			flags, nullptr, directory.empty() ? nullptr : directory.c_str(), &startup, &process)) {
			ThrowProcessError("Could not start process");
		}
		CloseHandle(process.hThread);
		return Handle(process.hProcess, CloseHandle);
	}

	std::string ReadProcessOutput(const std::filesystem::path& executable, const std::filesystem::path& directory,
		std::initializer_list<std::wstring_view> arguments, DWORD& exitCode) {
		SECURITY_ATTRIBUTES security{ sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
		HANDLE pipeRead = nullptr;
		HANDLE pipeWrite = nullptr;
		if (!CreatePipe(&pipeRead, &pipeWrite, &security, 0u)) {
			ThrowProcessError("Could not create output pipe");
		}
		Handle read(pipeRead, CloseHandle);
		Handle write(pipeWrite, CloseHandle);
		if (!SetHandleInformation(read.get(), HANDLE_FLAG_INHERIT, 0u)) {
			ThrowProcessError("Could not configure output pipe");
		}
		STARTUPINFOW startup{};
		startup.cb = sizeof(startup);
		startup.dwFlags = STARTF_USESTDHANDLES;
		startup.hStdOutput = write.get();
		startup.hStdError = write.get();
		// GUI アプリから起動しても、子プロセスに有効な標準入力を渡す。
		const HANDLE nullInput = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
			&security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (nullInput == INVALID_HANDLE_VALUE) {
			ThrowProcessError("Could not open standard input");
		}
		const Handle input(nullInput, CloseHandle);
		startup.hStdInput = input.get();
		const Handle process = StartProcess(executable, directory, arguments, startup, CREATE_NO_WINDOW, true);
		write.reset();

		constexpr std::size_t outputLimit = 16384u;
		std::string output;
		std::array<char, 4096> buffer{};
		DWORD size = 0u;
		while (ReadFile(read.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &size, nullptr) && size > 0u) {
			output.append(buffer.data(), size);
			if (output.size() > outputLimit) {
				output.erase(0u, output.size() - outputLimit);
			}
		}
		if (WaitForSingleObject(process.get(), INFINITE) != WAIT_OBJECT_0 || !GetExitCodeProcess(process.get(), &exitCode)) {
			ThrowProcessError("Could not read process result");
		}
		return output;
	}

	std::filesystem::path FindMSBuild() {
		PWSTR programFiles = nullptr;
		if (FAILED(SHGetKnownFolderPath(FOLDERID_ProgramFilesX86, 0u, nullptr, &programFiles))) {
			throw std::runtime_error("Could not locate Visual Studio Installer.");
		}
		const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> directory(programFiles, CoTaskMemFree);
		const auto vswhere = std::filesystem::path(directory.get()) / "Microsoft Visual Studio/Installer/vswhere.exe";
		DWORD exitCode = 0u;
		const std::string output = ReadProcessOutput(vswhere, {}, {
			L"-latest", L"-products", L"*", L"-requires", L"Microsoft.Component.MSBuild", L"-utf8",
			L"-find", L"MSBuild\\**\\Bin\\MSBuild.exe",
		}, exitCode);
		const auto position = output.find_first_of("\r\n");
		if (exitCode != 0u || output.empty() || position == 0u) {
			throw std::runtime_error("MSBuild was not found. Install Visual Studio with C++ build tools.");
		}
		const std::string path = output.substr(0u, position);
		return std::filesystem::path(std::u8string(path.begin(), path.end()));
	}

	BOOL CALLBACK CloseGameWindow(HWND window, LPARAM processId) {
		DWORD owner = 0u;
		GetWindowThreadProcessId(window, &owner);
		if (owner == static_cast<DWORD>(processId)) {
			PostMessageW(window, WM_CLOSE, 0u, 0);
		}
		return TRUE;
	}

}

BuildPlay::BuildResult BuildPlay::Build(const std::filesystem::path& project) {
	try {
		if (!std::filesystem::is_regular_file(project)) {
			return { .message = "Game project was not found. Generate the Visual Studio project first." };
		}
		const auto directory = project.parent_path();
		const std::wstring solutionDirectory = L"/p:SolutionDir=" + directory.native() + L"\\";
		DWORD exitCode = 0u;
		auto output = ReadProcessOutput(FindMSBuild(), directory, {
			project.native(), L"/nologo", L"/nr:false", L"/verbosity:minimal",
			L"/p:Configuration=Debug", L"/p:Platform=x64", solutionDirectory,
		}, exitCode);
		return { .succeeded = exitCode == 0u,
			.message = exitCode == 0u ? "Build succeeded." : "Build failed (" + std::to_string(exitCode) + ").",
			.output = std::move(output) };
	} catch (const std::exception& error) {
		return { .message = error.what() };
	}
}

void BuildPlay::StartBuild(const std::filesystem::path& project) {
	output_.clear();
	status_ = "Building Debug / x64...";
	try {
		build_ = std::async(std::launch::async, Build, project);
	} catch (const std::system_error& error) {
		status_ = error.what();
		hasBuildFailed_ = true;
	}
}

void BuildPlay::Play(const std::filesystem::path& executable, const std::filesystem::path& workingDirectory,
	const std::filesystem::path& level) {
	try {
		if (!std::filesystem::is_regular_file(executable)) {
			status_ = "Game executable was not found. Build the game first.";
			return;
		}
		STARTUPINFOW startup{};
		startup.cb = sizeof(startup);
		gameProcess_ = StartProcess(executable, workingDirectory, { L"--level", level.native() }, startup, 0u, false);
		status_ = "Playing.";
	} catch (const std::exception& error) {
		status_ = error.what();
	}
}

void BuildPlay::PlayPreview(const std::filesystem::path& executable, const std::filesystem::path& workingDirectory,
	const std::function<void(const std::filesystem::path&)>& writePreview) {
	try {
		const auto temporaryDirectory = std::filesystem::temp_directory_path();
		const std::string prefix = "LaziealLevelEditor-Play-" + std::to_string(GetCurrentProcessId()) + "-";
		for (std::size_t index = 1u; ; ++index) {
			auto directory = temporaryDirectory / (prefix + std::to_string(index));
			if (std::filesystem::create_directory(directory)) {
				previewDirectory_ = std::move(directory);
				break;
			}
		}
		const auto level = previewDirectory_ / "Preview.level.json";
		writePreview(level);
		Play(executable, workingDirectory, level);
	} catch (const std::exception& error) {
		status_ = error.what();
	}
	if (!IsPlaying()) {
		ClearPreviewFiles();
	}
}

void BuildPlay::ClearPreviewFiles() {
	if (!previewDirectory_.empty()) {
		std::error_code error;
		std::filesystem::remove(previewDirectory_ / "Preview.level.json", error);
		std::filesystem::remove(previewDirectory_ / "UI.json", error);
		std::filesystem::remove(previewDirectory_ / "World.json", error);
		std::filesystem::remove(previewDirectory_, error);
		previewDirectory_.clear();
	}
}

void BuildPlay::Update() {
	if (gameProcess_ && WaitForSingleObject(gameProcess_.get(), 0u) == WAIT_OBJECT_0) {
		gameProcess_.reset();
		ClearPreviewFiles();
		status_ = "Game exited.";
	}
	if (!IsBuilding() || build_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
		return;
	}
	auto result = build_.get();
	status_ = std::move(result.message);
	output_ = std::move(result.output);
	hasBuildFailed_ = !result.succeeded;
}

void BuildPlay::Stop() {
	if (gameProcess_) {
		EnumWindows(CloseGameWindow, static_cast<LPARAM>(GetProcessId(gameProcess_.get())));
	}
}

bool BuildPlay::IsBuilding() const {
	return build_.valid();
}

bool BuildPlay::IsPlaying() const {
	return gameProcess_ != nullptr;
}

bool BuildPlay::HasBuildFailed() const {
	return hasBuildFailed_;
}

const std::string& BuildPlay::GetStatus() const {
	return status_;
}

const std::string& BuildPlay::GetOutput() const {
	return output_;
}
