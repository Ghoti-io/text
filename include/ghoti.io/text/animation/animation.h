/*
 * SPDX-License-Identifier: LGPL-3.0-only
 *
 * Copyright (C) 2026 Corey Pennycuff
 *
 * This file is part of Ghoti.io Text.
 *
 * Ghoti.io Text is free software: you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * Ghoti.io Text is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public License
 * for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/**
 * @file animation.h
 * @brief The `Animation` of Web Animations 1 as a state machine: play state, pending tasks, start time, hold time, playback rate, `play()`, `pause()`, `finish()`, `cancel()`, `reverse()`,
 * `updatePlaybackRate()`, seeking, `persist()`, and the `ready` and `finished` promises and the playback events as state the host drains.
 *
 * Normative text: Web Animations 1, "Animation model" ("Animations": "Calculating the current time of an animation", "Setting the timeline of an animation", "Setting the associated effect of an
 * animation", "Setting the current time of an animation", "Setting the start time of an animation", "The current ready promise", "Playing an animation", "Pausing an animation", "The current
 * finished promise", "Updating the finished state", "Finishing an animation", "Canceling an animation", "Speed control", "Reversing an animation", "Play states", "Animation events",
 * "Animation playback events", "Removing replaced animations"), as pinned in tools/css/DRAFTS_SHA256. Each procedure is named in the code by its section title.
 *
 * **No clock, no promise, no task queue.** An animation never reads a time: each call takes `now`, the current time of its timeline (unresolved for an inactive one; ignored by an animation
 * with no timeline). Everything the specification does "as soon as the animation is ready" (the pending play and pause tasks) is a flag that gtext_anim_animation_run_pending() runs at a time
 * the host chooses (the first resolved tick after the call, which is "as soon as ready" for an animation the user agent has nothing to set up for); everything it does "in a microtask" is a flag
 * that gtext_anim_animation_checkpoint() runs. A promise is a *generation* and a state: the generation goes up when the specification makes a new promise, and the notes drained with
 * gtext_anim_animation_take_notes() say which generation settles when, so a binding keeps one promise for each generation. The events (`finish`, `cancel`, `remove`) are appended to the queue
 * gtext_anim_animation_take_events() drains, with their scheduled event time, in the form the events of the CSS animations have (events.h), so that one list holds a frame.
 *
 * **Not here.** The associated effect is its timing only (the keyframes and the effect stack are not here); the timelines are "none", the document timeline and, for the branches of the
 * procedures that depend on one that is not monotonically increasing, a progress-based timeline whose current time the host gives. Moving an animation from one kind of timeline to another
 * where one is progress-based is Web Animations 2's changed procedure ("Setting the timeline of an animation": auto-aligned start times) and is not supported here (GTEXT_ANIM_NOT_SUPPORTED).
 * An animation has no identity beyond its address; the binding keeps the identity of its object.
 */

#ifndef GHOTI_IO_GTEXT_ANIMATION_ANIMATION_H
#define GHOTI_IO_GTEXT_ANIMATION_ANIMATION_H

#include <ghoti.io/text/allocator.h>
#include <ghoti.io/text/animation/events.h>
#include <ghoti.io/text/animation/timeline.h>
#include <ghoti.io/text/animation/timing.h>
#include <ghoti.io/text/macros.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief The kind of timeline an animation is associated with. */
typedef enum {
  GTEXT_ANIM_TIMELINE_NONE = 0,   ///< No timeline: the animation's current time is held, or unresolved.
  GTEXT_ANIM_TIMELINE_DOCUMENT,   ///< A document timeline: monotonically increasing, associated with a document.
  GTEXT_ANIM_TIMELINE_PROGRESS    ///< A progress-based timeline (scroll, view): not monotonically increasing, "has finite timeline" in the procedures.
} GTEXT_Anim_Timeline_Kind;

/** @brief The replace state of an animation ("Animation playback events"). */
typedef enum {
  GTEXT_ANIM_REPLACE_ACTIVE = 0,
  GTEXT_ANIM_REPLACE_REMOVED,
  GTEXT_ANIM_REPLACE_PERSISTED
} GTEXT_Anim_Replace_State;

/** @brief The state of a promise the host keeps for a generation. */
typedef enum {
  GTEXT_ANIM_PROMISE_PENDING = 0,
  GTEXT_ANIM_PROMISE_RESOLVED,
  GTEXT_ANIM_PROMISE_REJECTED     ///< Rejected with an `AbortError` (the only rejection the model makes).
} GTEXT_Anim_Promise_State;

/** @brief What a note says happened to a promise. The animation is the value a promise resolves with. */
typedef enum {
  GTEXT_ANIM_NOTE_READY_RESOLVE = 0,
  GTEXT_ANIM_NOTE_READY_REJECT,
  GTEXT_ANIM_NOTE_FINISHED_RESOLVE,
  GTEXT_ANIM_NOTE_FINISHED_REJECT
} GTEXT_Anim_Note_Kind;

/** @brief One promise settlement owed to the host, in the order the specification makes them. */
typedef struct {
  GTEXT_Anim_Note_Kind kind;
  uint32_t generation;                  ///< The generation of the promise (`ready_generation` or `finished_generation` of the state at the moment it was current).
} GTEXT_Anim_Note;

/** @brief An animation. Opaque; one owner; not shared between threads. */
typedef struct GTEXT_Anim_Animation GTEXT_Anim_Animation;

/** @brief A keyframe effect (effect.h). Opaque. */
typedef struct GTEXT_Anim_Effect GTEXT_Anim_Effect;

/**
 * @struct GTEXT_Anim_Animation_State
 * @brief What `Animation` reads at a time.
 */
typedef struct {
  GTEXT_Anim_Time current_time;         ///< `currentTime`.
  GTEXT_Anim_Time start_time;           ///< `startTime`.
  GTEXT_Anim_Time hold_time;            ///< The hold time (not an IDL member).
  GTEXT_Anim_Play_State play_state;     ///< `playState`.
  GTEXT_Anim_Replace_State replace_state; ///< `replaceState`.
  bool pending;                         ///< `pending`: a play or pause task is waiting.
  bool pending_play;                    ///< A pending play task.
  bool pending_pause;                   ///< A pending pause task.
  double playback_rate;                 ///< `playbackRate`.
  bool has_pending_rate;                ///< A pending playback rate is set.
  double pending_rate;                  ///< The pending playback rate, when set.
  double effective_rate;                ///< The effective playback rate: the pending one if set.
  double effect_end;                    ///< The associated effect end: the end time of the effect, 0 with no effect (infinity allowed).
  bool has_effect;
  GTEXT_Anim_Timeline_Kind timeline;
  uint32_t ready_generation;            ///< The generation of the current ready promise; goes up when the specification replaces it.
  GTEXT_Anim_Promise_State ready;       ///< The state of the current ready promise.
  uint32_t finished_generation;         ///< The generation of the current finished promise.
  GTEXT_Anim_Promise_State finished;    ///< The state of the current finished promise.
  bool auto_align;                      ///< Web Animations 2, "auto align start time": the start time is the start (the end for a negative rate) of the attachment range, set by gtext_anim_animation_auto_align().
  double range_start;                   ///< The start of the attachment range on a progress-based timeline, in that timeline's percent (0 by default).
  double range_end;                     ///< Its end (100 by default).
  bool has_overall_progress;            ///< `overallProgress` is not `null`.
  double overall_progress;              ///< Web Animations 2, "Calculating the overall progress of an animation": the current time over the associated effect end, from 0 to 1.
  bool play_state_override;             ///< Script has played or paused it (or reversed it, or set its start time, so that it moved to or from paused): the CSS animation it holds no longer follows `animation-play-state` (CSS Animations 2, "Animations").
} GTEXT_Anim_Animation_State;

/**
 * @brief Make an animation: idle, with no effect, playback rate 1, a resolved ready promise (generation 1) and a pending finished promise (generation 1).
 * @param timeline The timeline it is associated with. @return GTEXT_ANIM_OK; GTEXT_ANIM_INVALID; GTEXT_ANIM_OOM.
 */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_new(const GTEXT_Allocator * allocator, GTEXT_Anim_Timeline_Kind timeline, GTEXT_Anim_Animation ** out);

/** @brief Release an animation; NULL is ignored. */
GTEXT_API void gtext_anim_animation_free(GTEXT_Anim_Animation * animation);

/**
 * @brief Web Animations 2, "Setting the timeline of an animation" (to `kind`), for the timelines of one kind that are the same object (no change) or are not (a scroll timeline for another).
 *
 * The procedure reads the current time of the timeline the animation leaves and of the one it gets, so both are given. A move to a progress-based timeline (the animation then has an auto-aligned
 * start time: "Set auto align start time to true", a start time and a hold time that are unresolved, a pending play task for an animation that was finished or running, and for a paused one a hold
 * time of the previous progress times the effect end) and a move from one (the previous progress times the effect end is the new current time) preserve the progress, not the time. The effect end is
 * in the unit of the timeline it is on: percent for a progress-based one.
 * @param same_object Whether the new timeline is the object the animation has (the procedure then ends: "If new timeline is the same object as old timeline, abort"); for a change of kind it is false.
 * @param old_now The current time of the old timeline (unresolved for none and for an inactive one). @param new_now The current time of the new one.
 * @return GTEXT_ANIM_OK; GTEXT_ANIM_INVALID; GTEXT_ANIM_OOM (nothing changed).
 */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_set_timeline_at(GTEXT_Anim_Animation * animation, GTEXT_Anim_Timeline_Kind kind, bool same_object, GTEXT_Anim_Time old_now, GTEXT_Anim_Time new_now);

/** @brief "Set the timeline of an animation" (to `kind`; the timeline it has, if of the same kind, is the same object): gtext_anim_animation_set_timeline_at() with one time for both timelines. @return GTEXT_ANIM_OK; GTEXT_ANIM_INVALID; GTEXT_ANIM_OOM. */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_set_timeline(GTEXT_Anim_Animation * animation, GTEXT_Anim_Timeline_Kind kind, GTEXT_Anim_Time now);

/**
 * @brief Attach the animation to a range of its progress-based timeline (`animation-range`): the start and the end of the range as percentages of the timeline (timeline.h: gtext_anim_timeline_attachment_range()),
 * 0 and 100 for the whole timeline. The effect fills the range: its normalized timing is made for a duration of `end - start` (gtext_anim_timing_normalize()), and the auto-aligned start time is the start (the end
 * for a negative playback rate) of the range. The range is kept for any timeline, and read for a progress-based one.
 * @return GTEXT_ANIM_OK; GTEXT_ANIM_INVALID (not finite numbers, or an end before the start); GTEXT_ANIM_OOM.
 */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_set_attachment_range(GTEXT_Anim_Animation * animation, double start, double end, GTEXT_Anim_Time now);

/**
 * @brief "Calculating an auto-aligned start time", for the host that has updated its timelines ("update their current time ... the start time of any attached animation is conditionally updated"): when the
 * animation has an auto-aligned start time, an active timeline and is not idle (or paused with a hold time), its start time becomes the start of its attachment range (the end for a negative effective playback
 * rate), the pending playback rate is applied, and the hold time is cleared. Every other case is a no-op. The finished state is updated after it.
 * @param now The current time of the timeline, after its update. @return GTEXT_ANIM_OK; GTEXT_ANIM_INVALID; GTEXT_ANIM_OOM.
 */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_auto_align(GTEXT_Anim_Animation * animation, GTEXT_Anim_Time now);

/** @brief Set or clear the "auto align start time" flag: for an owner that makes the animation of a CSS animation on a progress-based timeline, which has an auto-aligned start time from the moment it is made. @return GTEXT_ANIM_OK; GTEXT_ANIM_INVALID. */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_set_auto_align(GTEXT_Anim_Animation * animation, bool auto_align);

/** @brief The current time of the timeline an animation reads: that of the scroll or view timeline it is attached to, `document_now` for a document timeline, unresolved for none. What every procedure of the animation reads as `now` for a timeline it is attached to. */
GTEXT_API GTEXT_Anim_Time gtext_anim_animation_clock(const GTEXT_Anim_Animation * animation, GTEXT_Anim_Time document_now);

/**
 * @brief Attach the animation to a scroll or view timeline (`new Animation(effect, timeline)`, `animation.timeline = timeline`, `animation-timeline`) with an attachment range (`animation-range`), then
 * "set the timeline of the animation" (gtext_anim_animation_set_timeline_at()).
 *
 * The timeline is the host's value: the animation keeps its address (not a copy), reads its current time for every procedure from then on (the `now` its callers pass is ignored) and has the attachment range
 * of its offsets on it. The same address again changes the range only ("If new timeline is the same object as old timeline, abort"). The host updates the timeline's geometry for each frame and calls
 * gtext_anim_animation_timeline_updated(). The timeline must outlive the animation or be detached first.
 * @param start,end The offsets of `rangeStart` and `rangeEnd` (NULL is `normal`). @param document_now The current time of the document timeline, for an animation that leaves it.
 * @return GTEXT_ANIM_OK; GTEXT_ANIM_INVALID; GTEXT_ANIM_OOM.
 */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_attach_timeline(GTEXT_Anim_Animation * animation, const GTEXT_Anim_Timeline * timeline, const GTEXT_Anim_Range_Offset * start,
    const GTEXT_Anim_Range_Offset * end, GTEXT_Anim_Time document_now);

/** @brief Move the animation from its scroll or view timeline to the document timeline or to none (`kind`), keeping its progress. @return GTEXT_ANIM_OK; GTEXT_ANIM_INVALID (`kind` is another); GTEXT_ANIM_OOM. */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_detach_timeline(GTEXT_Anim_Animation * animation, GTEXT_Anim_Timeline_Kind kind, GTEXT_Anim_Time document_now);

/**
 * @brief The host has updated the attached timeline's geometry (a frame's "update their current time and associated ranges"): the attachment range is resolved again from the offsets, the effect end follows it,
 * the start time is aligned if the animation has an auto-aligned one, and the finished state is updated. A no-op for an animation that is not attached to a progress-based timeline. The pending play and pause
 * tasks are run by gtext_anim_animation_run_pending() after it, as for any animation.
 */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_timeline_updated(GTEXT_Anim_Animation * animation);

/** @brief `animation.timeline` for a scroll or view timeline: the timeline the animation is attached to (the address it was given, which is its identity), or NULL for an animation on the document timeline, on none, or on a progress-based timeline whose object the host did not give. */
GTEXT_API const GTEXT_Anim_Timeline * gtext_anim_animation_progress_timeline(const GTEXT_Anim_Animation * animation);

/** @brief `rangeStart` and `rangeEnd` as the offsets they were set to. @return false for an animation that is not attached to a progress-based timeline (`rangeStart` is then `normal`). */
GTEXT_API bool gtext_anim_animation_range_offsets(const GTEXT_Anim_Animation * animation, GTEXT_Anim_Range_Offset * start, GTEXT_Anim_Range_Offset * end);

/** @brief Set `rangeStart` and/or `rangeEnd` (NULL leaves one as it is) of an animation attached to a progress-based timeline, and resolve the range again. @return GTEXT_ANIM_OK; GTEXT_ANIM_OOM. */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_set_range_offsets(GTEXT_Anim_Animation * animation, const GTEXT_Anim_Range_Offset * start, const GTEXT_Anim_Range_Offset * end);

/** @brief The timing the animation plays its effect with: for a progress-based timeline the normalized timing of gtext_anim_timing_normalize() for the attachment range, else the specified one. @return GTEXT_ANIM_OK; GTEXT_ANIM_INVALID (no effect). */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_used_timing(const GTEXT_Anim_Animation * animation, GTEXT_Anim_Effect_Timing * out);

/** @brief "Validating a CSSNumberish time": a time that is a percentage is valid on a progress-based timeline only, and a duration on any other. @param is_percent Whether the value is a `CSSNumericValue` with percent units. @return GTEXT_ANIM_OK; GTEXT_ANIM_TYPE_ERROR; GTEXT_ANIM_INVALID. */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_validate_time(const GTEXT_Anim_Animation * animation, bool is_percent);

/**
 * @brief "Set the associated effect of an animation": the timing of the new effect, or NULL for none. The easing of the timing is not owned and must outlive the animation.
 * @return GTEXT_ANIM_OK; GTEXT_ANIM_TYPE_ERROR (the timing is invalid); GTEXT_ANIM_INVALID.
 */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_set_effect(GTEXT_Anim_Animation * animation, const GTEXT_Anim_Effect_Timing * timing, GTEXT_Anim_Time now);

/**
 * @brief `effect.updateTiming()`: the delta update of timing.h on the animation's effect, then "update an animation's finished state" (did seek false, notify false).
 * @return GTEXT_ANIM_OK; GTEXT_ANIM_TYPE_ERROR (nothing changed); GTEXT_ANIM_INVALID (no effect).
 */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_update_effect_timing(GTEXT_Anim_Animation * animation, const GTEXT_Anim_Optional_Timing * input, GTEXT_Anim_Time now);

/** @brief The keyframe effect the animation holds (gtext_anim_animation_set_effect_object()), or NULL: an effect that is only its timing (gtext_anim_animation_set_effect()) is not an object. */
GTEXT_API GTEXT_Anim_Effect * gtext_anim_animation_effect(const GTEXT_Anim_Animation * animation);

/**
 * @brief The timing of the associated effect, as the animation holds it (its easing pointer is the one given to it). @return GTEXT_ANIM_OK; GTEXT_ANIM_INVALID (no effect).
 */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_get_timing(const GTEXT_Anim_Animation * animation, GTEXT_Anim_Effect_Timing * out);

/**
 * @brief `animation.effect = effect` ("Setting the associated effect of an animation") with a keyframe effect object: the animation's effect is `effect` (NULL for none); an effect that is the effect of
 * another animation leaves that animation first ("If new effect is not null and if new effect is the associated effect of another previous animation ... set the associated effect of previous animation to null"),
 * and the finished state is updated. The timing of the effect is the animation's from then on, and the effect's again when it leaves.
 * @return GTEXT_ANIM_OK; GTEXT_ANIM_NOT_SUPPORTED (the old or the new effect is the view of a CSS animation or transition: the replacement of what the style owns is not built); GTEXT_ANIM_INVALID; GTEXT_ANIM_OOM
 * (nothing changed).
 */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_set_effect_object(GTEXT_Anim_Animation * animation, GTEXT_Anim_Effect * effect, GTEXT_Anim_Time now);

/**
 * @brief The current time the animation had when script last made it idle (`cancel()`, or the loss of its timeline while it played), which is the moment "the active time of the animation at the moment it
 * was canceled" of CSS Animations 2 and CSS Transitions 2 (Event dispatch) is measured at: the frame that sees the animation idle no longer has a current time to read.
 * @return false when script has not made it idle (nothing is written); true with the time in `out`.
 */
GTEXT_API bool gtext_anim_animation_idle_from(const GTEXT_Anim_Animation * animation, GTEXT_Anim_Time * out);

/** @brief The state at a time. */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_state(const GTEXT_Anim_Animation * animation, GTEXT_Anim_Time now, GTEXT_Anim_Animation_State * out);

/** @brief `currentTime = seek` ("set the current time"). @return GTEXT_ANIM_OK; GTEXT_ANIM_TYPE_ERROR (an unresolved time when the current time is resolved). */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_set_current_time(GTEXT_Anim_Animation * animation, GTEXT_Anim_Time seek, GTEXT_Anim_Time now);

/** @brief `startTime = start` ("set the start time"). */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_set_start_time(GTEXT_Anim_Animation * animation, GTEXT_Anim_Time start, GTEXT_Anim_Time now);

/** @brief `play()` ("play an animation" with auto-rewind). @return GTEXT_ANIM_OK; GTEXT_ANIM_INVALID_STATE (a negative rate and an infinite effect end; nothing changed). */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_play(GTEXT_Anim_Animation * animation, GTEXT_Anim_Time now);

/**
 * @brief "Play an animation" with the auto-rewind flag false: what `animation-play-state: running` does to an animation that was paused by the property (CSS Animations 2, "Animations"), and what
 * "seamlessly update the playback rate" does with an animation that runs. @return GTEXT_ANIM_OK; GTEXT_ANIM_INVALID_STATE (nothing changed).
 */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_play_from(GTEXT_Anim_Animation * animation, GTEXT_Anim_Time now);

/** @brief The state of an animation that something else held until now (gtext_anim_animation_restore()). */
typedef struct {
  GTEXT_Anim_Time hold_time;            ///< The hold time.
  GTEXT_Anim_Time start_time;           ///< The start time.
  bool pending_play;                    ///< A play task is waiting.
  bool pending_pause;                   ///< A pause task is waiting (not with a play task).
} GTEXT_Anim_Restore;

/**
 * @brief Put an animation in a state it has been in elsewhere: its hold time, start time and pending task are those given (the ready promise is pending, in a new generation, when a task is), then "update an
 * animation's finished state" runs (did seek false, notify false). For an owner that kept its own timing state and gives it to the model (the CSS animations of a document when script first touches one).
 */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_restore(GTEXT_Anim_Animation * animation, const GTEXT_Anim_Restore * state, GTEXT_Anim_Time now);

/**
 * @brief "Pause an animation" as `animation-play-state: paused` does it (CSS Animations 2, "The animation-play-state property"): the same procedure as gtext_anim_animation_pause(), which script's
 * call is not distinguished from only by what it records (the call of script makes the animation ignore the property from then on, this one does not).
 */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_css_pause(GTEXT_Anim_Animation * animation, GTEXT_Anim_Time now);

/**
 * @brief Reserve the room for the notes and events of the calls that follow, so that an owner that must not fail after a point can ask for it before. @return GTEXT_ANIM_OK; GTEXT_ANIM_OOM.
 */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_reserve(GTEXT_Anim_Animation * animation);

/**
 * @brief Reserve the room for the notes and events of `calls` calls that follow one another (each call reserves the room for its own, and an owner that makes two calls and must not fail at the second
 * reserves for both: a frame runs a pending task and then asks whether the animation finished).
 * @param calls How many calls, at most 1,024. @return GTEXT_ANIM_OK; GTEXT_ANIM_INVALID; GTEXT_ANIM_OOM.
 */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_reserve_calls(GTEXT_Anim_Animation * animation, size_t calls);

/** @brief `pause()` ("pause an animation"). @return GTEXT_ANIM_OK; GTEXT_ANIM_INVALID_STATE (an unresolved current time, a negative rate and an infinite effect end; nothing changed). */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_pause(GTEXT_Anim_Animation * animation, GTEXT_Anim_Time now);

/** @brief `finish()` ("finish an animation"). @return GTEXT_ANIM_OK; GTEXT_ANIM_INVALID_STATE (an effective rate of 0, or positive with an infinite effect end; nothing changed). */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_finish(GTEXT_Anim_Animation * animation, GTEXT_Anim_Time now);

/** @brief `cancel()` ("cancel an animation"). */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_cancel(GTEXT_Anim_Animation * animation, GTEXT_Anim_Time now);

/** @brief `reverse()` ("reverse an animation"). @return GTEXT_ANIM_OK; GTEXT_ANIM_INVALID_STATE (no active timeline, or the play throws; nothing changed). */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_reverse(GTEXT_Anim_Animation * animation, GTEXT_Anim_Time now);

/** @brief `playbackRate = rate` ("set the playback rate"). @return GTEXT_ANIM_OK; GTEXT_ANIM_TYPE_ERROR (not a finite number). */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_set_playback_rate(GTEXT_Anim_Animation * animation, double rate, GTEXT_Anim_Time now);

/** @brief `updatePlaybackRate(rate)` ("seamlessly update the playback rate"). @return GTEXT_ANIM_OK; GTEXT_ANIM_TYPE_ERROR (not a finite number); GTEXT_ANIM_INVALID_STATE (the play it may do throws; the pending rate is set). */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_update_playback_rate(GTEXT_Anim_Animation * animation, double rate, GTEXT_Anim_Time now);

/** @brief `persist()`: the replace state becomes persisted. */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_persist(GTEXT_Anim_Animation * animation);

/**
 * @brief "Removing replaced animations" for one animation whose other conditions the caller has decided (the effect has a target and every property of it is overridden by a replaceable animation
 * of higher composite order): if the animation is itself replaceable (finished, not removed, a monotonically increasing timeline, an effect that is in effect) its replace state becomes removed
 * and a `remove` event is owed.
 * @param removed Receives whether it was removed; may be NULL.
 */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_remove_replaced(GTEXT_Anim_Animation * animation, GTEXT_Anim_Time now, bool * removed);

/**
 * @brief The pending play or pause task, if there is one and the timeline is active: "as soon as the animation is ready", with `now` the time the animation became ready at. A no-op for an
 * animation with no pending task or an inactive timeline (the task waits).
 */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_run_pending(GTEXT_Anim_Animation * animation, GTEXT_Anim_Time now);

/** @brief A microtask checkpoint: the finish notification steps that were queued run (the finished promise is settled and a `finish` event owed if the animation is still finished). */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_checkpoint(GTEXT_Anim_Animation * animation, GTEXT_Anim_Time now);

/** @brief The step of "update animations and send events" that runs "update an animation's finished state" for the animation (did seek false, notify false). */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_update_finished(GTEXT_Anim_Animation * animation, GTEXT_Anim_Time now);

/** @brief How many promise settlements are owed. NULL is 0. */
GTEXT_API size_t gtext_anim_animation_note_count(const GTEXT_Anim_Animation * animation);

/** @brief Note `index` of those owed. @return false past the end. */
GTEXT_API bool gtext_anim_animation_note_at(const GTEXT_Anim_Animation * animation, size_t index, GTEXT_Anim_Note * out);

/** @brief The settlements are done: forget them. */
GTEXT_API void gtext_anim_animation_notes_clear(GTEXT_Anim_Animation * animation);

/**
 * @brief Move the playback events the animation owes (`finish`, `cancel`, `remove`) to the end of `events`, in the order they were queued, and forget them. Each has the animation's own `current_time` and
 * `timeline_time` (an unresolved one is `null`), the scheduled event time ("an unresolved time value" for an animation with no document timeline: the host dispatches it at its next task), and
 * `animation` as the id the caller gives. The `element` is NULL and the strings are empty. All or nothing.
 * @param id The value of the `animation` member of each event. @return GTEXT_ANIM_OK; GTEXT_ANIM_INVALID; GTEXT_ANIM_OOM (nothing moved).
 */
GTEXT_API GTEXT_Anim_Status gtext_anim_animation_take_events(GTEXT_Anim_Animation * animation, uint64_t id, GTEXT_Anim_Events * events);

/** @brief How many playback events are owed. NULL is 0. */
GTEXT_API size_t gtext_anim_animation_event_count(const GTEXT_Anim_Animation * animation);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GTEXT_ANIMATION_ANIMATION_H
