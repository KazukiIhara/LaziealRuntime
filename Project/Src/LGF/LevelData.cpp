#include "LGF/Level.h"

#include "Core/Framework/Framework.h"

LGF::LevelIoResult LGF::SetLevelData(const std::filesystem::path& fileName) {
	return Detail::GetFramework().SetLevelData(fileName);
}

void LGF::ClearLevelData() {
	Detail::GetFramework().ClearLevelData();
}

const LGF::LevelData* LGF::GetLevelData() {
	return Detail::GetFramework().GetLevelData();
}

LGF::GameObjectWorld* LGF::GetLevelGameObjectWorld() {
	return Detail::GetFramework().GetLevelGameObjectWorld();
}
