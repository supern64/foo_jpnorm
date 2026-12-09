#include "numbers.h"

namespace jpnorm {

namespace {

const char32_t* const kDigit[] = { U"ぜろ", U"いち", U"に", U"さん", U"よん", U"ご", U"ろく", U"なな", U"はち", U"きゅう" };

bool is_digit(char32_t c) { return c >= U'0' && c <= U'9'; }

// 1..9999
std::u32string group_reading(int n) {
	std::u32string out;
	const int th = n / 1000, hu = n / 100 % 10, te = n / 10 % 10, on = n % 10;
	if (th) {
		if (th == 1) out += U"せん";
		else if (th == 3) out += U"さんぜん";
		else if (th == 8) out += U"はっせん";
		else out += std::u32string(kDigit[th]) + U"せん";
	}
	if (hu) {
		if (hu == 1) out += U"ひゃく";
		else if (hu == 3) out += U"さんびゃく";
		else if (hu == 6) out += U"ろっぴゃく";
		else if (hu == 8) out += U"はっぴゃく";
		else out += std::u32string(kDigit[hu]) + U"ひゃく";
	}
	if (te) {
		if (te != 1) out += kDigit[te];
		out += U"じゅう";
	}
	if (on) out += kDigit[on];
	return out;
}

} // namespace

std::u32string number_reading(std::u32string_view digits) {
	std::u32string out;
	if (digits.empty()) return out;
	if ((digits.size() > 1 && digits[0] == U'0') || digits.size() > 12) {
		for (char32_t c : digits)
			if (is_digit(c)) out += kDigit[c - U'0'];
		return out;
	}
	long long n = 0;
	for (char32_t c : digits) n = n * 10 + (c - U'0');
	if (n == 0) return kDigit[0];
	const int oku = (int)(n / 100000000), man = (int)(n / 10000 % 10000), rest = (int)(n % 10000);
	if (oku) out += group_reading(oku) + U"おく";
	if (man) out += (man == 1 ? std::u32string(U"いち") : group_reading(man)) + U"まん";
	if (rest) out += group_reading(rest);
	return out;
}

bool expand_numbers(std::u32string_view text, std::u32string& out) {
	bool any = false;
	std::u32string r;
	for (size_t i = 0; i < text.size();) {
		if (!is_digit(text[i])) {
			r.push_back(text[i++]);
			continue;
		}
		size_t j = i;
		while (j < text.size() && is_digit(text[j])) ++j;
		r += number_reading(text.substr(i, j - i));
		any = true;
		i = j;
	}
	if (any) out = std::move(r);
	return any;
}

} // namespace jpnorm
