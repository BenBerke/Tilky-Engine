# Applies Tilky's small additions to the goossens ImGuiColorTextEdit
# (github.com/goossens/ImGuiColorTextEdit). Every change is marked "Tilky:"
# in the source.
#
# To update the editor: copy a new upstream TextEditor.cpp / TextEditor.h over
# these, then run `python TilkyPatches.py .` from this folder. It stops with
# a message if an edit no longer fits the new code. The languages folder and
# TextEditorLanguages.h are trimmed to Lua and GLSL by hand.
import sys, re

root = sys.argv[1]
hp = root + '/TextEditor.h'
cp = root + '/TextEditor.cpp'
h = open(hp, encoding='utf-8').read()
c = open(cp, encoding='utf-8').read()

def once(text, old, new, what):
    n = text.count(old)
    if n != 1:
        sys.exit(f'{what}: expected 1 match, found {n}')
    return text.replace(old, new)

# 1. Document text version: bumped on every change, so callers can cache work per text.
doc_start = h.index('\tclass Document : public std::vector<Line> {')
doc_end = h.index('\t\tbool updated = false;', doc_start)
body = h[doc_start:doc_end]
count = body.count('\t\t\tupdated = true;\n')
if count != 4: sys.exit(f'document setText sites: {count}')
body = body.replace('\t\t\tupdated = true;\n', '\t\t\tupdated = true;\n\t\t\tversion++; // Tilky\n')
body = once(body, '\t\tinline bool isUpdated() const { return updated; }\n',
            '\t\tinline bool isUpdated() const { return updated; }\n'
            '\t\t// Tilky: bumped by every change to the text\n'
            '\t\tinline size_t getVersion() const { return version; }\n', 'getVersion')
h = h[:doc_start] + body + h[doc_end:]
h = once(h, '\t\tbool updated = false;\n\n\t\tstd::function<bool(ImWchar)> wordCodePointValidator;',
         '\t\tbool updated = false;\n\t\tsize_t version = 1; // Tilky\n\n\t\tstd::function<bool(ImWchar)> wordCodePointValidator;', 'version member')

c = once(c, '\tupdateIndents(config, start.line, end.line);\n\tupdated = true;\n\treturn end;\n}',
         '\tupdateIndents(config, start.line, end.line);\n\tupdated = true;\n\tversion++; // Tilky\n\treturn end;\n}', 'insertText version')
c = once(c, '\tupdateIndents(config, start.line, start.line);\n\tupdated = true;\n}',
         '\tupdateIndents(config, start.line, start.line);\n\tupdated = true;\n\tversion++; // Tilky\n}', 'deleteText version')

# 2. GetText gives the file back as it was read: no newline is added after the last line.
old_nl = '\t\t\t\tif (line != std::prev(end()) || line->size()) {\n'
if h.count(old_nl) != 2: sys.exit(f'trailing newline sites: {h.count(old_nl)}')
h = h.replace(old_nl, '\t\t\t\t// Tilky: no newline after the last line (upstream adds one), so a file saves byte for byte\n'
                      '\t\t\t\tif (line != std::prev(end())) {\n')

# 3. Public API additions.
api = '''
	// Tilky additions -----------------------------------------------------

	// Changes whenever the text changes (typing, undo, SetText, any API edit).
	inline size_t GetTextVersion() const { return document.getVersion(); }

	// Called inside Render, right after the built-in colorizer has run on a
	// changed text (and whenever RequestColorOverlay was called), so the
	// application can recolor glyphs with SetGlyphColors. Brackets and
	// folding read the colors after it.
	inline void SetColorOverlay(std::function<void()> callback) { colorOverlay = std::move(callback); colorOverlayPending = true; }
	inline void RequestColorOverlay() { colorOverlayPending = true; }
	// Colors of line `line`, one per glyph (codepoint) from the start; extra entries are ignored.
	inline void SetGlyphColors(size_t line, const Color* colors, size_t count) {
		if (line >= document.size()) return;
		auto& glyphs = document[line];
		const size_t n = std::min(count, glyphs.size());
		for (size_t i = 0; i < n; i++) glyphs[i].color = colors[i];
	}

	// Extra indent levels (0 or more) for the line Enter starts at `pos` (the text before it stays),
	// on top of copying that line's indentation. Without one, only an
	// opening { or [ indents.
	inline void SetAutoIndentCallback(std::function<int(DocPos pos)> callback) { autoIndentCallback = std::move(callback); }

	// Off for a frame while the application's own popup uses the keys or the mouse.
	inline void SetHandleKeyboardInputs(bool value) { handleKeyboard = value; }
	inline void SetHandleMouseInputs(bool value) { handleMouse = value; }
'''
h = once(h, '\tinline void SetPalette(const Palette& newPalette)', api.lstrip('\n') + '\n\tinline void SetPalette(const Palette& newPalette)', 'api')

h = once(h, '\tbool focusOnEditor = false;',
         '\tbool focusOnEditor = false;\n\n'
         '\t// Tilky\n'
         '\tstd::function<void()> colorOverlay;\n'
         '\tbool colorOverlayPending = false;\n'
         '\tstd::function<int(DocPos pos)> autoIndentCallback;\n'
         '\tbool handleKeyboard = true;\n'
         '\tbool handleMouse = true;', 'private members')

c = once(c, '\t\thandleKeyboardInputs();\n',
         '\t\t// Tilky: SetHandleKeyboardInputs. Switched off, a focused editor still claims\n'
         '\t\t// the keyboard, so the application\'s shortcuts stay quiet that frame.\n'
         '\t\tif (handleKeyboard) {\n'
         '\t\t\thandleKeyboardInputs();\n\n'
         '\t\t} else if (ImGui::IsWindowFocused()) {\n'
         '\t\t\tImGui::GetCurrentContext()->PlatformImeData.WantTextInput = true;\n'
         '\t\t\tImGui::SetNextFrameWantCaptureKeyboard(true);\n'
         '\t\t}\n', 'keyboard flag')
c = once(c, '\t\thandleMouseInteractions();\n', '\t\tif (handleMouse) handleMouseInteractions(); // Tilky: SetHandleMouseInputs\n', 'mouse flag')

c = once(c, '\tpreserveScrolling();\n\tcolorizer.update(config, document);\n',
         '\tpreserveScrolling();\n\tconst bool recolored = colorizer.update(config, document);\n'
         '\t// Tilky: the application recolors after the colorizer, before brackets and folding read the colors\n'
         '\tif (colorOverlay && (recolored || colorOverlayPending || document.isUpdated())) {\n'
         '\t\tcolorOverlayPending = false;\n'
         '\t\tcolorOverlay();\n'
         '\t}\n', 'overlay hook')

c = once(c, '''		// determine text to insert
		std::string insert = "\\n" + whitespace;
		auto newCursorIndex = whitespace.size();

		// handle special cases
		if (previousChar == CodePoint::openCurlyBracket || previousChar == CodePoint::openSquareBracket) {''',
'''		// determine text to insert
		std::string insert = "\\n" + whitespace;
		auto newCursorIndex = whitespace.size();

		// Tilky: the application's extra indent levels (Lua: after then/do/function...)
		const int extraLevels = autoIndentCallback ? autoIndentCallback(start) : 0;

		if (extraLevels > 0 && previousChar != CodePoint::openCurlyBracket && previousChar != CodePoint::openSquareBracket) {
			for (int level = 0; level < extraLevels; level++) {
				if (config.insertSpacesOnTabs) {
					insert.append(config.tabSize, ' ');
					newCursorIndex += config.tabSize;

				} else {
					insert += '\\t';
					newCursorIndex++;
				}
			}
		}

		// handle special cases
		if (previousChar == CodePoint::openCurlyBracket || previousChar == CodePoint::openSquareBracket) {''', 'auto indent')

# 5. Typing a closer right before the same closer steps over it (not only
#    straight after the pair was inserted), like VS Code.
c = once(c, """void TextEditor::handleCharacter(ImWchar codepoint) {
	const auto transaction = startTransaction(false);
""", """void TextEditor::handleCharacter(ImWchar codepoint) {
	const auto transaction = startTransaction(false);

	// Tilky: a typed ) ] } " ' right before the same character steps over it
	if (!config.overwrite && config.completePairedGlyphs && !cursors.hasMultiple() && !cursors.anyHasSelection() && CodePoint::isPairCloser(codepoint)) {
		const auto pos = cursors.getCurrent().getSelectionEnd();
		const auto& line = document[pos.line];

		if (pos.index < line.size() && line[pos.index].codepoint == codepoint) {
			completePairCloser = 0;
			moveRight(false, false);
			return;
		}
	}
""", 'type over')

# 6. Typed characters in a row become one undo step, broken where whitespace
#    starts after other text: Ctrl+Z takes back about a word, not a letter.
c = once(c, """		char utf8[4];
		insertTextIntoAllCursors(transaction, std::string_view(utf8, CodePoint::write(utf8, codepoint)));
	}

	endTransaction(transaction);
""", """		char utf8[4];
		const bool typed = !config.overwrite && !cursors.hasMultiple() && !cursors.anyHasSelection(); // Tilky
		insertTextIntoAllCursors(transaction, std::string_view(utf8, CodePoint::write(utf8, codepoint)));
		transaction->typing = typed; // Tilky: see Transactions::add
	}

	endTransaction(transaction);
""", 'typing flag')
h = once(h, """		void addDelete(DocPos start, DocPos end, std::string_view text) { emplace_back(Action::Type::deleteText, start, end, text); };
""", """		void addDelete(DocPos start, DocPos end, std::string_view text) { emplace_back(Action::Type::deleteText, start, end, text); };

		// Tilky: one typed character (see Transactions::add)
		bool typing = false;
""", 'typing member')
c = once(c, """void TextEditor::Transactions::add(const std::shared_ptr<Transaction>& transaction) {
	resize(undoIndex);
	push_back(transaction);
	undoIndex++;
	version++;
""", """void TextEditor::Transactions::add(const std::shared_ptr<Transaction>& transaction) {
	resize(undoIndex);

	// Tilky: a typed character right after the previous one joins its undo
	// step, unless it starts whitespace after other text
	bool merged = false;

	if (transaction->typing && undoIndex > 0 && !aggregating && transaction->size() == 1) {
		auto& last = at(undoIndex - 1);
		const auto& action = transaction->front();

		if (last->typing && last->size() && last->back().type == Action::Type::insertText &&
			action.type == Action::Type::insertText && last->back().end == action.start && !action.text.empty() && !last->back().text.empty()) {

			const auto isSpace = [](char ch) { return ch == ' ' || ch == '\\t'; };
			const bool startsWhitespace = isSpace(action.text.front()) && !isSpace(last->back().text.back());

			if (!startsWhitespace) {
				last->push_back(action);
				last->setAfterState(transaction->getAfterState());
				merged = true;
			}
		}
	}

	if (!merged) {
		push_back(transaction);
		undoIndex++;
	}

	version++;
""", 'merge typing')

# 7. Markers and squiggles keep their own message when lines are deleted:
#    upstream stores the new index in a bool, so the third and later ones mix up.
old_index = '\t\t\tbool index = 0;'
if c.count(old_index) != 2: sys.exit(f'compress index sites: {c.count(old_index)}')
c = c.replace(old_index, '\t\t\tsize_t index = 0; // Tilky: was bool, which mixed up the third and later ones')

h = once(h, '//\tTextEditor - A syntax highlighting text editor for Dear ImGui.',
         '//\tTextEditor - A syntax highlighting text editor for Dear ImGui.\n'
         '//\n//\tTilky: vendored from github.com/goossens/ImGuiColorTextEdit (22dd074, 2026-12-14)\n'
         '//\twith a few additions, each marked "Tilky:" (GetTextVersion, SetColorOverlay,\n'
         '//\tSetGlyphColors, SetAutoIndentCallback, SetHandleKeyboard/MouseInputs, no\n'
         '//\tnewline added after the last line by GetText).', 'header note')

open(hp, 'w', encoding='utf-8', newline='\r\n').write(h)
open(cp, 'w', encoding='utf-8', newline='\r\n').write(c)
print('patched')
