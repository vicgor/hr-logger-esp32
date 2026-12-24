#include <unity.h>
#include "event_model.h"

using namespace hrlog;

void setUp() {}
void tearDown() {}

namespace {
void acceptance_sequence() {
  EventModel model;
  EventRequest request{};
  TEST_ASSERT_TRUE(model.activity() == EventKind::None);
  TEST_ASSERT_FALSE(model.begin(EventKind::None, 0, request));
  TEST_ASSERT_FALSE(model.begin(static_cast<EventKind>(255), 0, request));
  const EventKind kinds[] = {EventKind::Rest, EventKind::Walk, EventKind::Adjust,
                             EventKind::Artifact, EventKind::Walk};
  const char* names[] = {"REST", "WALK", "ADJUST", "ARTIFACT", "WALK"};
  for (unsigned i = 0; i < 5; ++i) {
    const auto before = model.activity();
    const uint64_t t = 0x100000000ULL + i * 500;
    TEST_ASSERT_TRUE(model.begin(kinds[i], t, request));
    TEST_ASSERT_EQUAL_STRING(names[i], event_name(request.kind));
    TEST_ASSERT_TRUE(request.seq == i + 1 && request.contact_ms == t);
    TEST_ASSERT_TRUE(model.activity() == before && model.saved() == i);
    TEST_ASSERT_TRUE(model.finish(request.attempt, EventResult::Synced));
    TEST_ASSERT_TRUE(model.activity() == (i == 0 ? EventKind::Rest : EventKind::Walk));
    TEST_ASSERT_TRUE(model.last_saved().kind == kinds[i] && model.last_saved().contact_ms == t);
  }
  TEST_ASSERT_TRUE(model.saved() == 5 && model.failed() == 0);
}

void delayed_success() {
  EventModel model;
  EventRequest request{};
  TEST_ASSERT_TRUE(model.begin(EventKind::Move, 0, request));
  const auto id = request.attempt;
  TEST_ASSERT_FALSE(model.begin(EventKind::Rest, 5000, request));
  TEST_ASSERT_TRUE(model.pending() && !model.saved() && !model.failed());
  TEST_ASSERT_TRUE(model.finish(id, EventResult::Synced));
  TEST_ASSERT_FALSE(model.finish(id, EventResult::Rejected));
  TEST_ASSERT_TRUE(model.activity() == EventKind::Move);
  TEST_ASSERT_TRUE(model.saved() == 1 && model.failed() == 0);
}

void rejection_and_retry() {
  EventModel model;
  EventRequest first{}, next{};
  TEST_ASSERT_TRUE(model.begin(EventKind::Walk, 100, first));
  TEST_ASSERT_TRUE(model.finish(first.attempt, EventResult::Rejected));
  TEST_ASSERT_FALSE(model.blocked());
  TEST_ASSERT_TRUE(model.begin(EventKind::Adjust, 500, next));
  TEST_ASSERT_TRUE(next.seq == 1 && next.attempt != first.attempt);
  TEST_ASSERT_FALSE(model.finish(first.attempt, EventResult::Synced));
  TEST_ASSERT_TRUE(model.pending());
  TEST_ASSERT_TRUE(model.finish(next.attempt, EventResult::Synced));
  TEST_ASSERT_TRUE(model.activity() == EventKind::None);
  TEST_ASSERT_TRUE(model.saved() == 1 && model.failed() == 1);
}

void delayed_rejection_preserves_history() {
  EventModel model;
  EventRequest request{};
  TEST_ASSERT_TRUE(model.begin(EventKind::Move, 100, request));
  TEST_ASSERT_EQUAL_STRING("MOVE", event_name(request.kind));
  TEST_ASSERT_TRUE(model.finish(request.attempt, EventResult::Synced));
  TEST_ASSERT_TRUE(model.begin(EventKind::Rest, 500, request));
  const auto id = request.attempt;
  TEST_ASSERT_FALSE(model.begin(EventKind::Walk, 4000, request));
  TEST_ASSERT_TRUE(model.pending() && model.saved() == 1 && model.failed() == 0);
  TEST_ASSERT_TRUE(model.finish(id, EventResult::Rejected));
  TEST_ASSERT_FALSE(model.finish(id, EventResult::Rejected));
  TEST_ASSERT_TRUE(model.saved() == 1 && model.failed() == 1);
  TEST_ASSERT_TRUE(model.activity() == EventKind::Move);
  const auto last = model.last_saved();
  TEST_ASSERT_TRUE(last.kind == EventKind::Move && last.contact_ms == 100 && last.seq == 1);
  TEST_ASSERT_TRUE(model.begin(EventKind::Walk, 4500, request));
  TEST_ASSERT_TRUE(request.seq == 2 && request.attempt != id);
  TEST_ASSERT_FALSE(model.finish(id, EventResult::Synced));
  TEST_ASSERT_TRUE(model.finish(request.attempt, EventResult::Synced));
  TEST_ASSERT_TRUE(model.saved() == 2 && model.failed() == 1);
  TEST_ASSERT_TRUE(model.activity() == EventKind::Walk);
}

void unknown_result_blocks_session() {
  EventModel model;
  EventRequest request{};
  TEST_ASSERT_TRUE(model.begin(EventKind::Walk, 100, request));
  TEST_ASSERT_TRUE(model.finish(request.attempt, static_cast<EventResult>(255)));
  TEST_ASSERT_TRUE(model.blocked());
  TEST_ASSERT_FALSE(model.pending());
  TEST_ASSERT_TRUE(model.failed() == 1);
  TEST_ASSERT_TRUE(model.saved() == 0);
  TEST_ASSERT_TRUE(model.activity() == EventKind::None);
  TEST_ASSERT_FALSE(model.begin(EventKind::Rest, 500, request));
}

void uncertain_write() {
  EventModel model;
  EventRequest request{};
  for (int i = 0; i < 3; ++i) {
    TEST_ASSERT_TRUE(model.begin(EventKind::Move, i * 500, request));
    TEST_ASSERT_TRUE(model.finish(request.attempt, EventResult::Synced));
  }
  TEST_ASSERT_TRUE(model.begin(EventKind::Rest, 1500, request));
  TEST_ASSERT_FALSE(model.begin(EventKind::Walk, 5000, request));
  TEST_ASSERT_TRUE(model.finish(request.attempt, EventResult::Uncertain));
  TEST_ASSERT_FALSE(model.finish(request.attempt, EventResult::Synced));
  TEST_ASSERT_TRUE(model.blocked() && !model.pending());
  TEST_ASSERT_FALSE(model.begin(EventKind::Walk, 6000, request));
  TEST_ASSERT_TRUE(model.activity() == EventKind::Move && model.last_saved().seq == 3);
  TEST_ASSERT_TRUE(model.saved() == 3 && model.failed() == 1);
}
}  // namespace

int main() {
  UNITY_BEGIN();
  RUN_TEST(acceptance_sequence);
  RUN_TEST(delayed_success);
  RUN_TEST(rejection_and_retry);
  RUN_TEST(delayed_rejection_preserves_history);
  RUN_TEST(unknown_result_blocks_session);
  RUN_TEST(uncertain_write);
  return UNITY_END();
}
