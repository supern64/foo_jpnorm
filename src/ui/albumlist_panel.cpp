#include "stdafx.h"

#include "reading_editor.h"
#include "views.h"

#include "config.h"
#include "engine.h"
#include "index/library_index.h"
#include "store/overrides.h"
#include "version.h"

#include "normalize/fold.h"
#include "normalize/normalizer.h"
#include "normalize/text_util.h"
#include "normalize/tree_model.h"

#include <helpers/BumpableElem.h>
#include <libPPUI/win32_op.h>
#include <SDK/coreDarkMode.h>

#include <windowsx.h>

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>

// Album List (JP): a Default UI panel that copies the built-in Album List (view-pattern tree +
// filter box) with the Japanese-aware filter from LibraryIndex.

namespace jpnorm {
namespace {

// {D5DDB7B9-99BD-4A8D-BBAB-364472E44059}
constexpr GUID guid_element = { 0xd5ddb7b9, 0x99bd, 0x4a8d, { 0xbb, 0xab, 0x36, 0x44, 0x72, 0xe4, 0x40, 0x59 } };

constexpr UINT kFilterDelayMs = 150;
constexpr UINT_PTR kTimerFilter = 1;
constexpr size_t kMaxCombos = 64;        // paths per track from %<field>% expansion

enum : int { IDC_VIEW = 1001, IDC_FILTER, IDC_TREE };

// ---- per-panel settings ------------------------------------------------------------

struct Settings {
	std::string view = kDefaultViewName;
	bool show_filter = true;
	bool show_view = true;
	bool show_root = true;
	bool show_counts = true;

	static constexpr uint32_t kVersion = 1;

	ui_element_config::ptr save() const {
		ui_element_config_builder b;
		b << kVersion << pfc::string8(view.c_str()) << show_filter << show_view << show_root << show_counts;
		return b.finish(guid_element);
	}
	static Settings load(ui_element_config::ptr cfg) {
		Settings s;
		try {
			ui_element_config_parser p(cfg);
			uint32_t version = 0;
			p >> version;
			if (version != kVersion) return s;
			pfc::string8 view;
			p >> view >> s.show_filter >> s.show_view >> s.show_root >> s.show_counts;
			s.view = view.c_str();
		} catch (const std::exception&) {
			return Settings{}; // empty or older config: defaults
		}
		return s;
	}
};

// ---- drag source -----------------------------------------------------------------------

class DropSource : public IDropSource {
public:
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
		if (iid == IID_IUnknown || iid == IID_IDropSource) {
			*out = static_cast<IDropSource*>(this);
			AddRef();
			return S_OK;
		}
		*out = nullptr;
		return E_NOINTERFACE;
	}
	ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
	ULONG STDMETHODCALLTYPE Release() override {
		const ULONG r = --refs_;
		if (r == 0) delete this;
		return r;
	}
	HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escape, DWORD keys) override {
		if (escape) return DRAGDROP_S_CANCEL;
		if (!(keys & (MK_LBUTTON | MK_RBUTTON))) return DRAGDROP_S_DROP;
		return S_OK;
	}
	HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }

private:
	ULONG refs_ = 1;
};

// ---- clear button --------------------------------------------------------------------------

// The ✕ inside the right end of the filter box. A child of the edit (which gets WS_CLIPCHILDREN
// and a right margin so text never runs under it); shown only while the box has text. It never
// takes the focus, so typing continues in the box after a click.
class ClearButton : public CWindowImpl<ClearButton> {
public:
	DECLARE_WND_CLASS_EX(TEXT("jpnorm_ClearButton"), CS_HREDRAW | CS_VREDRAW, -1);

	std::function<void()> on_click;
	COLORREF bg = RGB(255, 255, 255), fg = RGB(0, 0, 0), dim = RGB(128, 128, 128), hot_bg = RGB(229, 229, 229);

	BEGIN_MSG_MAP_EX(ClearButton)
		MSG_WM_PAINT(OnPaint)
		MSG_WM_ERASEBKGND(OnEraseBkgnd)
		MSG_WM_MOUSEMOVE(OnMouseMove)
		MSG_WM_MOUSELEAVE(OnMouseLeave)
		MSG_WM_LBUTTONDOWN(OnLButtonDown)
		MSG_WM_LBUTTONUP(OnLButtonUp)
		MSG_WM_CAPTURECHANGED(OnCaptureChanged)
		MSG_WM_SETCURSOR(OnSetCursor)
	END_MSG_MAP()

private:
	BOOL OnEraseBkgnd(CDCHandle) { return TRUE; }

	void OnPaint(CDCHandle) {
		CPaintDC dc(*this);
		CRect rc;
		GetClientRect(&rc);
		dc.FillSolidRect(&rc, hot_ ? hot_bg : bg);
		// An X of two strokes, about 40% of the button, centred.
		const int s = (std::max)(4, (int)(rc.Height() * 2 / 5) & ~1);
		const int x0 = rc.left + (rc.Width() - s) / 2, y0 = rc.top + (rc.Height() - s) / 2;
		const int width = (std::max)(1, rc.Height() / 14);
		CPen pen;
		pen.CreatePen(PS_SOLID, width, hot_ ? fg : dim);
		HGDIOBJ old = ::SelectObject(dc, pen); // (SelectPen is a windowsx.h macro)
		dc.MoveTo(x0, y0);
		dc.LineTo(x0 + s + 1, y0 + s + 1);
		dc.MoveTo(x0 + s, y0);
		dc.LineTo(x0 - 1, y0 + s + 1);
		::SelectObject(dc, old);
	}

	void set_hot(bool h) {
		if (hot_ == h) return;
		hot_ = h;
		Invalidate(FALSE);
	}

	void OnMouseMove(UINT, CPoint pt) {
		CRect rc;
		GetClientRect(&rc);
		set_hot(rc.PtInRect(pt) != FALSE);
		if (!tracking_) {
			TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, m_hWnd, 0 };
			tracking_ = TrackMouseEvent(&tme) != FALSE;
		}
	}
	void OnMouseLeave() {
		tracking_ = false;
		if (GetCapture() != m_hWnd) set_hot(false);
	}
	void OnLButtonDown(UINT, CPoint) {
		SetCapture(); // no SetFocus: the caret stays in the box
		set_hot(true);
	}
	void OnLButtonUp(UINT, CPoint pt) {
		if (GetCapture() != m_hWnd) return;
		ReleaseCapture();
		CRect rc;
		GetClientRect(&rc);
		if (rc.PtInRect(pt) && on_click) on_click();
	}
	void OnCaptureChanged(CWindow) {
		CPoint pt;
		GetCursorPos(&pt);
		ScreenToClient(&pt);
		CRect rc;
		GetClientRect(&rc);
		set_hot(rc.PtInRect(pt) != FALSE);
	}
	BOOL OnSetCursor(CWindow, UINT, UINT) {
		::SetCursor(::LoadCursor(nullptr, IDC_ARROW)); // not the edit's I-beam
		return TRUE;
	}

	bool hot_ = false, tracking_ = false;
};

// ---- %relative_path% ---------------------------------------------------------------------

// Adds %relative_path% to view patterns: the track's path below the Media Library folder it is
// in ("hololive\Artist\01.flac" for Z:\Media\Music\hololive\... with the library folder
// Z:\Media\Music), as Album List's "by folder structure" shows it. Outside the library: the
// full display path.
class LibraryPathHook : public titleformat_hook {
public:
	explicit LibraryPathHook(const metadb_handle_ptr& track) : track_(track) {}

	bool process_field(titleformat_text_out* out, const char* name, t_size len, bool& found) override {
		if (pfc::stricmp_ascii_ex(name, len, "relative_path", SIZE_MAX) != 0) return false;
		pfc::string8 path;
		if (!library_manager::get()->get_relative_path(track_, path)) filesystem::g_get_display_path(track_->get_path(), path);
		out->write(titleformat_inputtypes::meta, path.c_str(), path.length());
		found = !path.is_empty();
		return true;
	}
	bool process_function(titleformat_text_out*, const char*, t_size, titleformat_hook_function_params*, bool&) override { return false; }

private:
	metadb_handle_ptr track_;
};

// ---- the panel ---------------------------------------------------------------------------

std::wstring wide(std::string_view s) { return utf8_to_wide(s); }

class Panel : public ui_element_instance, public CWindowImpl<Panel> {
public:
	DECLARE_WND_CLASS_EX(TEXT("{DF481417-187A-4C32-BC45-496A5B989C04}"), 0, COLOR_WINDOW);

	Panel(ui_element_config::ptr cfg, ui_element_instance_callback_ptr cb)
		: m_callback(cb), settings_(Settings::load(cfg)), edit_(this, 1), tree_(this, 2) {}

	void initialize_window(HWND parent) { WIN32_OP(Create(parent, nullptr, nullptr, WS_CHILD | WS_CLIPCHILDREN) != NULL); }
	HWND get_wnd() override { return *this; }
	void set_configuration(ui_element_config::ptr cfg) override {
		settings_ = Settings::load(cfg);
		if (m_hWnd) {
			fill_view_combo();
			apply_view();
			layout();
		}
	}
	ui_element_config::ptr get_configuration() override { return settings_.save(); }

	static GUID g_get_guid() { return guid_element; }
	static GUID g_get_subclass() { return ui_element_subclass_media_library_viewers; }
	static void g_get_name(pfc::string_base& out) { out = "Album List (JP)"; }
	static ui_element_config::ptr g_get_default_configuration() { return Settings{}.save(); }
	static const char* g_get_description() {
		return "Album List with a filter that matches Japanese across hiragana, katakana, romaji and kanji readings.";
	}

	void notify(const GUID& what, t_size, const void*, t_size) override {
		if (what == ui_element_notify_colors_changed || what == ui_element_notify_font_changed) apply_look();
	}

	BEGIN_MSG_MAP_EX(Panel)
		MSG_WM_CREATE(OnCreate)
		MSG_WM_DESTROY(OnDestroy)
		MSG_WM_SIZE(OnSize)
		MSG_WM_TIMER(OnTimer)
		MSG_WM_CONTEXTMENU(OnContextMenu)
		MSG_WM_ERASEBKGND(OnEraseBkgnd)
		MSG_WM_CTLCOLOREDIT(OnCtlColor)
		MSG_WM_CTLCOLORLISTBOX(OnCtlColor)
		COMMAND_HANDLER_EX(IDC_FILTER, EN_CHANGE, OnFilterChange)
		COMMAND_HANDLER_EX(IDC_VIEW, CBN_SELCHANGE, OnViewChange)
		NOTIFY_HANDLER_EX(IDC_TREE, TVN_ITEMEXPANDING, OnItemExpanding)
		NOTIFY_HANDLER_EX(IDC_TREE, TVN_SELCHANGED, OnSelChanged)
		NOTIFY_HANDLER_EX(IDC_TREE, NM_SETFOCUS, OnTreeFocus)
		NOTIFY_HANDLER_EX(IDC_TREE, NM_DBLCLK, OnDblClick)
		NOTIFY_HANDLER_EX(IDC_TREE, TVN_BEGINDRAG, OnBeginDrag)
		NOTIFY_HANDLER_EX(IDC_TREE, TVN_GETINFOTIP, OnGetInfoTip)
	ALT_MSG_MAP(1) // filter edit
		MESSAGE_HANDLER_EX(WM_GETDLGCODE, OnEditGetDlgCode)
		MSG_WM_KEYDOWN(OnEditKeyDown)
		MSG_WM_CHAR(OnEditChar)
	ALT_MSG_MAP(2) // tree
		MESSAGE_HANDLER_EX(WM_GETDLGCODE, OnTreeGetDlgCode)
		MSG_WM_KEYDOWN(OnTreeKey)
		MSG_WM_CHAR(OnTreeChar)
		MSG_WM_LBUTTONDOWN(OnTreeLButtonDown)
		MESSAGE_HANDLER_EX(WM_MBUTTONDOWN, OnTreeMiddleDown)
	END_MSG_MAP()

private:
	// ---- lifetime ------------------------------------------------------------------------

	int OnCreate(LPCREATESTRUCT) {
		// Created in tab order: the tree on top, then the view selector and filter along the bottom.
		tree_.Create(*this, rcDefault, nullptr,
			WS_CHILD | WS_VISIBLE | WS_TABSTOP | TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS | TVS_INFOTIP,
			WS_EX_CLIENTEDGE, IDC_TREE);
		combo_.Create(*this, rcDefault, nullptr, WS_CHILD | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 0, IDC_VIEW);
		edit_.Create(*this, rcDefault, nullptr, WS_CHILD | WS_TABSTOP | WS_CLIPCHILDREN | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, IDC_FILTER);
		edit_.SetCueBannerText(L"Filter: kana, romaji or kanji", TRUE);
		tree().SetExtendedStyle(TVS_EX_DOUBLEBUFFER | TVS_EX_AUTOHSCROLL, TVS_EX_DOUBLEBUFFER | TVS_EX_AUTOHSCROLL);

		dark_.AddDialogWithControls(*this);
		clear_.Create(edit_, rcDefault, nullptr, WS_CHILD);
		clear_.on_click = [this] { clear_filter(); };
		apply_look();
		fill_view_combo();

		selection_ = ui_selection_manager::get()->acquire();
		listener_ = LibraryIndex::get().add_listener([this] { refresh(); });
		views_listener_ = add_views_listener([this] { on_views_changed(); });
		library_cb_ = std::make_unique<LibraryCallback>(*this);

		apply_view();
		layout();
		return 0;
	}

	void OnDestroy() {
		KillTimer(kTimerFilter);
		LibraryIndex::get().remove_listener(listener_);
		remove_views_listener(views_listener_);
		library_cb_.reset();
		selection_.release();
		tree().DeleteAllItems();
		SetMsgHandled(FALSE);
	}

	// ---- look ----------------------------------------------------------------------------

	void apply_look() {
		if (!m_hWnd) return;
		dark_.SetDark(m_callback->is_dark_mode());
		const HFONT list_font = m_callback->query_font_ex(ui_font_lists);
		const HFONT ui_font = m_callback->query_font_ex(ui_font_default);
		tree().SetFont(list_font);
		combo_.SetFont(ui_font);
		edit_.SetFont(ui_font);
		bg_ = m_callback->query_std_color(ui_color_background);
		fg_ = m_callback->query_std_color(ui_color_text);
		tree().SetBkColor(bg_);
		tree().SetTextColor(fg_);
		bg_brush_.reset(CreateSolidBrush(bg_));
		if (m_callback->is_dark_mode()) {
			clear_.bg = bg_;
			clear_.fg = fg_;
			clear_.dim = blend(fg_, bg_, 60);
			clear_.hot_bg = blend(fg_, bg_, 18);
		} else {
			clear_.bg = GetSysColor(COLOR_WINDOW);
			clear_.fg = GetSysColor(COLOR_WINDOWTEXT);
			clear_.dim = GetSysColor(COLOR_GRAYTEXT);
			clear_.hot_bg = blend(clear_.fg, clear_.bg, 12);
		}
		if (clear_.m_hWnd) clear_.Invalidate(FALSE);
		layout();
		Invalidate();
	}

	// `pct` percent of a over b.
	static COLORREF blend(COLORREF a, COLORREF b, int pct) {
		auto mix = [&](int x, int y) { return (BYTE)((x * pct + y * (100 - pct)) / 100); };
		return RGB(mix(GetRValue(a), GetRValue(b)), mix(GetGValue(a), GetGValue(b)), mix(GetBValue(a), GetBValue(b)));
	}

	BOOL OnEraseBkgnd(CDCHandle dc) {
		CRect rc;
		GetClientRect(&rc);
		dc.FillSolidRect(&rc, bg_);
		return TRUE;
	}

	HBRUSH OnCtlColor(CDCHandle dc, CWindow) {
		if (!m_callback->is_dark_mode()) {
			SetMsgHandled(FALSE);
			return nullptr;
		}
		dc.SetTextColor(fg_);
		dc.SetBkColor(bg_);
		return bg_brush_.get();
	}

	// The view selector and filter box sit in a row under the tree, as in Album List.
	void layout() {
		if (!m_hWnd) return;
		CRect rc;
		GetClientRect(&rc);
		int bar = 0;
		const bool view = settings_.show_view, filter = settings_.show_filter;
		combo_.ShowWindow(view ? SW_SHOWNA : SW_HIDE);
		edit_.ShowWindow(filter ? SW_SHOWNA : SW_HIDE);
		if (view || filter) {
			CRect cr;
			combo_.GetWindowRect(&cr); // a combo's height follows its font
			const int h = cr.Height();
			const int gap = 2;
			const int y = (std::max)(0, (int)rc.Height() - h);
			const int view_w = !view ? 0 : !filter ? rc.Width() : (std::max)(80, rc.Width() * 2 / 5);
			if (view) combo_.SetWindowPos(nullptr, 0, y, view_w, h * 12, SWP_NOZORDER | SWP_NOACTIVATE);
			if (filter) {
				const int x = view ? view_w + gap : 0;
				edit_.SetWindowPos(nullptr, x, y, (std::max)(0, (int)rc.Width() - x), h, SWP_NOZORDER | SWP_NOACTIVATE);
				place_clear_button();
			}
			bar = h + gap;
		}
		tree().SetWindowPos(nullptr, 0, 0, rc.Width(), (std::max)(0, (int)rc.Height() - bar), SWP_NOZORDER | SWP_NOACTIVATE);
	}

	void OnSize(UINT, CSize) { layout(); }

	// The clear button fills the right end of the box's client area; the box keeps its text clear of it.
	void place_clear_button() {
		if (!clear_.m_hWnd) return;
		CRect cr;
		edit_.GetClientRect(&cr);
		const int size = cr.Height();
		clear_.SetWindowPos(nullptr, cr.right - size, 0, size, size, SWP_NOZORDER | SWP_NOACTIVATE);
		edit_.SetMargins(LOWORD(edit_.GetMargins()), size);
		update_clear_button();
	}

	void update_clear_button() {
		if (clear_.m_hWnd) clear_.ShowWindow(edit_.GetWindowTextLength() > 0 ? SW_SHOWNA : SW_HIDE);
	}

	void clear_filter() {
		edit_.SetWindowText(L"");
		KillTimer(kTimerFilter);
		rebuild(true);
		edit_.SetFocus();
	}

	// ---- views ----------------------------------------------------------------------------

	void fill_view_combo() {
		views_ = get_views();
		combo_.ResetContent();
		int sel = 0;
		for (size_t i = 0; i < views_.size(); ++i) {
			combo_.AddString(wide(views_[i].name).c_str());
			if (views_[i].name == settings_.view) sel = (int)i;
		}
		combo_.SetCurSel(sel);
	}

	// The view list was edited in Preferences: keep the current view if it still exists (its
	// pattern may have changed), otherwise fall back to the first one.
	void on_views_changed() {
		const std::string old_pattern = current_view().pattern;
		fill_view_combo();
		bool found = false;
		for (const auto& v : views_) found |= v.name == settings_.view;
		if (!found) settings_.view = views_.front().name;
		if (!found || current_view().pattern != old_pattern) apply_view();
	}

	const View& current_view() const {
		for (const auto& v : views_)
			if (v.name == settings_.view) return v;
		return views_.front();
	}

	void OnViewChange(UINT, int, CWindow) {
		const int sel = combo_.GetCurSel();
		if (sel < 0 || sel >= (int)views_.size()) return;
		settings_.view = views_[sel].name;
		apply_view();
	}

	// Recompiles the view and rebuilds the tree from scratch (expansion is not kept across views).
	void apply_view() {
		pattern_ = ViewPattern::parse(current_view().pattern);
		scripts_.clear();
		paths_.clear();
		expanded_.clear();
		selected_.reset();
		rebuild(false);
	}

	// ---- filter ---------------------------------------------------------------------------

	void OnFilterChange(UINT, int, CWindow) {
		update_clear_button();
		SetTimer(kTimerFilter, kFilterDelayMs);
	}

	void OnTimer(UINT_PTR id) {
		if (id != kTimerFilter) {
			SetMsgHandled(FALSE);
			return;
		}
		KillTimer(kTimerFilter);
		rebuild(true);
	}

	std::string filter_text() const {
		const int n = edit_.GetWindowTextLength();
		std::wstring w(n + 1, L'\0');
		edit_.GetWindowText(w.data(), n + 1);
		w.resize(n);
		return wide_to_utf8(w);
	}

	void OnEditKeyDown(UINT vk, UINT, UINT) {
		if (vk == VK_ESCAPE) {
			clear_filter();
			return;
		}
		if (vk == VK_RETURN || vk == VK_UP || vk == VK_DOWN) {
			KillTimer(kTimerFilter);
			if (vk == VK_RETURN) rebuild(true);
			tree_.SetFocus();
			if (!tree().GetSelectedItem()) tree().SelectItem(tree().GetRootItem());
			return;
		}
		SetMsgHandled(FALSE);
	}

	void OnEditChar(TCHAR ch, UINT, UINT) {
		if (ch == VK_ESCAPE || ch == VK_RETURN) return; // no beep
		SetMsgHandled(FALSE);
	}

	// ---- library changes ------------------------------------------------------------------

	struct LibraryCallback : library_callback_v2_dynamic_impl_base {
		Panel& panel;
		explicit LibraryCallback(Panel& p) : panel(p) {}
		void on_items_removed(metadb_handle_list_cref items) override { panel.forget(items); }
		void on_items_modified_v2(metadb_handle_list_cref items, metadb_io_callback_v2_data&) override { panel.forget(items); }
	};

	// Cached tree paths of changed tracks are dropped; the index notifies us to rebuild afterwards.
	void forget(metadb_handle_list_cref items) {
		for (size_t i = 0; i < items.get_count(); ++i) paths_.erase(items[i].get_ptr());
	}

	void refresh() { rebuild(true); }

	// ---- tree paths -------------------------------------------------------------------------

	// The pattern compiled with its level separators marked (see TreeModel::mark_levels).
	titleformat_object::ptr& script(const std::string& spec) {
		auto& s = scripts_[spec];
		if (s.is_empty()) titleformat_compiler::get()->compile_safe_ex(s, TreeModel::mark_levels(spec).c_str());
		return s;
	}

	// The tree levels of a track; a '|' in a tag value stays inside its level.
	std::vector<std::string> format_levels(const metadb_handle_ptr& track, const std::string& spec) {
		pfc::string8 formatted;
		LibraryPathHook hook(track);
		track->format_title(&hook, formatted, script(spec), nullptr);
		return TreeModel::split_levels(formatted.c_str(), TreeModel::kLevelMark);
	}

	const std::vector<std::vector<std::string>>& paths_of(const metadb_handle_ptr& track) {
		auto it = paths_.find(track.get_ptr());
		if (it != paths_.end()) return it->second.second;

		std::vector<std::vector<std::string>> out;
		if (pattern_.fields.empty()) {
			out.push_back(format_levels(track, pattern_.pattern));
		} else {
			// One path per combination of values of the %<field>% fields.
			std::vector<std::string> names = pattern_.fields;
			std::vector<size_t> counts(names.size(), 0);
			metadb_info_container::ptr info;
			if (track->get_info_ref(info)) {
				const file_info& fi = info->info();
				for (size_t f = 0; f < names.size(); ++f) {
					auto count = [&](const char* name) {
						const t_size idx = fi.meta_find(name);
						return idx == SIZE_MAX ? (size_t)0 : (size_t)fi.meta_enum_value_count(idx);
					};
					counts[f] = count(names[f].c_str());
					if (counts[f] == 0 && names[f] == "album artist") {
						names[f] = "artist";
						counts[f] = count("artist");
					}
				}
			}
			std::vector<size_t> idx(names.size(), 0);
			for (size_t combo = 0; combo < kMaxCombos; ++combo) {
				out.push_back(format_levels(track, pattern_.expand(names, idx)));
				// odometer over the value indices
				size_t f = 0;
				for (; f < idx.size(); ++f) {
					if (++idx[f] < (std::max<size_t>)(1, counts[f])) break;
					idx[f] = 0;
				}
				if (f == idx.size()) break;
			}
		}
		return paths_.emplace(track.get_ptr(), std::make_pair(track, std::move(out))).first->second.second;
	}

	// ---- tree ---------------------------------------------------------------------------------

	CTreeViewCtrl tree() const { return CTreeViewCtrl(tree_.m_hWnd); }

	struct NodeData {
		TreeModel::Node node;
		std::string key; // labels from the root joined by \x1F: identifies the node across rebuilds
		bool populated = false;
	};

	static constexpr char kSep = '\x1F';

	// Rebuilds the tree from the current filter. keep_state restores expanded nodes and the
	// selection by their label paths, as Album List does when the library changes.
	void rebuild(bool keep_state) {
		if (keep_state) save_state();
		const std::string filter = filter_text();

		abort_callback_dummy abort;
		const metadb_handle_list found = LibraryIndex::get().search(filter.c_str(), abort);

		items_.clear();
		items_.reserve(found.get_count());
		std::vector<TreeModel::Entry> entries;
		entries.reserve(found.get_count());
		for (size_t i = 0; i < found.get_count(); ++i) {
			const uint32_t id = (uint32_t)items_.size();
			items_.push_back(found[i]);
			for (const auto& p : paths_of(found[i])) entries.push_back({ id, p });
		}
		model_.build(std::move(entries));

		CTreeViewCtrl t = tree();
		t.SetRedraw(FALSE);
		t.DeleteAllItems();
		nodes_.clear();
		anchor_ = nullptr;

		const auto root = model_.root();
		nodes_.push_back({ root, "", true });
		// "All Music" is a fixed root without an expand button; without it, the top-level nodes
		// get the buttons and lines instead.
		const DWORD lines = settings_.show_root ? 0 : TVS_LINESATROOT;
		if ((t.GetStyle() & TVS_LINESATROOT) != lines) t.ModifyStyle(TVS_LINESATROOT ^ lines, lines);
		if (!LibraryIndex::get().ready() && model_.entry_count() == 0) {
			t.InsertItem(L"Indexing library\x2026", TVI_ROOT, TVI_LAST);
		} else if (settings_.show_root) {
			// Counts what the first level of the view lists (albums, artists, folders...).
			const std::string label = "All Music" + (settings_.show_counts ? " (" + std::to_string(model_.children(root).size()) + ")" : std::string());
			HTREEITEM item = insert(TVI_ROOT, 0, label);
			nodes_[0].populated = false;
			t.Expand(item, TVE_EXPAND);
		} else {
			populate(TVI_ROOT, 0);
		}

		const size_t limit = config::auto_expand_limit();
		const bool few = !filter.empty() && limit > 0 && model_.item_count(root) <= limit;
		restore_state(TVI_ROOT, few);
		if (!t.GetSelectedItem() && t.GetRootItem()) t.SelectItem(t.GetRootItem());
		t.EnsureVisible(t.GetSelectedItem() ? t.GetSelectedItem() : t.GetRootItem());
		t.SetRedraw(TRUE);
		update_selection();
	}

	std::string count_suffix(const TreeModel::Node& n) const {
		if (!settings_.show_counts) return {};
		return " (" + std::to_string(model_.item_count(n)) + ")";
	}

	HTREEITEM insert(HTREEITEM parent, size_t node_index, const std::string& text) {
		TVINSERTSTRUCT is = {};
		is.hParent = parent;
		is.hInsertAfter = TVI_LAST;
		is.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_CHILDREN;
		const std::wstring w = wide(text);
		is.item.pszText = const_cast<wchar_t*>(w.c_str());
		is.item.cChildren = nodes_[node_index].node.has_children ? 1 : 0;
		is.item.lParam = (LPARAM)node_index;
		return tree().InsertItem(&is);
	}

	void populate(HTREEITEM parent, size_t node_index) {
		nodes_[node_index].populated = true;
		const auto kids = model_.children(nodes_[node_index].node);
		for (const auto& k : kids) {
			const std::string key = nodes_[node_index].key + kSep + std::string(k.label);
			nodes_.push_back({ k, key, false });
			insert(parent, nodes_.size() - 1, std::string(k.label) + (k.has_children ? count_suffix(k) : std::string()));
		}
	}

	NodeData* node_of(HTREEITEM item) {
		if (!item) return nullptr;
		const size_t idx = (size_t)tree().GetItemData(item);
		return idx < nodes_.size() ? &nodes_[idx] : nullptr;
	}

	LRESULT OnItemExpanding(LPNMHDR hdr) {
		auto* nm = reinterpret_cast<NMTREEVIEW*>(hdr);
		// "All Music" (node 0, only shown with show_root) cannot be collapsed.
		if ((nm->action & (TVE_COLLAPSE | TVE_EXPAND)) == TVE_COLLAPSE && (size_t)nm->itemNew.lParam == 0 && settings_.show_root) return TRUE;
		if ((nm->action & (TVE_COLLAPSE | TVE_EXPAND)) == TVE_COLLAPSE) {
			// Items hidden by the collapse leave the selection.
			std::vector<HTREEITEM> stack;
			CTreeViewCtrl t = tree();
			for (HTREEITEM c = t.GetChildItem(nm->itemNew.hItem); c; c = t.GetNextSiblingItem(c)) stack.push_back(c);
			bool changed = false;
			while (!stack.empty()) {
				HTREEITEM i = stack.back();
				stack.pop_back();
				if (is_selected(i) && i != t.GetSelectedItem()) {
					t.SetItemState(i, 0, TVIS_SELECTED);
					changed = true;
				}
				for (HTREEITEM c = t.GetChildItem(i); c; c = t.GetNextSiblingItem(c)) stack.push_back(c);
			}
			if (changed) update_selection();
		}
		if (nm->action & TVE_EXPAND) {
			const size_t idx = (size_t)nm->itemNew.lParam;
			if (idx < nodes_.size() && !nodes_[idx].populated) {
				populate(nm->itemNew.hItem, idx);
			}
		}
		return FALSE;
	}

	void save_state() {
		expanded_.clear();
		selected_.reset();
		CTreeViewCtrl t = tree();
		std::vector<HTREEITEM> stack;
		for (HTREEITEM i = t.GetRootItem(); i; i = t.GetNextSiblingItem(i)) stack.push_back(i);
		while (!stack.empty()) {
			HTREEITEM i = stack.back();
			stack.pop_back();
			if (t.GetItemState(i, TVIS_EXPANDED) & TVIS_EXPANDED) {
				if (NodeData* n = node_of(i)) expanded_.insert(n->key);
				for (HTREEITEM c = t.GetChildItem(i); c; c = t.GetNextSiblingItem(c)) stack.push_back(c);
			}
		}
		if (NodeData* n = node_of(t.GetSelectedItem())) selected_ = n->key;
	}

	void restore_state(HTREEITEM parent, bool expand_all) {
		CTreeViewCtrl t = tree();
		for (HTREEITEM i = parent == TVI_ROOT ? t.GetRootItem() : t.GetChildItem(parent); i; i = t.GetNextSiblingItem(i)) {
			NodeData* n = node_of(i);
			if (!n) continue;
			if (selected_ && n->key == *selected_) t.SelectItem(i);
			const bool expand = n->node.has_children && (expand_all || expanded_.count(n->key));
			if (expand) {
				t.Expand(i, TVE_EXPAND);
				restore_state(i, expand_all);
			}
		}
	}

	// ---- selection and actions -----------------------------------------------------------

	metadb_handle_list tracks_of(HTREEITEM item) {
		metadb_handle_list out;
		NodeData* n = node_of(item);
		if (!n) return out;
		const auto ids = model_.items(n->node);
		out.prealloc(ids.size());
		for (uint32_t id : ids) out.add_item(items_[id]);
		return out;
	}

	// ---- multiple selection ----------------------------------------------------------------
	// A tree control selects one item, the caret. Ctrl+click, Shift+click and Shift+arrow keys
	// select more by setting TVIS_SELECTED on other items, which the tree draws as selected. The
	// selection is the visible items that carry that state, in tree order.

	std::vector<HTREEITEM> visible_items() {
		std::vector<HTREEITEM> out;
		CTreeViewCtrl t = tree();
		for (HTREEITEM i = t.GetRootItem(); i; i = t.GetNextVisibleItem(i)) out.push_back(i);
		return out;
	}

	bool is_selected(HTREEITEM i) { return i && (tree().GetItemState(i, TVIS_SELECTED) & TVIS_SELECTED) != 0; }

	std::vector<HTREEITEM> selected_items() {
		std::vector<HTREEITEM> out;
		for (HTREEITEM i : visible_items())
			if (is_selected(i)) out.push_back(i);
		if (out.empty())
			if (HTREEITEM c = tree().GetSelectedItem()) out.push_back(c);
		return out;
	}

	// Visible items from a to b, both included, in either order.
	std::set<HTREEITEM> range(HTREEITEM a, HTREEITEM b) {
		std::set<HTREEITEM> out;
		bool in = false;
		for (HTREEITEM i : visible_items()) {
			if (i == a || i == b) {
				out.insert(i);
				if (a != b) in = !in;
			} else if (in) {
				out.insert(i);
			}
		}
		return out;
	}

	// Puts the caret on `caret` and leaves exactly `want` selected.
	void set_selection(HTREEITEM caret, const std::set<HTREEITEM>& want) {
		CTreeViewCtrl t = tree();
		if (t.GetSelectedItem() != caret) {
			moving_caret_ = true;
			t.SelectItem(caret);
			moving_caret_ = false;
		}
		for (HTREEITEM i : visible_items()) t.SetItemState(i, want.count(i) ? TVIS_SELECTED : 0, TVIS_SELECTED);
		update_selection();
	}

	void select_only_caret() {
		HTREEITEM c = tree().GetSelectedItem();
		set_selection(c, c ? std::set<HTREEITEM>{ c } : std::set<HTREEITEM>{});
		anchor_ = c;
	}

	bool anchor_visible() {
		if (!anchor_) return false;
		for (HTREEITEM i : visible_items())
			if (i == anchor_) return true;
		return false;
	}

	// The tracks of all selected nodes in tree order, each once.
	metadb_handle_list selection_tracks() {
		const std::vector<HTREEITEM> sel = selected_items();
		if (sel.size() == 1) return tracks_of(sel[0]);
		metadb_handle_list out;
		std::unordered_set<uint32_t> seen;
		for (HTREEITEM i : sel)
			if (NodeData* n = node_of(i))
				for (uint32_t id : model_.items(n->node))
					if (seen.insert(id).second) out.add_item(items_[id]);
		return out;
	}

	// The tracks a click on `item` acts on: the whole selection if the item is part of it.
	metadb_handle_list tracks_for(HTREEITEM item) {
		return is_selected(item) ? selection_tracks() : tracks_of(item);
	}

	void update_selection() {
		if (selection_.is_valid()) selection_->set_selection_ex(selection_tracks(), contextmenu_item::caller_media_library_viewer);
	}

	void auto_send() {
		if (config::auto_send()) run_action(Action::Send, selection_tracks());
	}

	void OnTreeLButtonDown(UINT keys, CPoint pt) {
		UINT flags = 0;
		HTREEITEM item = tree().HitTest(pt, &flags);
		const bool on_item = item && (flags & TVHT_ONITEM);
		const bool ctrl = (keys & MK_CONTROL) != 0, shift = (keys & MK_SHIFT) != 0;
		if (!on_item) {
			SetMsgHandled(FALSE);
			return;
		}
		if (!ctrl && !shift) {
			// The tree's own click: a drag of a selected node takes the whole selection along;
			// otherwise the click selects only the clicked node.
			dragged_ = false;
			tree_.DefWindowProc(WM_LBUTTONDOWN, keys, MAKELPARAM(pt.x, pt.y));
			if (!dragged_ && tree().GetSelectedItem() == item) select_only_caret();
			return;
		}
		tree_.SetFocus();
		std::set<HTREEITEM> want;
		if (ctrl)
			for (HTREEITEM i : selected_items()) want.insert(i);
		if (shift) {
			if (!anchor_visible()) anchor_ = tree().GetSelectedItem() ? tree().GetSelectedItem() : item;
			for (HTREEITEM i : range(anchor_, item)) want.insert(i);
		} else if (!want.erase(item)) {
			want.insert(item);
			anchor_ = item;
		} else {
			anchor_ = item;
		}
		set_selection(item, want);
		auto_send();
	}

	LRESULT OnSelChanged(LPNMHDR hdr) {
		if (moving_caret_) return 0;
		const auto* nm = reinterpret_cast<NMTREEVIEW*>(hdr);
		HTREEITEM now = nm->itemNew.hItem;
		if (nm->action == TVC_BYKEYBOARD && GetKeyState(VK_SHIFT) < 0 && now) {
			if (!anchor_visible()) anchor_ = nm->itemOld.hItem ? nm->itemOld.hItem : now;
			set_selection(now, range(anchor_, now));
		} else {
			select_only_caret();
		}
		// Only selections made by the user: rebuilding the tree also selects nodes.
		if (nm->action == TVC_BYMOUSE || nm->action == TVC_BYKEYBOARD) auto_send();
		return 0;
	}
	LRESULT OnTreeFocus(LPNMHDR) {
		update_selection();
		return 0;
	}

	using Action = config::Action;

	// Returns false for Expand and None, which leave the event to the tree.
	bool run_action(Action a, const metadb_handle_list& tracks) {
		if (a == Action::Expand || a == Action::None) return false;
		if (tracks.get_count() == 0) return true;
		auto pm = playlist_manager::get();
		if (a == Action::Add || a == Action::Replace || a == Action::ReplaceAndPlay) {
			t_size pl = pm->get_active_playlist();
			if (pl == pfc_infinite) {
				pl = pm->find_or_create_playlist(config::playlist_name().c_str());
				if (pl == pfc_infinite) return true;
				pm->set_active_playlist(pl);
			}
			pm->playlist_undo_backup(pl);
			if (a != Action::Add) pm->playlist_clear(pl);
			pm->playlist_add_items(pl, tracks, pfc::bit_array_false());
			if (a == Action::ReplaceAndPlay) pm->playlist_execute_default_action(pl, 0);
			return true;
		}
		const std::string name = config::playlist_name();
		const t_size pl = pm->find_or_create_playlist(name.c_str());
		if (pl == pfc_infinite) return true;
		pm->playlist_undo_backup(pl);
		pm->playlist_clear(pl);
		pm->playlist_add_items(pl, tracks, pfc::bit_array_false());
		pm->set_active_playlist(pl);
		if (a == Action::SendAndPlay) pm->playlist_execute_default_action(pl, 0);
		return true;
	}

	HTREEITEM item_under_cursor() {
		CPoint pt(GetMessagePos());
		tree_.ScreenToClient(&pt);
		UINT flags = 0;
		HTREEITEM item = tree().HitTest(pt, &flags);
		return (flags & TVHT_ONITEM) ? item : nullptr;
	}

	LRESULT OnDblClick(LPNMHDR) {
		HTREEITEM item = item_under_cursor();
		if (!item) return 0;
		// Returning 1 stops the tree from also expanding/collapsing the node, as in Album List.
		return run_action(config::double_click_action(), tracks_for(item)) ? 1 : 0;
	}

	// foobar2000's message loop runs dialog navigation over the main window, which turns Enter and
	// Escape into default-button commands before they reach a control. The tree and the filter
	// claim those keys so they arrive as WM_KEYDOWN.
	static LRESULT want_enter_escape(LRESULT code, LPARAM lp) {
		if (auto* m = reinterpret_cast<const MSG*>(lp); m && m->message == WM_KEYDOWN && (m->wParam == VK_RETURN || m->wParam == VK_ESCAPE))
			return code | DLGC_WANTMESSAGE;
		return code;
	}
	LRESULT OnTreeGetDlgCode(UINT msg, WPARAM wp, LPARAM lp) { return want_enter_escape(tree_.DefWindowProc(msg, wp, lp), lp); }
	LRESULT OnEditGetDlgCode(UINT msg, WPARAM wp, LPARAM lp) { return want_enter_escape(edit_.DefWindowProc(msg, wp, lp), lp); }

	void OnTreeKey(UINT vk, UINT, UINT) {
		if (vk != VK_RETURN) {
			SetMsgHandled(FALSE);
			return;
		}
		HTREEITEM sel = tree().GetSelectedItem();
		const Action a = GetKeyState(VK_SHIFT) < 0 ? Action::Add : config::enter_action();
		if (!run_action(a, selection_tracks()) && sel) tree().Expand(sel, TVE_TOGGLE);
	}

	void OnTreeChar(TCHAR ch, UINT, UINT) {
		if (ch == VK_RETURN || ch == VK_ESCAPE) return; // no beep, no incremental search
		SetMsgHandled(FALSE);
	}

	LRESULT OnTreeMiddleDown(UINT, WPARAM, LPARAM lp) {
		UINT flags = 0;
		HTREEITEM item = tree().HitTest(CPoint(GET_X_LPARAM(lp), GET_Y_LPARAM(lp)), &flags);
		if (item && (flags & TVHT_ONITEM)) run_action(config::middle_click_action(), tracks_for(item));
		return 0;
	}

	LRESULT OnBeginDrag(LPNMHDR hdr) {
		auto* nm = reinterpret_cast<NMTREEVIEW*>(hdr);
		dragged_ = true;
		const metadb_handle_list tracks = tracks_for(nm->itemNew.hItem);
		if (tracks.get_count() == 0) return 0;
		pfc::com_ptr_t<IDataObject> data = playlist_incoming_item_filter::get()->create_dataobject_ex(tracks);
		if (data.is_empty()) return 0;
		DropSource* src = new DropSource();
		DWORD effect = 0;
		DoDragDrop(data.get_ptr(), src, DROPEFFECT_COPY | DROPEFFECT_MOVE, &effect);
		src->Release();
		return 0;
	}

	// ---- context menu ------------------------------------------------------------------------

	enum : UINT {
		ID_SEND_PLAY = 1, ID_SEND, ID_ADD, ID_REPLACE,
		ID_SHOW_FILTER, ID_SHOW_VIEW, ID_SHOW_ROOT, ID_SHOW_COUNTS,
		ID_CONTEXT_BASE = 0x1000, ID_CONTEXT_LAST = 0x7FFF,
	};

	void OnContextMenu(CWindow wnd, CPoint pt) {
		if (m_callback->is_edit_mode_enabled() || wnd != tree_.m_hWnd) {
			SetMsgHandled(FALSE);
			return;
		}
		CTreeViewCtrl t = tree();
		HTREEITEM item = nullptr;
		// A mouse click arrives with the cursor position. The menu key / Shift+F10 arrives as
		// (-1,-1), but the tree control may rewrite that into a point outside itself, so any point
		// outside the tree is treated as a keyboard request for the selected node.
		CRect tree_rc;
		t.GetWindowRect(&tree_rc);
		if ((pt.x == -1 && pt.y == -1) || !tree_rc.PtInRect(pt)) {
			item = t.GetSelectedItem();
			CRect rc;
			if (item && t.GetItemRect(item, &rc, TRUE)) pt = CPoint(rc.left, rc.bottom);
			else pt = CPoint(0, 0);
			t.ClientToScreen(&pt);
		} else {
			CPoint cpt = pt;
			t.ScreenToClient(&cpt);
			UINT flags = 0;
			item = t.HitTest(cpt, &flags);
			if (!(flags & TVHT_ONITEM)) item = nullptr;
			if (item && !is_selected(item)) t.SelectItem(item);
		}

		const metadb_handle_list tracks = item ? tracks_for(item) : metadb_handle_list();
		CMenu menu;
		WIN32_OP(menu.CreatePopupMenu());
		contextmenu_manager::ptr cm;
		if (tracks.get_count() > 0) {
			menu.AppendMenu(MF_STRING, ID_SEND_PLAY, L"Send to playlist and play");
			menu.AppendMenu(MF_STRING, ID_SEND, L"Send to playlist");
			menu.AppendMenu(MF_STRING, ID_REPLACE, L"Replace current playlist");
			menu.AppendMenu(MF_STRING, ID_ADD, L"Add to current playlist");
			menu.AppendMenu(MF_SEPARATOR);
			cm = contextmenu_manager::g_create();
			cm->init_context(tracks, contextmenu_manager::flag_show_shortcuts);
			cm->win32_build_menu(menu, ID_CONTEXT_BASE, ID_CONTEXT_LAST - ID_CONTEXT_BASE);
			menu.AppendMenu(MF_SEPARATOR);
		}
		CMenu options;
		WIN32_OP(options.CreatePopupMenu());
		auto check = [](bool b) { return MF_STRING | (b ? MF_CHECKED : MF_UNCHECKED); };
		options.AppendMenu(check(settings_.show_filter), ID_SHOW_FILTER, L"Show filter box");
		options.AppendMenu(check(settings_.show_view), ID_SHOW_VIEW, L"Show view selector");
		options.AppendMenu(check(settings_.show_root), ID_SHOW_ROOT, L"Show \"All Music\" node");
		options.AppendMenu(check(settings_.show_counts), ID_SHOW_COUNTS, L"Show item counts");
		menu.AppendMenu(MF_POPUP, (UINT_PTR)options.Detach(), L"Panel options");

		const UINT cmd = (UINT)menu.TrackPopupMenu(TPM_RIGHTBUTTON | TPM_NONOTIFY | TPM_RETURNCMD, pt.x, pt.y, *this);
		switch (cmd) {
		case 0: break;
		case ID_SEND_PLAY: run_action(Action::SendAndPlay, tracks); break;
		case ID_SEND: run_action(Action::Send, tracks); break;
		case ID_ADD: run_action(Action::Add, tracks); break;
		case ID_REPLACE: run_action(Action::Replace, tracks); break;
		case ID_SHOW_FILTER: settings_.show_filter = !settings_.show_filter; layout(); break;
		case ID_SHOW_VIEW: settings_.show_view = !settings_.show_view; layout(); break;
		case ID_SHOW_ROOT: settings_.show_root = !settings_.show_root; rebuild(true); break;
		case ID_SHOW_COUNTS: settings_.show_counts = !settings_.show_counts; rebuild(true); break;
		default:
			if (cm.is_valid() && cmd >= ID_CONTEXT_BASE) cm->execute_by_id(cmd - ID_CONTEXT_BASE);
			break;
		}
	}

	// ---- tooltip: the reading the filter uses -------------------------------------------------

	// For a track node the title is read, not the whole label, so the track number and other
	// decorations from the view pattern stay out of it. A field override on the title is shown.
	LRESULT OnGetInfoTip(LPNMHDR hdr) {
		auto* nm = reinterpret_cast<NMTVGETINFOTIP*>(hdr);
		const size_t idx = (size_t)nm->lParam;
		if (!config::reading_tooltip() || idx >= nodes_.size() || nm->cchTextMax <= 1) return 0;
		const NodeData& n = nodes_[idx];
		std::string text(n.node.label);
		std::optional<std::string> override_reading;
		if (!n.node.has_children) {
			const metadb_handle_list tracks = tracks_of(nm->hItem);
			metadb_info_container::ptr info;
			if (tracks.get_count() > 0 && tracks[0]->get_info_ref(info)) {
				const char* title = info->info().meta_get("title", 0);
				if (title && *title && text.find(title) != std::string::npos) {
					text = title;
					const playable_location& loc = tracks[0]->get_location();
					override_reading = engine_overrides().field_reading(loc.get_path(), loc.get_subsong(), "title", text);
				}
			}
		}
		if (text.empty()) return 0;

		std::string tip;
		if (override_reading) {
			tip = "Reading: " + *override_reading + " (set for this track)\nRomaji: " + display_romaji(*override_reading);
		} else {
			const AutoReading a = auto_reading(text);
			if (a.reading.empty()) return 0; // matched as written: nothing to explain
			tip = "Reading: " + a.reading + "\nRomaji: " + display_romaji(a.reading);
			if (std::string_view(a.source) == "Phrase") tip += "\n(uses a phrase reading)";
		}
		const std::wstring w = wide(tip);
		wcsncpy_s(nm->pszText, nm->cchTextMax, w.c_str(), _TRUNCATE);
		return 0;
	}

	// ---- members ---------------------------------------------------------------------------

	struct BrushDeleter {
		void operator()(HBRUSH b) const { if (b) DeleteObject(b); }
	};

	Settings settings_;
	std::vector<View> views_;
	ViewPattern pattern_;
	std::map<std::string, titleformat_object::ptr> scripts_;
	std::unordered_map<const metadb_handle*, std::pair<metadb_handle_ptr, std::vector<std::vector<std::string>>>> paths_;

	TreeModel model_;
	std::vector<metadb_handle_ptr> items_;
	std::vector<NodeData> nodes_;
	std::set<std::string> expanded_;
	std::optional<std::string> selected_;
	HTREEITEM anchor_ = nullptr;       // where Shift+click / Shift+arrow ranges start
	bool moving_caret_ = false;        // set_selection() is moving the caret
	bool dragged_ = false;             // a drag started during the tree's own click handling

	CComboBox combo_;
	CContainedWindowT<CEdit> edit_;
	ClearButton clear_;
	CContainedWindowT<CTreeViewCtrl> tree_;
	fb2k::CCoreDarkModeHooks dark_;
	COLORREF bg_ = RGB(255, 255, 255), fg_ = RGB(0, 0, 0);
	std::unique_ptr<std::remove_pointer_t<HBRUSH>, BrushDeleter> bg_brush_;

	ui_selection_holder::ptr selection_;
	uint32_t listener_ = 0, views_listener_ = 0;
	std::unique_ptr<LibraryCallback> library_cb_;

protected:
	// Must be protected and named m_callback for ui_element_impl_withpopup.
	const ui_element_instance_callback_ptr m_callback;
};

class PanelImpl : public ui_element_impl_withpopup<Panel> {};
FB2K_SERVICE_FACTORY(PanelImpl);

// Lists the panel with the other media library viewers: "Library > Album List (JP)" and
// Preferences > Media Library > Installed media library viewers. Activating focuses an open
// panel, or opens one in its own window.
class Viewer : public library_viewer {
public:
	GUID get_preferences_page() override { return pfc::guid_null; }
	bool have_activate() override { return true; }
	void activate() override {
		if (ImplementBumpableElem<Panel>::Bump()) return;
		ui_element_common_methods_v2::get()->spawn_host_simple(core_api::get_main_window(), guid_element, false);
	}
	GUID get_guid() override {
		// {83FF2EDF-18CC-4945-84B8-CC65EFC82E66}
		return { 0x83ff2edf, 0x18cc, 0x4945, { 0x84, 0xb8, 0xcc, 0x65, 0xef, 0xc8, 0x2e, 0x66 } };
	}
	const char* get_name() override { return "Album List (JP)"; }
};
FB2K_SERVICE_FACTORY(Viewer);

} // namespace
} // namespace jpnorm
