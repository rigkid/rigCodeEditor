#include "CodeEditorWindow.h"

#include <cstring>
#include <imgui.h>
#include <imgui_internal.h>

namespace rigkit {
namespace {

bool isFileWindowTitle(const char* name) {
	return name && (std::strstr(name, "###codebuf.") != nullptr ||
					std::strstr(name, "###codeloose.") != nullptr);
}

/** @brief Dock id of another code-file window, or the legacy "Code Editor" node. */
ImGuiID peerCodeDock(const char* selfName) {
	ImGuiContext* ctx = ImGui::GetCurrentContext();
	if (!ctx) {
		return 0;
	}
	auto matches = [](const char* name) {
		return isFileWindowTitle(name) || (name && std::strcmp(name, "Code Editor") == 0);
	};
	for (ImGuiWindowSettings* settings = ctx->SettingsWindows.begin(); settings != nullptr;
		 settings = ctx->SettingsWindows.next_chunk(settings)) {
		const char* name = settings->GetName();
		if (!settings->DockId || !matches(name)) {
			continue;
		}
		if (selfName && std::strcmp(name, selfName) == 0) {
			continue;
		}
		return settings->DockId;
	}
	for (ImGuiWindow* window : ctx->Windows) {
		if (!window || !window->DockId || !matches(window->Name)) {
			continue;
		}
		if (selfName && window->Name && std::strcmp(window->Name, selfName) == 0) {
			continue;
		}
		return window->DockId;
	}
	return 0;
}

} // namespace

CodeEditorWindow::CodeEditorWindow(const std::string& title)
	: ImGuiPanel(title, ImGuiWindowFlags_MenuBar) {
	setCategory("Edit");
	m_panel.setup();
}

void CodeEditorWindow::render() {
	if (isVisible()) {
		const bool fileWindow = isFileWindowTitle(m_title.c_str());
		if (fileWindow && !m_peerDockApplied) {
			m_peerDockApplied = true;
			if (ImGuiID dock = peerCodeDock(m_title.c_str())) {
				ImGui::SetNextWindowDockID(dock, ImGuiCond_Once);
			}
		}
		if (!fileWindow) {
			// Undocked default footprint for heroes / first open (dock layout may override).
			ImGui::SetNextWindowPos(ImVec2(20.f, 44.f), ImGuiCond_FirstUseEver);
		}
		ImGui::SetNextWindowSize(ImVec2(1040.f, 640.f), ImGuiCond_FirstUseEver);
	}
	ImGuiPanel::render();
}

void CodeEditorWindow::renderContents() {
	m_panel.drawContents();
}

} // namespace rigkit
