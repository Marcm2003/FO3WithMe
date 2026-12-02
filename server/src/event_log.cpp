#include "event_log.h"

#include <algorithm>

namespace fo3coop::server {

namespace {
constexpr size_t kOverhead = 16;  // per-event bookkeeping, so a flood of empty events still counts
}

uint64_t EventLog::append(uint8_t origin, uint16_t kind, std::vector<uint8_t> payload) {
  const uint64_t seq = next_++;
  bytes_ += payload.size() + kOverhead;
  events_.push_back({seq, origin, kind, std::move(payload)});
  while (bytes_ > maxBytes_ && events_.size() > 1) {
    bytes_ -= events_.front().payload.size() + kOverhead;
    droppedThrough_ = events_.front().seq;
    events_.pop_front();
  }
  return seq;
}

std::vector<const LoggedEvent*> EventLog::after(uint64_t seq) const {
  std::vector<const LoggedEvent*> out;
  for (const auto& e : events_)
    if (e.seq > seq) out.push_back(&e);
  return out;
}

void EventLog::trimThrough(uint64_t seq) {
  while (!events_.empty() && events_.front().seq <= seq) {
    bytes_ -= events_.front().payload.size() + kOverhead;
    events_.pop_front();
  }
  if (seq > droppedThrough_) droppedThrough_ = std::min(seq, lastSeq());
}

void EventLog::reset() {
  events_.clear();
  next_ = 1;
  droppedThrough_ = 0;
  bytes_ = 0;
}

}  // namespace fo3coop::server
