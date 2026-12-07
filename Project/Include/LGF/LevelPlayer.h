#pragma once

#include "LGF/Level.h"

#include <memory>

namespace LGF {

	/// <summary>レベルをシーンとして切り替え、NativeScriptの更新と描画を行う。</summary>
	class LevelPlayer {
	public:
		/// <summary>起動引数に--levelがある場合は、指定されたレベルから開始する。</summary>
		explicit LevelPlayer(const std::filesystem::path& initialLevel);
		~LevelPlayer();

		void Update();
		void Draw() const;

		/// <summary>次回のUpdateにレベルの切り替えを予約する。相対パスの起点はAssets/LevelDatas。</summary>
		/// <returns>切り替えを予約できた場合はtrue。</returns>
		bool ChangeLevel(const std::filesystem::path& fileName);
		/// <summary>現在のレベルの再読み込みを予約する。</summary>
		bool Reload();
		/// <summary>現在のLevelを読み込み直し、各Worldを初期状態に戻す。</summary>
		bool ResetLevel();
		/// <summary>Worlds内のインデックスで指定したWorldの再読み込みを予約する。</summary>
		bool ResetWorld(std::size_t index);
		bool SetWorldVisible(std::size_t index, bool visible);
		bool SetWorldPaused(std::size_t index, bool paused);
		void SetLevelPaused(bool paused);
		/// <summary>直近のレベル読み込み結果を取得する。切り替えを予約できなかった場合はそのエラーを返す。</summary>
		const LevelIoResult& GetLoadResult() const;

	private:
		struct Impl;
		std::unique_ptr<Impl> impl_;
	};

}
