#pragma once

#include "kit/list_browser.hpp"

#include <deque>
#include <string>
#include <utility>

namespace layerc::editor::kit {

// Keep the key with the FLTK row, including across a sort. Labels can be
// identical, and clearing and rebuilding an unchanged list is not a new key.
class KeyedListBrowser final : public ListBrowser {
public:
  using ListBrowser::ListBrowser;

  void clear() {
    ListBrowser::clear();
    keys_.clear();
  }
  void add_row(const std::string &label, std::string key) {
    auto &stored = keys_.emplace_back(std::move(key));
    ListBrowser::add(label.c_str(), &stored);
  }
  [[nodiscard]] std::string row_key(int row) const override {
    const auto *key = static_cast<const std::string *>(data(row));
    return key ? *key : std::string{};
  }

private:
  using ListBrowser::add;
  std::deque<std::string> keys_;
};

} // namespace layerc::editor::kit
