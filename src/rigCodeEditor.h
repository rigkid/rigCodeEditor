#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "TextEditor.h"
#include "core/pack/IPack.h"

struct ImFont;

namespace rigkit {

class CodeEditorWindow;
class MEcs;

/**
 * @brief Shared ImGui code-editor pack for tool apps.
 * @details Registers a Code Editor window via IMui / MWindow. Mirrors every
 * `CCode` entity into tabs (edits write back); apps may also seed the window
 * with getText / setText. Files dropped on the window open as tabs.
 * `Options::windowPerBuffer` gives each buffer its own dockable window instead.
 * Vendors ImGuiColorTextEdit under third_party/.
 */
class rigCodeEditor : public IPack {
  public:
	/** @brief Bootstrap - register window, visibility, editor font size. */
	struct Options {
		bool registerWindow = true;
		bool windowVisible = true; ///< Hero default; hide then show when the app needs it.
		float fontSize = 14.f;
		/// One dockable window per `CCode` buffer and per dropped file.
		/// Off keeps a single Code Editor whose files are tabs.
		bool windowPerBuffer = false;
	};

	rigCodeEditor();
	explicit rigCodeEditor(Options opts);
	~rigCodeEditor() override;

	bool init() override;
	void setup() override;
	void update(float deltaTime) override;
	void cleanup() override;

	const Options& options() const { return m_opts; }
	ImFont* editorFont() const { return m_font; }

	/**
	 * @brief Highlighted inline TextEditor for a `CCode` buffer.
	 * @details Shared by Properties and kit panels (e.g. Snippets). Same slots  -
	 * edits stay in sync when both are visible.
	 */
	bool drawLightEdit(uint32_t entity, std::string& text, const std::string& language,
					   float height, bool readOnly);

	/**
	 * @brief Run @p hook on every code window, including ones opened later.
	 * @details Plotter UI uses this for the resource menu and the print-time note.
	 */
	void addWindowHook(std::function<void(CodeEditorWindow&)> hook);

  private:
	struct PropLightEditor {
		TextEditor editor;
		std::string language;
		std::string mirror; ///< Last text pushed to / pulled from the widget
		bool seeded = false;
	};

	/** @brief Mirror every `CCode` entity into the editor tabs. */
	void syncCodeBuffers(MEcs& ecs);
	void wirePropertiesHooks();
	void configureCodeWindow(CodeEditorWindow& win, bool fileWindow);
	CodeEditorWindow* openLoose(const std::string& path, bool show);
	void syncPerBuffer(MEcs& ecs);
	void refreshLooseTitles();
	void drainFileActions();

	struct CodeSurface {
		bool fromEntity = false;
		uint32_t entityId = 0;
		std::string stableId;
		std::string title;
		std::string fallbackLabel;
		CodeEditorWindow* window = nullptr;
	};
	struct FileAction {
		bool open = false;
		std::string path;
	};

	Options m_opts;
	ImFont* m_font = nullptr;
	bool m_fontHookRegistered = false;
	bool m_windowsReady = false;
	CodeEditorWindow* m_window = nullptr;
	/// Cheap change detector so tabs are rebuilt only when buffers differ.
	std::string m_bufferSignature;
	std::unordered_map<uint32_t, PropLightEditor> m_propEditors;
	std::vector<CodeSurface> m_surfaces;
	std::vector<std::function<void(CodeEditorWindow&)>> m_windowHooks;
	std::vector<FileAction> m_fileActions;
	int m_looseSerial = 0;
	uint32_t m_pendingFocus = 0xFFFFFFFFu;
};

} // namespace rigkit
