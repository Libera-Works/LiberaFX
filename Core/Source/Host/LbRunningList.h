#pragma once
#include <cstddef>
#include <utility>
#include <vector>

// #376: the running instances of a group, oldest first and one after the other in memory. The oldest usually ends first, so
// erase closes the gap from the nearer end: with thousands of instances each end moved all the others before.
namespace liberafx::spawnable_host_detail {
template <class T> class RunningList final {
public:
  auto begin() noexcept -> T * { return items_.data() + first_; }
  auto begin() const noexcept -> const T * { return items_.data() + first_; }
  auto end() noexcept -> T * { return items_.data() + items_.size(); }
  auto end() const noexcept -> const T * { return items_.data() + items_.size(); }
  auto size() const noexcept -> std::size_t { return items_.size() - first_; }
  auto empty() const noexcept -> bool { return size() == 0; }
  auto capacity() const noexcept -> std::size_t { return items_.capacity(); }
  auto operator[](std::size_t index) noexcept -> T & { return items_[first_ + index]; }
  void reserve(std::size_t count) { items_.reserve(count); }
  void clear() noexcept {
    items_.clear();
    first_ = 0;
  }
  void push_back(T &&item) {
    // The free places at the front are used again before the list grows; a long list waits until that pays.
    if (items_.size() == items_.capacity() && first_ != 0 && (items_.capacity() <= 32 || first_ >= items_.capacity() / 4)) {
      items_.erase(items_.begin(), items_.begin() + static_cast<std::ptrdiff_t>(first_));
      first_ = 0;
    }
    items_.push_back(std::move(item));
  }
  void pop_back() noexcept {
    items_.pop_back();
    if (empty()) clear();
  }
  void erase(T *at) noexcept {
    if (at - begin() < end() - at - 1) {
      for (; at != begin(); --at) *at = std::move(*(at - 1));
      *at = T{};
      ++first_;
      return;
    }
    for (; at + 1 != end(); ++at) *at = std::move(*(at + 1));
    pop_back();
  }

private:
  std::vector<T> items_;
  std::size_t first_ = 0;
};
} // namespace liberafx::spawnable_host_detail
