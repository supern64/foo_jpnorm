#pragma once

namespace jpnorm {

// Loose-matching rules. Defaults are the "Loose" preset from PLAN.md.
struct Options {
	// Hepburn / Kunrei / Nihon-shiki / wapuro spellings become one form:
	// shi/si, chi/ti, tsu/tu, fu/hu, ji/zi/di, zu/du/dzu, sha/sya, cha/tya/cya, ja/zya/jya,
	// tch/cch -> tt, m before b/m/p -> n, c/q -> k.
	bool romaji_systems = true;
	// ou oo uu aa ii ee collapse to one vowel, and "oh" before a consonant becomes "o" (ō is always o).
	bool long_vowels = true;
	// えい as e (sensei = sense). Off by default: it merges too many distinct words.
	bool ei_as_e = false;
	// ゔ/v as b (ヴァイオリン = バイオリン).
	bool v_as_b = true;
	// を/wo as o.
	bool wo_as_o = true;
	// Runs of n become one n (konnichiwa = konichiwa, ん before a vowel).
	bool collapse_n = true;
};

} // namespace jpnorm
