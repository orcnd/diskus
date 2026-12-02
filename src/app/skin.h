// Skeuomorphic drawing kit on top of ImDrawList: procedural textures (linen, brushed metal, leather,
// paper, treemap cushion), glossy controls, inset wells, embossed text and vector icons.
#pragma once

#include <cstdint>

#include "imgui.h"

namespace skin {

struct Fonts {
    ImFont* regular = nullptr;
    ImFont* bold = nullptr;
};
extern Fonts fonts;

enum class Tex { Linen, Metal, Leather, Paper, Pillow, Count };
struct TextureInfo {
    ImTextureID id = ImTextureID_Invalid;
    ImVec2 size{1, 1};
};
const TextureInfo& texture(Tex t);

void init();        // fonts, style, textures. Call once after the ImGui context and renderer exist.

// ---- colours -------------------------------------------------------------------------------
ImU32 rgba(int r, int g, int b, int a = 255);
ImU32 mix(ImU32 a, ImU32 b, float t);
ImU32 lighten(ImU32 c, float t);  // towards white
ImU32 darken(ImU32 c, float t);   // towards black
ImU32 withAlpha(ImU32 c, int a);
ImU32 categoryColor(int category);  // fsz::Category as int
inline constexpr ImU32 kFolderColor = IM_COL32(125, 143, 163, 255);

// ---- primitives ----------------------------------------------------------------------------
void gradientRect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 top, ImU32 bottom, float rounding = 0,
                  ImDrawFlags flags = 0);
void tile(ImDrawList* dl, Tex t, ImVec2 a, ImVec2 b, ImU32 tint = IM_COL32_WHITE, float scale = 1.0f);
void shadow(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, float radius, float alpha, ImVec2 offset = {0, 2});
void insetWell(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, ImU32 fill, bool darkBackground = false);
void gloss(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, float strength = 0.45f);
void stitches(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, ImU32 col, float dash = 5, float gap = 3);
void text(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* s, const char* end = nullptr);
// Letterpress: a light line under dark text, or a dark line over light text.
void embossed(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* s, bool onDark = false);
void textClipped(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, float maxWidth, ImU32 col, const char* s);
ImVec2 measure(ImFont* font, float size, const char* s, const char* end = nullptr);

// ---- surfaces ------------------------------------------------------------------------------
void metalPanel(ImDrawList* dl, ImVec2 a, ImVec2 b, bool unifiedTop = true);
void linenPanel(ImDrawList* dl, ImVec2 a, ImVec2 b);
void leatherCard(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding = 14);
void paperCard(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding = 6);
void sourceListBackground(ImDrawList* dl, ImVec2 a, ImVec2 b);
void lcdPanel(ImDrawList* dl, ImVec2 a, ImVec2 b);
void cushion(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 base);  // treemap tile

// ---- controls (ImGui items) ----------------------------------------------------------------
enum class Look { Metal, Aqua, Graphite, Red, Green, Leather };
bool button(const char* id, const char* label, ImVec2 size, Look look = Look::Metal, bool enabled = true,
            int icon = -1);
bool checkbox(const char* id, bool* v);
bool segmented(const char* id, const char* const* labels, int count, int* current, float height = 24);
bool searchField(const char* id, char* buf, size_t bufSize, float width, const char* placeholder);
void progressBar(ImDrawList* dl, ImVec2 a, ImVec2 b, float fraction, bool indeterminate, float time);
void sizeBar(ImDrawList* dl, ImVec2 a, ImVec2 b, float fraction, ImU32 color);
float badge(ImDrawList* dl, ImVec2 rightCenter, const char* s, ImU32 fill = IM_COL32(140, 155, 175, 255));
void pill(ImDrawList* dl, ImVec2 pos, const char* s, ImU32 fill, float* outWidth = nullptr);
void hud(const char* message, float alpha);  // translucent black HUD at the bottom of the window

// ---- icons ---------------------------------------------------------------------------------
enum Icon {
    IconFolder, IconFile, IconDisk, IconHome, IconBack, IconForward, IconUp, IconSearch, IconTrash, IconSparkle,
    IconCode, IconCopies, IconChart, IconBig, IconBasket, IconMap, IconChooser, IconReveal, IconWarning, IconStop,
    IconRefresh, IconCount
};
void icon(ImDrawList* dl, Icon i, ImVec2 center, float size, ImU32 col);
void folderIcon(ImDrawList* dl, ImVec2 center, float size, bool package = false);
void fileIcon(ImDrawList* dl, ImVec2 center, float size, ImU32 band);
void driveIcon(ImDrawList* dl, ImVec2 center, float size);

}  // namespace skin
