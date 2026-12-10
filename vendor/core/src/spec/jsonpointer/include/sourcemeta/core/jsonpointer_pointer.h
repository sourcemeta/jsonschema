#ifndef SOURCEMETA_CORE_JSONPOINTER_POINTER_H_
#define SOURCEMETA_CORE_JSONPOINTER_POINTER_H_

#include <sourcemeta/core/json.h>
#include <sourcemeta/core/jsonpointer_token.h>
#include <sourcemeta/core/preprocessor.h>

#include <algorithm>        // std::move, std::equal, std::copy
#include <cassert>          // assert
#include <cstddef>          // std::size_t
#include <functional>       // std::reference_wrapper
#include <initializer_list> // std::initializer_list
#include <iterator>         // std::advance, std::back_inserter, std::next
#include <optional>         // std::optional, std::nullopt
#include <ranges>           // std::ranges::subrange
#include <type_traits>      // std::is_same_v, std::decay_t
#include <utility>          // std::move, std::forward
#include <vector>           // std::vector

namespace sourcemeta::core {

/// @ingroup jsonpointer
/// A sequence of reference tokens that identifies a location within a JSON
/// document.
template <typename PropertyT, typename Hash> class GenericPointer {
public:
  /// A single reference token within this pointer
  using Token = GenericToken<PropertyT, Hash>;
  /// The JSON value type used for serialisation
  using Value = Token::Value;
  /// The underlying sequence container of tokens
  using Container = std::vector<Token>;

  /// This constructor creates an empty JSON Pointer. For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// const sourcemeta::core::Pointer pointer;
  /// assert(pointer.empty());
  /// ```
  GenericPointer() noexcept : data_{} {
  }

  /// This constructor is the preferred way of creating a pointer.
  /// For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// // Equivalent to /foo/bar/1
  /// const sourcemeta::core::Pointer pointer{"foo", "bar", 1};
  /// assert(pointer.size() == 3);
  /// ```
  GenericPointer(std::initializer_list<Token> tokens)
      : data_{std::move(tokens)} {
  }

  // Member types
  using value_type = Container::value_type;
  using allocator_type = Container::allocator_type;
  using size_type = Container::size_type;
  using difference_type = Container::difference_type;
  using reference = Container::reference;
  using const_reference = Container::const_reference;
  using pointer = Container::pointer;
  using const_pointer = Container::const_pointer;
  using iterator = Container::iterator;
  using const_iterator = Container::const_iterator;
  using reverse_iterator = Container::reverse_iterator;
  using const_reverse_iterator = Container::const_reverse_iterator;

  /// Get a mutable begin iterator on the pointer
  auto begin() noexcept -> iterator {
    return this->data_.begin();
  }

  /// Get a mutable end iterator on the pointer
  auto end() noexcept -> iterator {
    return this->data_.end();
  }

  /// Get a constant begin iterator on the pointer
  [[nodiscard]] auto begin() const noexcept -> const_iterator {
    return this->data_.begin();
  }

  /// Get a constant end iterator on the pointer
  [[nodiscard]] auto end() const noexcept -> const_iterator {
    return this->data_.end();
  }

  /// Get a constant begin iterator on the pointer
  [[nodiscard]] auto cbegin() const noexcept -> const_iterator {
    return this->data_.cbegin();
  }

  /// Get a constant end iterator on the pointer
  [[nodiscard]] auto cend() const noexcept -> const_iterator {
    return this->data_.cend();
  }

  /// Get a mutable reverse begin iterator on the pointer
  auto rbegin() noexcept -> reverse_iterator {
    return this->data_.rbegin();
  }

  /// Get a mutable reverse end iterator on the pointer
  auto rend() noexcept -> reverse_iterator {
    return this->data_.rend();
  }

  /// Get a constant reverse begin iterator on the pointer
  [[nodiscard]] auto rbegin() const noexcept -> const_reverse_iterator {
    return this->data_.rbegin();
  }

  /// Get a constant reverse end iterator on the pointer
  [[nodiscard]] auto rend() const noexcept -> const_reverse_iterator {
    return this->data_.rend();
  }

  /// Get a constant reverse begin iterator on the pointer
  [[nodiscard]] auto crbegin() const noexcept -> const_reverse_iterator {
    return this->data_.crbegin();
  }

  /// Get a constant reverse end iterator on the pointer
  [[nodiscard]] auto crend() const noexcept -> const_reverse_iterator {
    return this->data_.crend();
  }

  /// Access a token in a JSON Pointer at a given index.
  /// For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// const sourcemeta::core::Pointer pointer{"foo", "bar", 1};
  /// assert(pointer.at(1).is_property());
  /// assert(pointer.at(1).to_property() == "bar");
  /// ```
  [[nodiscard]] auto at(const size_type index) const -> const_reference {
    assert(this->size() > index);
    return this->data_[index];
  }

  /// Access the last token in a JSON Pointer
  /// For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// const sourcemeta::core::Pointer pointer{"foo", "bar", 1};
  /// assert(pointer.back().is_property());
  /// assert(pointer.back().to_property() == "bar");
  /// ```
  [[nodiscard]] SOURCEMETA_FORCEINLINE auto back() const -> const_reference {
    assert(!this->empty());
    return this->data_.back();
  }

  /// Get the number of tokens in a JSON Pointer.
  /// For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// const sourcemeta::core::Pointer pointer{"foo", "bar"};
  /// assert(pointer.size() == 2);
  /// ```
  [[nodiscard]] SOURCEMETA_FORCEINLINE auto size() const noexcept -> size_type {
    return this->data_.size();
  }

  /// Check if a JSON Pointer is the empty pointer.
  /// For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// const sourcemeta::core::Pointer empty_pointer;
  /// const sourcemeta::core::Pointer non_empty_pointer{"foo", "bar"};
  /// assert(empty_pointer.empty());
  /// assert(!non_empty_pointer.empty());
  /// ```
  [[nodiscard]] SOURCEMETA_FORCEINLINE auto empty() const noexcept -> bool {
    return this->data_.empty();
  }

  /// Emplace a token into the back of a JSON Pointer.
  /// For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// sourcemeta::core::Pointer pointer;
  /// assert(pointer.empty());
  /// auto &token{pointer.emplace_back("foo")};
  /// assert(!pointer.empty());
  /// assert(token.is_property());
  /// ```
  template <class... Args>
  SOURCEMETA_FORCEINLINE auto emplace_back(Args &&...args) -> reference {
    return this->data_.emplace_back(std::forward<Args>(args)...);
  }

  /// Reserve capacity for a JSON Pointer. For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  ///
  /// sourcemeta::core::Pointer pointer;
  /// pointer.reserve(1024);
  /// ```
  auto reserve(const Container::size_type capacity) -> void {
    this->data_.reserve(capacity);
  }

  /// Push a copy of a JSON Pointer into the back of a JSON Pointer.
  /// For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// sourcemeta::core::Pointer pointer{"foo"};
  /// const sourcemeta::core::Pointer other{"bar", "baz"};
  /// pointer.push_back(other);
  /// assert(pointer.size() == 3);
  ///
  /// assert(pointer.at(0).is_property());
  /// assert(pointer.at(1).is_property());
  /// assert(pointer.at(2).is_property());
  ///
  /// assert(pointer.at(0).to_property() == "foo");
  /// assert(pointer.at(1).to_property() == "bar");
  /// assert(pointer.at(2).to_property() == "baz");
  /// ```
  SOURCEMETA_FORCEINLINE auto
  push_back(const GenericPointer<PropertyT, Hash> &other) -> void {
    if (other.empty()) {
      return;
    }
    if (other.size() == 1) {
      this->emplace_back(other.back());
      return;
    }

    this->reserve(this->data_.size() + other.size());
// TODO: Remove once GitHub Actions ship proper C++23 support
#if __cpp_lib_containers_ranges >= 202202L
    this->data_.append_range(other.data_);
#else
    std::copy(other.data_.cbegin(), other.data_.cend(),
              std::back_inserter(this->data_));
#endif
  }

  /// Move a JSON Pointer into the back of a JSON Pointer. For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  /// #include <utility>
  ///
  /// sourcemeta::core::Pointer pointer{"foo"};
  /// sourcemeta::core::Pointer other{"bar", "baz"};
  /// pointer.push_back(std::move(other));
  /// assert(pointer.size() == 3);
  ///
  /// assert(pointer.at(0).is_property());
  /// assert(pointer.at(1).is_property());
  /// assert(pointer.at(2).is_property());
  ///
  /// assert(pointer.at(0).to_property() == "foo");
  /// assert(pointer.at(1).to_property() == "bar");
  /// assert(pointer.at(2).to_property() == "baz");
  /// ```
  SOURCEMETA_FORCEINLINE auto push_back(GenericPointer<PropertyT, Hash> &&other)
      -> void {
    if (other.empty()) {
      return;
    }
    if (other.size() == 1) {
      this->emplace_back(std::move(other.back()));
      return;
    }

    this->reserve(this->data_.size() + other.size());
    std::move(other.data_.begin(), other.data_.end(),
              std::back_inserter(this->data_));
  }

  /// Push a JSON Pointer into the back of a JSON WeakPointer. Make sure that
  /// the pointer you are pushing remains alive for the duration of the
  /// WeakPointer. For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// const std::string foo{"foo"};
  /// sourcemeta::core::WeakPointer pointer{std::cref(foo)};
  /// const sourcemeta::core::Pointer other{"bar", "baz"};
  /// pointer.push_back(other);
  /// assert(pointer.size() == 3);
  ///
  /// assert(pointer.at(0).is_property());
  /// assert(pointer.at(1).is_property());
  /// assert(pointer.at(2).is_property());
  ///
  /// assert(pointer.at(0).to_property() == "foo");
  /// assert(pointer.at(1).to_property() == "bar");
  /// assert(pointer.at(2).to_property() == "baz");
  /// ```
  template <typename OtherT>
  SOURCEMETA_FORCEINLINE auto
  push_back(const GenericPointer<OtherT, Hash> &other) -> void
    requires std::is_same_v<PropertyT, std::reference_wrapper<const OtherT>>
  {
    if (other.empty()) {
      return;
    }
    if (other.size() == 1) {
      const auto &token{other.back()};
      if (token.is_property()) {
        // We should make sure to re-use the existing hash
        this->data_.emplace_back(token.to_property(), token.property_hash());
      } else {
        this->data_.emplace_back(token.to_index());
      }
    } else {
      this->reserve(this->data_.size() + other.size());
      for (const auto &token : other) {
        if (token.is_property()) {
          // We should make sure to re-use the existing hash
          this->data_.emplace_back(token.to_property(), token.property_hash());
        } else {
          this->data_.emplace_back(token.to_index());
        }
      }
    }
  }

  /// Push a property token into the back of a JSON Pointer.
  /// For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// sourcemeta::core::Pointer pointer{"foo"};
  /// const sourcemeta::core::Pointer other{"bar"};
  /// pointer.push_back(other.back().to_property());
  /// assert(pointer.size() == 2);
  ///
  /// assert(pointer.at(0).is_property());
  /// assert(pointer.at(1).is_property());
  ///
  /// assert(pointer.at(0).to_property() == "foo");
  /// assert(pointer.at(1).to_property() == "bar");
  /// ```
  SOURCEMETA_FORCEINLINE auto push_back(const Token::Property &property)
      -> void {
    this->data_.emplace_back(property);
  }

  /// Move a property token into the back of a JSON Pointer.
  /// For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// sourcemeta::core::Pointer pointer{"foo"};
  /// pointer.push_back("bar");
  /// assert(pointer.size() == 2);
  ///
  /// assert(pointer.at(0).is_property());
  /// assert(pointer.at(1).is_property());
  ///
  /// assert(pointer.at(0).to_property() == "foo");
  /// assert(pointer.at(1).to_property() == "bar");
  /// ```
  SOURCEMETA_FORCEINLINE auto push_back(Token::Property &&property) -> void {
    this->data_.emplace_back(std::move(property));
  }

  /// Push an index token into the back of a JSON Pointer.
  /// For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// sourcemeta::core::Pointer pointer{"foo"};
  /// const sourcemeta::core::Pointer other{0};
  /// pointer.push_back(other.back().to_index());
  /// assert(pointer.size() == 2);
  ///
  /// assert(pointer.at(0).is_property());
  /// assert(pointer.at(1).is_index());
  ///
  /// assert(pointer.at(0).to_property() == "foo");
  /// assert(pointer.at(1).to_index() == 0);
  /// ```
  SOURCEMETA_FORCEINLINE auto push_back(const Token::Index &index) -> void {
    this->data_.emplace_back(index);
  }

  /// Remove the last token of a JSON Pointer. For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// sourcemeta::core::Pointer pointer{"foo", "bar"};
  /// pointer.pop_back();
  /// assert(pointer.size() == 1);
  /// assert(pointer.at(0).is_property());
  /// assert(pointer.at(0).to_property() == "foo");
  /// ```
  auto pop_back() -> void {
    assert(!this->empty());
    this->data_.pop_back();
  }

  /// Remove a number of tokens from the back of a JSON Pointer. For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// sourcemeta::core::Pointer pointer{"foo", "bar", "baz"};
  /// pointer.pop_back(2);
  /// assert(pointer.size() == 1);
  /// assert(pointer.at(0).is_property());
  /// assert(pointer.at(0).to_property() == "foo");
  /// ```
  auto pop_back(const size_type count) -> void {
    assert(this->size() >= count);
    for (std::size_t index = 0; index < count; index++) {
      this->data_.pop_back();
    }
  }

  /// Get a copy of the JSON Pointer including every token except the last. This
  /// method is undefined if the JSON Pointer is empty. For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// const sourcemeta::core::Pointer pointer{"foo", "bar", "baz"};
  /// const sourcemeta::core::Pointer result{pointer.initial()};
  /// assert(pointer.size() == 2);
  /// assert(pointer.at(0).is_property());
  /// assert(pointer.at(0).to_property() == "foo");
  /// assert(pointer.at(1).is_property());
  /// assert(pointer.at(1).to_property() == "bar");
  /// ```
  [[nodiscard]] auto initial() const -> GenericPointer<PropertyT, Hash> {
    assert(!this->empty());
    GenericPointer<PropertyT, Hash> result{*this};
    result.pop_back();
    return result;
  }

  /// Get a copy of the JSON Pointer starting from a given token index. This
  /// method is undefined if the index is greater than the pointer size. For
  /// example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// const sourcemeta::core::Pointer pointer{"foo", "bar", "baz"};
  /// const sourcemeta::core::Pointer result{pointer.slice(1)};
  /// assert(result.size() == 2);
  /// assert(result.at(0).is_property());
  /// assert(result.at(0).to_property() == "bar");
  /// assert(result.at(1).is_property());
  /// assert(result.at(1).to_property() == "baz");
  /// ```
  [[nodiscard]] auto slice(const std::size_t index) const
      -> GenericPointer<PropertyT, Hash> {
    assert(index <= this->size());
    auto new_begin{this->data_.cbegin()};
    std::advance(new_begin, index);
    GenericPointer<PropertyT, Hash> result;
    result.reserve(this->size() - index);
// TODO: Remove once GitHub Actions ship proper C++23 support
#if __cpp_lib_containers_ranges >= 202202L
    result.data_.append_range(
        std::ranges::subrange(new_begin, this->data_.cend()));
#else
    std::copy(new_begin, this->data_.cend(), std::back_inserter(result.data_));
#endif
    return result;
  }

  /// Get a copy of the JSON Pointer starting from a given token index up to
  /// (but not including) a given end index. This method is undefined if the
  /// start index is greater than the end index or if the end index is greater
  /// than the pointer size. For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// const sourcemeta::core::Pointer pointer{"foo", "bar", "baz", "qux"};
  /// const sourcemeta::core::Pointer result{pointer.slice(1, 3)};
  /// assert(result.size() == 2);
  /// assert(result.at(0).is_property());
  /// assert(result.at(0).to_property() == "bar");
  /// assert(result.at(1).is_property());
  /// assert(result.at(1).to_property() == "baz");
  /// ```
  [[nodiscard]] auto slice(const std::size_t start, const std::size_t end) const
      -> GenericPointer<PropertyT, Hash> {
    assert(start <= end);
    assert(end <= this->size());
    auto new_begin{this->data_.cbegin()};
    std::advance(new_begin, start);
    auto new_end{this->data_.cbegin()};
    std::advance(new_end, end);
    GenericPointer<PropertyT, Hash> result;
    result.reserve(end - start);
// TODO: Remove once GitHub Actions ship proper C++23 support
#if __cpp_lib_containers_ranges >= 202202L
    result.data_.append_range(std::ranges::subrange(new_begin, new_end));
#else
    std::copy(new_begin, new_end, std::back_inserter(result.data_));
#endif
    return result;
  }

  /// Concatenate a JSON Pointer with another JSON Pointer, getting a new
  /// pointer as a result. For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// const sourcemeta::core::Pointer left{"foo"};
  /// const sourcemeta::core::Pointer right{"bar", "baz"};
  /// assert(left.concat(right) ==
  ///   sourcemeta::core::Pointer{"foo", "bar", "baz"});
  /// ```
  [[nodiscard]] auto concat(const GenericPointer<PropertyT, Hash> &other) const
      -> GenericPointer<PropertyT, Hash> {
    GenericPointer<PropertyT, Hash> result;
    result.reserve(this->data_.size() + other.data_.size());
    result.push_back(*this);
    result.push_back(other);
    return result;
  }

  /// Concatenate a JSON Pointer with a single property token, getting a new
  /// pointer as a result. For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// const sourcemeta::core::Pointer pointer{"foo"};
  /// assert(pointer.concat("bar") == sourcemeta::core::Pointer{"foo", "bar"});
  /// ```
  [[nodiscard]] auto concat(const Token::Property &property) const
      -> GenericPointer<PropertyT, Hash> {
    GenericPointer<PropertyT, Hash> result;
    result.reserve(this->data_.size() + 1);
    result.push_back(*this);
    result.push_back(property);
    return result;
  }

  /// Concatenate a JSON Pointer with a single index token, getting a new
  /// pointer as a result. For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// const sourcemeta::core::Pointer pointer{"foo"};
  /// assert(pointer.concat(0) == sourcemeta::core::Pointer{"foo", 0});
  /// ```
  [[nodiscard]] auto concat(const Token::Index &index) const
      -> GenericPointer<PropertyT, Hash> {
    GenericPointer<PropertyT, Hash> result;
    result.reserve(this->data_.size() + 1);
    result.push_back(*this);
    result.push_back(index);
    return result;
  }

  /// Check whether a JSON Pointer starts with another JSON Pointer. For
  /// example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// const sourcemeta::core::Pointer pointer{"foo", "bar", "baz"};
  /// const sourcemeta::core::Pointer prefix{"foo", "bar"};
  /// assert(pointer.starts_with(prefix));
  /// ```
  [[nodiscard]] auto
  starts_with(const GenericPointer<PropertyT, Hash> &other) const -> bool {
    return other.data_.size() <= this->data_.size() &&
           std::equal(other.data_.cbegin(), other.data_.cend(),
                      this->data_.cbegin());
  }

  /// Check whether a JSON Pointer plus a given tail starts with another JSON
  /// Pointer. For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// const sourcemeta::core::Pointer pointer{"foo", "bar"};
  /// const sourcemeta::core::Pointer::Token tail{"baz"};
  /// const sourcemeta::core::Pointer prefix{"foo", "bar", "baz"};
  /// assert(pointer.starts_with(prefix, tail));
  /// ```
  [[nodiscard]] auto starts_with(const GenericPointer<PropertyT, Hash> &other,
                                 const Token &tail) const -> bool {
    if (other.size() == this->size() + 1) {
      assert(!other.empty());
      return other.starts_with(*this) && other.back() == tail;
    }
    return this->starts_with(other);
  }

  /// Check whether a JSON Pointer starts with another JSON Pointer followed
  /// by a property token. This is useful for checking container membership
  /// without allocating a new pointer. For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// const sourcemeta::core::Pointer pointer{"foo", "$defs", "bar"};
  /// const sourcemeta::core::Pointer prefix{"foo"};
  /// assert(pointer.starts_with(prefix, "$defs"));
  /// assert(!pointer.starts_with(prefix, "other"));
  /// ```
  template <typename StringT>
    requires(!std::is_same_v<std::decay_t<StringT>, Token>)
  [[nodiscard]] auto starts_with(const GenericPointer<PropertyT, Hash> &other,
                                 const StringT &tail) const -> bool {
    return this->starts_with_property(other, tail);
  }

  /// Check whether a JSON Pointer starts with another JSON Pointer followed
  /// by two property tokens. This is useful for checking nested container
  /// membership without allocating a new pointer. For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// const sourcemeta::core::Pointer pointer{"foo", "$defs", "bar", "baz"};
  /// const sourcemeta::core::Pointer prefix{"foo"};
  /// assert(pointer.starts_with(prefix, "$defs", "bar"));
  /// assert(!pointer.starts_with(prefix, "$defs", "other"));
  /// ```
  template <typename StringLeftT, typename StringRightT>
    requires(!std::is_same_v<std::decay_t<StringLeftT>, Token> &&
             !std::is_same_v<std::decay_t<StringRightT>, Token>)
  [[nodiscard]] auto starts_with(const GenericPointer<PropertyT, Hash> &other,
                                 const StringLeftT &tail_left,
                                 const StringRightT &tail_right) const -> bool {
    return this->starts_with_property(other, tail_left, tail_right);
  }

  /// Check whether two JSON Pointers are equal up to a given number of
  /// leading tokens. For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// const sourcemeta::core::Pointer pointer{"foo", "bar", "baz"};
  /// const sourcemeta::core::Pointer other{"foo", "bar", "qux"};
  /// assert(pointer.shares_prefix(other, 2));
  /// assert(!pointer.shares_prefix(other, 3));
  /// ```
  [[nodiscard]] auto shares_prefix(const GenericPointer<PropertyT, Hash> &other,
                                   const size_type prefix_size) const -> bool {
    return this->data_.size() >= prefix_size &&
           other.data_.size() >= prefix_size &&
           std::equal(this->data_.cbegin(),
                      std::next(this->data_.cbegin(),
                                static_cast<difference_type>(prefix_size)),
                      other.data_.cbegin());
  }

  /// Check whether a JSON Pointer starts with another JSON Pointer without
  /// the two being equal. For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// const sourcemeta::core::Pointer pointer{"foo", "bar", "baz"};
  /// const sourcemeta::core::Pointer prefix{"foo", "bar"};
  /// assert(pointer.starts_with_strict(prefix));
  /// assert(!pointer.starts_with_strict(pointer));
  /// ```
  [[nodiscard]] auto
  starts_with_strict(const GenericPointer<PropertyT, Hash> &other) const
      -> bool {
    return this->data_.size() > other.data_.size() &&
           this->shares_prefix(other, other.data_.size());
  }

  /// Check whether a JSON Pointer starts with the initial part of another JSON
  /// Pointer. For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// const sourcemeta::core::Pointer pointer{"foo", "bar", "baz"};
  /// const sourcemeta::core::Pointer prefix{"foo", "bar", "qux"};
  /// assert(pointer.starts_with_initial(prefix));
  /// ```
  [[nodiscard]] auto
  starts_with_initial(const GenericPointer<PropertyT, Hash> &other) const
      -> bool {
    const auto prefix_size{other.size()};
    if (prefix_size == 0) {
      return true;
    }
    if (this->size() < prefix_size - 1) {
      return false;
    }

    for (std::size_t index = 0; index < prefix_size - 1; index++) {
      if (this->data_[index] != other.data_[index]) {
        return false;
      }
    }

    return true;
  }

  /// Replace a base of a JSON Pointer with another JSON Pointer. For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// const sourcemeta::core::Pointer pointer{"foo", "bar", "baz"};
  /// const sourcemeta::core::Pointer prefix{"foo", "bar"};
  /// const sourcemeta::core::Pointer replacement{"qux"};
  ///
  /// assert(pointer.rebase(prefix, replacement) ==
  ///   sourcemeta::core::Pointer{"qux", "baz"});
  /// ```
  [[nodiscard]] auto
  rebase(const GenericPointer<PropertyT, Hash> &prefix,
         const GenericPointer<PropertyT, Hash> &replacement) const
      -> GenericPointer<PropertyT, Hash> {
    typename Container::size_type index{0};
    while (index < prefix.size()) {
      if (index >= this->size() || prefix.data_[index] != this->data_[index]) {
        return *this;
      }
      index++;
    }

    assert(index == prefix.size());
    assert(this->starts_with(prefix));
    auto new_begin{this->data_.cbegin()};
    std::advance(new_begin, index);
    GenericPointer<PropertyT, Hash> result{replacement};
// TODO: Remove once GitHub Actions ship proper C++23 support
#if __cpp_lib_containers_ranges >= 202202L
    result.data_.append_range(
        std::ranges::subrange(new_begin, this->data_.cend()));
#else
    std::copy(new_begin, this->data_.cend(), std::back_inserter(result.data_));
#endif
    return result;
  }

  /// Resolve a JSON Pointer relative to another JSON Pointer. For example:
  ///
  /// ```cpp
  /// #include <sourcemeta/core/jsonpointer.h>
  /// #include <cassert>
  ///
  /// const sourcemeta::core::Pointer pointer{"foo", "bar"};
  /// const sourcemeta::core::Pointer base{"foo"};
  /// assert(pointer.resolve_from(base) ==
  ///   sourcemeta::core::Pointer{"bar"});
  /// ```
  ///
  /// If the JSON Pointer is not relative to the base, a copy of the original
  /// input pointer is returned.
  [[nodiscard]] auto
  resolve_from(const GenericPointer<PropertyT, Hash> &base) const
      -> GenericPointer<PropertyT, Hash> {
    if (base.empty()) {
      return *this;
    }

    typename Container::size_type index{0};
    while (index < base.size()) {
      if (index >= this->size() || base.data_[index] != this->data_[index]) {
        return *this;
      }
      index++;
    }

    // Make a pointer from the remaining tokens
    auto new_begin{this->data_.cbegin()};
    std::advance(new_begin, index);
    GenericPointer<PropertyT, Hash> result;
    const auto remaining{
        static_cast<Container::size_type>(this->data_.cend() - new_begin)};
    result.data_.reserve(remaining);
// TODO: Remove once GitHub Actions ship proper C++23 support
#if __cpp_lib_containers_ranges >= 202202L
    result.data_.append_range(
        std::ranges::subrange(new_begin, this->data_.cend()));
#else
    std::copy(new_begin, this->data_.cend(), std::back_inserter(result.data_));
#endif
    return result;
  }

  /// Compare JSON Pointer instances
  [[nodiscard]] auto
  operator==(const GenericPointer<PropertyT, Hash> &other) const noexcept
      -> bool {
    return this->data_ == other.data_;
  }

  /// Compare with a reference wrapper
  [[nodiscard]] auto
  operator==(const std::reference_wrapper<const GenericPointer<PropertyT, Hash>>
                 &other) const noexcept -> bool {
    return this->data_ == other.get().data_;
  }

  /// Overload to support ordering of JSON Pointers. Typically for sorting
  /// reasons.
  [[nodiscard]] auto
  operator<(const GenericPointer<PropertyT, Hash> &other) const noexcept
      -> bool {
    return this->data_ < other.data_;
  }

  /// Compare with a reference wrapper for ordering
  [[nodiscard]] auto
  operator<(const std::reference_wrapper<const GenericPointer<PropertyT, Hash>>
                &other) const noexcept -> bool {
    return this->data_ < other.get().data_;
  }

  /// Hash functor for use with containers
  struct Hasher {
    using is_transparent = void;

    auto
    operator()(const GenericPointer<PropertyT, Hash> &pointer) const noexcept
        -> std::size_t {
      const auto size{pointer.size()};
      if (size == 0) {
        return size;
      }

      const auto &first{pointer.at(0)};
      const auto &middle{pointer.at(size / 2)};
      const auto &last{pointer.at(size - 1)};

      return size +
             (first.is_property() ? property_hash(first.property_hash())
                                  : first.to_index()) +
             (middle.is_property() ? property_hash(middle.property_hash())
                                   : middle.to_index()) +
             (last.is_property() ? property_hash(last.property_hash())
                                 : last.to_index());
    }

    auto operator()(
        const std::reference_wrapper<const GenericPointer<PropertyT, Hash>>
            &reference) const noexcept -> std::size_t {
      return (*this)(reference.get());
    }

  private:
    // Intentionally only fold hash.a for performance, as the first
    // 16 bytes already provide sufficient entropy for bucketing
    static auto property_hash(const Hash::HashType &hash) noexcept
        -> std::size_t {
      return static_cast<std::size_t>(hash.a) ^
             static_cast<std::size_t>(hash.a >> 64);
    }
  };

  /// Comparator for use with containers
  struct Comparator {
    using is_transparent = void;

    auto operator()(const GenericPointer<PropertyT, Hash> &left,
                    const GenericPointer<PropertyT, Hash> &right) const noexcept
        -> bool {
      return left == right;
    }

    auto operator()(
        const std::reference_wrapper<const GenericPointer<PropertyT, Hash>>
            &left,
        const std::reference_wrapper<const GenericPointer<PropertyT, Hash>>
            &right) const noexcept -> bool {
      return left.get() == right.get();
    }

    auto operator()(
        const std::reference_wrapper<const GenericPointer<PropertyT, Hash>>
            &left,
        const GenericPointer<PropertyT, Hash> &right) const noexcept -> bool {
      return left.get() == right;
    }

    auto operator()(
        const GenericPointer<PropertyT, Hash> &left,
        const std::reference_wrapper<const GenericPointer<PropertyT, Hash>>
            &right) const noexcept -> bool {
      return left == right.get();
    }
  };

  /// Serialise a JSON Pointer as a JSON array of tokens
  [[nodiscard]] auto to_json() const -> Value {
    auto result{Value::make_array()};
    for (const auto &token : this->data_) {
      result.push_back(token.to_json());
    }

    return result;
  }

  /// Deserialise a JSON Pointer from a JSON array of tokens
  static auto from_json(const Value &value)
      -> std::optional<GenericPointer<PropertyT, Hash>>
    requires std::is_same_v<PropertyT, typename Value::String>
  {
    if (!value.is_array()) {
      return std::nullopt;
    }

    GenericPointer<PropertyT, Hash> result;
    for (const auto &element : value.as_array()) {
      if (element.is_string()) {
        result.emplace_back(element.to_string());
      } else if (element.is_integer() && element.to_integer() >= 0) {
        result.emplace_back(static_cast<Token::Index>(element.to_integer()));
      } else {
        return std::nullopt;
      }
    }

    return result;
  }

private:
  // The string type a caller spells reaches no further than the templates
  // above, so each comparison below is written once instead of once per type,
  // which is also what makes a single decision out of it
  [[nodiscard]] auto
  starts_with_property(const GenericPointer<PropertyT, Hash> &other,
                       const JSON::StringView tail) const -> bool {
    const auto prefix_size{other.size()};
    return this->size() > prefix_size && this->starts_with(other) &&
           this->data_[prefix_size].is_property() &&
           this->data_[prefix_size].to_property() == tail;
  }

  [[nodiscard]] auto
  starts_with_property(const GenericPointer<PropertyT, Hash> &other,
                       const JSON::StringView tail_left,
                       const JSON::StringView tail_right) const -> bool {
    const auto prefix_size{other.size()};
    return this->size() > prefix_size + 1 &&
           this->starts_with_property(other, tail_left) &&
           this->data_[prefix_size + 1].is_property() &&
           this->data_[prefix_size + 1].to_property() == tail_right;
  }

  Container data_;
};

} // namespace sourcemeta::core

#endif
