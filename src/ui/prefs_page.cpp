#include "stdafx.h"

#include "reading_editor.h"
#include "views.h"

#include "config.h"
#include "engine.h"
#include "index/library_index.h"
#include "resource.h"
#include "version.h"

#include "normalize/text_util.h"
#include "store/overrides.h"

#include <helpers/atl-misc.h>
#include <SDK/coreDarkMode.h>

// Preferences > Media Library > Album List (JP)
//   - this page: views and click actions
//   - child page "Matching and readings": indexed fields, matching rules, dictionary and
//     reading database status, override import/export, index maintenance

namespace jpnorm {
namespace {

// {0B6A9E51-7C3D-4F28-A1E4-5D9C2B7F3A10}
constexpr GUID guid_page_panel = { 0x0b6a9e51, 0x7c3d, 0x4f28, { 0xa1, 0xe4, 0x5d, 0x9c, 0x2b, 0x7f, 0x3a, 0x10 } };
// {0B6A9E51-7C3D-4F28-A1E4-5D9C2B7F3A11}
constexpr GUID guid_page_matching = { 0x0b6a9e51, 0x7c3d, 0x4f28, { 0xa1, 0xe4, 0x5d, 0x9c, 0x2b, 0x7f, 0x3a, 0x11 } };

std::wstring wide(std::string_view s) { return utf8_to_wide(s); }

std::string window_text(CWindow w) {
	const int n = w.GetWindowTextLength();
	std::wstring s(n + 1, L'\0');
	w.GetWindowText(s.data(), n + 1);
	s.resize(n);
	return wide_to_utf8(s);
}

std::string with_commas(size_t n) {
	std::string s = std::to_string(n);
	for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert((size_t)i, ",");
	return s;
}

bool same_views(const std::vector<View>& a, const std::vector<View>& b) {
	if (a.size() != b.size()) return false;
	for (size_t i = 0; i < a.size(); ++i)
		if (a[i].name != b[i].name || a[i].pattern != b[i].pattern) return false;
	return true;
}

bool same_options(const Options& a, const Options& b) {
	return a.romaji_systems == b.romaji_systems && a.long_vowels == b.long_vowels && a.ei_as_e == b.ei_as_e && a.v_as_b == b.v_as_b &&
		a.wo_as_o == b.wo_as_o && a.collapse_n == b.collapse_n;
}

// ==== Album List (JP): views and actions =====================================================

class PanelPrefs : public CDialogImpl<PanelPrefs>, public preferences_page_instance {
public:
	enum { IDD = IDD_PREFS_PANEL };
	explicit PanelPrefs(preferences_page_callback::ptr cb) : callback_(cb) {}

	t_uint32 get_state() override {
		t_uint32 s = preferences_state::resettable | preferences_state::dark_mode_supported;
		if (has_changed()) s |= preferences_state::changed;
		return s;
	}

	void apply() override {
		std::vector<View> views = cleaned_views();
		if (!same_views(views, get_views())) set_views(views);
		views_ = views;
		config::set_actions(action_of(IDC_PA_DBL), action_of(IDC_PA_MID), action_of(IDC_PA_ENTER));
		config::set_playlist_name(playlist());
		config::set_auto_expand_limit(GetDlgItemInt(IDC_PA_EXPAND, nullptr, FALSE));
		config::set_auto_send(IsDlgButtonChecked(IDC_PA_AUTOSEND) == BST_CHECKED);
		config::set_reading_tooltip(IsDlgButtonChecked(IDC_PA_TOOLTIP) == BST_CHECKED);
		fill_views(selected_view());
		changed();
	}

	void reset() override {
		views_ = default_views();
		fill_views(0);
		load_actions(config::kDefaultDoubleClick, config::kDefaultMiddleClick, config::kDefaultEnter, config::kDefaultPlaylistName,
			config::kDefaultAutoExpand, false, true);
		changed();
	}

	BEGIN_MSG_MAP_EX(PanelPrefs)
		MSG_WM_INITDIALOG(OnInitDialog)
		COMMAND_HANDLER_EX(IDC_PV_LIST, LBN_SELCHANGE, OnViewSelected)
		COMMAND_HANDLER_EX(IDC_PV_NAME, EN_CHANGE, OnViewEdited)
		COMMAND_HANDLER_EX(IDC_PV_PATTERN, EN_CHANGE, OnViewEdited)
		COMMAND_ID_HANDLER_EX(IDC_PV_NEW, OnNew)
		COMMAND_ID_HANDLER_EX(IDC_PV_REMOVE, OnRemove)
		COMMAND_ID_HANDLER_EX(IDC_PV_UP, OnMove)
		COMMAND_ID_HANDLER_EX(IDC_PV_DOWN, OnMove)
		COMMAND_ID_HANDLER_EX(IDC_PV_DEFAULTS, OnDefaults)
		COMMAND_HANDLER_EX(IDC_PA_DBL, CBN_SELCHANGE, OnChanged)
		COMMAND_HANDLER_EX(IDC_PA_MID, CBN_SELCHANGE, OnChanged)
		COMMAND_HANDLER_EX(IDC_PA_ENTER, CBN_SELCHANGE, OnChanged)
		COMMAND_HANDLER_EX(IDC_PA_PLAYLIST, EN_CHANGE, OnChanged)
		COMMAND_HANDLER_EX(IDC_PA_EXPAND, EN_CHANGE, OnChanged)
		COMMAND_ID_HANDLER_EX(IDC_PA_AUTOSEND, OnChanged)
		COMMAND_ID_HANDLER_EX(IDC_PA_TOOLTIP, OnChanged)
	END_MSG_MAP()

private:
	// Combo entries: label and action, per combo.
	struct Choice {
		const wchar_t* label;
		config::Action action;
	};
	static constexpr Choice kClickChoices[] = {
		{ L"Replace current playlist and play", config::Action::ReplaceAndPlay },
		{ L"Replace current playlist", config::Action::Replace },
		{ L"Send to playlist and play", config::Action::SendAndPlay },
		{ L"Send to playlist", config::Action::Send },
		{ L"Add to current playlist", config::Action::Add },
		{ L"Expand / collapse", config::Action::Expand },
	};
	static constexpr Choice kMiddleChoices[] = {
		{ L"Replace current playlist and play", config::Action::ReplaceAndPlay },
		{ L"Replace current playlist", config::Action::Replace },
		{ L"Send to playlist and play", config::Action::SendAndPlay },
		{ L"Send to playlist", config::Action::Send },
		{ L"Add to current playlist", config::Action::Add },
		{ L"Nothing", config::Action::None },
	};
	static std::pair<const Choice*, size_t> choices(int id) {
		if (id == IDC_PA_MID) return { kMiddleChoices, std::size(kMiddleChoices) };
		return { kClickChoices, std::size(kClickChoices) };
	}

	BOOL OnInitDialog(CWindow, LPARAM) {
		loading_ = true;
		for (int id : { IDC_PA_DBL, IDC_PA_MID, IDC_PA_ENTER }) {
			CComboBox combo(GetDlgItem(id));
			auto [list, n] = choices(id);
			for (size_t i = 0; i < n; ++i) combo.AddString(list[i].label);
		}
		views_ = get_views();
		fill_views(0);
		load_actions(config::double_click_action(), config::middle_click_action(), config::enter_action(), config::playlist_name(),
			config::auto_expand_limit(), config::auto_send(), config::reading_tooltip());
		dark_.AddDialogWithControls(*this);
		loading_ = false;
		return FALSE;
	}

	// ---- views ------------------------------------------------------------------------------

	CListBox list() { return CListBox(GetDlgItem(IDC_PV_LIST)); }

	int selected_view() {
		const int i = list().GetCurSel();
		return i >= 0 && i < (int)views_.size() ? i : -1;
	}

	void fill_views(int select) {
		const bool was_loading = loading_;
		loading_ = true;
		CListBox lb = list();
		lb.ResetContent();
		for (const auto& v : views_) lb.AddString(wide(v.name).c_str());
		if (!views_.empty()) lb.SetCurSel((std::max)(0, (std::min)(select, (int)views_.size() - 1)));
		show_selected();
		loading_ = was_loading;
	}

	void show_selected() {
		const bool was_loading = loading_;
		loading_ = true;
		const int i = selected_view();
		SetDlgItemText(IDC_PV_NAME, i >= 0 ? wide(views_[i].name).c_str() : L"");
		SetDlgItemText(IDC_PV_PATTERN, i >= 0 ? wide(views_[i].pattern).c_str() : L"");
		for (int id : { IDC_PV_NAME, IDC_PV_PATTERN, IDC_PV_REMOVE }) GetDlgItem(id).EnableWindow(i >= 0);
		GetDlgItem(IDC_PV_REMOVE).EnableWindow(views_.size() > 1);
		GetDlgItem(IDC_PV_UP).EnableWindow(i > 0);
		GetDlgItem(IDC_PV_DOWN).EnableWindow(i >= 0 && i + 1 < (int)views_.size());
		loading_ = was_loading;
	}

	void OnViewSelected(UINT, int, CWindow) { show_selected(); }

	void OnViewEdited(UINT, int id, CWindow) {
		const int i = selected_view();
		if (loading_ || i < 0) return;
		if (id == IDC_PV_NAME) {
			views_[i].name = window_text(GetDlgItem(IDC_PV_NAME));
			loading_ = true;
			CListBox lb = list();
			lb.DeleteString(i);
			lb.InsertString(i, wide(views_[i].name).c_str());
			lb.SetCurSel(i);
			loading_ = false;
		} else {
			views_[i].pattern = window_text(GetDlgItem(IDC_PV_PATTERN));
		}
		changed();
	}

	void OnNew(UINT, int, CWindow) {
		views_.push_back({ "new view", "%album artist%|%album%|[%tracknumber%. ]%title%" });
		fill_views((int)views_.size() - 1);
		GotoDlgCtrl(GetDlgItem(IDC_PV_NAME));
		CEdit(GetDlgItem(IDC_PV_NAME)).SetSel(0, -1);
		changed();
	}

	void OnRemove(UINT, int, CWindow) {
		const int i = selected_view();
		if (i < 0 || views_.size() <= 1) return;
		views_.erase(views_.begin() + i);
		fill_views(i);
		changed();
	}

	void OnMove(UINT, int id, CWindow) {
		const int i = selected_view();
		const int j = id == IDC_PV_UP ? i - 1 : i + 1;
		if (i < 0 || j < 0 || j >= (int)views_.size()) return;
		std::swap(views_[i], views_[j]);
		fill_views(j);
		changed();
	}

	void OnDefaults(UINT, int, CWindow) {
		views_ = default_views();
		fill_views(0);
		changed();
	}

	// Views as they would be saved: line breaks removed from patterns, empty names filled in,
	// rows with no pattern dropped.
	std::vector<View> cleaned_views() const {
		std::vector<View> out;
		for (View v : views_) {
			std::string p;
			for (char c : v.pattern)
				if (c != '\r' && c != '\n' && c != '\t') p += c;
			std::string n;
			for (char c : v.name)
				if (c != '\t' && c != '\r' && c != '\n') n += c;
			if (p.empty()) continue;
			if (n.empty()) n = "untitled view";
			out.push_back({ n, p });
		}
		if (out.empty()) out = default_views();
		return out;
	}

	// ---- actions --------------------------------------------------------------------------------

	void load_actions(config::Action dbl, config::Action mid, config::Action enter, const std::string& playlist, size_t expand, bool auto_send, bool tooltip) {
		const bool was_loading = loading_;
		loading_ = true;
		select_action(IDC_PA_DBL, dbl);
		select_action(IDC_PA_MID, mid);
		select_action(IDC_PA_ENTER, enter);
		SetDlgItemText(IDC_PA_PLAYLIST, wide(playlist).c_str());
		SetDlgItemInt(IDC_PA_EXPAND, (UINT)expand, FALSE);
		CheckDlgButton(IDC_PA_AUTOSEND, auto_send ? BST_CHECKED : BST_UNCHECKED);
		CheckDlgButton(IDC_PA_TOOLTIP, tooltip ? BST_CHECKED : BST_UNCHECKED);
		loading_ = was_loading;
	}

	void select_action(int id, config::Action a) {
		auto [list, n] = choices(id);
		int sel = 0;
		for (size_t i = 0; i < n; ++i)
			if (list[i].action == a) sel = (int)i;
		CComboBox(GetDlgItem(id)).SetCurSel(sel);
	}

	config::Action action_of(int id) {
		auto [list, n] = choices(id);
		const int sel = CComboBox(GetDlgItem(id)).GetCurSel();
		return sel >= 0 && sel < (int)n ? list[sel].action : list[0].action;
	}

	std::string playlist() {
		std::string s = window_text(GetDlgItem(IDC_PA_PLAYLIST));
		return s.empty() ? config::kDefaultPlaylistName : s;
	}

	bool has_changed() {
		if (!m_hWnd) return false;
		return !same_views(cleaned_views(), get_views()) || action_of(IDC_PA_DBL) != config::double_click_action() ||
			action_of(IDC_PA_MID) != config::middle_click_action() || action_of(IDC_PA_ENTER) != config::enter_action() ||
			playlist() != config::playlist_name() || GetDlgItemInt(IDC_PA_EXPAND, nullptr, FALSE) != config::auto_expand_limit() ||
			(IsDlgButtonChecked(IDC_PA_AUTOSEND) == BST_CHECKED) != config::auto_send() ||
			(IsDlgButtonChecked(IDC_PA_TOOLTIP) == BST_CHECKED) != config::reading_tooltip();
	}

	void OnChanged(UINT, int, CWindow) {
		if (!loading_) changed();
	}
	void changed() { callback_->on_state_changed(); }

	const preferences_page_callback::ptr callback_;
	std::vector<View> views_;
	bool loading_ = false;
	fb2k::CCoreDarkModeHooks dark_;
};

class PanelPrefsPage : public preferences_page_impl<PanelPrefs> {
public:
	const char* get_name() override { return "Album List (JP)"; }
	GUID get_guid() override { return guid_page_panel; }
	GUID get_parent_guid() override { return guid_media_library; }
};
FB2K_SERVICE_FACTORY(PanelPrefsPage);

// ==== Matching and readings ===================================================================

class MatchingPrefs : public CDialogImpl<MatchingPrefs>, public preferences_page_instance {
public:
	enum { IDD = IDD_PREFS_MATCHING };
	explicit MatchingPrefs(preferences_page_callback::ptr cb) : callback_(cb) {}

	t_uint32 get_state() override {
		t_uint32 s = preferences_state::resettable | preferences_state::dark_mode_supported;
		if (has_changed()) s |= preferences_state::changed;
		return s;
	}

	void apply() override {
		const auto fields = shown_fields();
		const Options opt = shown_options();
		const bool rebuild = fields != config::indexed_fields() || !same_options(opt, config::match_options());
		config::set_indexed_fields(fields);
		config::set_match_options(opt);
		load(config::indexed_fields(), config::match_options()); // shows the cleaned-up field list
		if (rebuild) LibraryIndex::get().rebuild();
		callback_->on_state_changed();
	}

	void reset() override {
		load(config::default_indexed_fields(), Options{});
		callback_->on_state_changed();
	}

	BEGIN_MSG_MAP_EX(MatchingPrefs)
		MSG_WM_INITDIALOG(OnInitDialog)
		MSG_WM_DESTROY(OnDestroy)
		COMMAND_HANDLER_EX(IDC_PM_FIELDS, EN_CHANGE, OnChanged)
		COMMAND_RANGE_HANDLER_EX(IDC_PM_RULE_SYSTEMS, IDC_PM_RULE_N, OnChanged)
		COMMAND_ID_HANDLER_EX(IDC_PM_EDIT, OnEdit)
		COMMAND_ID_HANDLER_EX(IDC_PM_IMPORT, OnImport)
		COMMAND_ID_HANDLER_EX(IDC_PM_EXPORT, OnExport)
		COMMAND_ID_HANDLER_EX(IDC_PM_REBUILD, OnRebuild)
		COMMAND_ID_HANDLER_EX(IDC_PM_CLEAR, OnClear)
	END_MSG_MAP()

private:
	BOOL OnInitDialog(CWindow, LPARAM) {
		load(config::indexed_fields(), config::match_options());
		update_info();
		listener_ = LibraryIndex::get().add_listener([this] { update_info(); });
		dark_.AddDialogWithControls(*this);
		return FALSE;
	}

	void OnDestroy() {
		LibraryIndex::get().remove_listener(listener_);
		SetMsgHandled(FALSE);
	}

	struct Rule {
		int id;
		bool Options::*member;
	};
	static constexpr Rule kRules[] = {
		{ IDC_PM_RULE_SYSTEMS, &Options::romaji_systems }, { IDC_PM_RULE_LONG, &Options::long_vowels }, { IDC_PM_RULE_EI, &Options::ei_as_e },
		{ IDC_PM_RULE_V, &Options::v_as_b },               { IDC_PM_RULE_WO, &Options::wo_as_o },       { IDC_PM_RULE_N, &Options::collapse_n },
	};

	void load(const std::vector<std::string>& fields, const Options& opt) {
		loading_ = true;
		SetDlgItemText(IDC_PM_FIELDS, wide(config::format_fields(fields)).c_str());
		for (const auto& r : kRules) CheckDlgButton(r.id, opt.*r.member ? BST_CHECKED : BST_UNCHECKED);
		loading_ = false;
	}

	std::vector<std::string> shown_fields() {
		auto f = config::parse_fields(window_text(GetDlgItem(IDC_PM_FIELDS)));
		return f.empty() ? config::default_indexed_fields() : f;
	}

	Options shown_options() {
		Options o;
		for (const auto& r : kRules) o.*r.member = IsDlgButtonChecked(r.id) == BST_CHECKED;
		return o;
	}

	bool has_changed() {
		if (!m_hWnd) return false;
		return shown_fields() != config::indexed_fields() || !same_options(shown_options(), config::match_options());
	}

	void OnChanged(UINT, int, CWindow) {
		if (!loading_) callback_->on_state_changed();
	}

	void update_info() {
		const EngineInfo e = engine_info();
		const LibraryIndex& index = LibraryIndex::get();
		const Overrides& o = engine_overrides();
		std::string s = "Dictionary: IPADIC 2.7.0 with MeCab 0.996 (bundled), ";
		s += e.dictionary_loaded ? "loaded" : "not loaded (" + e.dictionary_error + "); kanji readings are off";
		s += "\nReading database: " + e.database_path + "\n    ";
		if (e.database_open) s += with_commas(e.cache_entries) + " cached readings";
		else s += "unavailable (" + e.database_error + "); overrides are not saved";
		const size_t phrases = o.phrases().size(), fields = o.field_overrides().size();
		s += "\nOverrides: " + with_commas(phrases) + (phrases == 1 ? " phrase, " : " phrases, ") + with_commas(fields) +
			(fields == 1 ? " per-track reading" : " per-track readings");
		s += "\nIndex: " + with_commas(index.track_count()) + " tracks, " + with_commas(index.string_count()) + " unique field values";
		if (!index.ready()) s += " (indexing...)";
		SetDlgItemText(IDC_PM_INFO, wide(s).c_str());
	}

	void OnEdit(UINT, int, CWindow) { open_reading_editor(metadb_handle_list()); }

	void OnImport(UINT, int, CWindow) {
		import_overrides(*this);
		update_info();
	}

	void OnExport(UINT, int, CWindow) { export_overrides(*this); }

	void OnRebuild(UINT, int, CWindow) {
		LibraryIndex::get().rebuild();
		update_info();
	}

	void OnClear(UINT, int, CWindow) {
		engine_clear_cache();
		update_info();
	}

	const preferences_page_callback::ptr callback_;
	bool loading_ = false;
	uint32_t listener_ = 0;
	fb2k::CCoreDarkModeHooks dark_;
};

class MatchingPrefsPage : public preferences_page_impl<MatchingPrefs> {
public:
	const char* get_name() override { return "Matching and readings"; }
	GUID get_guid() override { return guid_page_matching; }
	GUID get_parent_guid() override { return guid_page_panel; }
};
FB2K_SERVICE_FACTORY(MatchingPrefsPage);

} // namespace
} // namespace jpnorm
