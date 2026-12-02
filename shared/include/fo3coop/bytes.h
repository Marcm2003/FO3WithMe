#pragma once
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace fo3coop {

static_assert(std::endian::native == std::endian::little, "the wire format is little-endian, like every target");

// Appends little-endian fields to a growing buffer.
class ByteWriter {
public:
  void u8(uint8_t v) { buf_.push_back(v); }
  void u16(uint16_t v) { raw(&v, sizeof v); }
  void u32(uint32_t v) { raw(&v, sizeof v); }
  void u64(uint64_t v) { raw(&v, sizeof v); }
  void f32(float v) { raw(&v, sizeof v); }
  void boolean(bool v) { u8(v ? 1 : 0); }
  // u16 length + bytes. Callers keep their own (much smaller) limits; this only guards the prefix.
  void str(std::string_view s) {
    const auto n = static_cast<uint16_t>(std::min<size_t>(s.size(), 0xFFFF));
    u16(n);
    raw(s.data(), n);
  }
  // u32 length + bytes.
  void blob(const uint8_t* p, size_t n) {
    u32(static_cast<uint32_t>(n));
    raw(p, n);
  }
  void blob(const std::vector<uint8_t>& v) { blob(v.data(), v.size()); }
  void raw(const void* p, size_t n) {
    const auto* b = static_cast<const uint8_t*>(p);
    buf_.insert(buf_.end(), b, b + n);
  }

  size_t size() const { return buf_.size(); }
  const std::vector<uint8_t>& data() const { return buf_; }
  std::vector<uint8_t> take() { return std::move(buf_); }

private:
  std::vector<uint8_t> buf_;
};

// Reads what ByteWriter wrote. Every read is bounds-checked; the first failure latches, so a
// decoder can read every field and check ok()/done() once at the end.
class ByteReader {
public:
  ByteReader(const uint8_t* p, size_t n) : p_(p), n_(n) {}
  explicit ByteReader(const std::vector<uint8_t>& v) : ByteReader(v.data(), v.size()) {}

  bool u8(uint8_t& v) { return raw(&v, 1); }
  bool u16(uint16_t& v) { return raw(&v, sizeof v); }
  bool u32(uint32_t& v) { return raw(&v, sizeof v); }
  bool u64(uint64_t& v) { return raw(&v, sizeof v); }
  // NaN and infinities never come from a healthy peer; refusing them keeps them out of game memory.
  bool f32(float& v) { return raw(&v, sizeof v) && (std::isfinite(v) || fail()); }
  bool boolean(bool& v) {
    uint8_t b = 0;
    if (!u8(b)) return false;
    if (b > 1) return fail();
    v = b != 0;
    return true;
  }
  bool str(std::string& s, size_t maxLen) {
    uint16_t n = 0;
    if (!u16(n)) return false;
    if (n > maxLen || n > remaining()) return fail();
    s.assign(reinterpret_cast<const char*>(p_ + at_), n);
    at_ += n;
    return true;
  }
  bool blob(std::vector<uint8_t>& v, size_t maxLen) {
    uint32_t n = 0;
    if (!u32(n)) return false;
    if (n > maxLen || n > remaining()) return fail();
    v.assign(p_ + at_, p_ + at_ + n);
    at_ += n;
    return true;
  }
  bool raw(void* out, size_t n) {
    if (failed_ || n > remaining()) return fail();
    std::memcpy(out, p_ + at_, n);
    at_ += n;
    return true;
  }

  size_t remaining() const { return n_ - at_; }
  bool ok() const { return !failed_; }
  // Everything read and nothing left over: a message with trailing bytes is malformed too.
  bool done() const { return !failed_ && at_ == n_; }

private:
  bool fail() {
    failed_ = true;
    return false;
  }

  const uint8_t* p_;
  size_t n_;
  size_t at_ = 0;
  bool failed_ = false;
};

}  // namespace fo3coop
