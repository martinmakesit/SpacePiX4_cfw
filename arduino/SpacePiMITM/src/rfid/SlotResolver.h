// Works out which spool is in which slot from what each reader saw.
// Plain C++, host-tested.
//
// The two middle readers sit between spools, so a reader can pick up a
// neighbour's tag as well as its own (and Bambu spools carry a tag on both
// sides). Hardware is the first defence (one reader's field on at a time,
// a ferrite/copper shield behind each antenna, reduced RF power). This is the
// second: each cycle every reader reports the spools it saw, and
//
//   1. a spool that only one reader saw goes to that reader;
//   2. a reader that saw exactly one spool gets it (unless another reader
//      also saw only that spool);
//   3. on a tie, a slot keeps the spool it already had;
//   each claimed spool is struck off the other readers' lists and the rules
//   run again. A slot still ambiguous after that is flagged as a conflict
//   and holds its last answer instead of guessing.
//
// On top of that a slot only changes after `confirm` cycles in a row and
// only empties after `release` cycles of seeing nothing, so a tag that
// drops out for a moment (spool rotating, reader hiccup) doesn't flicker.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace spx {

template <int kSlots, int kMaxSeen = 2>
class SlotResolver {
 public:
  struct Seen {
    int n = 0;
    uint64_t id[kMaxSeen] = {};
  };

  struct Slot {
    uint64_t id = 0;         // 0 = empty
    bool conflict = false;   // ambiguous this cycle; id kept from before
    uint64_t pending = 0;    // candidate waiting for confirmation
    int pendingCount = 0;
    int misses = 0;
  };

  SlotResolver(int confirm = 2, int release = 3) : confirm_(confirm), release_(release) {}

  // seen[r] = distinct spool ids reader r saw this cycle (0 is not a valid id).
  void update(const Seen seen[kSlots]) {
    uint64_t assigned[kSlots] = {};
    bool done[kSlots] = {};
    bool conflict[kSlots] = {};
    uint64_t cand[kSlots][kMaxSeen];
    int nc[kSlots];
    for (int r = 0; r < kSlots; ++r) {
      nc[r] = 0;
      for (int k = 0; k < seen[r].n && k < kMaxSeen; ++k)
        if (seen[r].id[k] && !has(cand[r], nc[r], seen[r].id[k])) cand[r][nc[r]++] = seen[r].id[k];
      if (!nc[r]) done[r] = true;  // empty
    }

    // Each pass tries the strongest rule first and starts over after any
    // assignment, so the result doesn't depend on reader order.
    for (;;) {
      int r = -1;
      uint64_t pick = 0;
      // 1. A spool only one reader saw belongs to that reader.
      for (int i = 0; i < kSlots && !pick; ++i)
        for (int k = 0; !done[i] && k < nc[i] && !pick; ++k)
          if (readersWith(cand, nc, done, cand[i][k]) == 1) r = i, pick = cand[i][k];
      // 2. A reader that saw just one spool gets it, unless another reader
      //    also saw only that spool (then it's a genuine tie).
      for (int i = 0; i < kSlots && !pick; ++i)
        if (!done[i] && nc[i] == 1 && singletonReadersWith(cand, nc, done, cand[i][0]) == 1) r = i, pick = cand[i][0];
      // 3. Ties: a slot keeps the spool it already had.
      for (int i = 0; i < kSlots && !pick; ++i)
        if (!done[i] && slots_[i].id && has(cand[i], nc[i], slots_[i].id)) r = i, pick = slots_[i].id;
      if (!pick) break;
      assigned[r] = pick;
      done[r] = true;
      for (int o = 0; o < kSlots; ++o)
        if (!done[o]) {
          remove(cand[o], nc[o], pick);
          if (!nc[o]) done[o] = true;
        }
    }
    for (int r = 0; r < kSlots; ++r)
      if (!done[r]) conflict[r] = true;  // still ambiguous: hold, don't guess

    for (int r = 0; r < kSlots; ++r) apply(slots_[r], assigned[r], conflict[r]);
  }

  const Slot& slot(int r) const { return slots_[r]; }

 private:
  static bool has(const uint64_t* a, int n, uint64_t v) {
    for (int i = 0; i < n; ++i)
      if (a[i] == v) return true;
    return false;
  }
  static void remove(uint64_t* a, int& n, uint64_t v) {
    for (int i = 0; i < n; ++i)
      if (a[i] == v) {
        a[i] = a[--n];
        return;
      }
  }
  static int singletonReadersWith(const uint64_t (*cand)[kMaxSeen], const int* nc, const bool* done, uint64_t v) {
    int c = 0;
    for (int r = 0; r < kSlots; ++r)
      if (!done[r] && nc[r] == 1 && cand[r][0] == v) ++c;
    return c;
  }
  static int readersWith(const uint64_t (*cand)[kMaxSeen], const int* nc, const bool* done, uint64_t v) {
    int c = 0;
    for (int r = 0; r < kSlots; ++r)
      if (!done[r] && has(cand[r], nc[r], v)) ++c;
    return c;
  }

  void apply(Slot& s, uint64_t id, bool conflict) {
    s.conflict = conflict;
    if (conflict) return;  // hold everything until it clears up
    if (!id) {
      s.pending = 0;
      s.pendingCount = 0;
      if (s.id && ++s.misses >= release_) {
        s.id = 0;
        s.misses = 0;
      }
      return;
    }
    s.misses = 0;
    if (id == s.id) {
      s.pending = 0;
      s.pendingCount = 0;
      return;
    }
    if (id != s.pending) {
      s.pending = id;
      s.pendingCount = 0;
    }
    if (++s.pendingCount >= confirm_) {
      s.id = id;
      s.pending = 0;
      s.pendingCount = 0;
    }
  }

  int confirm_, release_;
  Slot slots_[kSlots];
};

}  // namespace spx
