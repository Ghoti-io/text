/**
 * @file
 *
 * What the JSON DOM's own walks can be handed, from the side the parser does
 * not guard.
 *
 * `max_depth` is a *parser* limit. json_core.h documents it carefully - the
 * parser is a recursive descent at about 448 bytes a level, the default 256 is
 * safe anywhere, and raising it "is choosing a number rather than removing
 * one" - and all of that is about a document that arrived as text. A value
 * built through the DOM API arrived no such way, and nothing bounded it.
 *
 * Two shapes get in that way, and both ended the process:
 *
 * - a value that contains itself, which four bytes of API misuse made and
 *   nothing reported;
 * - a value a few tens of thousands deep, which every walk over it - free,
 *   write, equality - recursed into.
 *
 * Copyright 2026 by Corey Pennycuff
 */

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <gtest/gtest.h>

#include <ghoti.io/text/json.h>

#include "../src/json/json_internal.h"

namespace {

/* n nested arrays, assembled inside-out: each new array wraps the previous
   one, so the *child* of every push is the big half.  That is the shape the
   cycle check is quadratic in if it has no shortcut, which is why the tests
   below are written this way round rather than top-down. */
GTEXT_JSON_Value * BuildNested(size_t n) {
	GTEXT_JSON_Value * inner = gtext_json_new_null();
	if (!inner) return nullptr;
	for (size_t i = 0; i < n; i++) {
		GTEXT_JSON_Value * outer = gtext_json_new_array();
		if (!outer) return nullptr;
		if (gtext_json_array_push(outer, inner) != GTEXT_JSON_OK) return nullptr;
		inner = outer;
	}
	return inner;
}

/* What the value actually is, rather than what it was asked to be. */
size_t MeasureDepth(const GTEXT_JSON_Value * v) {
	size_t d = 0;
	while (v && gtext_json_typeof(v) == GTEXT_JSON_ARRAY
			&& gtext_json_array_size(v) > 0) {
		v = gtext_json_array_get(v, 0);
		d++;
	}
	return d;
}

/* n nested objects, one member each, for the walks that descend through
   objects rather than arrays - RFC 7386's MergePatch is defined over members,
   so a nested *array* says nothing about it. */
GTEXT_JSON_Value * BuildNestedObjects(size_t n) {
	GTEXT_JSON_Value * inner = gtext_json_new_object();
	if (!inner) return nullptr;
	for (size_t i = 0; i < n; i++) {
		GTEXT_JSON_Value * outer = gtext_json_new_object();
		if (!outer) return nullptr;
		if (gtext_json_object_put(outer, "k", 1, inner) != GTEXT_JSON_OK) {
			return nullptr;
		}
		inner = outer;
	}
	return inner;
}

size_t MeasureObjectDepth(const GTEXT_JSON_Value * v) {
	size_t d = 0;
	while (v && gtext_json_typeof(v) == GTEXT_JSON_OBJECT
			&& gtext_json_object_size(v) > 0) {
		v = gtext_json_object_get(v, "k", 1);
		d++;
	}
	return d;
}

/* Run @p fn on a thread with a deliberately small stack.
 *
 * The walks under test die in proportion to depth, and on the main thread's
 * 8 MiB that takes a *lot* of depth: bisected on this machine, free survived
 * 104535 levels and died at 104925, equality survived 74532 and died at 74922,
 * and the writer survived 32450 and died at 32839 - about 80, 112 and 257 bytes
 * a level.
 *
 * Reaching those depths is not the problem; paying for them is.  Every level of
 * a value built through the DOM API is a separate context with an arena of its
 * own, and that arena's first block was 64 KiB, so depth cost about 3 KB a
 * level of real memory - and a shared 200000 for all three tests came to
 * 1.3 GB, which under ASan's redzones was enough to have the run killed by the
 * OOM killer.  That is a bad test however it finishes.  (The first block is
 * 512 bytes now - AConstructedValueDoesNotReserveADocumentsWorthOfArena below -
 * but a level still costs a context, an arena and a block, and the small stack
 * keeps the test independent of what they cost.)
 *
 * So the stack is made small instead of the value large.  The property is the
 * same one - this walk's stack use is proportional to the depth of what it
 * walks - and asking it with 512 KB costs megabytes rather than gigabytes.  A
 * recursive walk still takes the whole process down, which is the honest way
 * for it to report. */
void RunOnSmallStack(const std::function<void()> & fn) {
#ifdef _WIN32
	/* The same thing in the terms Windows has: a thread made with the stack size it is to reserve. */
	auto trampoline = [](LPVOID arg) -> DWORD {
		(*static_cast<const std::function<void()> *>(arg))();
		return 0;
	};
	HANDLE thread = CreateThread(nullptr, 512 * 1024, trampoline,
		const_cast<std::function<void()> *>(&fn), STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
	ASSERT_NE(thread, nullptr);
	ASSERT_EQ(WaitForSingleObject(thread, INFINITE), WAIT_OBJECT_0);
	CloseHandle(thread);
#else
	pthread_attr_t attr;
	ASSERT_EQ(pthread_attr_init(&attr), 0);
	ASSERT_EQ(pthread_attr_setstacksize(&attr, 512 * 1024), 0);
	pthread_t thread;
	auto trampoline = [](void * arg) -> void * {
		(*static_cast<const std::function<void()> *>(arg))();
		return nullptr;
	};
	ASSERT_EQ(pthread_create(&thread, &attr, trampoline,
		const_cast<std::function<void()> *>(&fn)), 0);
	ASSERT_EQ(pthread_join(thread, nullptr), 0);
	pthread_attr_destroy(&attr);
#endif
}

} // namespace

/* The witness, and it is four bytes of ordinary API use:
 *
 *     GTEXT_JSON_Value *a = gtext_json_new_array();
 *     gtext_json_array_push(a, a);   // returned GTEXT_JSON_OK
 *     gtext_json_free(a);            // SIGSEGV
 *
 * Nothing reported anything until the process died.  A cyclic value is not
 * merely unfreeable: it has no JSON to be written as, and every DOM walk here
 * - free, write, equality, clone, merge-patch, JSONPath, schema compilation -
 * is a walk over containment, so the place to refuse it is the door it comes in
 * by rather than a dozen walks in turn.  The YAML half refuses the equivalent
 * in apply_merge_keys() for the same reason. */
TEST(JsonDomLimits, AValueMayNotBeStoredInsideItself) {
	GTEXT_JSON_Value * a = gtext_json_new_array();
	ASSERT_NE(a, nullptr);
	EXPECT_EQ(gtext_json_array_push(a, a), GTEXT_JSON_E_INVALID);
	/* Refused means nothing happened, not "half happened". */
	EXPECT_EQ(gtext_json_array_size(a), 0u);
	gtext_json_free(a);

	GTEXT_JSON_Value * o = gtext_json_new_object();
	ASSERT_NE(o, nullptr);
	EXPECT_EQ(gtext_json_object_put(o, "k", 1, o), GTEXT_JSON_E_INVALID);
	EXPECT_EQ(gtext_json_object_size(o), 0u);
	gtext_json_free(o);

	/* set() and insert() are the same door with a different handle, and both
	   are checked before the element they would replace is freed - so a refused
	   call leaves the value it was called on exactly as it was. */
	GTEXT_JSON_Value * s = gtext_json_new_array();
	ASSERT_NE(s, nullptr);
	ASSERT_EQ(gtext_json_array_push(s, gtext_json_new_null()), GTEXT_JSON_OK);
	EXPECT_EQ(gtext_json_array_set(s, 0, s), GTEXT_JSON_E_INVALID);
	EXPECT_EQ(gtext_json_array_insert(s, 0, s), GTEXT_JSON_E_INVALID);
	EXPECT_EQ(gtext_json_array_size(s), 1u);
	EXPECT_EQ(gtext_json_typeof(gtext_json_array_get(s, 0)), GTEXT_JSON_NULL);
	gtext_json_free(s);
}

/* Identity is the cheap case and not the whole question: the cycle may close
   through any number of values.  These are the cases the `contained` shortcut
   must *not* skip, which is what makes them worth writing down separately - a
   check that only compared the two pointers would pass the test above and fail
   every one of these. */
TEST(JsonDomLimits, ACycleIsRefusedHoweverLongItIs) {
	{
		GTEXT_JSON_Value * a = gtext_json_new_array();
		GTEXT_JSON_Value * b = gtext_json_new_array();
		ASSERT_NE(a, nullptr);
		ASSERT_NE(b, nullptr);
		ASSERT_EQ(gtext_json_array_push(b, a), GTEXT_JSON_OK);
		EXPECT_EQ(gtext_json_array_push(a, b), GTEXT_JSON_E_INVALID);
		EXPECT_EQ(gtext_json_array_size(a), 0u);
		gtext_json_free(b);
	}
	{
		GTEXT_JSON_Value * a = gtext_json_new_array();
		GTEXT_JSON_Value * b = gtext_json_new_array();
		GTEXT_JSON_Value * c = gtext_json_new_array();
		ASSERT_NE(a, nullptr);
		ASSERT_NE(b, nullptr);
		ASSERT_NE(c, nullptr);
		ASSERT_EQ(gtext_json_array_push(c, b), GTEXT_JSON_OK);
		ASSERT_EQ(gtext_json_array_push(b, a), GTEXT_JSON_OK);
		EXPECT_EQ(gtext_json_array_push(a, c), GTEXT_JSON_E_INVALID);
		EXPECT_EQ(gtext_json_array_size(a), 0u);
		gtext_json_free(c);
	}
	{
		/* Through objects, and through a mix of the two. */
		GTEXT_JSON_Value * o = gtext_json_new_object();
		GTEXT_JSON_Value * p = gtext_json_new_object();
		ASSERT_NE(o, nullptr);
		ASSERT_NE(p, nullptr);
		ASSERT_EQ(gtext_json_object_put(p, "k", 1, o), GTEXT_JSON_OK);
		EXPECT_EQ(gtext_json_object_put(o, "k", 1, p), GTEXT_JSON_E_INVALID);
		EXPECT_EQ(gtext_json_object_size(o), 0u);
		gtext_json_free(p);
	}
	{
		GTEXT_JSON_Value * arr = gtext_json_new_array();
		GTEXT_JSON_Value * obj = gtext_json_new_object();
		ASSERT_NE(arr, nullptr);
		ASSERT_NE(obj, nullptr);
		ASSERT_EQ(gtext_json_object_put(obj, "a", 1, arr), GTEXT_JSON_OK);
		EXPECT_EQ(gtext_json_array_push(arr, obj), GTEXT_JSON_E_INVALID);
		EXPECT_EQ(gtext_json_array_size(arr), 0u);
		gtext_json_free(obj);
	}
}

/* The lower bound, which is the half a refusal can get wrong in the other
   direction: an ordinary insertion of a value that has children of its own,
   and of a value that is already a child somewhere else, are both fine. */
TEST(JsonDomLimits, AnOrdinaryInsertionIsNotRefused) {
	GTEXT_JSON_Value * root = gtext_json_new_array();
	GTEXT_JSON_Value * branch = gtext_json_new_array();
	GTEXT_JSON_Value * leaf = gtext_json_new_array();
	ASSERT_NE(root, nullptr);
	ASSERT_NE(branch, nullptr);
	ASSERT_NE(leaf, nullptr);

	ASSERT_EQ(gtext_json_array_push(branch, leaf), GTEXT_JSON_OK);
	EXPECT_EQ(gtext_json_array_push(root, branch), GTEXT_JSON_OK);
	EXPECT_EQ(gtext_json_array_size(root), 1u);
	/* Two steps, not three: MeasureDepth stops at the empty array at the
	   bottom, which has no element 0 to follow. */
	EXPECT_EQ(MeasureDepth(root), 2u);

	/* A sibling that is not an ancestor, so the walk has somewhere to go and
	   still has to say yes. */
	GTEXT_JSON_Value * other = gtext_json_new_array();
	ASSERT_NE(other, nullptr);
	EXPECT_EQ(gtext_json_array_push(other, root), GTEXT_JSON_OK);
	EXPECT_EQ(MeasureDepth(other), 3u);
	gtext_json_free(other);
}

/* And the depth the DOM API can reach, which the parser's limit says nothing
   about.  Each of these three walks recursed; each takes the process down if it
   goes back to recursing, which is the honest way to report the thing it exists
   to prevent.
   
   See RunOnSmallStack() for why the stack is small rather than the value deep,
   and for the depths at which each of them died on the main thread's 8 MiB.
   Every depth here is at least twice what 512 KB can hold of that walk's
   frames. */
TEST(JsonDomLimits, FreeingADeepValueDoesNotUseTheCStack) {
	const size_t depth = 15000;   /* 512 KB holds about 6550 of its frames */
	GTEXT_JSON_Value * v = BuildNested(depth);
	ASSERT_NE(v, nullptr);
	/* The control: a value that is not actually this deep would be freed by any
	   implementation. */
	ASSERT_EQ(MeasureDepth(v), depth);
	RunOnSmallStack([v] { gtext_json_free(v); });
}

TEST(JsonDomLimits, WritingADeepValueDoesNotUseTheCStack) {
	const size_t depth = 6000;    /* 512 KB holds about 2040 of its frames */
	GTEXT_JSON_Value * v = BuildNested(depth);
	ASSERT_NE(v, nullptr);
	ASSERT_EQ(MeasureDepth(v), depth);

	GTEXT_JSON_Sink sink;
	ASSERT_EQ(gtext_json_sink_buffer(&sink), GTEXT_JSON_OK);
	GTEXT_JSON_Status status = GTEXT_JSON_E_INVALID;
	RunOnSmallStack([&] {
		status = gtext_json_write_value(&sink, nullptr, v, nullptr);
	});
	EXPECT_EQ(status, GTEXT_JSON_OK);
	/* The control: one "[" and one "]" per level, and "null" at the bottom.  A
	   walk that stopped early would not crash either. */
	EXPECT_EQ(gtext_json_sink_buffer_size(&sink), 2 * depth + 4);
	gtext_json_sink_buffer_free(&sink);
	gtext_json_free(v);
}

TEST(JsonDomLimits, ComparingDeepValuesDoesNotUseTheCStack) {
	const size_t depth = 12000;   /* 512 KB holds about 4680 of its frames */
	GTEXT_JSON_Value * a = BuildNested(depth);
	GTEXT_JSON_Value * b = BuildNested(depth);
	ASSERT_NE(a, nullptr);
	ASSERT_NE(b, nullptr);
	ASSERT_EQ(MeasureDepth(a), depth);
	ASSERT_EQ(MeasureDepth(b), depth);

	bool same = false;
	RunOnSmallStack([&] { same = gtext_json_equal(a, b, GTEXT_JSON_EQUAL_LEXEME); });
	EXPECT_TRUE(same);

	/* And the comparison really went to the bottom: a walk that gave up early
	   would answer "equal" for these two as well. */
	GTEXT_JSON_Value * c = BuildNested(depth);
	ASSERT_NE(c, nullptr);
	GTEXT_JSON_Value * tail = c;
	for (size_t i = 0; i + 1 < depth; i++) {
		tail = const_cast<GTEXT_JSON_Value *>(gtext_json_array_get(tail, 0));
		ASSERT_NE(tail, nullptr);
	}
	ASSERT_EQ(gtext_json_array_set(tail, 0, gtext_json_new_bool(true)),
		GTEXT_JSON_OK);
	bool differ = true;
	RunOnSmallStack([&] { differ = !gtext_json_equal(a, c, GTEXT_JSON_EQUAL_LEXEME); });
	EXPECT_TRUE(differ);

	gtext_json_free(a);
	gtext_json_free(b);
	gtext_json_free(c);
}

int main(int argc, char ** argv) {
	::testing::InitGoogleTest(&argc, argv);
	return RUN_ALL_TESTS();
}

/* The atomic clone-and-copy-back in gtext_json_merge_patch() and
   gtext_json_patch_apply() replaces the original's content, which makes
   whatever the original was holding from *other* arenas unreachable - and
   nothing else frees those.  A target assembled by storing separately created
   values, which is every target built through the DOM API rather than parsed,
   leaked all of it on every call.
   
   Two levels is enough to show it and LSan is what sees it, so this test's
   assertions are about the result and its verdict comes from the sanitizer
   build.  It was found by the 8000-level merge test above, which leaked
   1.3 GB and so could not be committed until this was fixed: a number big
   enough to be noticed is sometimes the only reason a small one gets looked
   at. */
TEST(JsonDomLimits, APatchDoesNotLeakWhatTheTargetWasHolding) {
	{
		GTEXT_JSON_Value * target = gtext_json_new_object();
		ASSERT_NE(target, nullptr);
		/* A separately created value, so it carries an arena of its own. */
		GTEXT_JSON_Value * grafted = gtext_json_new_object();
		ASSERT_NE(grafted, nullptr);
		ASSERT_EQ(gtext_json_object_put(grafted, "x", 1,
			gtext_json_new_number_i64(1)), GTEXT_JSON_OK);
		ASSERT_EQ(gtext_json_object_put(target, "a", 1, grafted), GTEXT_JSON_OK);

		GTEXT_JSON_Value * patch = gtext_json_new_object();
		ASSERT_NE(patch, nullptr);
		ASSERT_EQ(gtext_json_object_put(patch, "a", 1,
			gtext_json_new_number_i64(2)), GTEXT_JSON_OK);

		EXPECT_EQ(gtext_json_merge_patch(target, patch, nullptr), GTEXT_JSON_OK);
		const GTEXT_JSON_Value * a = gtext_json_object_get(target, "a", 1);
		ASSERT_NE(a, nullptr);
		EXPECT_EQ(gtext_json_typeof(a), GTEXT_JSON_NUMBER);

		gtext_json_free(patch);
		gtext_json_free(target);
	}
	{
		GTEXT_JSON_Value * root = gtext_json_new_object();
		ASSERT_NE(root, nullptr);
		GTEXT_JSON_Value * grafted = gtext_json_new_array();
		ASSERT_NE(grafted, nullptr);
		ASSERT_EQ(gtext_json_array_push(grafted, gtext_json_new_number_i64(1)),
			GTEXT_JSON_OK);
		ASSERT_EQ(gtext_json_object_put(root, "a", 1, grafted), GTEXT_JSON_OK);

		/* [{"op":"replace","path":"/a","value":2}] */
		GTEXT_JSON_Value * op = gtext_json_new_object();
		ASSERT_NE(op, nullptr);
		ASSERT_EQ(gtext_json_object_put(op, "op", 2,
			gtext_json_new_string("replace", 7)), GTEXT_JSON_OK);
		ASSERT_EQ(gtext_json_object_put(op, "path", 4,
			gtext_json_new_string("/a", 2)), GTEXT_JSON_OK);
		ASSERT_EQ(gtext_json_object_put(op, "value", 5,
			gtext_json_new_number_i64(2)), GTEXT_JSON_OK);
		GTEXT_JSON_Value * patch = gtext_json_new_array();
		ASSERT_NE(patch, nullptr);
		ASSERT_EQ(gtext_json_array_push(patch, op), GTEXT_JSON_OK);

		EXPECT_EQ(gtext_json_patch_apply(root, patch, nullptr), GTEXT_JSON_OK);
		const GTEXT_JSON_Value * a = gtext_json_object_get(root, "a", 1);
		ASSERT_NE(a, nullptr);
		EXPECT_EQ(gtext_json_typeof(a), GTEXT_JSON_NUMBER);

		gtext_json_free(patch);
		gtext_json_free(root);
	}
}

/* The deep copy everything else is built on: gtext_json_clone(),
   gtext_json_object_merge(), and every patch operation that stores a value all
   go through it, so it is the most ordinary call in the library to reach a
   recursion with. */
TEST(JsonDomLimits, CloningADeepValueDoesNotUseTheCStack) {
	const size_t depth = 12000;
	GTEXT_JSON_Value * v = BuildNested(depth);
	ASSERT_NE(v, nullptr);
	ASSERT_EQ(MeasureDepth(v), depth);

	GTEXT_JSON_Value * copy = nullptr;
	RunOnSmallStack([&] { copy = gtext_json_clone(v); });
	ASSERT_NE(copy, nullptr);
	/* The control: a clone that came back shallower would not crash either. */
	EXPECT_EQ(MeasureDepth(copy), depth);
	/* And it is a copy rather than the same value. */
	EXPECT_NE(copy, v);

	gtext_json_free(copy);
	gtext_json_free(v);
}

/* RFC 7386's MergePatch walks *members*, so this nests objects: a deep array
   would be cloned rather than merged and would say nothing about the merge
   itself.  That distinction is why this is a separate test and not a second
   depth in the one above - the first version of this probe used arrays and the
   merge never recursed at all. */
TEST(JsonDomLimits, MergePatchingADeepObjectDoesNotUseTheCStack) {
	const size_t depth = 8000;
	GTEXT_JSON_Value * target = BuildNestedObjects(depth);
	GTEXT_JSON_Value * patch = BuildNestedObjects(depth);
	ASSERT_NE(target, nullptr);
	ASSERT_NE(patch, nullptr);
	ASSERT_EQ(MeasureObjectDepth(target), depth);
	ASSERT_EQ(MeasureObjectDepth(patch), depth);

	GTEXT_JSON_Status status = GTEXT_JSON_E_INVALID;
	RunOnSmallStack([&] { status = gtext_json_merge_patch(target, patch, nullptr); });
	EXPECT_EQ(status, GTEXT_JSON_OK);
	/* The control: the merge reached the bottom.  Merging a shape into itself
	   leaves it unchanged, so the depth is the thing to check. */
	EXPECT_EQ(MeasureObjectDepth(target), depth);

	gtext_json_free(target);
	gtext_json_free(patch);
}

/* The patch file had a second copy of deep equality - its own type switch, its
   own number ladder, its own unordered key match - used by RFC 6902's "test"
   operation and by schema validation.  It now calls the one in json_dom.c,
   which is both the de-duplication and the depth fix.
   
   Reached here through gtext_json_patch_apply(), which is the door that gets to
   it: a first version of this test called gtext_json_equal() directly and
   passed with the recursion still in place, which is a test of the wrong
   function wearing the right name. */
TEST(JsonDomLimits, ThePatchTestOperationComparesDeeply) {
	const size_t depth = 12000;

	GTEXT_JSON_Value * doc = gtext_json_new_object();
	ASSERT_NE(doc, nullptr);
	ASSERT_EQ(gtext_json_object_put(doc, "deep", 4, BuildNested(depth)),
		GTEXT_JSON_OK);

	/* [{"op":"test","path":"/deep","value":<the same deep value>}] */
	GTEXT_JSON_Value * op = gtext_json_new_object();
	ASSERT_NE(op, nullptr);
	ASSERT_EQ(gtext_json_object_put(op, "op", 2,
		gtext_json_new_string("test", 4)), GTEXT_JSON_OK);
	ASSERT_EQ(gtext_json_object_put(op, "path", 4,
		gtext_json_new_string("/deep", 5)), GTEXT_JSON_OK);
	GTEXT_JSON_Value * expected = BuildNested(depth);
	ASSERT_NE(expected, nullptr);
	ASSERT_EQ(gtext_json_object_put(op, "value", 5, expected), GTEXT_JSON_OK);
	GTEXT_JSON_Value * patch = gtext_json_new_array();
	ASSERT_NE(patch, nullptr);
	ASSERT_EQ(gtext_json_array_push(patch, op), GTEXT_JSON_OK);

	GTEXT_JSON_Status status = GTEXT_JSON_E_INVALID;
	RunOnSmallStack([&] { status = gtext_json_patch_apply(doc, patch, nullptr); });
	/* The control is the answer itself: "test" succeeds only if the comparison
	   went all the way down, and a walk that gave up early would report a
	   mismatch rather than crash. */
	EXPECT_EQ(status, GTEXT_JSON_OK);

	gtext_json_free(patch);
	gtext_json_free(doc);
}

/* What a value costs. Every value built through the DOM API has a context and
 * an arena of its own, and the arena's first block was 64 KiB: a 100,000-level
 * value reserved 6.4 GB, touched 441 MiB of it, and under valgrind - which
 * shadows every byte it reserved - went past 4 GiB and was killed. An arena now
 * starts at 512 bytes and doubles per block.
 *
 * The public constructors take no allocator, so the cost of one is asked of
 * json_value_new_string_on(), the same constructor with the allocator a caller
 * inside the library passes; a parse is asked through its options. Both go
 * through the one arena. */
namespace {

struct CountingAllocator {
	GTEXT_Allocator allocator{};
	size_t requested = 0; ///< Bytes asked for, in total (frees not subtracted).
	size_t calls = 0;     ///< Allocation calls.
	size_t blocks = 0;    ///< Of those, the ones of 512 bytes or more: an arena's blocks, and little else.
	CountingAllocator() {
		allocator.ctx = this;
		allocator.malloc_fn = [](void * ctx, size_t size) -> void * {
			auto * self = static_cast<CountingAllocator *>(ctx);
			self->calls++;
			self->blocks += size >= 512;
			self->requested += size;
			return std::malloc(size ? size : 1);
		};
		allocator.calloc_fn = [](void * ctx, size_t count, size_t size) -> void * {
			auto * self = static_cast<CountingAllocator *>(ctx);
			if (size && count > SIZE_MAX / size) {
				return nullptr;
			}
			self->calls++;
			self->blocks += count * size >= 512;
			self->requested += count * size;
			return std::calloc(count && size ? count : 1, count && size ? size : 1);
		};
		allocator.realloc_fn = [](void * ctx, void * old, size_t size) -> void * {
			auto * self = static_cast<CountingAllocator *>(ctx);
			self->calls++;
			self->blocks += size >= 512;
			self->requested += size;
			return std::realloc(old, size ? size : 1);
		};
		allocator.free_fn = [](void *, void * memory) { std::free(memory); };
	}
};

} // namespace

TEST(JsonDomLimits, AConstructedValueDoesNotReserveADocumentsWorthOfArena) {
	CountingAllocator counting;
	GTEXT_JSON_Value * v = json_value_new_string_on("a", 1, &counting.allocator);
	ASSERT_NE(v, nullptr);
	/* The context, the arena, one block: a few hundred bytes of bookkeeping and
	   the 512-byte block. 4 KiB is well clear of that and of the old 64 KiB. */
	EXPECT_LT(counting.requested, 4096u)
		<< "one string value asked for " << counting.requested << " bytes";
	gtext_json_free(v);
}

TEST(JsonDomLimits, ASmallParseDoesNotReserveADocumentsWorthOfArena) {
	CountingAllocator counting;
	GTEXT_JSON_Parse_Options opts = gtext_json_parse_options_default();
	opts.allocator = &counting.allocator;
	GTEXT_JSON_Value * v = gtext_json_parse("[1,2]", 5, &opts, nullptr);
	ASSERT_NE(v, nullptr);
	EXPECT_LT(counting.requested, 4096u)
		<< "parsing [1,2] asked for " << counting.requested << " bytes";
	gtext_json_free(v);
}

/* ...and the small start is not paid for in blocks by a large document: the
 * blocks double, so a parse reaches 64 KiB blocks after seven of them. With a
 * fixed 512-byte block this parse would take a new block every few values -
 * thousands of them - where it takes well under a hundred. (The parse makes
 * other, small allocations of its own; only those of 512 bytes or more are
 * counted.) */
TEST(JsonDomLimits, ALargeParseGrowsItsArenaBlocks) {
	std::string text = "[";
	for (int i = 0; i < 100000; i++) {
		text += i ? ",1" : "1";
	}
	text += "]";
	CountingAllocator counting;
	GTEXT_JSON_Parse_Options opts = gtext_json_parse_options_default();
	opts.allocator = &counting.allocator;
	GTEXT_JSON_Value * v = gtext_json_parse(text.data(), text.size(), &opts, nullptr);
	ASSERT_NE(v, nullptr);
	EXPECT_EQ(gtext_json_array_size(v), 100000u);
	EXPECT_LT(counting.blocks, 500u)
		<< "a parse of 100,000 numbers made " << counting.blocks
		<< " allocations of 512 bytes or more";
	gtext_json_free(v);
}
