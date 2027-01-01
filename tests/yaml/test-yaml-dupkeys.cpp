/**
 * @file test-yaml-dupkeys.cpp
 * @brief Tests for duplicate key handling policies.
 */

#include <gtest/gtest.h>
#include <string.h>

#include <string>

#include "../cpu_time.h"

extern "C" {
#include <ghoti.io/text/yaml.h>
}

TEST(YamlDupkeys, DefaultIsError) {
	const char *yaml = "a: 1\na: 2\n";
	GTEXT_YAML_Error error;
	memset(&error, 0, sizeof(error));

	GTEXT_YAML_Document *doc = gtext_yaml_parse(yaml, strlen(yaml), NULL, &error);
	EXPECT_EQ(doc, nullptr);
	EXPECT_EQ(error.code, GTEXT_YAML_E_DUPKEY);
}

TEST(YamlDupkeys, FirstWins) {
	const char *yaml = "a: 1\na: 2\n";
	GTEXT_YAML_Parse_Options opts = gtext_yaml_parse_options_default();
	opts.dupkeys = GTEXT_YAML_DUPKEY_FIRST_WINS;

	GTEXT_YAML_Error error;
	memset(&error, 0, sizeof(error));

	GTEXT_YAML_Document *doc = gtext_yaml_parse(yaml, strlen(yaml), &opts, &error);
	ASSERT_NE(doc, nullptr);

	const GTEXT_YAML_Node *root = gtext_yaml_document_root(doc);
	ASSERT_NE(root, nullptr);
	EXPECT_EQ(gtext_yaml_mapping_size(root), 1u);

	const GTEXT_YAML_Node *value = gtext_yaml_mapping_get(root, "a");
	ASSERT_NE(value, nullptr);
	EXPECT_STREQ(gtext_yaml_node_as_string(value), "1");

	gtext_yaml_free(doc);
}

TEST(YamlDupkeys, LastWins) {
	const char *yaml = "a: 1\na: 2\n";
	GTEXT_YAML_Parse_Options opts = gtext_yaml_parse_options_default();
	opts.dupkeys = GTEXT_YAML_DUPKEY_LAST_WINS;

	GTEXT_YAML_Error error;
	memset(&error, 0, sizeof(error));

	GTEXT_YAML_Document *doc = gtext_yaml_parse(yaml, strlen(yaml), &opts, &error);
	ASSERT_NE(doc, nullptr);

	const GTEXT_YAML_Node *root = gtext_yaml_document_root(doc);
	ASSERT_NE(root, nullptr);
	EXPECT_EQ(gtext_yaml_mapping_size(root), 1u);

	const GTEXT_YAML_Node *value = gtext_yaml_mapping_get(root, "a");
	ASSERT_NE(value, nullptr);
	EXPECT_STREQ(gtext_yaml_node_as_string(value), "2");

	gtext_yaml_free(doc);
}

TEST(YamlDupkeys, CoreSchemaBoolCaseIsDuplicate) {
	const char *yaml = "true: 1\nTRUE: 2\n";
	GTEXT_YAML_Parse_Options opts = gtext_yaml_parse_options_default();
	opts.schema = GTEXT_YAML_SCHEMA_CORE;

	GTEXT_YAML_Error error;
	memset(&error, 0, sizeof(error));

	GTEXT_YAML_Document *doc = gtext_yaml_parse(yaml, strlen(yaml), &opts, &error);
	EXPECT_EQ(doc, nullptr);
	EXPECT_EQ(error.code, GTEXT_YAML_E_DUPKEY);
}

TEST(YamlDupkeys, JsonSchemaBoolCaseIsDistinct) {
	const char *yaml = "true: 1\nTRUE: 2\n";
	GTEXT_YAML_Parse_Options opts = gtext_yaml_parse_options_default();
	opts.schema = GTEXT_YAML_SCHEMA_JSON;

	GTEXT_YAML_Error error;
	memset(&error, 0, sizeof(error));

	GTEXT_YAML_Document *doc = gtext_yaml_parse(yaml, strlen(yaml), &opts, &error);
	ASSERT_NE(doc, nullptr);

	const GTEXT_YAML_Node *root = gtext_yaml_document_root(doc);
	ASSERT_NE(root, nullptr);
	EXPECT_EQ(gtext_yaml_mapping_size(root), 2u);

	gtext_yaml_free(doc);
}

TEST(YamlDupkeys, ExplicitStrNotEqualBool) {
	const char *yaml = "true: 1\n!!str true: 2\n";
	GTEXT_YAML_Parse_Options opts = gtext_yaml_parse_options_default();
	opts.schema = GTEXT_YAML_SCHEMA_CORE;

	GTEXT_YAML_Error error;
	memset(&error, 0, sizeof(error));

	GTEXT_YAML_Document *doc = gtext_yaml_parse(yaml, strlen(yaml), &opts, &error);
	ASSERT_NE(doc, nullptr);

	const GTEXT_YAML_Node *root = gtext_yaml_document_root(doc);
	ASSERT_NE(root, nullptr);
	EXPECT_EQ(gtext_yaml_mapping_size(root), 2u);

	gtext_yaml_free(doc);
}

TEST(YamlDupkeys, CoreSchemaNullTildeIsDuplicate) {
	const char *yaml = "null: 1\n~: 2\n";
	GTEXT_YAML_Parse_Options opts = gtext_yaml_parse_options_default();
	opts.schema = GTEXT_YAML_SCHEMA_CORE;

	GTEXT_YAML_Error error;
	memset(&error, 0, sizeof(error));

	GTEXT_YAML_Document *doc = gtext_yaml_parse(yaml, strlen(yaml), &opts, &error);
	EXPECT_EQ(doc, nullptr);
	EXPECT_EQ(error.code, GTEXT_YAML_E_DUPKEY);
}

/* KEEP_ALL is the only mode that keeps the document.  ERROR removes the
 * parse and the other two remove a pair; a tool that has to see what was
 * written - a linter, a formatter, the event stream that scores this library
 * against yaml-test-suite - needs the pairs the mapping actually holds.
 *
 * Several suite cases exist only because of this: ": a" over ": b" has two
 * null keys and no JSON value to compare against, so the suite gives an
 * event stream instead, and scoring it means not collapsing the pairs. */
TEST(YamlDupkeys, KeepAllKeepsBothPairs) {
	const char *yaml = "a: 1\na: 2\n";
	GTEXT_YAML_Parse_Options opts = gtext_yaml_parse_options_default();
	opts.dupkeys = GTEXT_YAML_DUPKEY_KEEP_ALL;

	GTEXT_YAML_Error error;
	memset(&error, 0, sizeof(error));
	GTEXT_YAML_Document *doc =
		gtext_yaml_parse(yaml, strlen(yaml), &opts, &error);
	ASSERT_NE(doc, nullptr) << (error.message ? error.message : "?");

	const GTEXT_YAML_Node *root = gtext_yaml_document_root(doc);
	ASSERT_NE(root, nullptr);
	EXPECT_EQ(gtext_yaml_mapping_size(root), 2u);

	/* A lookup answers with the first of them, because that is the one it
	   reaches first; the mode is for reading the document, not for looking
	   things up in it. */
	const GTEXT_YAML_Node *found = gtext_yaml_mapping_get(root, "a");
	ASSERT_NE(found, nullptr);
	int64_t value = 0;
	ASSERT_TRUE(gtext_yaml_node_as_int(found, &value));
	EXPECT_EQ(value, 1);
	gtext_yaml_free(doc);
}

/* The JSON fast path builds the document out of a JSON DOM, which has no way
 * to hold two pairs with the same key.  It is turned off for this mode rather
 * than quietly answering differently from the ordinary path. */
TEST(YamlDupkeys, KeepAllAlsoAppliesToJsonShapedInput) {
	const char *yaml = "{\"a\": 1, \"a\": 2}\n";
	GTEXT_YAML_Parse_Options opts = gtext_yaml_parse_options_default();
	opts.dupkeys = GTEXT_YAML_DUPKEY_KEEP_ALL;

	GTEXT_YAML_Error error;
	memset(&error, 0, sizeof(error));
	GTEXT_YAML_Document *doc =
		gtext_yaml_parse(yaml, strlen(yaml), &opts, &error);
	ASSERT_NE(doc, nullptr) << (error.message ? error.message : "?");
	const GTEXT_YAML_Node *root = gtext_yaml_document_root(doc);
	ASSERT_NE(root, nullptr);
	EXPECT_EQ(gtext_yaml_mapping_size(root), 2u);
	gtext_yaml_free(doc);
}

/* Parse @p yaml, requiring @p code and no more than a few seconds of work:
   each of these took minutes when keys were compared a pair at a time. */
static GTEXT_YAML_Document *parseQuickly(
		const std::string &yaml, GTEXT_YAML_Status code,
		const GTEXT_YAML_Parse_Options *opts = nullptr) {
	GTEXT_YAML_Error error;
	memset(&error, 0, sizeof(error));
	const double start = test_cpu::seconds();
	GTEXT_YAML_Document *doc =
		gtext_yaml_parse(yaml.data(), yaml.size(), opts, &error);
	EXPECT_LT(test_cpu::seconds() - start, 10.0);
	if (code == GTEXT_YAML_OK) {
		EXPECT_NE(doc, nullptr) << (error.message ? error.message : "?");
	} else {
		EXPECT_EQ(doc, nullptr);
		EXPECT_EQ(error.code, code) << (error.message ? error.message : "?");
	}
	return doc;
}

/* "&a40" spells 2^40 leaves; two of them as keys of one mapping are equal. */
static std::string aliasLadder(const char *p) {
	std::string y = std::string(p) + "0: &" + p + "0 [x, x]\n";
	for (int i = 1; i <= 40; i++) {
		const std::string n = std::to_string(i), m = std::to_string(i - 1);
		y += p + n + ": &" + p + n + " [*" + p + m + ", *" + p + m + "]\n";
	}
	return y;
}

TEST(YamlDupkeys, AliasGraphKeysAreComparedByStructure) {
	const std::string ladders = aliasLadder("a") + aliasLadder("b");
	parseQuickly(ladders + "? *a40\n: 1\n? *b40\n: 2\n", GTEXT_YAML_E_DUPKEY);
	gtext_yaml_free(parseQuickly(
		ladders + "? *a40\n: 1\n? *b39\n: 2\n", GTEXT_YAML_OK));
}

TEST(YamlDupkeys, RecursiveKeysAreStillCompared) {
	parseQuickly("? &x [*x]\n: 1\n? &y [*y]\n: 2\n", GTEXT_YAML_E_DUPKEY);
	gtext_yaml_free(parseQuickly(
		"? &x [*x]\n: 1\n? &y [*y, 1]\n: 2\n", GTEXT_YAML_OK));
}

TEST(YamlDupkeys, ManyKeysAreNotComparedPairByPair) {
	std::string y;
	for (int i = 0; i < 200000; i++) y += "k" + std::to_string(i) + ": 1\n";
	GTEXT_YAML_Document *doc = parseQuickly(y, GTEXT_YAML_OK);
	ASSERT_NE(doc, nullptr);
	EXPECT_EQ(gtext_yaml_mapping_size(gtext_yaml_document_root(doc)), 200000u);
	gtext_yaml_free(doc);
	parseQuickly(y + "k0: 2\n", GTEXT_YAML_E_DUPKEY);

	GTEXT_YAML_Parse_Options opts = gtext_yaml_parse_options_default();
	opts.dupkeys = GTEXT_YAML_DUPKEY_LAST_WINS;
	std::string twice = y + y;
	doc = parseQuickly(twice, GTEXT_YAML_OK, &opts);
	ASSERT_NE(doc, nullptr);
	EXPECT_EQ(gtext_yaml_mapping_size(gtext_yaml_document_root(doc)), 200000u);
	gtext_yaml_free(doc);
}

TEST(YamlDupkeys, MergeKeysAreLinearAndBounded) {
	std::string base = "base: &b\n";
	for (int i = 0; i < 2000; i++) base += "  k" + std::to_string(i) + ": 1\n";

	GTEXT_YAML_Parse_Options opts = gtext_yaml_parse_options_default();
	GTEXT_YAML_Document *doc =
		parseQuickly(base + "a: {<<: [*b, *b, *b]}\n", GTEXT_YAML_OK, &opts);
	ASSERT_NE(doc, nullptr);
	const GTEXT_YAML_Node *a =
		gtext_yaml_mapping_get(gtext_yaml_document_root(doc), "a");
	ASSERT_NE(a, nullptr);
	EXPECT_EQ(gtext_yaml_mapping_size(a), 2000u);
	gtext_yaml_free(doc);

	/* 600 merges of 2000 pairs is past a hundred times 10000. */
	std::string many = base;
	for (int i = 0; i < 600; i++) {
		many += "m" + std::to_string(i) + ": {<<: *b}\n";
	}
	parseQuickly(many, GTEXT_YAML_E_LIMIT);
}

// Each of these was searched or measured from the start every time it was asked,
// so a document chose how long it took: between four and fourteen seconds for
// well under a megabyte.
TEST(YamlScaling, AnchorsTagsBlanksAndCompactEntriesAreLinear) {
	std::string anchors, tags, uses;
	for (int i = 0; i < 100000; i++) {
		const std::string n = std::to_string(i);
		anchors += "- &a" + n + " x\n- *a" + n + "\n";
		tags += "%TAG !t" + n + "! tag:example.com," + n + ":\n";
		uses += "- !t" + n + "!x y\n";
	}
	GTEXT_YAML_Parse_Options opts = gtext_yaml_parse_options_default();
	opts.max_alias_expansion = 1000000;
	GTEXT_YAML_Document *doc = parseQuickly(anchors, GTEXT_YAML_OK, &opts);
	gtext_yaml_free(doc);

	doc = parseQuickly(tags + "---\n" + uses, GTEXT_YAML_OK, &opts);
	ASSERT_NE(doc, nullptr);
	const GTEXT_YAML_Node *last =
		gtext_yaml_sequence_get(gtext_yaml_document_root(doc), 99999);
	ASSERT_NE(last, nullptr);
	EXPECT_STREQ(gtext_yaml_node_tag(last), "tag:example.com,99999:x");
	gtext_yaml_free(doc);

	doc = parseQuickly("a" + std::string(1000000, ' ') + "b", GTEXT_YAML_OK);
	gtext_yaml_free(doc);
	doc = parseQuickly(
		"[a" + std::string(1000000, ' ') + "b]", GTEXT_YAML_OK);
	gtext_yaml_free(doc);

	std::string nested;
	for (int i = 0; i < 100000; i++) nested += "- ";
	opts.max_depth = SIZE_MAX;
	doc = parseQuickly(nested + "a", GTEXT_YAML_OK, &opts);
	gtext_yaml_free(doc);
}

int main(int argc, char **argv) {
	::testing::InitGoogleTest(&argc, argv);
	return RUN_ALL_TESTS();
}
