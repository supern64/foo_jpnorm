#include "test.h"

#include "normalize/tree_model.h"

using namespace jpnorm;

namespace {

TreeModel::Entry entry(uint32_t item, const char* formatted) { return { item, TreeModel::split_levels(formatted) }; }

std::string labels(const std::vector<TreeModel::Node>& nodes) {
	std::string s;
	for (const auto& n : nodes) {
		if (!s.empty()) s += ",";
		s += std::string(n.label);
	}
	return s;
}

std::string items(const std::vector<uint32_t>& v) {
	std::string s;
	for (uint32_t i : v) s += (s.empty() ? "" : ",") + std::to_string(i);
	return s;
}

} // namespace

TEST(tree_split_levels) {
	auto v = TreeModel::split_levels("a|b|c");
	CHECK_EQ(v.size(), (size_t)3);
	CHECK_EQ(v[2], std::string("c"));
	v = TreeModel::split_levels("a||");
	CHECK_EQ(v.size(), (size_t)3);
	CHECK_EQ(v[1], std::string("?"));
	CHECK_EQ(TreeModel::split_levels("").size(), (size_t)1);
}

TEST(tree_level_marks) {
	const std::string m(TreeModel::kLevelMark);
	// every unquoted '|' of the pattern is a separator, including inside [] and $func()
	CHECK_EQ(TreeModel::mark_levels("%a%|[%b%|]$replace(%p%,\\,|)'x|y'"),
	         "%a%" + m + "[%b%" + m + "]$replace(%p%,\\," + m + ")'x|y'");
	// a '|' from a tag value is not: "Artist" + mark + "||:Caesura of Despair" + mark + "01. Despair"
	const auto v = TreeModel::split_levels("Artist" + m + "||:Caesura of Despair" + m + "01. Despair", m);
	CHECK_EQ(v.size(), (size_t)3);
	CHECK_EQ(v[1], std::string("||:Caesura of Despair"));
}

TEST(tree_natural_case_insensitive_order) {
	CHECK(TreeModel::compare("Track 2", "Track 10") < 0);
	CHECK(TreeModel::compare("abc", "ABC") == 0);
	CHECK(TreeModel::compare("a", "b") < 0);
	CHECK(TreeModel::compare("b", "a") > 0);
}

TEST(tree_grouping_and_lazy_children) {
	TreeModel m;
	m.build({
		entry(0, "YOASOBI|THE BOOK|02. 怪物"),
		entry(1, "YOASOBI|THE BOOK|01. 夜に駆ける"),
		entry(2, "Vaundy|strobo|10. 東京フラッシュ"),
		entry(3, "Vaundy|strobo|2. 不可幸力"),
		entry(4, "yoasobi|E-SIDE|01. Into The Night"), // case differs: same artist node
	});
	const auto root = m.root();
	CHECK(root.has_children);
	CHECK_EQ(m.item_count(root), (size_t)5);
	const auto artists = m.children(root);
	// Case variants merge; the label comes from the first entry in view order ("yoasobi|E-SIDE").
	CHECK_EQ(labels(artists), std::string("Vaundy,yoasobi"));
	CHECK_EQ(m.item_count(artists[1]), (size_t)3);

	const auto albums = m.children(artists[1]);
	CHECK_EQ(labels(albums), std::string("E-SIDE,THE BOOK"));
	const auto tracks = m.children(albums[1]);
	CHECK_EQ(labels(tracks), std::string("01. 夜に駆ける,02. 怪物"));
	CHECK(!tracks[0].has_children);
	CHECK(m.children(tracks[0]).empty());

	// natural order inside an album, and items come out in view order
	const auto vaundy = m.children(m.children(artists[0])[0]);
	CHECK_EQ(labels(vaundy), std::string("2. 不可幸力,10. 東京フラッシュ"));
	CHECK_EQ(items(m.items(artists[0])), std::string("3,2"));
	CHECK_EQ(items(m.items(root)), std::string("3,2,4,1,0"));
}

TEST(tree_multi_value_track_counted_once) {
	TreeModel m;
	// Track 7 has two artists, so it has two paths.
	m.build({ entry(7, "A|song"), entry(7, "B|song"), entry(8, "A|other") });
	CHECK_EQ(m.entry_count(), (size_t)3);
	CHECK_EQ(m.item_count(m.root()), (size_t)2);
	CHECK_EQ(items(m.items(m.root())), std::string("8,7"));
	const auto artists = m.children(m.root());
	CHECK_EQ(labels(artists), std::string("A,B"));
	CHECK_EQ(m.item_count(artists[0]), (size_t)2);
	CHECK_EQ(m.item_count(artists[1]), (size_t)1);
}

TEST(tree_uneven_depth) {
	TreeModel m;
	// A path that ends at a level has no child node; its track still belongs to the parent.
	m.build({ entry(0, "X"), entry(1, "X|a"), entry(2, "X|b") });
	const auto x = m.children(m.root());
	CHECK_EQ(labels(x), std::string("X"));
	CHECK(x[0].has_children);
	CHECK_EQ(labels(m.children(x[0])), std::string("a,b"));
	CHECK_EQ(m.item_count(x[0]), (size_t)3);
}

TEST(tree_empty) {
	TreeModel m;
	m.build({});
	CHECK(!m.root().has_children);
	CHECK(m.children(m.root()).empty());
	CHECK_EQ(m.item_count(m.root()), (size_t)0);
}

TEST(view_pattern_multi_value) {
	auto v = ViewPattern::parse("%<Artist>%|%album%|%<genre>% - %<artist>%");
	CHECK_EQ(v.fields.size(), (size_t)2);
	CHECK_EQ(v.fields[0], std::string("artist"));
	CHECK_EQ(v.fields[1], std::string("genre"));
	CHECK_EQ(v.expand({ "artist", "genre" }, { 1, 0 }), std::string("$meta(artist,1)|%album%|$meta(genre,0) - $meta(artist,1)"));

	auto aa = ViewPattern::parse("%<album artist>%|%album%");
	CHECK_EQ(aa.expand({ "artist" }, { 2 }), std::string("$meta(artist,2)|%album%")); // fallback tag chosen by caller

	auto plain = ViewPattern::parse("%album artist%|%album%");
	CHECK(plain.fields.empty());
	CHECK_EQ(plain.expand({}, {}), plain.pattern);

	auto broken = ViewPattern::parse("%<>%|%<unterminated");
	CHECK(broken.fields.empty());
}
