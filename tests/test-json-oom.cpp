/**
 * @file
 *
 * Every allocation of a JSON parse may fail, and the parse then returns NULL
 * having freed everything it took, each block once.
 *
 * Nothing swept the parser's allocations until a consumer did (a storage
 * library's model loader, failing each allocation of its own work in turn),
 * and its run ended in a segmentation fault: the parser's error paths freed a
 * value that lives in the arena of the document being built.
 * gtext_json_free() frees a value's whole context, so for a member, an array
 * element or a number that context was the document's, and the parse's own
 * cleanup then freed it a second time and read the freed context to do so.
 * Eight places did it - an object member whose pair could not be stored, an
 * array element whose string or number text could not be copied or was too
 * long to be (six), and a number's text in json_parse_value(), which the
 * function's own exit then freed again - the same mistake the object parser
 * had already been fixed for once ("five bytes of truncated input"), at the
 * sites that fix did not reach.
 *
 * The allocator here counts a free of a block it does not hold, which a double
 * free is, so the defect fails these tests without a sanitizer, and holds the
 * live set, so a leak fails them too.
 *
 * Copyright 2026 by Corey Pennycuff
 */

#include <cstring>
#include <functional>
#include <string>

#include <gtest/gtest.h>

#include "fault_allocator.h"

#include <ghoti.io/text/json.h>

namespace {

/** Run @p body with the n-th allocation failing, for n = 1, 2, ... until a run fails none. Returns the number of allocations the failure-free run made. */
size_t sweep(FaultAllocator & fa, const std::function<void()> & body) {
	for (size_t n = 1; n < 20000; n++) {
		fa.arm(n);
		body();
		const bool failed = fa.failed;
		fa.disarm();
		EXPECT_TRUE(fa.live.empty()) << "leak after failing allocation " << n << ": " << fa.live.size() << " blocks";
		EXPECT_EQ(fa.bad_frees, 0u) << "a free of a block this allocator does not hold (freed twice), after failing allocation " << n;
		fa.bad_frees = 0;
		if (!failed) {
			return n - 1;
		}
	}
	ADD_FAILURE() << "a parse that never stops allocating";
	return 0;
}

/** Sweep gtext_json_parse() of @p text: every run either fails, or gives the tree the parse with the default allocator gives. */
size_t sweep_parse(const std::string & text, bool in_situ) {
	GTEXT_JSON_Parse_Options plain = gtext_json_parse_options_default();
	plain.in_situ_mode = in_situ;
	GTEXT_JSON_Value * want = gtext_json_parse(text.data(), text.size(), &plain, nullptr);
	EXPECT_NE(want, nullptr) << text;
	FaultAllocator fa;
	GTEXT_JSON_Parse_Options opts = plain;
	opts.allocator = &fa.alloc;
	const size_t calls = sweep(fa, [&] {
		GTEXT_JSON_Value * v = gtext_json_parse(text.data(), text.size(), &opts, nullptr);
		if (v) {
			EXPECT_TRUE(gtext_json_equal(v, want, GTEXT_JSON_EQUAL_LEXEME)) << "a parse that succeeded gave another tree: " << text;
			gtext_json_free(v);
		}
	});
	gtext_json_free(want);
	return calls;
}

} // namespace

// An object member whose pair cannot be stored once its value has been parsed.
TEST(JsonOom, EveryAllocationOfANestedObjectMayFail) {
	EXPECT_GE(sweep_parse(R"({"a":{"b":1,"c":"x","d":{"e":null}},"f":true})", false), 1u);
	EXPECT_GE(sweep_parse(R"({"k1":1,"k2":2,"k3":3,"k4":4,"k5":5,"k6":6,"k7":7,"k8":8,"k9":9,"k10":10,"k11":11,"k12":12,"k13":13,"k14":14,"k15":15,"k16":16,"k17":17})", false), 1u);
}

// Array elements whose string or number text cannot be copied into the arena.
TEST(JsonOom, EveryAllocationOfAnArrayOfStringsAndNumbersMayFail) {
	EXPECT_GE(sweep_parse(R"(["one","two",12345678901234567890,-0.5e10,"three",[4,"five"],{"six":[7.25]}])", false), 1u);
	EXPECT_GE(sweep_parse(R"(["one","two",12345678901234567890,-0.5e10,"three",[4,"five"],{"six":[7.25]}])", true), 1u);
}

// A document that is one number or one string: json_parse_value()'s own copy of the text.
TEST(JsonOom, EveryAllocationOfAScalarDocumentMayFail) {
	EXPECT_GE(sweep_parse("42.5", false), 1u);
	EXPECT_GE(sweep_parse("-1234567890123456789012345", false), 1u);
	EXPECT_GE(sweep_parse("\"a string of some length, to be copied\"", false), 1u);
}

// A document large enough that the arena takes more than one block, so a failure lands between blocks too.
TEST(JsonOom, EveryAllocationOfALargerDocumentMayFail) {
	std::string text = "[";
	for (int i = 0; i < 300; i++) {
		text += i ? "," : "";
		text += "{\"n\":" + std::to_string(i * 7919) + ",\"s\":\"value number " + std::to_string(i) + "\"}";
	}
	text += "]";
	EXPECT_GE(sweep_parse(text, false), 10u);
}
