#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "TextEditor.h"
#include "TextEditorFindReplace.h"
#include "imgui.h"

namespace rigkit {

/**
 * @brief Full code-editor chrome (menu, find/replace, open-file tabs).
 * @details Draw into an existing ImGui window begun with ImGuiWindowFlags_MenuBar.
 * Host buffers and disk opens appear as Sublime-style tabs above the editor.
 */
class TextEditorPanel {
  public:
	using ConfirmPath = std::function<void(const std::string& path)>;

	/// Refuse loads larger than this (TextEditor builds one glyph per character).
	static constexpr std::size_t kMaxLoadBytes = 2 * 1024 * 1024;

	void setup();

	/// Host open/save (IMui FileDialogs - extension filters like ".py", ".*").
	void setDialogCallbacks(
		std::function<void(const std::string& title, std::vector<std::string> filters,
						   ConfirmPath onConfirm)>
			openFile,
		std::function<void(const std::string& title, std::vector<std::string> filters,
						   ConfirmPath onConfirm)>
			saveFile);

	/** @brief Menu bar + tabs + editor + status - call inside an open ImGui window. */
	void drawContents();

	/**
	 * @brief New, open, save, close, and find shortcuts for the focused window.
	 * @details Call once per frame from the host window. `drawContents` already
	 * does this. A host that draws its own menu bar calls this, then `drawMenus`
	 * and `drawBody`.
	 */
	void handleShortcuts();

	/**
	 * @brief File, Edit, and View menus.
	 * @details Call between `BeginMenuBar` and `EndMenuBar`. Does not open the
	 * menu bar itself, so a host can add its own menus on the same bar.
	 */
	void drawMenus();

	/**
	 * @brief Toolbar, find bar, tabs, editor, and status. No menu bar.
	 * @details The find bar stays hidden until Find or Ctrl+F. Regex is the
	 * `[.*]` toggle on that bar.
	 */
	void drawBody();

	/** @brief Empty the buffer and drop its disk path. */
	void clearBuffer();

	void setText(const std::string& text,
				 TextEditor::LanguageDefinitionId lang = TextEditor::LanguageDefinitionId::None);
	std::string getText() const;
	void setLanguage(TextEditor::LanguageDefinitionId lang);

	struct SidebarAction {
		std::string label;
		std::function<void()> onClick;
	};
	/**
	 * @brief One host-supplied source tab - a file or a live buffer.
	 * @details Set `read` to back the entry with memory instead of disk; `write`
	 * then receives every edit, making the host's buffer the source of truth.
	 * Without `write` the entry loads read-only.
	 */
	struct SidebarEntry {
		std::string id; ///< Stable key across rebuilds; falls back to `label`.
		std::string label;
		std::string path;
		bool isActive = false;
		std::vector<SidebarAction> actions;
		std::function<std::string()> read;
		std::function<void(const std::string&)> write;
		TextEditor::LanguageDefinitionId lang = TextEditor::LanguageDefinitionId::None;
		/// Bump when the backing buffer changed underneath the editor.
		uint32_t revision = 0;
	};
	void setSidebarEntries(std::vector<SidebarEntry> entries);

	/**
	 * @brief Activate the host tab whose `id` matches (no-op if missing).
	 * @details Re-selecting the tab already shown reloads it from its
	 * backing buffer, so a host that just swapped the buffer text (and
	 * bumped `revision`) can call this to make the editor follow.
	 */
	bool selectSidebarEntryById(const std::string& id);

	/**
	 * @brief Id of the host tab currently shown.
	 * @return The entry `id` (or its label when it has no id). Empty when a
	 * disk-opened file is active or no host tab is selected - hosts that mirror
	 * the editor selection (a live preview, say) should leave their own
	 * selection alone while this is empty.
	 */
	std::string selectedSidebarId() const;

	/** @brief Show disk-opened buffers as closable tabs (default on). */
	void setOpenFilesSidebarEnabled(bool enabled) { m_openFilesSidebar = enabled; }
	bool isOpenFilesSidebarEnabled() const { return m_openFilesSidebar; }

	/** @brief Draw the tab strip. Off when this window is a single file. */
	void setShowTabBar(bool enabled) { m_showTabBar = enabled; }

	/**
	 * @brief Hand New / Open / Close to the host.
	 * @details Set when each file is its own window. Empty callbacks keep the
	 * in-panel tab behavior. Invoked from the menu and shortcuts; the host
	 * should defer window creation until after the current ImGui frame.
	 */
	void setFileActions(std::function<void()> onNew, std::function<void(const std::string&)> onOpen,
						std::function<void()> onClose) {
		m_onNew = std::move(onNew);
		m_onOpen = std::move(onOpen);
		m_onClose = std::move(onClose);
	}

	struct StatusNote {
		std::string label;
		std::string tooltip;
	};
	/**
	 * @brief Extra status-bar text for the buffer on screen.
	 * @details Called when the undo index or language changes, with the full
	 * buffer text. Empty label draws nothing. Not called every frame.
	 */
	void setStatusNote(
		std::function<StatusNote(const std::string& text, const char* language)> fn) {
		m_statusNoteFn = std::move(fn);
		m_statusNoteUndo = -1;
	}

	const std::string& filePath() const { return m_filePath; }

	/**
	 * @brief Open a disk path as its own tab.
	 * @details Reloads when that path is already open. Directories are refused.
	 * Does not create a `CCode` entity.
	 */
	void openPath(const std::string& path);
	/** @brief Load @p path into this panel. Does not call the Open file action. */
	void loadPath(const std::string& path);

	void setHighlightLine(int line);
	void setCursorLine(int line);
	int getCursorLine() const;
	int getLineCount() const;
	int getUndoIndex() const;

	void setSyncPlaybackFromCursor(bool enabled) { m_syncPlaybackFromCursor = enabled; }
	void setOnCursorLineChanged(std::function<void(int line)> cb) {
		m_onCursorLineChanged = std::move(cb);
	}

	void setToolbarDraw(std::function<void()> cb) { m_toolbarDraw = std::move(cb); }

	/**
	 * @brief Optional File to Open to Resource menu body (drawn live each frame).
	 * @details When set, File to Open becomes a submenu: File... + Resource to ....
	 */
	void setOpenResourceMenuDraw(std::function<void()> cb) {
		m_openResourceMenuDraw = std::move(cb);
	}

	void showFind(bool withReplace = false) { m_findReplace.showFind(withReplace); }
	void handleFindReplaceShortcuts() { m_findReplace.handleShortcuts(); }

	TextEditor& editor() { return m_editor; }
	const TextEditor& editor() const { return m_editor; }

	/** @brief Monospace editor font (JetBrains Mono). */
	void setFont(ImFont* font) {
		m_font = font;
		m_editor.SetFont(font);
	}

  private:
	struct OpenBuffer {
		std::string path;
		std::string text;
		TextEditor::LanguageDefinitionId lang = TextEditor::LanguageDefinitionId::None;
	};

	std::vector<std::string> dialogFilters() const;
	void openFromDialog();
	void saveFromMenu();
	void saveAsFromMenu();

	TextEditor::LanguageDefinitionId languageForPath(const std::string& path) const;
	void detectLanguage(const std::string& path);
	bool readFileText(const std::string& path, std::string& outText, std::string& err) const;
	void stashActiveBuffer();
	void activateSidebarEntry(int index);
	void loadSidebarEntry(int index);
	/** @brief Push editor text back into the active host buffer. */
	void flushSidebarEntry();
	void activateOpenFile(int index);
	void closeOpenFile(int index);
	void newDocument();
	void invalidateStatusNote() { m_statusNoteUndo = -1; }
	void renameActivePath(const std::string& path);
	void writeActiveToDisk(const std::string& path);

	TextEditor m_editor;
	ImFont* m_font = nullptr;
	std::string m_filePath;
	std::string m_statusMessage;

	std::function<void(const std::string& title, std::vector<std::string> filters, ConfirmPath)>
		m_openFile;
	std::function<void(const std::string& title, std::vector<std::string> filters, ConfirmPath)>
		m_saveFile;

	TextEditorFindReplace m_findReplace;

	std::vector<SidebarEntry> m_sidebarEntries;
	int m_sidebarSelected = -1;
	uint32_t m_sidebarRevision = 0; ///< Revision of the entry currently loaded.
	int m_lastUndoIndex = 0;		///< Cheap edit detector for buffer write-back.

	bool m_openFilesSidebar = true;
	bool m_showTabBar = true;
	std::function<void()> m_onNew;
	std::function<void(const std::string&)> m_onOpen;
	std::function<void()> m_onClose;
	std::function<StatusNote(const std::string&, const char*)> m_statusNoteFn;
	std::string m_statusNote;
	std::string m_statusNoteTip;
	int m_statusNoteUndo = -1;
	std::string m_statusNoteLang;
	bool m_statusNotePending = false;
	double m_statusNoteDue = 0;
	std::vector<OpenBuffer> m_openFiles;
	int m_activeOpenFile = -1;
	// One-shot tab to show. SetSelected every frame snaps the click back and
	// stashes this buffer's text into the other file.
	int m_pendingSidebar = -1;
	int m_pendingOpen = -1;

	int m_highlightLine = -1;
	bool m_syncPlaybackFromCursor = false;
	int m_lastReportedCursorLine = -1;
	std::function<void(int)> m_onCursorLineChanged;
	std::function<void()> m_toolbarDraw;
	std::function<void()> m_openResourceMenuDraw;
};

} // namespace rigkit
