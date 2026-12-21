#pragma once

#include <string>
#include <string_view>

#include <pl/Config.hpp>

namespace cm {

struct ModConfig {
 int version = 1;
 int uiWidth = 80;
 int uiHeight = 90;
 bool floatingLogo = true;
 std::string runName;
 std::string gridColor = "#3ED6A0";
 int gridSize = 100;
 int gridAlpha = 55;
 int pointerType = 0;
 std::string chatKey = "T";
};

nlohmann::json makeDefaultConfigJson();
nlohmann::json makeConfigSchemaJson();

}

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
 if (name == "floatingLogo")
 return {.title = "Floating logo button", .description = "Shows a draggable logo on screen. Tap it to open the code editor; it comes back when the editor closes."};
 if (name == "runName")
 return {.title = "Saved macro to run", .description = "Name of a saved macro started by the Run key, without opening the editor."};
 if (name == "gridColor")
 return {.title = "Grid color", .description = "Color of the pixel grid, as #RRGGBB."};
 if (name == "gridSize")
 return {.title = "Grid spacing (px)", .description = "Distance between grid lines in screen pixels (20-400)."};
 if (name == "gridAlpha")
 return {.title = "Grid opacity (%)", .description = "How solid the grid lines are (5-100)."};
 if (name == "pointerType")
 return {.title = "Pixel click type", .description = "0 = automatic, 1 = touch, 2 = mouse."};
 if (name == "chatKey")
 return {.title = "Chat key", .description = "Key the chat() and command() macro functions press to open chat."};
 return {};
 }
};
