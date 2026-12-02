#pragma once
#include <cstdint>
#include <deque>
#include <vector>

namespace fo3coop::server {

struct LoggedEvent {
  uint64_t seq = 0;
  uint8_t origin = 0;
  uint16_t kind = 0;
  std::vector<uint8_t> payload;
};

// The ordered world events since the newest snapshot. A guest that loads a snapshot taken at
// `seq` replays everything after it. Bounded: when full, the oldest go, and covers() says so.
class EventLog {
public:
  explicit EventLog(size_t maxBytes = 32u << 20) : maxBytes_(maxBytes) {}

  uint64_t append(uint8_t origin, uint16_t kind, std::vector<uint8_t> payload);
  uint64_t lastSeq() const { return next_ - 1; }
  // Every event after `seq` is still here (so a snapshot at `seq` can be caught up).
  bool covers(uint64_t seq) const { return seq >= droppedThrough_ && seq <= lastSeq(); }
  std::vector<const LoggedEvent*> after(uint64_t seq) const;
  // Drop events up to and including `seq`: nobody will ever need them again.
  void trimThrough(uint64_t seq);
  // A new world: forget everything and start numbering again.
  void reset();

  size_t count() const { return events_.size(); }
  size_t bytes() const { return bytes_; }

private:
  std::deque<LoggedEvent> events_;
  uint64_t next_ = 1;
  uint64_t droppedThrough_ = 0;
  size_t bytes_ = 0;
  size_t maxBytes_;
};

}  // namespace fo3coop::server
