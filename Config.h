#pragma once

#include <string>
#include <string_view>

#include <pl/Config.hpp>

namespace cm {

struct ModConfig {
  int version = 1;
  int uiWidth = 80;
  int uiHeight = 90;
  std::string runName;
};

nlohmann::json makeDefaultConfigJson();
nlohmann::json makeConfigSchemaJson();

}  // namespace cm

template <> struct pl::config::Schema<cm::ModConfig> {
  static constexpr std::string_view title = "Code Macro Config";
  static constexpr std::string_view description = {};

  static constexpr FieldSchema field(std::string_view name) {
    if (name == "version")
      return {.readOnly = true};
    if (name == "uiWidth")
      return {.title = "Editor width (%)", .description = "Width of the code editor as a share of the screen (30-100)."};
    if (name == "uiHeight")
      return {.title = "Editor height (%)", .description = "Height of the code editor as a share of the screen (30-100)."};
    if (name == "runName")
      return {.title = "Saved macro to run", .description = "Name of a saved macro started by the Run key, without opening the editor."};
    return {};
  }
};
