#pragma once

#include "LGF/UI/UILayout2D.h"

#include <nlohmann/json.hpp>

namespace LGF::Internal {

	UILayout2D ReadUILayout(const nlohmann::json& value);
	nlohmann::json WriteUILayout(const UILayout2D& layout);

}
