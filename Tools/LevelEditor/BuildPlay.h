#pragma once

#include <Windows.h>

#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <string>

class BuildPlay {
public:
	void StartBuild(const std::filesystem::path& project);
	void Play(const std::filesystem::path& executable, const std::filesystem::path& workingDirectory,
		const std::filesystem::path& level);
	void PlayPreview(const std::filesystem::path& executable, const std::filesystem::path& workingDirectory,
		const std::function<void(const std::filesystem::path&)>& writePreview);
	void Update();
	void Stop();

	bool IsBuilding() const;
	bool IsPlaying() const;
	bool HasBuildFailed() const;
	const std::string& GetStatus() const;
	const std::string& GetOutput() const;

private:
	struct BuildResult {
		bool succeeded{};
		std::string message;
		std::string output;
	};

	static BuildResult Build(const std::filesystem::path& project);
	void ClearPreviewFiles();

	std::future<BuildResult> build_;
	std::unique_ptr<void, decltype(&CloseHandle)> gameProcess_{ nullptr, CloseHandle };
	std::filesystem::path previewDirectory_;
	std::string status_;
	std::string output_;
	bool hasBuildFailed_{};
};
