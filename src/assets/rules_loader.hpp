#pragma once
#include <filesystem>
#include <string>
#include <string_view>

#include "core/rules.hpp"

namespace md {

// Reads data/rules.json and converts seconds/pixels/fractions into the
// integer units the core uses. Missing keys keep their defaults.
Rules load_rules(const std::filesystem::path& path);
// From the file's text; origin names it in errors.
Rules parse_rules(std::string_view text, const std::string& origin);

}  // namespace md
