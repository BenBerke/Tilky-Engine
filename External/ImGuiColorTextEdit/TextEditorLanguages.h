//	TextEditor - A syntax highlighting text editor for Dear ImGui.
//	Copyright (c) 2024-2026 Johan A. Goossens. All rights reserved.
//
//	This work is licensed under the terms of the MIT license.
//	For a copy, see <https://opensource.org/licenses/MIT>.


#pragma once


//	This file configures the language definitions. By default, all provided languages are included.
//	If you want to save space, you can deactivate/remove unwanted/unused definitions from this file
//	by commenting out or removing the corresponding include and RegisterLanguage statements.
//
//	One important note is that some languages reuse parts of the C language definition so although you
//	might not need C directly, if you use AngelScript, C++, C#, GLSL, HLSL, JavaScript, Lua, Python, Shell, SQL or Wgsl,
//	the C definition is automatically included.
//
//	If you want to add your own languages, you must create new language definition files in a place where
//	the compiler can find them and add an include and RegisterLanguage statement below below for each
//	language. Any of the language definitions in the languages folder can be used as a template.

#include "languages/TextEditorC.h"
#include "languages/TextEditorGlsl.h"
#include "languages/TextEditorLua.h"


//
//	TextEditorLanguages
//
//	Tilky: trimmed to the languages the engine uses (Lua, GLSL)
//

struct TextEditorLanguages {
	static void registerLanguages() {
		TextEditor::RegisterLanguage("GLSL", TextEditorGlsl::getDefinition, {".glsl"});
		TextEditor::RegisterLanguage("Lua", TextEditorLua::getDefinition, {".lua"});
	}
};
