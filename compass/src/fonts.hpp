// The compass's own fonts (test build 6, style option B): Cinzel for headings, compass letters and the area
// name; EB Garamond for all other text. Both SIL OFL 1.1, embedded in the add-on (fonts.rc; licences in
// compass/fonts/). ReShade 6.9's ImGui function table has no ImFontAtlas calls, so an add-on can't add
// fonts to ReShade's atlas: Windows (GDI) draws the glyphs at the sizes the compass uses into one texture
// of our own, created through ReShade's device, and text is drawn as textured quads. Until that texture
// is ready, or if anything fails, text falls back to ReShade's own font (the log says which).
#pragma once
#define ImTextureID ImU64
#include <imgui.h>
#include <reshade.hpp>

namespace fonts
{
	enum Face { Body = 0, Heading = 1 };

	// Called every overlay frame: starts the glyph build (on a worker thread) for this screen height and
	// creates the texture once the glyphs are ready. Logs once what loaded.
	void update(reshade::api::effect_runtime *rt, void *module, float screen_height);
	bool ready();
	void release(reshade::api::effect_runtime *rt); // the device is going away

	ImVec2 measure(Face face, float px, const char *utf8);
	void draw(ImDrawList *dl, Face face, float px, ImVec2 pos, ImU32 col, const char *utf8);
}
