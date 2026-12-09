#include "stdafx.h"

#include "reading_editor.h"

#include "config.h"
#include "engine.h"
#include "index/library_index.h"
#include "resource.h"
#include "version.h"

#include "normalize/fold.h"
#include "normalize/kana_romaji.h"
#include "normalize/normalizer.h"
#include "normalize/text_util.h"
#include "store/overrides.h"

#include <SDK/coreDarkMode.h>

#include <commdlg.h>
#include <uxtheme.h>
#pragma comment(lib, "uxtheme.lib")

#include <cstdio>
#include <map>
#include <optional>

// The "Japanese readings" window: edits the phrase and field overrides the filter uses.
//  - Fields tab: each indexed field value of the selected tracks (identical values merged),
//    with its current reading and where it comes from. Setting a reading there creates field
//    overrides for exactly those tracks.
//  - Phrases tab: the global phrase list.
// Changes are saved and re-indexed at once; there is no OK/Cancel.

namespace jpnorm {

// What the filter currently reads a piece of text as, without field overrides.
AutoReading auto_reading(const std::string& text) {
	const Reader* reader = engine_reader();
	if (!reader) return { "", "As written (no dictionary)" };
	if (!has_japanese(fold_width(text)) && !reader->overrides(text)) return { "", "As written" };
	std::string out;
	bool phrase = false;
	for (const Morpheme& m : reader->analyze(text)) {
		if (m.overridden) phrase = true;
		const bool use_reading = m.overridden || (!m.reading.empty() && has_japanese(fold_width(m.surface)));
		out += use_reading ? m.reading : m.surface;
	}
	return { u32_to_utf8(to_hiragana(fold_width(out))), phrase ? "Phrase" : "Dictionary" };
}

// Hepburn romaji of a reading for display (kana converted, anything else kept as written).
std::string display_romaji(std::string_view reading) {
	const std::u32string h = to_hiragana(fold_width(reading));
	std::string out;
	std::u32string run;
	auto flush = [&] {
		if (!run.empty()) out += kana_to_romaji(run);
		run.clear();
	};
	for (char32_t c : h) {
		if (is_kana(c)) {
			run.push_back(c);
		} else {
			flush();
			append_utf8(out, c);
		}
	}
	flush();
	return out;
}

namespace {

std::wstring wide(std::string_view s) { return utf8_to_wide(s); }

std::string hiragana(std::string_view s) { return u32_to_utf8(to_hiragana(fold_width(s))); }

std::string field_display_name(const std::string& field) {
	std::string s = field;
	if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = (char)(s[0] - 'a' + 'A');
	return s;
}

class ReadingEditor;
ReadingEditor* g_editor = nullptr;

class ReadingEditor : public CDialogImpl<ReadingEditor> {
public:
	enum { IDD = IDD_READINGS };

	explicit ReadingEditor(metadb_handle_list_cref tracks) : tracks_(tracks), field_list_(this, 1), phrase_list_(this, 1) {}

	void set_tracks(metadb_handle_list_cref tracks) {
		tracks_ = tracks;
		build_field_rows();
		fill_field_filter();
		fill_field_list();
		select_tab(tracks_.get_count() ? 0 : 1);
	}

	BEGIN_MSG_MAP_EX(ReadingEditor)
		MSG_WM_INITDIALOG(OnInitDialog)
		MSG_WM_DESTROY(OnDestroy)
		MSG_WM_SIZE(OnSize)
		MSG_WM_GETMINMAXINFO(OnGetMinMaxInfo)
		COMMAND_ID_HANDLER_EX(IDCANCEL, OnClose)
		COMMAND_ID_HANDLER_EX(IDC_FIELD_SET, OnFieldSet)
		COMMAND_ID_HANDLER_EX(IDC_FIELD_RESET, OnFieldReset)
		COMMAND_ID_HANDLER_EX(IDC_FIELD_TO_PHRASE, OnFieldToPhrase)
		COMMAND_ID_HANDLER_EX(IDC_PHRASE_SET, OnPhraseSet)
		COMMAND_ID_HANDLER_EX(IDC_PHRASE_REMOVE, OnPhraseRemove)
		COMMAND_ID_HANDLER_EX(IDC_IMPORT, OnImport)
		COMMAND_ID_HANDLER_EX(IDC_EXPORT, OnExport)
		COMMAND_HANDLER_EX(IDC_FIELD_READING, EN_CHANGE, OnFieldReadingChange)
		COMMAND_HANDLER_EX(IDC_FIELD_FILTER, CBN_SELCHANGE, OnFieldFilterChange)
		COMMAND_HANDLER_EX(IDC_FIELD_SEARCH, EN_CHANGE, OnFieldSearchChange)
		COMMAND_HANDLER_EX(IDC_PHRASE_READING, EN_CHANGE, OnPhraseEditChange)
		COMMAND_HANDLER_EX(IDC_PHRASE_TEXT, EN_CHANGE, OnPhraseEditChange)
		NOTIFY_HANDLER_EX(IDC_TABS, TCN_SELCHANGE, OnTabChange)
		NOTIFY_HANDLER_EX(IDC_FIELD_LIST, LVN_ITEMCHANGED, OnFieldItemChanged)
		NOTIFY_HANDLER_EX(IDC_PHRASE_LIST, LVN_ITEMCHANGED, OnPhraseItemChanged)
		NOTIFY_HANDLER_EX(IDC_FIELD_LIST, NM_DBLCLK, OnFieldDblClick)
	ALT_MSG_MAP(1) // both list views: their header's custom draw
		MESSAGE_HANDLER_EX(WM_NOTIFY, OnListNotify)
	END_MSG_MAP()

	void OnFinalMessage(HWND) override {
		if (g_editor == this) g_editor = nullptr;
		delete this;
	}

private:
	// ---- setup ------------------------------------------------------------------------------

	BOOL OnInitDialog(CWindow, LPARAM) {
		tabs_ = GetDlgItem(IDC_TABS);
		field_list_.SubclassWindow(GetDlgItem(IDC_FIELD_LIST));
		phrase_list_.SubclassWindow(GetDlgItem(IDC_PHRASE_LIST));
		tabs_.InsertItem(0, L"Fields of selected tracks");
		tabs_.InsertItem(1, L"Phrases (all tracks)");
		tabs_.SetWindowPos(HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

		const DWORD lv_ex = LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP;
		field_list_.SetExtendedListViewStyle(lv_ex, lv_ex);
		phrase_list_.SetExtendedListViewStyle(lv_ex, lv_ex);
		add_column(field_list_, 0, L"Field", 45);
		add_column(field_list_, 1, L"Text", 105);
		add_column(field_list_, 2, L"Reading", 100);
		add_column(field_list_, 3, L"From", 50);
		add_column(field_list_, 4, L"Romaji", 90);
		add_column(field_list_, 5, L"Tracks", 30);
		add_column(phrase_list_, 0, L"Phrase", 100);
		add_column(phrase_list_, 1, L"Reading", 110);
		add_column(phrase_list_, 2, L"Romaji", 130);
		add_column(phrase_list_, 3, L"Tracks", 40);

		CEdit(GetDlgItem(IDC_FIELD_SEARCH)).SetCueBannerText(L"Text, reading or romaji", TRUE);
		CEdit(GetDlgItem(IDC_FIELD_READING)).SetCueBannerText(L"Kana, romaji or both; empty uses the automatic reading", TRUE);
		CEdit(GetDlgItem(IDC_PHRASE_TEXT)).SetCueBannerText(L"Text as it appears in tags, e.g. 星街", TRUE);
		CEdit(GetDlgItem(IDC_PHRASE_READING)).SetCueBannerText(L"Reading, e.g. ほしまち or hoshimachi", TRUE);

		apply_dark_mode();
		modeless_dialog_manager::g_add(*this);
		listener_ = LibraryIndex::get().add_listener([this] { on_index_changed(); });

		build_field_rows();
		fill_field_filter();
		fill_field_list();
		fill_phrase_list();
		select_tab(tracks_.get_count() ? 0 : 1);
		layout();
		CenterWindow(core_api::get_main_window());
		return TRUE;
	}

	// foobar2000's dark mode hooks replace list views with their own list control, which does not
	// answer the list view messages used here. So the lists are left out and themed directly.
	void apply_dark_mode() {
		dark_.AddDialog(*this);
		for (HWND w = GetWindow(GW_CHILD); w; w = ::GetWindow(w, GW_HWNDNEXT)) {
			wchar_t cls[64] = {};
			::GetClassNameW(w, cls, (int)std::size(cls));
			if (_wcsicmp(cls, WC_LISTVIEWW) != 0) dark_.AddCtrlAuto(w);
		}
		const bool dark = dark_lists_ = (bool)dark_;
		for (CListViewCtrl* list : { &field_list_, &phrase_list_ }) {
			if (!dark) continue;
			::SetWindowTheme(*list, L"DarkMode_Explorer", nullptr);
			::SetWindowTheme(list->GetHeader(), L"DarkMode_ItemsView", nullptr);
			list->SetBkColor(RGB(32, 32, 32));
			list->SetTextBkColor(RGB(32, 32, 32));
			list->SetTextColor(RGB(255, 255, 255));
		}
	}

	// Header text is drawn dark by the header theme; in dark mode it is painted light instead.
	LRESULT OnListNotify(UINT, WPARAM, LPARAM lp) {
		auto* hdr = reinterpret_cast<NMHDR*>(lp);
		const bool header = hdr->hwndFrom == field_list_.GetHeader() || hdr->hwndFrom == phrase_list_.GetHeader();
		if (!dark_lists_ || !header || hdr->code != NM_CUSTOMDRAW) {
			SetMsgHandled(FALSE);
			return 0;
		}
		auto* cd = reinterpret_cast<NMCUSTOMDRAW*>(lp);
		if (cd->dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
		if (cd->dwDrawStage == CDDS_ITEMPREPAINT) ::SetTextColor(cd->hdc, RGB(255, 255, 255));
		return CDRF_DODEFAULT;
	}

	void OnDestroy() {
		LibraryIndex::get().remove_listener(listener_);
		modeless_dialog_manager::g_remove(*this);
		SetMsgHandled(FALSE);
	}

	void OnClose(UINT, int, CWindow) { DestroyWindow(); }

	CSize dlu(int x, int y) {
		CRect r(0, 0, x, y);
		MapDialogRect(&r);
		return CSize(r.right, r.bottom);
	}

	void add_column(CListViewCtrl& list, int i, const wchar_t* name, int width_dlu) {
		list.AddColumn(name, i);
		list.SetColumnWidth(i, dlu(width_dlu, 0).cx);
	}

	// ---- layout -------------------------------------------------------------------------------

	void place(int id, int x, int y, int w, int h) {
		GetDlgItem(id).SetWindowPos(nullptr, x, y, (std::max)(0, w), (std::max)(0, h), SWP_NOZORDER | SWP_NOACTIVATE);
	}

	struct PageIds {
		int list, label1, edit1, button1, label2, edit2, button2a, button2b, preview;
	};
	static constexpr PageIds kFieldPage = { IDC_FIELD_LIST, IDC_FIELD_TEXT_LABEL, IDC_FIELD_TEXT, IDC_FIELD_TO_PHRASE, IDC_FIELD_READING_LABEL,
		IDC_FIELD_READING, IDC_FIELD_SET, IDC_FIELD_RESET, IDC_FIELD_PREVIEW };
	static constexpr PageIds kPhrasePage = { IDC_PHRASE_LIST, IDC_PHRASE_TEXT_LABEL, IDC_PHRASE_TEXT, 0, IDC_PHRASE_READING_LABEL,
		IDC_PHRASE_READING, IDC_PHRASE_SET, IDC_PHRASE_REMOVE, IDC_PHRASE_PREVIEW };

	void layout() {
		CRect rc;
		GetClientRect(&rc);
		const CSize m = dlu(7, 7), g = dlu(4, 3);
		const int bh = dlu(0, 14).cy, lh = dlu(0, 8).cy, bw = dlu(50, 0).cx;

		const int bottom = rc.bottom - m.cy - bh;
		place(IDC_IMPORT, m.cx, bottom, bw, bh);
		place(IDC_EXPORT, m.cx + bw + g.cx, bottom, bw, bh);
		place(IDCANCEL, rc.right - m.cx - bw, bottom, bw, bh);

		CRect tab(m.cx, m.cy, rc.right - m.cx, bottom - dlu(0, 7).cy);
		tabs_.SetWindowPos(nullptr, tab, SWP_NOZORDER | SWP_NOACTIVATE);
		CRect page = tab;
		tabs_.AdjustRect(FALSE, &page);
		page.DeflateRect(g.cx, g.cy);

		// Fields tab: "Field: [combo]  Find: [edit]" above the list.
		{
			const int lw = dlu(34, 0).cx, label_dy = (bh - lh) / 2 + 1;
			const int combo_w = dlu(90, 0).cx, find_lw = dlu(24, 0).cx;
			place(IDC_FIELD_FILTER_LABEL, page.left, page.top + label_dy, lw, lh);
			place(IDC_FIELD_FILTER, page.left + lw, page.top, combo_w, dlu(0, 120).cy);
			const int find_x = page.left + lw + combo_w + 2 * g.cx;
			place(IDC_FIELD_SEARCH_LABEL, find_x, page.top + label_dy, find_lw, lh);
			place(IDC_FIELD_SEARCH, find_x + find_lw, page.top, page.right - find_x - find_lw, bh);
		}
		CRect field_page = page;
		field_page.top += bh + g.cy;
		layout_page(kFieldPage, field_page, dlu(110, 0).cx, bw, bh, lh, g);
		layout_page(kPhrasePage, page, 0, dlu(60, 0).cx, bh, lh, g);
	}

	void layout_page(const PageIds& p, const CRect& page, int button1_w, int button2a_w, int bh, int lh, CSize g) {
		const int lw = dlu(34, 0).cx, bw = dlu(50, 0).cx;
		const int label_dy = (bh - lh) / 2 + 1;
		const int preview_y = page.bottom - lh;
		const int row2 = preview_y - g.cy - bh;
		const int row1 = row2 - g.cy - bh;
		place(p.list, page.left, page.top, page.Width(), row1 - g.cy - page.top);

		const int edit_x = page.left + lw;
		place(p.label1, page.left, row1 + label_dy, lw, lh);
		if (p.button1) {
			place(p.edit1, edit_x, row1, page.right - edit_x - g.cx - button1_w, bh);
			place(p.button1, page.right - button1_w, row1, button1_w, bh);
		} else {
			place(p.edit1, edit_x, row1, page.right - edit_x, bh);
		}
		place(p.label2, page.left, row2 + label_dy, lw, lh);
		place(p.edit2, edit_x, row2, page.right - edit_x - 2 * g.cx - button2a_w - bw, bh);
		place(p.button2a, page.right - bw - g.cx - button2a_w, row2, button2a_w, bh);
		place(p.button2b, page.right - bw, row2, bw, bh);
		place(p.preview, edit_x, preview_y, page.right - edit_x, lh);
	}

	void OnSize(UINT, CSize) { layout(); }

	void OnGetMinMaxInfo(LPMINMAXINFO info) {
		const CSize min = dlu(320, 200);
		info->ptMinTrackSize = CPoint(min.cx, min.cy);
	}

	// ---- tabs -----------------------------------------------------------------------------------

	void select_tab(int tab) {
		tabs_.SetCurSel(tab);
		show_page(kFieldPage, tab == 0);
		for (int id : { IDC_FIELD_FILTER_LABEL, IDC_FIELD_FILTER, IDC_FIELD_SEARCH_LABEL, IDC_FIELD_SEARCH })
			GetDlgItem(id).ShowWindow(tab == 0 ? SW_SHOW : SW_HIDE);
		show_page(kPhrasePage, tab == 1);
		SendMessage(DM_SETDEFID, tab == 0 ? IDC_FIELD_SET : IDC_PHRASE_SET);
	}

	void show_page(const PageIds& p, bool show) {
		for (int id : { p.list, p.label1, p.edit1, p.button1, p.label2, p.edit2, p.button2a, p.button2b, p.preview })
			if (id) GetDlgItem(id).ShowWindow(show ? SW_SHOW : SW_HIDE);
	}

	LRESULT OnTabChange(LPNMHDR) {
		select_tab(tabs_.GetCurSel());
		return 0;
	}

	// ---- helpers -------------------------------------------------------------------------------

	std::string text_of(int id) {
		CWindow w = GetDlgItem(id);
		const int n = w.GetWindowTextLength();
		std::wstring s(n + 1, L'\0');
		w.GetWindowText(s.data(), n + 1);
		s.resize(n);
		return wide_to_utf8(s);
	}
	void set_text(int id, std::string_view s) { GetDlgItem(id).SetWindowText(wide(s).c_str()); }

	static std::vector<int> selected(CListViewCtrl& list) {
		std::vector<int> out;
		for (int i = list.GetNextItem(-1, LVNI_SELECTED); i >= 0; i = list.GetNextItem(i, LVNI_SELECTED)) out.push_back(i);
		return out;
	}

	static void set_cell(CListViewCtrl& list, int row, int col, std::string_view s) { list.SetItemText(row, col, wide(s).c_str()); }

	void on_index_changed() {
		// Phrase track counts change once a re-index finishes; tags may have changed too.
		fill_phrase_list();
		drop_find_keys();
		update_field_cells();
	}

	// ---- fields tab ------------------------------------------------------------------------------

	struct FieldRow {
		std::string field;
		std::string text;
		metadb_handle_list tracks;
		std::optional<std::vector<FieldKeys>> keys; // for Find; dropped when readings change
	};

	void build_field_rows() {
		rows_.clear();
		std::map<std::pair<std::string, std::string>, size_t> index;
		const std::vector<std::string> fields = config::indexed_fields();
		for (size_t t = 0; t < tracks_.get_count(); ++t) {
			metadb_info_container::ptr info;
			if (!tracks_[t]->get_info_ref(info)) continue;
			const file_info& fi = info->info();
			for (const std::string& f : fields) {
				const t_size idx = fi.meta_find(f.c_str());
				if (idx == SIZE_MAX) continue;
				for (t_size v = 0; v < fi.meta_enum_value_count(idx); ++v) {
					std::string text = fi.meta_enum_value(idx, v);
					if (text.empty()) continue;
					auto [it, fresh] = index.try_emplace({ f, text }, rows_.size());
					if (fresh) rows_.push_back({ f, std::move(text), {} });
					rows_[it->second].tracks.add_item(tracks_[t]);
				}
			}
		}
	}

	struct FieldState {
		std::optional<std::string> override_reading; // first track's field override, if any
		size_t overridden = 0;                        // tracks of the row with a field override
		AutoReading automatic;
	};

	FieldState state_of(const FieldRow& r) {
		FieldState s;
		const Overrides& ov = engine_overrides();
		for (size_t i = 0; i < r.tracks.get_count(); ++i) {
			const playable_location& loc = r.tracks[i]->get_location();
			if (auto x = ov.field_reading(loc.get_path(), loc.get_subsong(), r.field, r.text)) {
				++s.overridden;
				if (!s.override_reading) s.override_reading = std::move(x);
			}
		}
		s.automatic = auto_reading(r.text);
		return s;
	}

	// The Field combo: "All fields" and each field the rows have, in indexed-field order.
	void fill_field_filter() {
		CComboBox combo(GetDlgItem(IDC_FIELD_FILTER));
		combo.ResetContent();
		filter_fields_.assign(1, std::string());
		combo.AddString(wide("All fields (" + std::to_string(rows_.size()) + ")").c_str());
		for (const std::string& f : config::indexed_fields()) {
			size_t n = 0;
			for (const FieldRow& r : rows_) n += r.field == f;
			if (!n) continue;
			filter_fields_.push_back(f);
			combo.AddString(wide(field_display_name(f) + " (" + std::to_string(n) + ")").c_str());
		}
		// Keep the field last chosen, if these tracks have it.
		const std::string want = config::editor_field();
		int sel = 0;
		for (size_t i = 1; i < filter_fields_.size(); ++i)
			if (filter_fields_[i] == want) sel = (int)i;
		combo.SetCurSel(sel);
	}

	std::string filter_field() {
		const int i = CComboBox(GetDlgItem(IDC_FIELD_FILTER)).GetCurSel();
		return i > 0 && i < (int)filter_fields_.size() ? filter_fields_[i] : std::string();
	}

	// Find uses the same matching as the panel's filter, on the text and on its track reading.
	bool row_matches(FieldRow& r, const std::vector<QueryToken>& query) {
		if (query.empty()) return true;
		if (!r.keys) {
			const Options opt = config::match_options();
			const Reader* reader = engine_reader();
			r.keys.emplace();
			r.keys->push_back(make_field_keys(r.text, opt, reader));
			if (auto o = state_of(r).override_reading) r.keys->push_back(make_field_keys(*o, opt, reader));
		}
		return query_matches(query, *r.keys);
	}

	void fill_field_list() {
		std::pair<std::string, std::string> keep;
		if (const auto sel = selected(field_list_); !sel.empty() && sel[0] < (int)shown_.size())
			keep = { rows_[shown_[sel[0]]].field, rows_[shown_[sel[0]]].text };

		const std::string field = filter_field();
		const std::string find = text_of(IDC_FIELD_SEARCH);
		std::vector<QueryToken> query;
		if (find.find_first_not_of(" \t") != std::string::npos) query = make_query(find, config::match_options(), engine_reader());

		filling_ = true;
		field_list_.SetRedraw(FALSE);
		field_list_.DeleteAllItems();
		shown_.clear();
		int keep_row = -1;
		for (size_t i = 0; i < rows_.size(); ++i) {
			if (!field.empty() && rows_[i].field != field) continue;
			if (!row_matches(rows_[i], query)) continue;
			const int row = (int)shown_.size();
			shown_.push_back(i);
			field_list_.InsertItem(row, wide(field_display_name(rows_[i].field)).c_str());
			set_cell(field_list_, row, 1, rows_[i].text);
			if (rows_[i].field == keep.first && rows_[i].text == keep.second) keep_row = row;
		}
		update_field_cells();
		if (!shown_.empty()) {
			const int row = keep_row >= 0 ? keep_row : 0;
			field_list_.SetItemState(row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
			field_list_.EnsureVisible(row, FALSE);
		}
		field_list_.SetRedraw(TRUE);
		filling_ = false;
		on_field_selection();
		std::string title = "Japanese readings";
		if (tracks_.get_count() == 1) title += " - 1 track";
		else if (tracks_.get_count() > 1) title += " - " + std::to_string(tracks_.get_count()) + " tracks";
		SetWindowText(wide(title).c_str());
	}

	void drop_find_keys() {
		for (FieldRow& r : rows_) r.keys.reset();
	}

	void OnFieldFilterChange(UINT, int, CWindow) {
		config::set_editor_field(filter_field());
		fill_field_list();
	}

	void OnFieldSearchChange(UINT, int, CWindow) { fill_field_list(); }

	void update_field_cells() {
		for (size_t i = 0; i < shown_.size(); ++i) {
			const FieldRow& r = rows_[shown_[i]];
			const FieldState s = state_of(r);
			const size_t n = r.tracks.get_count();
			std::string reading, from;
			if (s.override_reading) {
				reading = *s.override_reading; // as typed
				from = s.overridden == n ? "Track" : "Track (" + std::to_string(s.overridden) + " of " + std::to_string(n) + ")";
			} else {
				reading = s.automatic.reading;
				from = s.automatic.source;
			}
			set_cell(field_list_, (int)i, 2, reading);
			set_cell(field_list_, (int)i, 3, from);
			set_cell(field_list_, (int)i, 4, display_romaji(s.override_reading ? *s.override_reading : s.automatic.reading.empty() ? r.text : s.automatic.reading));
			set_cell(field_list_, (int)i, 5, std::to_string(n));
		}
	}

	LRESULT OnFieldItemChanged(LPNMHDR hdr) {
		auto* nm = reinterpret_cast<NMLISTVIEW*>(hdr);
		if (!filling_ && (nm->uChanged & LVIF_STATE) && ((nm->uNewState ^ nm->uOldState) & LVIS_SELECTED)) on_field_selection();
		return 0;
	}

	LRESULT OnFieldDblClick(LPNMHDR) {
		GotoDlgCtrl(GetDlgItem(IDC_FIELD_READING));
		return 0;
	}

	// The edits show the first selected row: its text, and its field override if it has one.
	void on_field_selection() {
		const auto sel = selected(field_list_);
		const bool any = !sel.empty();
		for (int id : { IDC_FIELD_TEXT, IDC_FIELD_READING, IDC_FIELD_SET, IDC_FIELD_RESET, IDC_FIELD_TO_PHRASE })
			GetDlgItem(id).EnableWindow(any);
		if (!any) {
			set_text(IDC_FIELD_TEXT, "");
			set_text(IDC_FIELD_READING, "");
			return;
		}
		const FieldRow& r = rows_[shown_[sel[0]]];
		const FieldState s = state_of(r);
		set_text(IDC_FIELD_TEXT, r.text);
		set_text(IDC_FIELD_READING, s.override_reading ? *s.override_reading : std::string());
		update_field_preview();
	}

	void OnFieldReadingChange(UINT, int, CWindow) { update_field_preview(); }

	void update_field_preview() {
		const auto sel = selected(field_list_);
		const std::string reading = text_of(IDC_FIELD_READING);
		std::string preview;
		if (!reading.empty()) {
			preview = "Romaji: " + display_romaji(reading);
		} else if (!sel.empty()) {
			const auto a = auto_reading(rows_[shown_[sel[0]]].text);
			preview = a.reading.empty() ? std::string("Automatic: matched as written")
			                            : "Automatic: " + a.reading + " (" + display_romaji(a.reading) + ")";
		}
		if (sel.size() > 1) preview += "   [applies to " + std::to_string(sel.size()) + " rows]";
		set_text(IDC_FIELD_PREVIEW, preview);
	}

	// Sets (or with an empty reading, removes) the field override of every track of the selected rows.
	void apply_field(const std::string& reading) {
		Overrides& ov = engine_overrides();
		metadb_handle_list changed;
		for (int i : selected(field_list_)) {
			const FieldRow& r = rows_[shown_[i]];
			for (size_t t = 0; t < r.tracks.get_count(); ++t) {
				const playable_location& loc = r.tracks[t]->get_location();
				const bool did = reading.empty() ? ov.remove_field(loc.get_path(), loc.get_subsong(), r.field, r.text)
				                                 : ov.set_field({ loc.get_path(), loc.get_subsong(), r.field, r.text, reading });
				if (did) changed.add_item(r.tracks[t]);
			}
		}
		if (changed.get_count()) {
			changed.remove_duplicates();
			LibraryIndex::get().reindex(changed);
		}
		drop_find_keys();
		update_field_cells();
		on_field_selection();
	}

	void OnFieldSet(UINT, int, CWindow) {
		const std::string reading = text_of(IDC_FIELD_READING);
		if (reading.find_first_not_of(" \t") == std::string::npos) {
			MessageBeep(MB_OK); // use Reset to remove an override
			return;
		}
		apply_field(reading);
	}

	void OnFieldReset(UINT, int, CWindow) { apply_field(""); }

	// "Always read selection as...": the selected part of the text (or all of it) becomes a phrase.
	void OnFieldToPhrase(UINT, int, CWindow) {
		CEdit edit(GetDlgItem(IDC_FIELD_TEXT));
		int a = 0, b = 0;
		edit.GetSel(a, b);
		const int n = edit.GetWindowTextLength();
		std::wstring w(n + 1, L'\0');
		edit.GetWindowText(w.data(), n + 1);
		w.resize(n);
		if (b > a && b <= n) w = w.substr(a, b - a);
		const std::string phrase = wide_to_utf8(w);
		if (phrase.empty()) return;

		select_tab(1);
		set_text(IDC_PHRASE_TEXT, phrase);
		std::string reading;
		const std::string folded = Overrides::fold_phrase(phrase);
		for (const auto& p : engine_overrides().phrases())
			if (Overrides::fold_phrase(p.phrase) == folded) reading = p.reading;
		set_text(IDC_PHRASE_READING, reading);
		GotoDlgCtrl(GetDlgItem(IDC_PHRASE_READING));
	}

	// ---- phrases tab --------------------------------------------------------------------------------

	void fill_phrase_list() {
		std::string keep;
		if (const auto sel = selected(phrase_list_); !sel.empty() && sel[0] < (int)phrases_.size()) keep = phrases_[sel[0]].phrase;

		filling_ = true;
		phrases_ = engine_overrides().phrases();
		phrase_list_.DeleteAllItems();
		const LibraryIndex& index = LibraryIndex::get();
		for (size_t i = 0; i < phrases_.size(); ++i) {
			const auto& p = phrases_[i];
			phrase_list_.InsertItem((int)i, wide(p.phrase).c_str());
			set_cell(phrase_list_, (int)i, 1, p.reading);
			set_cell(phrase_list_, (int)i, 2, display_romaji(p.reading));
			set_cell(phrase_list_, (int)i, 3, std::to_string(index.count_tracks_containing(p.phrase)));
			if (p.phrase == keep) phrase_list_.SetItemState((int)i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
		}
		filling_ = false;
		GetDlgItem(IDC_PHRASE_REMOVE).EnableWindow(!selected(phrase_list_).empty());
		update_phrase_preview();
	}

	LRESULT OnPhraseItemChanged(LPNMHDR hdr) {
		auto* nm = reinterpret_cast<NMLISTVIEW*>(hdr);
		if (filling_ || !(nm->uChanged & LVIF_STATE) || !((nm->uNewState ^ nm->uOldState) & LVIS_SELECTED)) return 0;
		const auto sel = selected(phrase_list_);
		GetDlgItem(IDC_PHRASE_REMOVE).EnableWindow(!sel.empty());
		if (!sel.empty() && sel[0] < (int)phrases_.size()) {
			set_text(IDC_PHRASE_TEXT, phrases_[sel[0]].phrase);
			set_text(IDC_PHRASE_READING, phrases_[sel[0]].reading);
		}
		return 0;
	}

	void OnPhraseEditChange(UINT, int, CWindow) { update_phrase_preview(); }

	void update_phrase_preview() {
		const std::string phrase = text_of(IDC_PHRASE_TEXT), reading = text_of(IDC_PHRASE_READING);
		std::string preview;
		if (!reading.empty()) preview = "Romaji: " + display_romaji(reading);
		if (!phrase.empty()) {
			const size_t n = LibraryIndex::get().count_tracks_containing(phrase);
			if (!preview.empty()) preview += "   ";
			preview += "(" + std::to_string(n) + (n == 1 ? " track contains it)" : " tracks contain it)");
		}
		set_text(IDC_PHRASE_PREVIEW, preview);
	}

	void OnPhraseSet(UINT, int, CWindow) {
		const std::string phrase = text_of(IDC_PHRASE_TEXT), reading = text_of(IDC_PHRASE_READING);
		if (phrase.find_first_not_of(" \t") == std::string::npos || reading.find_first_not_of(" \t") == std::string::npos) {
			MessageBeep(MB_OK);
			return;
		}
		if (engine_overrides().set_phrase(phrase, reading)) {
			LibraryIndex::get().phrases_changed({ phrase });
			phrase_changes_done();
		}
		// Select the row of the phrase just set.
		const std::string folded = Overrides::fold_phrase(phrase);
		for (size_t i = 0; i < phrases_.size(); ++i) {
			const bool match = Overrides::fold_phrase(phrases_[i].phrase) == folded;
			phrase_list_.SetItemState((int)i, match ? LVIS_SELECTED | LVIS_FOCUSED : 0, LVIS_SELECTED | LVIS_FOCUSED);
			if (match) phrase_list_.EnsureVisible((int)i, FALSE);
		}
	}

	void OnPhraseRemove(UINT, int, CWindow) {
		std::vector<std::string> removed;
		for (int i : selected(phrase_list_))
			if (i < (int)phrases_.size() && engine_overrides().remove_phrase(phrases_[i].phrase)) removed.push_back(phrases_[i].phrase);
		if (removed.empty()) return;
		LibraryIndex::get().phrases_changed(removed);
		set_text(IDC_PHRASE_TEXT, "");
		set_text(IDC_PHRASE_READING, "");
		phrase_changes_done();
	}

	void phrase_changes_done() {
		fill_phrase_list();
		drop_find_keys();
		update_field_cells(); // phrases change the automatic readings of the fields tab
	}

	void OnExport(UINT, int, CWindow) { export_overrides(*this); }

	void OnImport(UINT, int, CWindow) { import_overrides(*this); }

public:
	// After overrides changed elsewhere (import from Preferences).
	void refresh() {
		phrase_changes_done();
		on_field_selection();
	}

private:
	// ---- members ---------------------------------------------------------------------------------------

	metadb_handle_list tracks_;
	std::vector<FieldRow> rows_;
	std::vector<size_t> shown_;              // list row -> rows_ index (after Field and Find)
	std::vector<std::string> filter_fields_; // Field combo item -> field ("" = all)
	std::vector<PhraseOverride> phrases_;
	bool filling_ = false;
	uint32_t listener_ = 0;

	CTabCtrl tabs_;
	CContainedWindowT<CListViewCtrl> field_list_, phrase_list_;
	bool dark_lists_ = false;
	fb2k::CCoreDarkModeHooks dark_; // follows the foobar2000 dark mode setting
};

// ---- import / export ----------------------------------------------------------------------------------

std::wstring file_dialog(HWND owner, bool save) {
	wchar_t path[MAX_PATH * 4] = L"jpnorm-readings.tsv";
	if (!save) path[0] = 0;
	OPENFILENAMEW ofn = { sizeof(ofn) };
	ofn.hwndOwner = owner;
	ofn.lpstrFilter = L"Tab-separated values (*.tsv)\0*.tsv\0Text files (*.txt)\0*.txt\0All files\0*.*\0";
	ofn.lpstrFile = path;
	ofn.nMaxFile = (DWORD)std::size(path);
	ofn.lpstrDefExt = L"tsv";
	ofn.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
	const BOOL ok = save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn);
	return ok ? std::wstring(path) : std::wstring();
}

// ---- context menu: "Edit Japanese readings..." ------------------------------------------------------

class EditReadingsCommand : public contextmenu_item_simple {
public:
	GUID get_parent() override { return contextmenu_groups::root; }
	unsigned get_num_items() override { return 1; }
	void get_item_name(unsigned, pfc::string_base& out) override { out = "Edit Japanese readings..."; }
	void context_command(unsigned, metadb_handle_list_cref data, const GUID&) override { open_reading_editor(data); }
	GUID get_item_guid(unsigned) override {
		// {3C0B5E0A-8E5B-4F0F-9B0A-6E2B7D4C1A55}
		return { 0x3c0b5e0a, 0x8e5b, 0x4f0f, { 0x9b, 0x0a, 0x6e, 0x2b, 0x7d, 0x4c, 0x1a, 0x55 } };
	}
	bool get_item_description(unsigned, pfc::string_base& out) override {
		out = "Sets how the Japanese Album List filter reads the titles, artists and albums of these tracks.";
		return true;
	}
};
FB2K_SERVICE_FACTORY(EditReadingsCommand);

} // namespace

void export_overrides(HWND owner) {
	const std::wstring path = file_dialog(owner, true);
	if (path.empty()) return;
	const std::string tsv = "\xEF\xBB\xBF" + engine_overrides().export_tsv(); // BOM: spreadsheets read it as UTF-8
	FILE* f = nullptr;
	bool ok = _wfopen_s(&f, path.c_str(), L"wb") == 0 && f;
	if (ok) {
		ok = fwrite(tsv.data(), 1, tsv.size(), f) == tsv.size();
		fclose(f);
	}
	if (!ok) popup_message::g_show(pfc::format("Cannot write ", wide_to_utf8(path).c_str()), JPNORM_NAME, popup_message::icon_error);
}

bool import_overrides(HWND owner) {
	const std::wstring path = file_dialog(owner, false);
	if (path.empty()) return false;
	std::string data;
	FILE* f = nullptr;
	if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) {
		popup_message::g_show(pfc::format("Cannot read ", wide_to_utf8(path).c_str()), JPNORM_NAME, popup_message::icon_error);
		return false;
	}
	char buf[65536];
	for (size_t n; (n = fread(buf, 1, sizeof(buf), f)) > 0;) data.append(buf, n);
	fclose(f);

	auto r = engine_overrides().import_tsv(data);
	const bool changed = !r.changed_phrases.empty() || !r.changed_paths.empty();
	if (!r.changed_phrases.empty()) LibraryIndex::get().phrases_changed(std::move(r.changed_phrases));
	if (!r.changed_paths.empty()) LibraryIndex::get().reindex_paths(std::move(r.changed_paths));
	if (g_editor) g_editor->refresh();

	std::string msg = "Imported " + std::to_string(r.phrases) + " phrase" + (r.phrases == 1 ? "" : "s") + " and " +
		std::to_string(r.fields) + " field override" + (r.fields == 1 ? "" : "s") + ".";
	if (r.skipped) msg += "\n" + std::to_string(r.skipped) + " line" + (r.skipped == 1 ? " was" : "s were") + " not understood and skipped.";
	popup_message::g_show(msg.c_str(), JPNORM_NAME);
	return changed;
}

void open_reading_editor(metadb_handle_list_cref tracks) {
	if (g_editor) {
		g_editor->set_tracks(tracks);
		if (g_editor->IsIconic()) g_editor->ShowWindow(SW_RESTORE);
		::SetForegroundWindow(*g_editor);
		return;
	}
	auto* dlg = new ReadingEditor(tracks);
	if (!dlg->Create(core_api::get_main_window())) {
		delete dlg;
		return;
	}
	g_editor = dlg;
	dlg->ShowWindow(SW_SHOW);
}

} // namespace jpnorm
