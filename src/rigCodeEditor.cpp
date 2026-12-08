#include "rigCodeEditor.h"

#include "CAssetRef.h"
#include "CCode.h"
#include "CodeEditorFonts.h"
#include "CodeEditorWindow.h"
#include "MWindow.h"
#include "Mui.h"
#include "PropertiesWindow.h"
#include "TextEditorView.h"
#include "core/IMui.h"
#include "core/RigKitEngine.h"
#include "core/pack/PackRegistry.h"
#include "ecs/MEcs.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <imgui.h>
#include <memory>
#include <spdlog/spdlog.h>
#include <string>
#include <vector>

namespace rigkit {
namespace {

/** @brief `CCode::language` id to highlighter. Unknown ids stay unhighlighted. */
TextEditor::LanguageDefinitionId languageFromId(const std::string& id) {
	using Lang = TextEditor::LanguageDefinitionId;
	if (id == "gcode" || id == "nc")
		return Lang::Gcode;
	if (id == "svg" || id == "xml")
		return Lang::Xml;
	if (id == "python" || id == "py")
		return Lang::Python;
	if (id == "json")
		return Lang::Json;
	if (id == "cpp" || id == "c" || id == "h")
		return Lang::Cpp;
	if (id == "cs")
		return Lang::Cs;
	if (id == "lua")
		return Lang::Lua;
	if (id == "sql")
		return Lang::Sql;
	if (id == "glsl")
		return Lang::Glsl;
	if (id == "hlsl")
		return Lang::Hlsl;
	if (id == "markdown" || id == "md")
		return Lang::Markdown;
	if (id == "fea")
		return Lang::Fea;
	if (id == "csv" || id == "tsv")
		return Lang::Csv;
	return Lang::None;
}

TextEditorPanel::SidebarEntry sidebarEntryFor(entt::registry* reg, entt::entity e) {
	const auto& code = reg->get<ecs::CCode>(e);
	TextEditorPanel::SidebarEntry entry;
	entry.id = std::to_string(static_cast<std::uint32_t>(e));
	entry.label = code.dirty ? code.name + " *" : code.name;
	if (reg->all_of<ecs::CAssetRef>(e)) {
		entry.path = reg->get<ecs::CAssetRef>(e).path;
	}
	entry.lang = languageFromId(code.language);
	entry.revision = code.epoch;
	entry.read = [reg, e]() -> std::string {
		return reg->valid(e) && reg->all_of<ecs::CCode>(e) ? reg->get<ecs::CCode>(e).text
														   : std::string{};
	};
	if (!code.readOnly) {
		entry.write = [reg, e](const std::string& text) {
			if (!reg->valid(e) || !reg->all_of<ecs::CCode>(e)) {
				return;
			}
			auto& target = reg->get<ecs::CCode>(e);
			if (target.text == text) {
				return;
			}
			target.text = text;
			target.dirty = true;
			++target.touch;
		};
	}
	return entry;
}

MWindow* windowManagerOf(RigKitEngine* engine) {
	auto* ui = engine ? engine->getUiManager() : nullptr;
	auto* mui = dynamic_cast<Mui*>(ui);
	return mui ? mui->getWindowManager() : nullptr;
}

} // namespace

rigCodeEditor::rigCodeEditor() : rigCodeEditor(Options{}) {}

rigCodeEditor::rigCodeEditor(Options opts) : IPack("rigCodeEditor"), m_opts(opts) {}

rigCodeEditor::~rigCodeEditor() {
	auto* engine = getEngine();
	auto* mui = engine ? dynamic_cast<Mui*>(engine->getUiManager()) : nullptr;
	if (mui) {
		mui->setUnclaimedFileDropHandler(nullptr);
	}
}

bool rigCodeEditor::init() {
	spdlog::info("[rigCodeEditor] init");
	return true;
}

void rigCodeEditor::setup() {
	auto* engine = getEngine();
	if (!engine) {
		return;
	}
	auto* ui = engine->getUiManager();
	auto* mui = dynamic_cast<Mui*>(ui);
	if (!mui) {
		spdlog::warn("[rigCodeEditor] no IMui - skip Code Editor (need rigImGui)");
		return;
	}

	// One hook per pack instance; reloadFonts still re-runs registered hooks.
	if (!m_fontHookRegistered) {
		mui->registerFontAtlasHook([this](ImFontAtlas& atlas) {
			m_font = loadCodeEditorFont(atlas, m_opts.fontSize);
			if (m_font) {
				if (m_window) {
					m_window->setEditorFont(m_font);
				}
				for (auto& surface : m_surfaces) {
					if (surface.window) {
						surface.window->setEditorFont(m_font);
					}
				}
			}
			for (auto& [id, slot] : m_propEditors) {
				(void)id;
				if (m_font) {
					slot.editor.SetFont(m_font);
				}
			}
		});
		m_fontHookRegistered = true;
	}

	wirePropertiesHooks();

	if (!m_opts.registerWindow) {
		spdlog::info("[rigCodeEditor] registerWindow=false - inline light edit only");
		return;
	}

	auto* wm = mui->getWindowManager();
	if (!wm) {
		return;
	}

	if (!m_opts.windowPerBuffer) {
		auto win = wm->createWindow<CodeEditorWindow>();
		m_window = win.get();
		configureCodeWindow(*win, false);
		if (m_opts.windowVisible) {
			wm->showWindow("Code Editor");
		}
	}

	// Re-wire now that a window may exist (Open in Code Editor needs it).
	wirePropertiesHooks();

	m_windowsReady = true;

	// File dialogs own the GLFW drop callback and reinstall it every frame.
	// Unclaimed drops (no dialog open) open here. Per-buffer mode queues the
	// open until Update so MWindow is not mutated mid-render.
	mui->setUnclaimedFileDropHandler([this](const std::vector<std::string>& paths) {
		if (m_opts.windowPerBuffer) {
			for (const auto& path : paths) {
				FileAction action;
				action.open = true;
				action.path = path;
				m_fileActions.push_back(std::move(action));
			}
			return;
		}
		if (!m_window) {
			return;
		}
		for (const auto& path : paths) {
			m_window->panel().openPath(path);
		}
	});

	spdlog::info("[rigCodeEditor] Code Editor registered (visible={} perBuffer={})",
				 m_opts.windowVisible, m_opts.windowPerBuffer);
}

void rigCodeEditor::update(float /*deltaTime*/) {
	if (!m_windowsReady) {
		return;
	}
	auto* engine = getEngine();
	if (auto* ecs = engine ? engine->getECSManager() : nullptr) {
		syncCodeBuffers(*ecs);
	}
}

void rigCodeEditor::wirePropertiesHooks() {
	auto* engine = getEngine();
	auto* ui = engine ? engine->getUiManager() : nullptr;
	auto* mui = dynamic_cast<Mui*>(ui);
	auto* wm = mui ? mui->getWindowManager() : nullptr;
	if (!wm) {
		return;
	}
	auto props = wm->getWindow<PropertiesWindow>("Properties");
	if (!props) {
		return;
	}

	props->setOnOpenCodeEditor([this, wm](uint32_t entity) {
		if (m_opts.windowPerBuffer) {
			for (const auto& surface : m_surfaces) {
				if (surface.fromEntity && surface.entityId == entity) {
					wm->showWindow(surface.title);
					return;
				}
			}
			m_pendingFocus = entity;
			return;
		}
		if (!m_window) {
			return;
		}
		wm->showWindow("Code Editor");
		if (auto* ecs = getEngine() ? getEngine()->getECSManager() : nullptr) {
			syncCodeBuffers(*ecs);
		}
		m_window->panel().selectSidebarEntryById(std::to_string(entity));
	});

	props->setCodeLightEditDraw(
		[this](uint32_t entity, std::string& text, const std::string& language, float height,
			   bool readOnly) { return drawLightEdit(entity, text, language, height, readOnly); });
}

bool rigCodeEditor::drawLightEdit(uint32_t entity, std::string& text, const std::string& language,
								  float height, bool readOnly) {
	auto& slot = m_propEditors[entity];
	if (slot.language != language || !slot.seeded) {
		slot.editor.SetLanguageDefinition(languageFromId(language));
		slot.language = language;
	}
	if (m_font) {
		slot.editor.SetFont(m_font);
	}

	// Resync whenever ECS text changes underneath (catalog Load, regenerate, etc.).
	// Do not gate on window focus - the Snippets combo lives in the same window,
	// so a Load while focused never refreshed the widget and left the old body.
	if (!slot.seeded || slot.mirror != text) {
		slot.editor.SetText(text);
		slot.mirror = text;
		slot.seeded = true;
	}

	ImGui::PushID(static_cast<int>(entity));
	const bool changed = TextEditorView::drawEditor(slot.editor, height, readOnly);
	ImGui::PopID();
	if (changed) {
		text = slot.editor.GetText();
		slot.mirror = text;
	}
	return changed;
}

void rigCodeEditor::addWindowHook(std::function<void(CodeEditorWindow&)> hook) {
	if (!hook) {
		return;
	}
	m_windowHooks.push_back(std::move(hook));
	const auto& fn = m_windowHooks.back();
	if (m_window) {
		fn(*m_window);
	}
	for (auto& surface : m_surfaces) {
		if (surface.window) {
			fn(*surface.window);
		}
	}
}

void rigCodeEditor::configureCodeWindow(CodeEditorWindow& win, bool fileWindow) {
	auto* ui = getEngine() ? dynamic_cast<Mui*>(getEngine()->getUiManager()) : nullptr;
	if (ui) {
		win.panel().setDialogCallbacks(
			[ui](const std::string& title, std::vector<std::string> filters,
				 TextEditorPanel::ConfirmPath onConfirm) {
				ui->openFileDialog(title, std::move(filters), std::move(onConfirm));
			},
			[ui](const std::string& title, std::vector<std::string> filters,
				 TextEditorPanel::ConfirmPath onConfirm) {
				ui->saveFileDialog(title, std::move(filters), std::move(onConfirm));
			});
	}
	if (m_font) {
		win.setEditorFont(m_font);
	}
	if (fileWindow) {
		CodeEditorWindow* self = &win;
		win.panel().setShowTabBar(false);
		win.panel().setOpenFilesSidebarEnabled(false);
		win.panel().setFileActions(
			[this] {
				FileAction action;
				m_fileActions.push_back(std::move(action));
			},
			[this](const std::string& path) {
				FileAction action;
				action.open = true;
				action.path = path;
				m_fileActions.push_back(std::move(action));
			},
			[self] { self->setVisible(false); });
	}
	for (const auto& hook : m_windowHooks) {
		if (hook) {
			hook(win);
		}
	}
}

CodeEditorWindow* rigCodeEditor::openLoose(const std::string& path, bool show) {
	auto* wm = windowManagerOf(getEngine());
	if (!wm) {
		return nullptr;
	}
	if (!path.empty()) {
		for (auto& surface : m_surfaces) {
			if (!surface.fromEntity && surface.window && surface.window->filePath() == path) {
				if (show) {
					wm->showWindow(surface.title);
				}
				return surface.window;
			}
		}
	}

	++m_looseSerial;
	std::string label;
	if (!path.empty()) {
		label = std::filesystem::path(path).filename().string();
	} else {
		int empties = 0;
		for (const auto& surface : m_surfaces) {
			if (!surface.fromEntity && surface.fallbackLabel.rfind("untitled", 0) == 0) {
				++empties;
			}
		}
		label = empties == 0 ? "untitled" : "untitled " + std::to_string(empties + 1);
	}
	if (label.empty()) {
		label = "untitled";
	}
	const std::string stable = "codeloose." + std::to_string(m_looseSerial);
	const std::string title = label + "###" + stable;
	auto win = wm->createWindow<CodeEditorWindow>(title);
	CodeSurface surface;
	surface.stableId = stable;
	surface.title = title;
	surface.fallbackLabel = label;
	surface.window = win.get();
	m_surfaces.push_back(surface);
	configureCodeWindow(*win, true);
	if (!path.empty()) {
		win->panel().loadPath(path);
	}
	if (show) {
		wm->showWindow(title);
	} else {
		win->setVisible(false);
	}
	return win.get();
}

void rigCodeEditor::refreshLooseTitles() {
	auto* wm = windowManagerOf(getEngine());
	if (!wm) {
		return;
	}
	for (auto& surface : m_surfaces) {
		if (surface.fromEntity || !surface.window) {
			continue;
		}
		const std::string& path = surface.window->filePath();
		std::string label =
			path.empty() ? surface.fallbackLabel : std::filesystem::path(path).filename().string();
		if (label.empty()) {
			label = surface.fallbackLabel;
		}
		const std::string title = label + "###" + surface.stableId;
		if (title == surface.title) {
			continue;
		}
		wm->retitleWindow(surface.title, title);
		surface.title = title;
	}
}

void rigCodeEditor::drainFileActions() {
	std::vector<FileAction> actions = std::move(m_fileActions);
	m_fileActions.clear();
	for (const auto& action : actions) {
		if (action.open) {
			openLoose(action.path, true);
		} else {
			openLoose("", true);
		}
	}
	if (m_pendingFocus == 0xFFFFFFFFu) {
		return;
	}
	const uint32_t focus = m_pendingFocus;
	m_pendingFocus = 0xFFFFFFFFu;
	auto* wm = windowManagerOf(getEngine());
	if (!wm) {
		return;
	}
	for (const auto& surface : m_surfaces) {
		if (surface.fromEntity && surface.entityId == focus) {
			wm->showWindow(surface.title);
			return;
		}
	}
}

void rigCodeEditor::syncPerBuffer(MEcs& ecs) {
	drainFileActions();
	refreshLooseTitles();

	auto* wm = windowManagerOf(getEngine());
	if (!wm) {
		return;
	}
	auto* reg = &ecs.registry();

	std::vector<entt::entity> buffers;
	for (auto e : reg->view<ecs::CCode>()) {
		buffers.push_back(e);
	}
	std::sort(buffers.begin(), buffers.end(), [reg](entt::entity a, entt::entity b) {
		const auto& ca = reg->get<ecs::CCode>(a);
		const auto& cb = reg->get<ecs::CCode>(b);
		if (ca.order != cb.order) {
			return ca.order < cb.order;
		}
		return ca.name < cb.name;
	});

	std::string signature;
	for (auto e : buffers) {
		const auto& code = reg->get<ecs::CCode>(e);
		signature += std::to_string(static_cast<std::uint32_t>(e)) + ':' + code.name + ':' +
					 std::to_string(code.epoch) + (code.dirty ? "*" : "") + ';';
	}

	if (signature != m_bufferSignature) {
		m_bufferSignature = std::move(signature);

		std::vector<std::uint32_t> live;
		live.reserve(buffers.size());
		for (auto e : buffers) {
			const auto id = static_cast<std::uint32_t>(e);
			live.push_back(id);
			const auto& code = reg->get<ecs::CCode>(e);
			std::string label = code.name.empty() ? "untitled" : code.name;
			if (code.dirty) {
				label += " *";
			}
			const std::string stable = "codebuf." + std::to_string(id);
			const std::string title = label + "###" + stable;

			CodeSurface* surface = nullptr;
			for (auto& candidate : m_surfaces) {
				if (candidate.fromEntity && candidate.entityId == id) {
					surface = &candidate;
					break;
				}
			}
			if (!surface) {
				auto win = wm->createWindow<CodeEditorWindow>(title);
				CodeSurface created;
				created.fromEntity = true;
				created.entityId = id;
				created.stableId = stable;
				created.title = title;
				created.fallbackLabel = label;
				created.window = win.get();
				m_surfaces.push_back(std::move(created));
				surface = &m_surfaces.back();
				configureCodeWindow(*win, true);
				if (!m_opts.windowVisible) {
					win->setVisible(false);
				}
			} else if (surface->title != title) {
				wm->retitleWindow(surface->title, title);
				surface->title = title;
			}
			if (surface->window) {
				std::vector<TextEditorPanel::SidebarEntry> entries;
				entries.push_back(sidebarEntryFor(reg, e));
				surface->window->panel().setSidebarEntries(std::move(entries));
			}
		}

		for (auto it = m_surfaces.begin(); it != m_surfaces.end();) {
			if (!it->fromEntity) {
				++it;
				continue;
			}
			if (std::find(live.begin(), live.end(), it->entityId) == live.end()) {
				wm->removeWindow(it->title);
				it = m_surfaces.erase(it);
			} else {
				++it;
			}
		}
	}

	if (m_surfaces.empty() && m_opts.windowVisible) {
		openLoose("", true);
	}
}

void rigCodeEditor::syncCodeBuffers(MEcs& ecs) {
	if (m_opts.windowPerBuffer) {
		syncPerBuffer(ecs);
		return;
	}
	if (!m_window) {
		return;
	}
	auto* reg = &ecs.registry();

	std::vector<entt::entity> buffers;
	for (auto e : reg->view<ecs::CCode>()) {
		buffers.push_back(e);
	}
	std::sort(buffers.begin(), buffers.end(), [reg](entt::entity a, entt::entity b) {
		const auto& ca = reg->get<ecs::CCode>(a);
		const auto& cb = reg->get<ecs::CCode>(b);
		if (ca.order != cb.order) {
			return ca.order < cb.order;
		}
		return ca.name < cb.name;
	});

	std::string signature;
	for (auto e : buffers) {
		const auto& code = reg->get<ecs::CCode>(e);
		signature += std::to_string(static_cast<std::uint32_t>(e)) + ':' + code.name + ':' +
					 std::to_string(code.epoch) + (code.dirty ? "*" : "") + ';';
	}
	if (signature == m_bufferSignature) {
		return;
	}
	m_bufferSignature = std::move(signature);

	std::vector<TextEditorPanel::SidebarEntry> entries;
	entries.reserve(buffers.size());
	for (auto e : buffers) {
		entries.push_back(sidebarEntryFor(reg, e));
	}
	m_window->panel().setSidebarEntries(std::move(entries));
}

} // namespace rigkit

namespace {
struct rigCodeEditorRegistrar {
	rigCodeEditorRegistrar() {
		rigkit::PackRegistry::instance().addFactory("rigCodeEditor", []() {
			return std::shared_ptr<rigkit::IPack>(std::make_shared<rigkit::rigCodeEditor>());
		});
	}
};
static rigCodeEditorRegistrar rigCodeEditor_auto_reg;
} // namespace
