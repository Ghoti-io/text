@page format_web_animations Web Animations: timing, the CSS animations of an element and the animations of a document

# The Web Animations model

Headers: `animation/timing.h`, `animation/timeline.h`, `animation/animation.h`, `animation/events.h`, `animation/css_animations.h`, `animation/world.h` (all through `animation.h`), `css_cssom_computed.h` (the tracker).

Web Animations 1, CSS Animations 2 and CSS Transitions 2 (pinned by `tools/css/DRAFTS_SHA256`) are built here as a model that owns **no clock, no promise and no event loop**: every call that depends on a
time takes it, an unresolved time is a value (`GTEXT_Anim_Time`, never a NaN), the events a frame owes are returned in the order the specification gives and the host dispatches them, and an exception
of the IDL is a status (`GTEXT_Anim_Status`) that a binding throws. What is built is the part that needs only the style change events: the timing of an effect, the CSS Animations and CSS Transitions of an
element, and `getAnimations()`, the Animation state machine as a value of its own (`animation/animation.h`), keyframe effects and `Element.animate()`, and scroll and view progress timelines
(`animation/timeline.h`, below).

# Timing (`animation/timing.h`)

`GTEXT_Anim_Effect_Timing` is `EffectTiming` (delay, endDelay, fill, iterationStart, iterations, duration, direction, easing) with an infinity for `Infinity`, `GTEXT_Anim_Optional_Timing` is
`OptionalEffectTiming`, and `GTEXT_Anim_Computed_Timing` is `ComputedEffectTiming` with the intermediate results of the model (the phase, the active time, the overall and simple progress, the iteration index, the
directed progress, the before flag, the transformed progress). `gtext_anim_computed_timing()` is the whole of "Timing model" at a local time, a playback rate (which decides the *animation direction* of the phase)
and the endpoint-inclusive flag. `gtext_anim_timing_validate()` and `gtext_anim_timing_update()` are the checks and the delta update of "Updating the timing of an AnimationEffect" (a `TypeError` for a negative
`iterationStart`, a negative or NaN `iterations` or `duration`, an easing that is not one `<easing-function>`; all or nothing), and `gtext_anim_easing_parse()` reads the easing member. The older
`gtext_css_anim_timing()` (a playback rate of 1, an iteration start of 0) is the sampler's fast path, and a test holds the two to the same answer on a grid of more than 20,000 inputs.

# The Animation state machine (`animation/animation.h`)

`GTEXT_Anim_Animation` is an `Animation` with an associated effect that is its timing only: the **play state**, the pending play and pause tasks, the start time, the hold time, the playback rate and the
pending playback rate, the replace state, and the `ready` and `finished` promises. Each procedure of "Animation model" is one function that names the section it is (`play()` is "play an animation" with
auto-rewind, `updatePlaybackRate()` is "seamlessly update the playback rate", `finish()` is "finish an animation", `cancel()`, `reverse()`, `persist()`, `currentTime = x` is "set the current time",
`startTime = x` is "set the start time", `playbackRate = x` is "set the playback rate"). Every call takes `now`, the current time of the animation's timeline (unresolved for an inactive one), and the
animation never reads a time. What the specification does "as soon as the animation is ready" is a flag that `gtext_anim_animation_run_pending()` runs at the first resolved tick the host gives it, and what it
does in a microtask (the finish notification steps) is a flag that `gtext_anim_animation_checkpoint()` runs. A promise is a **generation** and a state: `ready_generation` and `finished_generation` go up when the
specification makes a new promise (a pause or play that finds no pending task, a cancel, an animation that leaves the finished state), and the *notes* (`gtext_anim_animation_note_at()`) say which generation
settles when and in what order, so a binding keeps one promise for each generation and settles it on the note. The `finish`, `cancel` and `remove` events are appended to the event list of a frame
(`gtext_anim_animation_take_events()`, with `currentTime`, `timelineTime` and the scheduled event time as the specification computes them), in the same list as the events of CSS animations and transitions.
A call that makes an exception changes nothing; one that cannot reserve room for its notes and events fails whole with `GTEXT_ANIM_OOM`. Not in it: a timeline that is not monotonic and is changed to or from
(Web Animations 2 changes "Setting the timeline of an animation": `GTEXT_ANIM_NOT_SUPPORTED`), an effect that is more than its timing, and the decision that an animation is replaced (which needs the effect stack).

# The CSS animations of an element (`animation/css_animations.h`)

A `GTEXT_Anim_Css_Set` holds the `CSSAnimation` objects of one element or pseudo-element as values. A style change event (`gtext_anim_css_set_update()`) gives it the effects of the after-change style and the
`@keyframes` that exist: an effect with a `@keyframes` of its name that uses the document timeline is an animation (a new one is **pending**, with its current time held at 0, until the next frame), the n-th
effect of a name is the n-th animation of it, a change of the properties updates its timing (except the members `updateTiming()` has taken over: "any subsequent change to a corresponding animation property will
not be reflected"), a newly `paused` or `running` `animation-play-state` holds the current time or plays again (the start time is then the time of the style change event less the time held), and an animation no
effect matches is cancelled. A frame (`gtext_anim_css_set_frame()`) makes the pending ready and reports the events of the table of CSS Animations 2, "Event dispatch": `animationstart`, `animationiteration` (one
for several boundaries, with the elapsed time of the boundary), `animationend` and, for a cancellation, `animationcancel` with "the active time ... calculated using a fill mode of both". The snapshot
(`gtext_anim_css_set_info()`) is `animationName`, `playState`, `pending`, `startTime`, `currentTime`, `getTiming()`, `getComputedTiming()` and whether the animation is *relevant* (its effect is current or in effect:
what `getAnimations()` returns). The start of an animation is the time of the style change event that played it, where the specification makes it the time of the frame that made it ready; the same simplification the
transitions of the library make (a probe of both browsers answers alike for the pages the model is scored on).

# The animations of a document (`animation/world.h`)

The tracker holds one set of transitions and one of CSS animations for each element and pseudo-element that has been through a style change event, and the time (`gtext_cssom_transition_tracker_set_time()`: the host's
tick, the only clock). `gtext_cssom_transition_tracker_animation_time()` is the layout interface's `animation_time`, so a style computed at the tracker's time samples each animation at its current time.
`GTEXT_Anim_World` is a view over the tracker. `gtext_anim_world_get_animations()` is `Element.getAnimations({subtree})` and `Document.getAnimations()`: the relevant animations in the composite order (CSS
Transitions before CSS Animations, each by the tree order of its owning element, the pseudo-elements of one element as the specifications list them, then a transition's generation and property name or an animation's
place in `animation-name`). The tree order is the element interface's `compare_order`, which the Markup adapter provides; without it the order the tracker first saw the elements in.
`gtext_anim_world_update()` is "update animations and send events": the events of every transition and animation, in one list, by a stable sort on the scheduled event time, with transitions before animations between
equal times (an animation with no start time has an unresolved scheduled time, which sorts first). It is all or nothing: a frame that cannot be made whole is made, whole, by the next call.

# The Animation of a CSS animation or transition (`gtext_anim_world_control()`)

A `CSSAnimation` or `CSSTransition` that script calls a method on, or whose `ready` or `finished` it reads, is held by an `GTEXT_Anim_Animation`: `gtext_anim_world_control(world, kind, id, &animation)` (the kind and the id name the animation: an id of one kind is not one of the other) makes
it the first time (the effect's timing and the state the record had: start and hold time, a pending task), returns the same pointer afterwards, and the world owns it. From then on the Animation holds the
animation's timing state: the current time the style samples and the events of CSS Animations 2 compare is the Animation's (a paused, seeked, finished, reversed or cancelled animation is what the model says), the
frame runs its pending task (ready at the time of the style change event for a task a style change made, at the frame for a task script made) and asks whether it finished, a style change does to it what CSS
Animations 2 says (`animation-play-state` pauses it or plays it again, a changed timing is the effect's new timing, a name that leaves the list cancels it, which settles its promises and owes the `cancel` event),
and `gtext_anim_world_update()` adds its `finish`, `cancel` and `remove` events to the frame. An `animationcancel` is also owed when script cancels an animation a frame had seen begin. Its elapsed time is "the active time of the animation at the moment it was canceled": the Animation keeps the current time it had when script made it idle (`cancel()`, or the loss of its timeline while it played; `gtext_anim_animation_idle_from()`), because the frame that sees it idle has no current time to read. The host calls
`gtext_anim_world_checkpoint()` where a microtask checkpoint is, and drains the notes of each Animation (`gtext_anim_world_control_at()`, `gtext_anim_animation_note_at()`) to settle its promises. After a
call that changes an Animation the host calls `gtext_anim_world_touch()`, so that a style computed before is computed again.

**A transition is held the same way** (`gtext_css_transition_set_bind()`), and what its record reads from the Animation is the current time: the time the record's own arithmetic uses is the time of the style change event
that made the transition plus the Animation's current time, so the sampled value, the phase the events of Transitions 2 compare (a `transitioncancel` for an Animation that script made idle, from the active time at the moment script cancelled it), the completion at a style change event ("Running transitions complete at a time that is equal to or after their end time") and the reversing shortening factor of a transition the style reverses
(the output of the timing function at the Animation's own time) are all the Animation's: `pause()`, `play()`, `finish()`, `reverse()`, `cancel()`, `currentTime`, `startTime` and `playbackRate` act on a `CSSTransition`.
"Calling the cancel() method on the CSSTransition object representing a running transition does not cause the transition to be disassociated from its owning element": the transition stays in the set with an idle
Animation, no effect, and no style change brings it back; one that the style cancels, replaces or reverses has its Animation cancelled (its promises settle, its `cancel` event is owed) after the whole update has
succeeded, and one that completes at a style change event lets go of its Animation, which keeps its state while the effect is gone from the element. A transition that no ready frame has seen is pending, with its
current time held at 0, until a frame runs the task. When the world is freed a transition is where its Animation was, running on at the rate of 1.

# Keyframe effects and the animations script makes (`animation/effect.h`, `gtext_anim_world_animate()`)

`KeyframeEffect` is a value the world owns (`gtext_anim_world_effect_new()`, `..._copy()`): a target (an element handle and a pseudo-element selector, `::before` for `:before`), the effect's composite operation and
its iteration composite operation (Web Animations 2), its timing (its own until an animation holds the effect and the animation's from then on: `updateTiming()` goes through the animation either way), and its keyframes.

**The `keyframes` argument is data.** A binding reads the JavaScript object and hands over what it read (`GTEXT_Anim_Keyframes_Argument`: an array of keyframe-like objects, or a property-indexed object of
lists); "processing a keyframes argument" is run here (`gtext_anim_keyframes_process()`): the properties of a keyframe-like object are the animatable ones (an IDL name such as `marginLeft` or `cssFloat`, or a custom
property) sorted by the code points of the names they were given under, the lists of the object form become keyframes (the offsets assigned in order, the easings and composite modes repeated, the ones that are over
checked), the keyframes are sorted by their computed offset and merged when they share one, a value that does not parse for its property is discarded, an easing that does not parse is a `TypeError`, and the offsets
nobody gave are computed ("compute missing keyframe offsets"). The result is what `getKeyframes()` returns (`gtext_anim_effect_get_keyframes()`), and `setKeyframes()` that throws leaves the keyframes as they were.

**Script animations.** `gtext_anim_world_animate()` is `Element.animate()` (an effect, an Animation on the document timeline, played with the auto-rewind flag) and `gtext_anim_world_animation_new()` is
`new Animation(effect, timeline)`. They are `GTEXT_ANIM_KIND_SCRIPT` animations, numbered from 2^40 so that no id is a tracker id, in the order they were made (the global animation list): `getAnimations()` lists them
after the CSS animations, and the effect stack puts them above the effects of the `animation-name` list. Their pending play and pause tasks run at the next frame (`gtext_anim_world_update()`), where the world also
removes the replaced animations ("Removing replaced animations": a finished animation whose every target property is covered by a finished animation above it on the same target becomes `removed`, with a `remove`
event, and is out of every effect stack; `persist()` keeps it). **The sampler** (`GTEXT_CSS_Style_Animation::script_effects`) gets the keyframes of each effect with their computed offsets, the keyframe easings and
composite operations, the effect's composite operation, the iteration composite operation and the iteration progress and index, and applies "The effect value of a keyframe effect": the interval endpoints (the first
or last of the keyframes at 0 or 1 when the progress is below 0 or at least 1), the keyframe and effect composite operations against the underlying value, the iteration accumulation (by repeated squaring, not
one step per iteration), and the interpolation. A shorthand in a keyframe is expanded, and a value computed, in the context of the target when the effect is sampled ("computed keyframes are live").

**`commitStyles()`** is `gtext_anim_world_commit_styles()`: for each physical longhand the animation's effect targets, the computed value of the stack up to and including the animation, with the
endpoint-inclusive active interval, as declarations for the binding to write to the target's style attribute (the library does not own it). It refuses a pseudo-element target (`NoModificationAllowedError`) and a target
that is not being rendered (`InvalidStateError`).

**The effect of a CSS animation or transition** (`gtext_anim_world_effect_of()`) is an object that reads the target, composite operation and timing the style gave the animation (`updateTiming()` on a CSS animation
locks the members it names against the style, as CSS Animations 2 says), and for a transition its two keyframes. What would change what the style owns (`setKeyframes()`, `target =`, `composite =`, replacing the effect) and the
computed keyframes of a CSS animation are `GTEXT_ANIM_NOT_SUPPORTED`: the sampler keeps one keyframe for each offset and the model of CSS Animations 2 groups declarations by offset, timing function and composite
operation.

# Scroll-driven animations (`animation/timeline.h`)

Scroll-driven Animations 1 and the progress-based timeline text of Web Animations 2 (pinned by `tools/css/DRAFTS_SHA256`) are built over **geometry the host supplies**: the model has no layout. A
`GTEXT_Anim_Timeline` is a plain value, a scroll or a view timeline with the numbers a host measures for one frame, all in CSS pixels along the timeline's axis from the scroll origin (so a right-to-left or a
vertical writing mode is the host's to flip, and nothing here reads one): the scroll container's offset, its scrollable overflow size and its size (`GTEXT_Anim_Scroll_Geometry`), and for a view timeline the
subject's border box and the two insets of the visibility range, `auto` already resolved to the container's `scroll-padding` (`GTEXT_Anim_View_Geometry`).

* `gtext_anim_scroll_timeline_time()` and `gtext_anim_view_timeline_time()` are "Calculating Progress for a Scroll Progress Timeline" and "... for a View Progress Timeline": a percentage (0 to 100 inside the
  range, not clamped outside it, as both browsers write it), unresolved for an inactive timeline (no scroll container in the axis, no subject, no overflow, or the 0% and 100% positions coincide).
* `gtext_anim_view_range()` gives the six named ranges (`cover`, `contain`, `entry`, `exit`, `entry-crossing`, `exit-crossing`) as scroll offsets, and `gtext_anim_timeline_attachment_range()` the start and end of an
  `animation-range` in the timeline's own percent: a name and a percentage of it, plus a length, per end (`GTEXT_Anim_Range_Offset`; `GTEXT_CSS_Anim_Range` is the style's form of it). A length on the whole
  timeline is a distance of scrolling.
* `gtext_anim_timeline_lookup()` is "Named Timeline Scoping and Lookup": the element's own timeline, else, past an element that scopes the name with `timeline-scope` (or the document element), the last timeline of
  its descendants in flat tree order, else its parent's; the host answers four questions about its tree.
* **The Animation on such a timeline** follows Web Animations 2. `gtext_anim_animation_attach_timeline()` keeps the timeline's address and reads its current time for every procedure from then on, whatever `now` the
  caller passes; "Setting the timeline of an animation" keeps the *progress*, not the time (`gtext_anim_animation_set_timeline_at()` takes the time of the timeline the animation leaves and of the one it gets); `play()`
  and `pause()` on it set an *auto-aligned start time*, which `gtext_anim_animation_timeline_updated()` (the host's call after it updates a timeline's geometry for a frame) fills with the start of the attachment
  range, or its end for a negative playback rate; the pending task waits until a start time or a hold time exists. **The effect fills the attachment range**: `gtext_anim_timing_normalize()` turns delays and
  duration into proportions of the range's length (an `auto` duration is the range over the iteration count, and its delays are zero), and every reader of the timing (`getComputedTiming()`, the sampler) uses the
  normalized one; `getTiming()` is what the author gave. `overallProgress` is read from the state.
* **From CSS.** `animation-timeline` and `animation-range-start/end` are read into each effect of a style (`GTEXT_CSS_Anim_Effect`: the kind, the name, the scroller, the axis, the insets, the range). The host's
  layout interface answers `animation_progress` with the **measured timeline** (a `GTEXT_Anim_Timeline`: its kind and axis and the geometry along the axis; the host finds the scroll container and the subject, which is
  layout, and resolves a name with `gtext_anim_timeline_lookup()`); the library does the rest: the timeline's current time and named ranges, the attachment range of the effect and the animation's time in it.
  `animation-timeline: none` holds the current time at zero. A name the host does not know, a timeline that cannot scroll and a view timeline with no subject are inactive timelines: the animation has no current time and
  applies nothing.
* **A `CSSAnimation` on such a timeline** is an animation of the style's set (`animation/css_animations.h`) like one on the document timeline, but its timing state is an `Animation` made with it: attached to a timeline
  object the set owns (its address is `animation.timeline`), played or paused as `animation-play-state` says, with the auto-aligned start time and the normalized timing of Web Animations 2. The timeline is
  measured when the animation is made and **at every frame** (`gtext_anim_world_update()`, or `gtext_cssom_transition_tracker_update_timelines()` for a host with no world): the pinned text updates the "stale
  timelines" at the frame and says `getComputedStyle()` sees them as they were, so a scroll is seen at the next frame, and an animation has no current time (it is idle: not in `getAnimations()`, applying nothing)
  until its first frame. Its events are those of CSS Animations 2 in both directions (`animationstart` at the end of the interval when scrolling back; `finish` only forwards); the elapsed time of an event reads a
  percent of the timeline as a millisecond (the text gives no conversion), and its scheduled time is unresolved (a progress-based timeline has no origin-relative time). The `Animation` is the set's until the world
  gives it to a binding (`gtext_anim_world_control()`); after the world is freed the set makes another that starts again.
* **Keyframes attached to named ranges** (`@keyframes { entry 20% { ... } cover 100% { ... } }`): each is placed in the animation's attachment range (`(position - range start) / range length`, so a point before the
  range has an offset below 0 and one after it above 1), the keyframes with a percentage come first in the computed order and the ranged ones follow in the order written, and the used order sorts all of them by
  place, ties in the computed order. A timeline without the range (a scroll timeline has the whole timeline only; the document timeline has none) ignores the keyframes attached to it, and a property that only they
  set is not animated; the initial and final keyframes are generated for a property only where it has none at or before 0 or at or after 1. A `calc()` in a selector is not read.
* **Script.** `animate()` takes `timeline`, `rangeStart` and `rangeEnd`; `gtext_anim_world_attach_timeline()` is `animation.timeline = timeline`; the world's frame aligns and runs the pending tasks.
* `getKeyframes()` of a CSS animation reports a keyframe attached to a named range with `has_offset_range` (the `{ rangeName, offset }` of the page) after the keyframes that have an offset, in the order written, with
  the computed offset the timeline gives it (NaN where the effect's timeline has none: the document timeline, or one that is not measured).
* **Keyframes of script attached to named ranges.** The `offset` of a keyframe may be a `TimelineRangeOffset` ("interpreted as defined for `@keyframes`"): `GTEXT_Anim_Offset::has_range` with the range and the percentage, which a binding
  reads from `{ rangeName, offset }` (the `CSSNumericValue` is a percentage) as it reads `rangeStart`, or `gtext_anim_offset_parse()` reads from a `DOMString` (a `<keyframe-selector>`; one that is not one is a
  `TypeError`). A percentage outside 0 to 100, a name that is not a range and the whole timeline as the name are a `TypeError` too. The keyframes attached to a range follow the others, in the order given
  (the computed keyframe order of CSS Animations 2); the missing offsets are computed among the others, and a ranged keyframe has no offset and a computed offset of NaN (`null`) until a timeline places it:
  `getKeyframes()` reports the offset that the timeline of the effect's animation gives it (`gtext_anim_timeline_place_keyframe()`), and the sampler sets them on the timeline at every sample, in the used order,
  leaving out a keyframe that the timeline has no range for. The text does not say how the missing offsets are computed beside a keyframe with no offset yet; this reading leaves the ranged ones out of that.
* **Not here:** a `CSSNumericValue` as the offset (and as `rangeStart`) is the binding's: it reads the typed value and hands over the percentage and the length; `ScrollTimeline` and `ViewTimeline` as JavaScript objects, `AnimationTimeline.currentTime` as a `CSSUnitValue` and the `TimelineRangeOffset` dictionary are the binding's. Where the text and the browsers differ the
  library reads one and names it in `css_readings.h`.

# Checks

`tests/test-anim-timing.cpp`, `test-anim-timeline.cpp` (the probes of Chromium 156 are the numbers of its tests), `test-anim-animation.cpp`, `test-anim-css.cpp`, `test-anim-world.cpp`, `test-anim-effect.cpp`, `test-anim-progress.cpp` (the CSS animation on a progress timeline) and `test-css-animation-ranges.cpp` (the named-range keyframes) (each rule a test that quotes its text, an allocation sweep, planted defects of every function in
`tools/conformance/CSS_ANIMATION_PLANTS` and `CSS_CSSOM_PLANTS`, each seen to fail); the pages of web-platform-tests that read `getAnimations()` and the effect's timing are scored by the CSSOM script gate against
the recorded answers of both browsers.
