#ifndef SOURCEMETA_CORE_YAML_LEXER_H_
#define SOURCEMETA_CORE_YAML_LEXER_H_

#include <sourcemeta/core/numeric.h>
#include <sourcemeta/core/unicode.h>
#include <sourcemeta/core/yaml_error.h>

#include <algorithm>    // std::max
#include <cassert>      // assert
#include <charconv>     // std::from_chars
#include <cstdint>      // std::uint8_t, std::uint64_t
#include <deque>        // std::deque
#include <optional>     // std::optional
#include <string>       // std::string
#include <string_view>  // std::string_view
#include <system_error> // std::errc
#include <vector>       // std::vector

namespace sourcemeta::core::yaml {

enum class TokenType : std::uint8_t {
  StreamStart,
  StreamEnd,
  DocumentStart,
  DocumentEnd,
  MappingStart,
  MappingEnd,
  SequenceStart,
  SequenceEnd,
  BlockMappingKey,
  BlockMappingValue,
  BlockSequenceEntry,
  FlowEntry,
  Scalar,
  Anchor,
  Alias,
  Tag,
  DirectiveYAML,
  DirectiveTag,
  DirectiveReserved
};

enum class ScalarStyle : std::uint8_t {
  Plain,
  SingleQuoted,
  DoubleQuoted,
  Literal,
  Folded
};

enum class BlockChomping : std::uint8_t { Clip, Strip, Keep };

struct Token {
  TokenType type;
  std::string_view value;
  std::uint64_t line;
  std::uint64_t column;
  std::size_t position{0};
  ScalarStyle scalar_style{ScalarStyle::Plain};
  BlockChomping chomping{BlockChomping::Clip};
  bool multiline{false};
  std::string_view block_original{};
  std::string_view quoted_original{};
  std::size_t explicit_indent{0};
  bool indent_before_chomping{false};
  bool compact_separator{false};
};

class Lexer {
public:
  Lexer(const std::string_view input, const bool roundtrip_mode = false)
      : input_{strip_byte_order_mark(input)},
        bom_length_{input.size() - this->input_.size()},
        roundtrip_{roundtrip_mode} {
    this->validate_characters();
  }

  // The number of leading bytes consumed by a stripped byte order mark, so a
  // caller reading from a stream can map a consumed count back to the original
  // input offset
  [[nodiscard]] auto bom_length() const noexcept -> std::size_t {
    return this->bom_length_;
  }

  // The end of the stream is a token of its own, and it is handed out for
  // every read from there on, so a caller has one thing to look for
  auto next() -> Token {
    if (this->roundtrip_) {
      this->inline_comment_buffer_.reset();
    }
    const bool block_indicator_separation{this->after_block_indicator_};
    this->after_block_indicator_ = false;
    this->separation_tab_after_indicator_ = false;
    this->skip_whitespace_and_comments(block_indicator_separation);
    if (this->roundtrip_) {
      this->comment_reference_line_ = this->line_;
    }

    if (this->position_ >= this->input_.size()) {
      if (!this->stream_started_) {
        this->stream_started_ = true;
        return Token{.type = TokenType::StreamStart,
                     .value = {},
                     .line = this->line_,
                     .column = this->column_};
      }
      return Token{.type = TokenType::StreamEnd,
                   .value = {},
                   .line = this->line(),
                   .column = this->column()};
    }

    // Read before the stream start token is handed out, as the leading
    // whitespace of the first line has already been stepped over by this point
    // and the next call would find the flag cleared
    if (this->tab_at_line_start_) {
      this->tab_at_line_start_ = false;
      const char next_char{this->peek()};
      // YAML 1.2.2 production 63 writes indentation as `s-indent(n+1) ::=
      // s-space s-indent(n)`, so a tab can be none of it. Production 197 has a
      // flow node at block level preceded by `s-separate` instead, which does
      // admit one, so a tab opening a flow collection is separation rather
      // than indentation
      if (next_char != '{' && next_char != '[') [[unlikely]] {
        throw YAMLParseError{"Tab characters cannot be used for indentation",
                             this->line_, this->column_};
      }
    }

    if (!this->stream_started_) {
      this->stream_started_ = true;
      return Token{.type = TokenType::StreamStart,
                   .value = {},
                   .line = this->line_,
                   .column = this->column_};
    }

    const auto current_line{this->line_};
    const auto current_column{this->column_};
    const auto current_position{this->position_};

    // YAML 1.2.2 Section 8.2: a flow collection nested in a block context
    // continues on the following lines only when they are indented past that
    // block context with spaces, since a tab never counts as indentation. The
    // closing indicator is exempt, as it merely ends the collection rather than
    // adding content
    if (this->flow_level_ > 0 && this->crossed_newline_ &&
        this->flow_base_indent_ != SIZE_MAX && this->peek() != ']' &&
        this->peek() != '}' &&
        this->line_leading_spaces_ <= this->flow_base_indent_) [[unlikely]] {
      throw YAMLParseError{"Insufficient indentation in flow collection",
                           current_line, current_column};
    }

    if (this->column_ == 1 && this->check_document_marker('-')) {
      this->advance(3);
      return Token{.type = TokenType::DocumentStart,
                   .value = "---",
                   .line = current_line,
                   .column = current_column,
                   .position = current_position};
    }

    if (this->column_ == 1 && this->check_document_marker('.')) {
      this->advance(3);
      this->validate_trailing_content();
      return Token{.type = TokenType::DocumentEnd,
                   .value = "...",
                   .line = current_line,
                   .column = current_column,
                   .position = current_position};
    }

    const char current{this->peek()};

    if (current == '{') {
      if (this->flow_level_ == 0) {
        this->flow_base_indent_ = this->block_indent_;
      }
      this->advance(1);
      this->flow_level_++;
      this->last_was_json_like_ = false;
      return Token{.type = TokenType::MappingStart,
                   .value = "{",
                   .line = current_line,
                   .column = current_column};
    }

    if (current == '[') {
      if (this->flow_level_ == 0) {
        this->flow_base_indent_ = this->block_indent_;
      }
      this->advance(1);
      this->flow_level_++;
      this->last_was_json_like_ = false;
      return Token{.type = TokenType::SequenceStart,
                   .value = "[",
                   .line = current_line,
                   .column = current_column};
    }

    if (this->flow_level_ > 0) {
      if (current == '}') {
        this->advance(1);
        this->flow_level_--;
        this->last_was_json_like_ = true;
        if (this->flow_level_ == 0) {
          this->validate_flow_collection_end();
        }
        return Token{.type = TokenType::MappingEnd,
                     .value = "}",
                     .line = current_line,
                     .column = current_column};
      }
      if (current == ']') {
        this->advance(1);
        this->flow_level_--;
        this->last_was_json_like_ = true;
        if (this->flow_level_ == 0) {
          this->validate_flow_collection_end();
        }
        return Token{.type = TokenType::SequenceEnd,
                     .value = "]",
                     .line = current_line,
                     .column = current_column};
      }
      if (current == ',') {
        this->advance(1);
        this->last_was_json_like_ = false;
        const bool compact{this->roundtrip_ &&
                           this->position_ < this->input_.size() &&
                           this->peek() != ' ' && this->peek() != '\n' &&
                           this->peek() != '\r'};
        return Token{.type = TokenType::FlowEntry,
                     .value = ",",
                     .line = current_line,
                     .column = current_column,
                     .compact_separator = compact};
      }
    } else if (current == '-' && this->is_followed_by_whitespace()) {
      if (this->separation_tab_after_indicator_) [[unlikely]] {
        throw YAMLParseError{"Tab characters cannot be used for indentation",
                             current_line, current_column};
      }
      this->advance(1);
      this->after_block_indicator_ = true;
      return Token{.type = TokenType::BlockSequenceEntry,
                   .value = "-",
                   .line = current_line,
                   .column = current_column};
    }

    if (current == '?' && this->is_followed_by_whitespace()) {
      if (this->separation_tab_after_indicator_) [[unlikely]] {
        throw YAMLParseError{"Tab characters cannot be used for indentation",
                             current_line, current_column};
      }
      this->advance(1);
      this->after_block_indicator_ = true;
      this->last_was_json_like_ = false;
      return Token{.type = TokenType::BlockMappingKey,
                   .value = "?",
                   .line = current_line,
                   .column = current_column};
    }

    if (current == ':' && this->is_value_indicator()) {
      // YAML 1.2.2 Section 6.1: a block mapping key establishes its
      // indentation, which is made of spaces, so a tab in the leading
      // whitespace of the key's line is invalid
      if (this->flow_level_ == 0 && this->tab_in_line_indent_) [[unlikely]] {
        throw YAMLParseError{"Tab characters cannot be used for indentation",
                             current_line, current_column};
      }
      this->advance(1);
      this->last_was_json_like_ = false;
      // Section 8.2.1 indents the compact content that shares a line with its
      // indicator by spaces, and a value indicator opens such a line just as a
      // sequence entry or an explicit key does, so a tab separating it from a
      // nested block indicator is invalid the same way
      if (this->flow_level_ == 0) {
        this->after_block_indicator_ = true;
      }

      return Token{.type = TokenType::BlockMappingValue,
                   .value = ":",
                   .line = current_line,
                   .column = current_column};
    }

    if (current == '&') {
      this->last_was_json_like_ = false;
      return this->scan_anchor_or_alias(TokenType::Anchor);
    }

    if (current == '*') {
      this->last_was_json_like_ = false;
      return this->scan_anchor_or_alias(TokenType::Alias);
    }

    if (current == '!') {
      this->last_was_json_like_ = false;
      return this->scan_tag();
    }

    if (current == '%') {
      return this->scan_directive();
    }

    if (current == '\'') {
      this->last_was_json_like_ = true;
      return this->scan_single_quoted_scalar();
    }

    if (current == '"') {
      this->last_was_json_like_ = true;
      return this->scan_double_quoted_scalar();
    }

    if (current == '|') {
      this->last_was_json_like_ = false;
      return this->scan_block_scalar(ScalarStyle::Literal);
    }

    if (current == '>') {
      this->last_was_json_like_ = false;
      return this->scan_block_scalar(ScalarStyle::Folded);
    }

    if (current == '#') [[unlikely]] {
      throw YAMLParseError{"Unexpected '#' character", current_line,
                           current_column};
    }

    this->last_was_json_like_ = false;
    return this->scan_plain_scalar();
  }

  // Where the input ran out before what was being read could be finished,
  // the position reported is the start of the line that never came, which
  // pairs with a column of zero to say there is no character to point at
  [[nodiscard]] auto line() const noexcept -> std::uint64_t {
    if (this->position_ >= this->input_.size() && this->column_ > 1) {
      return this->line_ + 1;
    }
    return this->line_;
  }

  [[nodiscard]] auto column() const noexcept -> std::uint64_t {
    if (this->position_ >= this->input_.size()) {
      return 0;
    }
    return this->column_;
  }

  [[nodiscard]] auto flow_level() const noexcept -> std::size_t {
    return this->flow_level_;
  }

  auto set_block_indent(const std::size_t indent) noexcept -> void {
    this->block_indent_ = indent;
  }

  [[nodiscard]] auto block_indent() const noexcept -> std::size_t {
    return this->block_indent_;
  }

  [[nodiscard]] auto position() const noexcept -> std::size_t {
    return this->position_;
  }

  // The line break that closes a document suffix belongs to the document that
  // is ending rather than to whatever follows it.
  // See https://yaml.org/spec/1.2.2/#912-document-markers
  auto skip_line_break() -> void {
    if (this->position_ >= this->input_.size()) {
      return;
    }

    const auto current{this->input_[this->position_]};
    if (current != '\n' && current != '\r') {
      return;
    }

    this->advance(1);
    if (current == '\r' && this->position_ < this->input_.size() &&
        this->input_[this->position_] == '\n') {
      this->advance(1);
    }
  }

  auto take_inline_comment() -> std::optional<std::string> {
    auto result{std::move(this->inline_comment_buffer_)};
    this->inline_comment_buffer_.reset();
    return result;
  }

  auto take_preceding_comments() -> std::vector<std::string> {
    auto result{std::move(this->preceding_comments_buffer_)};
    this->preceding_comments_buffer_.clear();
    return result;
  }

  auto take_block_scalar_comment() -> std::optional<std::string> {
    auto result{std::move(this->block_scalar_comment_)};
    this->block_scalar_comment_.reset();
    return result;
  }

private:
  // YAML 1.2.2 Section 5.2: a stream may begin with a byte order mark that
  // selects the character encoding. Only the UTF-8 encoding is supported here,
  // so its byte order mark is skipped before lexing
  [[nodiscard]] static auto
  strip_byte_order_mark(const std::string_view input) noexcept
      -> std::string_view {
    if (input.size() >= 3 && static_cast<unsigned char>(input[0]) == 0xEF &&
        static_cast<unsigned char>(input[1]) == 0xBB &&
        static_cast<unsigned char>(input[2]) == 0xBF) {
      return std::string_view{input.data() + 3, input.size() - 3};
    }
    return input;
  }

  // YAML 1.2.2 Section 5.1: the JSON-compatible production is "nb-json ::= x09
  // | [x20-x10FFFF]", and every character in the stream is built on it, so a C0
  // control other than tab, line feed, and carriage return is never allowed in
  // any context, including inside a quoted scalar. The narrower printable set
  // excludes further code points such as the delete character, the high control
  // block, and the two permanently unassigned code points, but only outside
  // quoted scalars, so that context-specific restriction is left to the
  // per-context scanners rather than enforced by this whole-stream pass
  [[nodiscard]] static auto
  is_disallowed_control(const char32_t codepoint) noexcept -> bool {
    return codepoint <= 0x1F && codepoint != 0x09 && codepoint != 0x0A &&
           codepoint != 0x0D;
  }

  auto validate_characters() const -> void {
    std::uint64_t line{1};
    std::uint64_t column{1};
    std::size_t position{0};
    while (position < this->input_.size()) {
      const auto decoded{utf8_decode(this->input_, position)};
      // YAML 1.2.2 Section 5.2: a stream is a sequence of characters in one of
      // the supported encodings, so a byte sequence that does not decode is not
      // a well-formed stream
      if (!decoded.has_value()) [[unlikely]] {
        throw YAMLParseError{"Invalid UTF-8 sequence in YAML stream", line,
                             column};
      }
      if (is_disallowed_control(decoded->first)) [[unlikely]] {
        throw YAMLParseError{"Control character not allowed in YAML stream",
                             line, column};
      }
      if (decoded->first == '\n') {
        line++;
        column = 1;
      } else {
        column++;
      }
      position += decoded->second;
    }
  }

  [[nodiscard]] static auto is_whitespace(const char character) noexcept
      -> bool {
    return character == ' ' || character == '\t' || character == '\n' ||
           character == '\r';
  }

  [[nodiscard]] static auto is_flow_indicator(const char character) noexcept
      -> bool {
    return character == ',' || character == '[' || character == ']' ||
           character == '{' || character == '}';
  }

  [[nodiscard]] auto peek(const std::size_t offset = 0) const noexcept -> char {
    const auto index{this->position_ + offset};
    if (index >= this->input_.size()) {
      return '\0';
    }
    return this->input_[index];
  }

  auto advance(const std::size_t count) noexcept -> void {
    // Every caller has read what it asks to move over, so the input holds it
    assert(this->position_ + count <= this->input_.size());
    for (std::size_t index = 0; index < count; ++index) {
      // A lone carriage return is a line break of its own, while the one that
      // opens a carriage return and line feed pair leaves the counting to the
      // line feed. See https://yaml.org/spec/1.2.2/#54-line-break-characters
      const auto character{this->input_[this->position_]};
      if (character == '\n' ||
          (character == '\r' && (this->position_ + 1 >= this->input_.size() ||
                                 this->input_[this->position_ + 1] != '\n'))) {
        this->line_++;
        this->column_ = 1;
      } else {
        this->column_++;
      }
      this->position_++;
    }
  }

  auto skip_whitespace_and_comments(bool block_indicator_separation = false)
      -> void {
    assert(this->column_ == 1 || this->position_ > 0);
    bool preceded_by_whitespace{
        this->column_ == 1 || is_whitespace(this->input_[this->position_ - 1])};
    bool at_line_start{this->column_ == 1};
    bool blank_line{at_line_start};
    // YAML 1.2.2 Section 6.1: indentation is made of spaces only. A tab in the
    // leading whitespace is only invalid indentation when no space has yet
    // established the indent; a tab that follows a space is separation
    bool space_in_indent{false};
    bool leading_space_run{at_line_start};
    this->tab_at_line_start_ = false;
    this->crossed_newline_ = false;
    this->line_leading_spaces_ = 0;
    while (this->position_ < this->input_.size()) {
      const char current{this->peek()};

      if (current == ' ') {
        if (at_line_start) {
          space_in_indent = true;
          if (leading_space_run) {
            this->line_leading_spaces_++;
          }
        }
        preceded_by_whitespace = true;
        this->advance(1);
        continue;
      }

      if (current == '\t') {
        // YAML 1.2.2 Section 8.2.1: the compact content of a block collection
        // entry or explicit key on the same line as its indicator is indented
        // by spaces, so a tab in that separation is invalid when the content is
        // itself a nested block indicator
        if (this->flow_level_ == 0 && block_indicator_separation) {
          this->separation_tab_after_indicator_ = true;
          this->tab_in_line_indent_ = true;
        }
        if (this->flow_level_ == 0 && at_line_start && !space_in_indent) {
          this->tab_at_line_start_ = true;
        }
        if (this->flow_level_ == 0 && at_line_start && space_in_indent) {
          this->tab_in_line_indent_ = true;
        }
        if (at_line_start) {
          leading_space_run = false;
        }
        preceded_by_whitespace = true;
        this->advance(1);
        continue;
      }

      if (current == '\n' || current == '\r') {
        if (this->roundtrip_ && blank_line) {
          this->preceding_comments_buffer_.emplace_back();
        }
        this->advance(1);
        if (current == '\r' && this->peek() == '\n') {
          this->advance(1);
        }
        preceded_by_whitespace = true;
        at_line_start = true;
        blank_line = true;
        space_in_indent = false;
        block_indicator_separation = false;
        this->tab_at_line_start_ = false;
        this->tab_in_line_indent_ = false;
        this->separation_tab_after_indicator_ = false;
        this->crossed_newline_ = true;
        this->line_leading_spaces_ = 0;
        leading_space_run = true;
        continue;
      }

      if (current == '#' && preceded_by_whitespace) {
        blank_line = false;
        const auto comment_line{this->line_};
        const auto comment_start{this->position_};
        // YAML 1.2.2 Section 6.6 ends a comment at a line break, and Section
        // 5.4 counts a lone carriage return as one
        while (this->position_ < this->input_.size() && this->peek() != '\n' &&
               this->peek() != '\r') {
          this->advance(1);
        }
        if (this->roundtrip_) {
          std::string text{this->input_.substr(
              comment_start, this->position_ - comment_start)};
          assert(comment_line != this->comment_reference_line_ ||
                 !this->inline_comment_buffer_.has_value());
          if (comment_line == this->comment_reference_line_) {
            this->inline_comment_buffer_ = std::move(text);
          } else {
            this->preceding_comments_buffer_.push_back(std::move(text));
          }
        }
        continue;
      }

      break;
    }
  }

  [[nodiscard]] auto check_document_marker(const char marker) const noexcept
      -> bool {
    if (this->position_ + 2 >= this->input_.size()) {
      return false;
    }
    if (this->input_[this->position_] != marker ||
        this->input_[this->position_ + 1] != marker ||
        this->input_[this->position_ + 2] != marker) {
      return false;
    }
    if (this->position_ + 3 < this->input_.size()) {
      // Read straight out of the input rather than through the accessor that
      // reports the end as a null character, and the whole stream was turned
      // down for carrying one of those, so what stands here is a character of
      // the document
      return is_whitespace(this->input_[this->position_ + 3]);
    }
    return true;
  }

  [[nodiscard]] auto is_followed_by_whitespace() const noexcept -> bool {
    if (this->position_ + 1 >= this->input_.size()) {
      return true;
    }
    return is_whitespace(this->input_[this->position_ + 1]);
  }

  [[nodiscard]] auto is_value_indicator() const noexcept -> bool {
    if (this->flow_level_ > 0) {
      // YAML 1.2.2 Section 7.4.2 lets the value stand adjacent to the
      // indicator wherever the key is JSON-like, which production 157 reads as
      // a flow collection or a quoted scalar
      if (this->last_was_json_like_) {
        return true;
      }
      if (this->position_ + 1 >= this->input_.size()) {
        return true;
      }
      const char after{this->input_[this->position_ + 1]};
      return is_whitespace(after) || is_flow_indicator(after);
    }
    return this->is_followed_by_whitespace();
  }

  [[nodiscard]] auto line_contains_mapping_key() const noexcept -> bool {
    auto scan_position{this->position_};
    while (scan_position < this->input_.size()) {
      const char character{this->input_[scan_position]};
      if (character == '\n' || character == '\r') {
        return false;
      }
      if (character == ':') {
        if (scan_position + 1 >= this->input_.size()) {
          return true;
        }
        const char after{this->input_[scan_position + 1]};
        if (is_whitespace(after)) {
          return true;
        }
      }
      scan_position++;
    }
    return false;
  }

  auto scan_anchor_or_alias(const TokenType type) -> Token {
    const auto start_line{this->line_};
    const auto start_column{this->column_};
    const auto start_position{this->position_};
    this->advance(1);
    while (this->position_ < this->input_.size()) {
      const char current{this->peek()};
      if (is_whitespace(current) || is_flow_indicator(current)) {
        break;
      }
      this->advance(1);
    }
    const auto length{this->position_ - start_position};
    return Token{.type = type,
                 .value = this->input_.substr(start_position + 1, length - 1),
                 .line = start_line,
                 .column = start_column};
  }

  auto scan_tag() -> Token {
    const auto start_line{this->line_};
    const auto start_column{this->column_};
    const auto start_position{this->position_};

    this->advance(1);

    if (this->peek() == '<') {
      this->advance(1);
      while (this->position_ < this->input_.size() && this->peek() != '>' &&
             this->peek() != '\n' && this->peek() != '\r') {
        this->advance(1);
      }
      // YAML 1.2.2 Section 6.9.1 closes a verbatim tag with an angle bracket,
      // and the opening bracket is no tag character, so one left unclosed can
      // fall back on nothing
      if (this->peek() != '>') [[unlikely]] {
        throw YAMLParseError{"Unterminated verbatim tag", start_line,
                             start_column};
      }
      this->advance(1);
    } else {
      while (this->position_ < this->input_.size()) {
        const char current{this->peek()};
        if (is_whitespace(current) || is_flow_indicator(current)) {
          break;
        }
        this->advance(1);
      }
    }

    const auto length{this->position_ - start_position};

    if (this->position_ < this->input_.size() && this->flow_level_ == 0) {
      const char after_tag{this->peek()};
      if (after_tag == ',') [[unlikely]] {
        throw YAMLParseError{"Invalid character after tag in block context",
                             this->line_, this->column_};
      }
    }

    return Token{.type = TokenType::Tag,
                 .value = this->input_.substr(start_position, length),
                 .line = start_line,
                 .column = start_column};
  }

  auto scan_directive() -> Token {
    const auto start_line{this->line_};
    const auto start_column{this->column_};
    const auto start_position{this->position_};

    this->advance(1);

    while (this->position_ < this->input_.size() && this->peek() != '\n' &&
           this->peek() != '\r') {
      this->advance(1);
    }

    const auto length{this->position_ - start_position};
    const auto directive_content{this->input_.substr(start_position, length)};

    // YAML 1.2.2 Section 6.8: the directive name ends at the first separation
    // space, so a longer word such as "YAMLL" is a distinct reserved directive
    // rather than the reserved "YAML" directive with junk appended
    const auto name_boundary{directive_content.find_first_of(" \t")};
    const auto directive_name{directive_content.substr(
        1, name_boundary == std::string_view::npos ? std::string_view::npos
                                                   : name_boundary - 1)};

    TokenType token_type{TokenType::DirectiveReserved};
    if (directive_name == "YAML") {
      token_type = TokenType::DirectiveYAML;
    } else if (directive_name == "TAG") {
      token_type = TokenType::DirectiveTag;
    }

    return Token{.type = token_type,
                 .value = directive_content,
                 .line = start_line,
                 .column = start_column};
  }

  auto scan_single_quoted_scalar() -> Token {
    const auto start_line{this->line_};
    const auto start_column{this->column_};
    const auto quote_start{this->position_};

    this->advance(1);

    auto &buffer{this->get_buffer()};
    std::string line_content;
    bool first_line{true};
    std::size_t pending_newlines{0};
    bool found_closing_quote{false};

    while (this->position_ < this->input_.size()) {
      const char current{this->peek()};

      if (current == '\'') {
        if (this->peek(1) == '\'') {
          line_content += '\'';
          this->advance(2);
        } else {
          this->flush_flow_line(buffer, line_content, pending_newlines, true);
          this->advance(1);
          found_closing_quote = true;
          break;
        }
      } else if (current == '\n' || current == '\r') {
        this->flush_flow_line(buffer, line_content, pending_newlines);
        first_line = false;
        this->skip_flow_scalar_line_break(current, pending_newlines);
      } else {
        line_content += current;
        this->advance(1);
      }
    }

    if (!found_closing_quote) [[unlikely]] {
      throw YAMLParseError{"Missing closing quote in single-quoted scalar",
                           start_line, start_column};
    }

    this->validate_trailing_content();

    const auto quoted_raw{
        this->roundtrip_
            ? this->input_.substr(quote_start + 1,
                                  this->position_ - quote_start - 2)
            : std::string_view{}};
    return Token{.type = TokenType::Scalar,
                 .value = buffer,
                 .line = start_line,
                 .column = start_column,
                 .scalar_style = ScalarStyle::SingleQuoted,
                 .multiline = !first_line,
                 .quoted_original = quoted_raw};
  }

  auto flush_flow_line(std::string &buffer, std::string &line_content,
                       std::size_t &pending_newlines,
                       const bool is_final = false,
                       const std::size_t protected_length = 0) -> void {
    if (!is_final) {
      // YAML 1.2.2 Section 7.3.1: only literal trailing white space folds away.
      // A space or tab produced by an escape is content and must be preserved
      while (line_content.size() > protected_length &&
             (line_content.back() == ' ' || line_content.back() == '\t')) {
        line_content.pop_back();
      }
    }

    if (pending_newlines > 0) {
      if (pending_newlines == 1) {
        buffer += ' ';
      } else {
        for (std::size_t count = 1; count < pending_newlines; ++count) {
          buffer += '\n';
        }
      }
      pending_newlines = 0;
    }

    if (!line_content.empty()) {
      buffer += line_content;
    }
    line_content.clear();
  }

  auto skip_flow_scalar_line_break(const char current,
                                   std::size_t &pending_newlines) -> void {
    this->advance(1);
    if (current == '\r' && this->peek() == '\n') {
      this->advance(1);
    }
    pending_newlines++;
    bool space_in_indent{false};
    bool leading_space_run{true};
    // Only spaces count toward indentation, so the leading-space count of the
    // final continuation line, not its column, drives the indentation check
    std::size_t space_indent{0};
    while (this->position_ < this->input_.size()) {
      const char character{this->peek()};
      if (character == ' ') {
        space_in_indent = true;
        if (leading_space_run) {
          space_indent++;
        }
        this->advance(1);
      } else if (character == '\t') {
        // YAML 1.2.2 Section 6.1: when a folded line must reach a block
        // indentation, that indentation is made of spaces, so a tab before any
        // space establishes no indentation
        if (this->flow_level_ == 0 && this->block_indent_ != SIZE_MAX &&
            !space_in_indent) [[unlikely]] {
          throw YAMLParseError{"Tab characters cannot be used for indentation",
                               this->line_, this->column_};
        }
        leading_space_run = false;
        this->advance(1);
      } else if (character == '\n') {
        pending_newlines++;
        space_in_indent = false;
        leading_space_run = true;
        space_indent = 0;
        this->advance(1);
      } else if (character == '\r') {
        pending_newlines++;
        space_in_indent = false;
        leading_space_run = true;
        space_indent = 0;
        this->advance(1);
        if (this->peek() == '\n') {
          this->advance(1);
        }
      } else {
        break;
      }
    }
    this->validate_flow_scalar_continuation(space_indent);
  }

  auto validate_flow_scalar_continuation(const std::size_t space_indent)
      -> void {
    if (this->position_ >= this->input_.size()) {
      return;
    }
    if (this->column_ == 1 && (this->check_document_marker('-') ||
                               this->check_document_marker('.'))) [[unlikely]] {
      throw YAMLParseError{"Document marker inside flow scalar", this->line_,
                           this->column_};
    }
    if (this->flow_level_ == 0 && this->block_indent_ != SIZE_MAX) {
      if (space_indent <= this->block_indent_) [[unlikely]] {
        throw YAMLParseError{"Insufficient indentation in flow scalar",
                             this->line_, this->column_};
      }
    }
  }

  // A flow collection that closes outside any other is read against the block
  // structure around it, so what stands after it answers to that as well
  auto validate_flow_collection_end() -> void {
    // RFC 8259 Section 4: an object member name is a string, so a flow
    // collection standing before a value indicator, which YAML 1.2.2
    // production 193 reads as the implicit key of a block mapping entry,
    // cannot be represented as JSON. PyYAML raises on the unhashable key and
    // js-yaml rejects the complex key, so such a key is rejected rather than
    // read as a document of its own
    if (this->validate_trailing_content() == ':') [[unlikely]] {
      throw YAMLParseError{"Mapping key cannot be a collection", this->line_,
                           this->column_};
    }
  }

  // What stands after the content just read, with the spaces and tabs between
  // skipped over, or the null character where the line or the input ends
  auto validate_trailing_content() -> char {
    auto lookahead{this->position_};
    bool seen_whitespace{false};
    while (lookahead < this->input_.size()) {
      const char character{this->input_[lookahead]};
      if (character == ' ' || character == '\t') {
        seen_whitespace = true;
        lookahead++;
        continue;
      }
      if (character == '\n' || character == '\r') {
        return '\0';
      }
      if (character == '#') {
        if (seen_whitespace) {
          return '\0';
        }
        throw YAMLParseError{"Invalid trailing content", this->line_,
                             this->column_};
      }
      if (character == ':') {
        return character;
      }
      if (this->flow_level_ > 0 && is_flow_indicator(character)) {
        return character;
      }
      throw YAMLParseError{"Invalid trailing content", this->line_,
                           this->column_};
    }

    return '\0';
  }

  auto scan_double_quoted_scalar() -> Token {
    const auto start_line{this->line_};
    const auto start_column{this->column_};
    const auto quote_start{this->position_};

    this->advance(1);

    auto &buffer{this->get_buffer()};
    std::string line_content;
    bool first_line{true};
    std::size_t pending_newlines{0};
    std::size_t protected_length{0};
    bool found_closing_quote{false};

    while (this->position_ < this->input_.size()) {
      const char current{this->peek()};

      if (current == '"') {
        this->flush_flow_line(buffer, line_content, pending_newlines, true);
        this->advance(1);
        found_closing_quote = true;
        break;
      }

      if (current == '\\') {
        this->advance(1);
        if (this->position_ < this->input_.size()) {
          const char escaped{this->peek()};
          switch (escaped) {
            case '0':
              line_content += '\0';
              break;
            case 'a':
              line_content += '\a';
              break;
            case 'b':
              line_content += '\b';
              break;
            case 't':
            case '\t':
              line_content += '\t';
              break;
            case 'n':
              line_content += '\n';
              break;
            case 'v':
              line_content += '\v';
              break;
            case 'f':
              line_content += '\f';
              break;
            case 'r':
              line_content += '\r';
              break;
            case 'e':
              line_content += '\x1b';
              break;
            case ' ':
              line_content += ' ';
              break;
            case '"':
              line_content += '"';
              break;
            case '/':
              line_content += '/';
              break;
            case '\\':
              line_content += '\\';
              break;
            case 'N':
              line_content += "\xc2\x85";
              break;
            case '_':
              line_content += "\xc2\xa0";
              break;
            case 'L':
              line_content += "\xe2\x80\xa8";
              break;
            case 'P':
              line_content += "\xe2\x80\xa9";
              break;
            case 'x':
              this->advance(1);
              line_content += this->parse_hex_escape(2);
              protected_length = line_content.size();
              continue;
            case 'u':
              this->advance(1);
              line_content += this->parse_hex_escape(4);
              protected_length = line_content.size();
              continue;
            case 'U':
              this->advance(1);
              line_content += this->parse_hex_escape(8);
              protected_length = line_content.size();
              continue;
            case '\n':
            case '\r':
              if (escaped == '\r' && this->peek(1) == '\n') {
                this->advance(1);
              }
              this->advance(1);
              while (this->position_ < this->input_.size() &&
                     (this->peek() == ' ' || this->peek() == '\t')) {
                this->advance(1);
              }
              continue;
            default:
              throw YAMLParseError{"Invalid escape sequence in "
                                   "double-quoted scalar",
                                   this->line_, this->column_};
          }
          this->advance(1);
          protected_length = line_content.size();
        }
      } else if (current == '\n' || current == '\r') {
        this->flush_flow_line(buffer, line_content, pending_newlines, false,
                              protected_length);
        protected_length = 0;
        first_line = false;
        this->skip_flow_scalar_line_break(current, pending_newlines);
      } else {
        line_content += current;
        this->advance(1);
      }
    }

    if (!found_closing_quote) [[unlikely]] {
      throw YAMLParseError{"Missing closing quote in double-quoted scalar",
                           start_line, start_column};
    }

    this->validate_trailing_content();

    const auto quoted_raw{
        this->roundtrip_
            ? this->input_.substr(quote_start + 1,
                                  this->position_ - quote_start - 2)
            : std::string_view{}};
    return Token{.type = TokenType::Scalar,
                 .value = buffer,
                 .line = start_line,
                 .column = start_column,
                 .scalar_style = ScalarStyle::DoubleQuoted,
                 .multiline = !first_line,
                 .quoted_original = quoted_raw};
  }

  auto parse_hex_escape(const std::size_t digits) -> std::string {
    std::string hex;
    for (std::size_t index = 0;
         index < digits && this->position_ < this->input_.size(); ++index) {
      hex += this->peek();
      this->advance(1);
    }

    if (hex.size() != digits) [[unlikely]] {
      throw YAMLParseError{"Truncated hex escape sequence", this->line_,
                           this->column_};
    }

    unsigned long codepoint{};
    const auto result =
        std::from_chars(hex.data(), hex.data() + hex.size(), codepoint, 16);
    if (result.ec != std::errc{} || result.ptr != hex.data() + hex.size())
        [[unlikely]] {
      throw YAMLParseError{"Invalid hex escape sequence", this->line_,
                           this->column_};
    }

    // YAML 1.2.2 Section 5.7: an escape names a Unicode scalar value, so a
    // surrogate or out-of-range code point is rejected rather than encoded as
    // malformed UTF-8
    const auto character{static_cast<char32_t>(codepoint)};
    if (!is_valid_codepoint(character)) [[unlikely]] {
      throw YAMLParseError{"Invalid Unicode escape sequence", this->line_,
                           this->column_};
    }

    return codepoint_to_utf8(character);
  }

  auto detect_block_scalar_indent(const std::size_t explicit_indent,
                                  const std::uint64_t start_line,
                                  const std::uint64_t start_column)
      -> std::size_t {
    std::size_t content_indent{0};

    if (explicit_indent > 0) {
      // The content indentation level of a block scalar is the indentation
      // level of the node itself plus the indicator, and the node at the
      // document root sits one level further out than the leftmost column.
      // See https://yaml.org/spec/1.2.2/#8111-block-indentation-indicator
      content_indent = this->block_indent_ == SIZE_MAX
                           ? explicit_indent - 1
                           : this->block_indent_ + explicit_indent;
    } else {
      const auto saved_position{this->position_};
      const auto saved_line{this->line_};
      const auto saved_column{this->column_};

      std::size_t max_leading_empty_indent{0};
      std::size_t current_empty_indent{0};
      bool found_content{false};
      while (this->position_ < this->input_.size()) {
        if (this->peek() == ' ') {
          content_indent++;
          current_empty_indent++;
          this->advance(1);
        } else if (this->peek() == '\n' || this->peek() == '\r') {
          max_leading_empty_indent =
              std::max(current_empty_indent, max_leading_empty_indent);
          content_indent = 0;
          current_empty_indent = 0;
          this->advance(1);
        } else {
          found_content = true;
          break;
        }
      }

      this->position_ = saved_position;
      this->line_ = saved_line;
      this->column_ = saved_column;

      // YAML 1.2.2 production 170 reads the content of a literal at
      // `s-indent(n+m)` where the increment auto-detection yields is positive,
      // so content stands further in than the node holding the scalar. A first
      // non-empty line that stands no further in is a sibling of that node
      // rather than a line of the contents, and at the root there is no node
      // for it to be a sibling of
      const bool first_line_is_content{found_content &&
                                       (this->block_indent_ == SIZE_MAX ||
                                        content_indent > this->block_indent_)};
      if (first_line_is_content) {
        // Section 8.1.1.1: "It is an error for any of the leading empty lines
        // to contain more spaces than the first non-empty line"
        if (max_leading_empty_indent > content_indent) [[unlikely]] {
          throw YAMLParseError{
              "Leading empty line has more spaces than content indentation",
              start_line, start_column};
        }
      } else {
        // Section 8.1.1.1: with no non-empty line of its own the level is
        // "the number of spaces on the longest line", and it still stands
        // further in than the node holding the scalar so that what follows at
        // that node's own level is read as a sibling rather than as content
        content_indent = std::max(content_indent, max_leading_empty_indent);
        if (this->block_indent_ != SIZE_MAX) {
          content_indent = std::max(content_indent, this->block_indent_ + 1);
        }
      }
    }

    return content_indent;
  }

  // One line of a block scalar's content, answering whether the scan
  // carries on past it (YAML 1.2.2 Section 8.1)
  auto scan_block_scalar_line(const ScalarStyle style,
                              const std::size_t content_indent,
                              std::string &buffer, std::string *const original,
                              std::string &original_trailing,
                              std::string &trailing_newlines,
                              std::size_t &blank_line_count,
                              bool &had_line_break,
                              bool &previous_was_more_indented,
                              bool &previous_started_with_whitespace) -> bool {
    std::size_t line_indent{0};
    while (this->position_ < this->input_.size() && this->peek() == ' ') {
      line_indent++;
      this->advance(1);
    }

    // YAML 1.2.2 Section 6.1: the white space of an empty block scalar line
    // is indentation, which is made of spaces, so a tab before any space,
    // leaving the line otherwise blank, is invalid indentation
    if (line_indent == 0 && this->peek() == '\t') {
      auto lookahead{this->position_};
      while (
          lookahead < this->input_.size() &&
          (this->input_[lookahead] == ' ' || this->input_[lookahead] == '\t')) {
        lookahead++;
      }
      if (lookahead >= this->input_.size() || this->input_[lookahead] == '\n' ||
          this->input_[lookahead] == '\r') [[unlikely]] {
        throw YAMLParseError{"Tab characters cannot be used for indentation",
                             this->line_, this->column_};
      }
    }

    // A line that holds only white space, whether it ends with a line break
    // or the end of input, is empty. YAML 1.2.2 Section 8.1.1.1 treats the
    // spaces beyond the content indentation of such a line as content
    const bool blank_line_at_input_end{this->position_ >= this->input_.size()};
    if (this->peek() == '\n' || this->peek() == '\r' ||
        blank_line_at_input_end) {
      if (style == ScalarStyle::Literal) {
        if (line_indent > content_indent) {
          buffer += trailing_newlines;
          trailing_newlines.clear();
          for (std::size_t index = content_indent; index < line_indent;
               ++index) {
            buffer += ' ';
          }
        }
        trailing_newlines += '\n';
      } else {
        blank_line_count++;
        if (original != nullptr) {
          if (line_indent > content_indent) {
            *original += original_trailing;
            original_trailing.clear();
            for (std::size_t index = content_indent; index < line_indent;
                 ++index) {
              *original += ' ';
            }
          }
          original_trailing += '\n';
        }
      }
      if (blank_line_at_input_end) {
        return false;
      }
      this->advance(1);
      if (this->input_[this->position_ - 1] == '\r' && this->peek() == '\n') {
        this->advance(1);
      }
      return true;
    }

    if (line_indent < content_indent) {
      for (std::size_t index = 0; index < line_indent; ++index) {
        this->position_--;
        this->column_--;
      }
      return false;
    }

    // YAML 1.2.2 production 206 forbids a document marker from standing at
    // the start of a line of the bare document, and the marker is only one
    // where white space or the end of input follows it, so a line that
    // merely begins with those three characters is content
    if (line_indent == 0 && (this->check_document_marker('-') ||
                             this->check_document_marker('.'))) {
      return false;
    }

    if (style == ScalarStyle::Literal) {
      buffer += trailing_newlines;
      trailing_newlines.clear();
    } else {
      const bool starts_with_whitespace{this->peek() == '\t'};
      if (had_line_break) {
        const bool preserve_line_break{
            previous_was_more_indented || previous_started_with_whitespace ||
            line_indent > content_indent || starts_with_whitespace};
        if (blank_line_count == 0 && !preserve_line_break) {
          buffer += ' ';
        } else {
          if (preserve_line_break) {
            buffer += '\n';
          }
          for (std::size_t count = 0; count < blank_line_count; ++count) {
            buffer += '\n';
          }
        }
      } else if (blank_line_count > 0) {
        for (std::size_t count = 0; count < blank_line_count; ++count) {
          buffer += '\n';
        }
      }
      blank_line_count = 0;
      had_line_break = false;
      previous_started_with_whitespace = starts_with_whitespace;

      if (original != nullptr) {
        *original += original_trailing;
        original_trailing.clear();
      }
    }

    for (std::size_t index = content_indent; index < line_indent; ++index) {
      buffer += ' ';
      if (original != nullptr) {
        *original += ' ';
      }
    }

    while (this->position_ < this->input_.size() && this->peek() != '\n' &&
           this->peek() != '\r') {
      const auto character{this->peek()};
      buffer += character;
      if (original != nullptr) {
        *original += character;
      }
      this->advance(1);
    }

    if (style == ScalarStyle::Folded) {
      previous_was_more_indented = (line_indent > content_indent);
    }

    if (this->peek() == '\n' || this->peek() == '\r') {
      if (style == ScalarStyle::Literal) {
        trailing_newlines += '\n';
      } else {
        had_line_break = true;
        if (original != nullptr) {
          original_trailing += '\n';
        }
      }
      this->advance(1);
      if (this->input_[this->position_ - 1] == '\r' && this->peek() == '\n') {
        this->advance(1);
      }
    }

    return true;
  }

  auto scan_block_scalar(const ScalarStyle style) -> Token {
    const auto start_line{this->line_};
    const auto start_column{this->column_};

    this->advance(1);

    char chomping{'c'};
    std::size_t explicit_indent{0};
    bool indent_first{false};

    bool seen_header_whitespace{false};
    while (this->position_ < this->input_.size()) {
      const char current{this->peek()};
      if (current == '-') {
        chomping = '-';
        this->advance(1);
      } else if (current == '+') {
        chomping = '+';
        this->advance(1);
      } else if (is_positive_digit(current)) {
        explicit_indent = static_cast<std::size_t>(current - '0');
        if (chomping == 'c') {
          indent_first = true;
        }
        this->advance(1);
      } else if (current == ' ' || current == '\t') {
        seen_header_whitespace = true;
        this->advance(1);
      } else if (current == '#' && seen_header_whitespace) {
        const auto comment_start{this->position_};
        // YAML 1.2.2 Section 6.6 ends a comment at a line break, and Section
        // 5.4 counts a lone carriage return as one
        while (this->position_ < this->input_.size() && this->peek() != '\n' &&
               this->peek() != '\r') {
          this->advance(1);
        }
        if (this->roundtrip_) {
          this->block_scalar_comment_ = this->input_.substr(
              comment_start, this->position_ - comment_start);
        }
      } else if (current == '\n' || current == '\r') {
        break;
      } else {
        throw YAMLParseError{"Invalid content in block scalar header",
                             this->line_, this->column_};
      }
    }

    bool header_line_break{false};
    if (this->peek() == '\n' || this->peek() == '\r') {
      header_line_break = true;
      this->advance(1);
      if (this->input_[this->position_ - 1] == '\r' && this->peek() == '\n') {
        this->advance(1);
      }
    }

    auto &buffer{this->get_buffer()};

    // For folded scalars in roundtrip mode, build a parallel buffer that
    // preserves original line breaks (literal-style) for round-trip output
    const bool build_original{style == ScalarStyle::Folded && this->roundtrip_};
    std::string *original{nullptr};
    std::string original_trailing;
    if (build_original) {
      original = &this->get_buffer();
    }

    const auto content_indent{this->detect_block_scalar_indent(
        explicit_indent, start_line, start_column)};

    std::size_t blank_line_count{0};
    bool previous_was_more_indented{false};
    bool previous_started_with_whitespace{false};
    bool had_line_break{false};
    std::string trailing_newlines;

    while (this->position_ < this->input_.size()) {
      if (!this->scan_block_scalar_line(
              style, content_indent, buffer, original, original_trailing,
              trailing_newlines, blank_line_count, had_line_break,
              previous_was_more_indented, previous_started_with_whitespace)) {
        break;
      }
    }

    if (chomping == '+') {
      if (style == ScalarStyle::Literal) {
        buffer += trailing_newlines;
      } else {
        if (had_line_break) {
          buffer += '\n';
        }
        for (std::size_t count = 0; count < blank_line_count; ++count) {
          buffer += '\n';
        }
        if (original != nullptr) {
          *original += original_trailing;
        }
      }

      // YAML 1.2.2 Section 8.1.1.2: keep chomping preserves the line break that
      // ends an otherwise empty block scalar header, in both the literal and
      // the folded styles
      if (buffer.empty() && header_line_break) {
        buffer += '\n';
      }
    } else if (chomping == 'c' && !buffer.empty()) {
      if (style == ScalarStyle::Literal) {
        if (!trailing_newlines.empty()) {
          buffer += '\n';
        }
      } else {
        // Every empty line counted here follows a line of content, and that
        // content line was only left behind by the line break that ends it,
        // which is the very break the parallel buffer is holding
        assert(had_line_break || blank_line_count == 0);
        assert(!had_line_break || original == nullptr ||
               !original_trailing.empty());
        if (had_line_break) {
          buffer += '\n';
          if (original != nullptr) {
            *original += '\n';
          }
        }
      }
    }

    BlockChomping block_chomping{BlockChomping::Clip};
    if (chomping == '-') {
      block_chomping = BlockChomping::Strip;
    } else if (chomping == '+') {
      block_chomping = BlockChomping::Keep;
    }

    return Token{.type = TokenType::Scalar,
                 .value = buffer,
                 .line = start_line,
                 .column = start_column,
                 .scalar_style = style,
                 .chomping = block_chomping,
                 .block_original = (original != nullptr)
                                       ? std::string_view{*original}
                                       : std::string_view{},
                 .explicit_indent = explicit_indent,
                 .indent_before_chomping = indent_first};
  }

  // Reads the content of the line the reader stands on into a plain scalar
  // already under way, and answers where that content ends
  auto absorb_plain_line(const bool in_flow, const bool used_multiline,
                         std::string *const buffer,
                         std::string &pending_whitespace) -> std::size_t {
    assert(this->position_ < this->input_.size());
    const auto line_start{this->position_};

    while (this->position_ < this->input_.size()) {
      const char current{this->peek()};

      if (current == ':') {
        const char after{this->peek(1)};
        if (after == '\0' || is_whitespace(after)) {
          break;
        }
        if (in_flow && is_flow_indicator(after)) {
          break;
        }
      }

      if (current == '#') {
        assert(this->position_ > line_start);
        const char before{this->input_[this->position_ - 1]};
        if (before == ' ' || before == '\t') {
          break;
        }
      }

      if (in_flow && is_flow_indicator(current)) {
        break;
      }

      if (current == '\n' || current == '\r') {
        break;
      }

      this->advance(1);
    }

    auto segment_end{this->position_};
    while (segment_end > line_start &&
           (this->input_[segment_end - 1] == ' ' ||
            this->input_[segment_end - 1] == '\t')) {
      segment_end--;
    }

    const auto segment{
        this->input_.substr(line_start, segment_end - line_start)};

    if (!segment.empty()) {
      if (used_multiline) {
        *buffer += pending_whitespace;
        *buffer += segment;
      }
      pending_whitespace.clear();
    }

    return segment_end;
  }

  // Whether another line carries a plain scalar on, leaving the reader on the
  // first character of that line when it does and where it stood when it does
  // not
  auto takes_another_plain_line(const bool in_flow,
                                const std::size_t min_indent,
                                std::size_t &newline_count) -> bool {
    if (this->position_ >= this->input_.size()) {
      return false;
    }

    const char current{this->peek()};
    if (current != '\n' && current != '\r') {
      return false;
    }

    const auto saved_position{this->position_};
    const auto saved_line{this->line_};
    const auto saved_column{this->column_};

    newline_count = 0;
    std::size_t next_line_indent{0};

    while (this->position_ < this->input_.size()) {
      const char character{this->peek()};
      if (character == '\n') {
        newline_count++;
        this->advance(1);
        next_line_indent = 0;
      } else if (character == '\r') {
        newline_count++;
        this->advance(1);
        if (this->peek() == '\n') {
          this->advance(1);
        }
        next_line_indent = 0;
      } else if (character == ' ' || character == '\t') {
        next_line_indent++;
        this->advance(1);
      } else {
        break;
      }
    }

    if (this->position_ >= this->input_.size()) {
      this->position_ = saved_position;
      this->line_ = saved_line;
      this->column_ = saved_column;
      return false;
    }

    if (next_line_indent < min_indent) {
      this->position_ = saved_position;
      this->line_ = saved_line;
      this->column_ = saved_column;
      return false;
    }

    const char next_char{this->peek()};

    if (in_flow && is_flow_indicator(next_char)) {
      this->position_ = saved_position;
      this->line_ = saved_line;
      this->column_ = saved_column;
      return false;
    }

    if (!in_flow && this->line_contains_mapping_key()) {
      this->position_ = saved_position;
      this->line_ = saved_line;
      this->column_ = saved_column;
      return false;
    }

    // Production 206 only forbids a document marker that white space or the
    // end of input follows, so a line that merely begins with those three
    // characters carries on the scalar
    if (next_line_indent == 0 && (this->check_document_marker('-') ||
                                  this->check_document_marker('.'))) {
      this->position_ = saved_position;
      this->line_ = saved_line;
      this->column_ = saved_column;
      return false;
    }

    if (next_char == '#') {
      this->position_ = saved_position;
      this->line_ = saved_line;
      this->column_ = saved_column;
      return false;
    }

    return true;
  }

  auto scan_plain_scalar() -> Token {
    const auto start_line{this->line_};
    const auto start_column{this->column_};
    const auto start_position{this->position_};
    const bool in_flow{this->flow_level_ > 0};

    // YAML 1.2.2 production 126 writes `ns-plain-first(c)` as `( ns-char -
    // c-indicator ) | ( ( "?" | ":" | "-" ) /* Followed by an ns-plain-safe(c)
    // */ )` and production 129 takes the flow indicators out of
    // `ns-plain-safe-in`, so inside a flow collection one of those three opens
    // a scalar only when a character that is neither white space nor a flow
    // indicator follows. A colon that one of those follows is read as a value
    // indicator instead, so it never arrives here
    if (in_flow) {
      const char first{this->peek()};
      if (first == '-' || first == '?') {
        const char after{this->peek(1)};
        if (after == '\0' || is_whitespace(after) || is_flow_indicator(after))
            [[unlikely]] {
          throw YAMLParseError{"Invalid plain scalar start in flow context",
                               start_line, start_column};
        }
      }
    }

    const std::size_t min_indent{
        in_flow
            ? 0
            : (this->block_indent_ == SIZE_MAX ? 0 : this->block_indent_ + 1)};
    bool used_multiline{false};
    std::string pending_whitespace;
    std::string *buffer{nullptr};

    std::size_t newline_count{0};
    auto segment_end{this->absorb_plain_line(in_flow, used_multiline, buffer,
                                             pending_whitespace)};
    while (this->takes_another_plain_line(in_flow, min_indent, newline_count)) {
      if (!used_multiline) {
        buffer = &this->get_buffer();
        *buffer =
            this->input_.substr(start_position, segment_end - start_position);
      }
      used_multiline = true;
      if (newline_count == 1) {
        pending_whitespace = " ";
      } else {
        pending_whitespace = std::string(newline_count - 1, '\n');
      }
      segment_end = this->absorb_plain_line(in_flow, used_multiline, buffer,
                                            pending_whitespace);
    }

    if (used_multiline) {
      // A plain scalar opens on a character that is no white space, so every
      // scan back over trailing white space stops on it at the latest
      assert(!is_whitespace(this->input_[start_position]));
      auto raw_end{this->position_};
      while (this->input_[raw_end - 1] == ' ' ||
             this->input_[raw_end - 1] == '\t') {
        raw_end--;
      }
      return Token{.type = TokenType::Scalar,
                   .value = *buffer,
                   .line = start_line,
                   .column = start_column,
                   .scalar_style = ScalarStyle::Plain,
                   .multiline = true,
                   .block_original =
                       this->roundtrip_
                           ? this->input_.substr(start_position,
                                                 raw_end - start_position)
                           : std::string_view{}};
    }

    assert(!is_whitespace(this->input_[start_position]));
    auto length{this->position_ - start_position};
    while (this->input_[start_position + length - 1] == ' ' ||
           this->input_[start_position + length - 1] == '\t') {
      length--;
    }

    return Token{.type = TokenType::Scalar,
                 .value = this->input_.substr(start_position, length),
                 .line = start_line,
                 .column = start_column,
                 .scalar_style = ScalarStyle::Plain};
  }

  auto get_buffer() -> std::string & {
    this->scalar_buffers_.emplace_back();
    return this->scalar_buffers_.back();
  }

  std::string_view input_;
  std::size_t bom_length_{0};
  std::size_t position_{0};
  std::uint64_t line_{1};
  std::uint64_t column_{1};
  std::size_t flow_level_{0};
  bool stream_started_{false};
  bool last_was_json_like_{false};
  bool tab_at_line_start_{false};
  bool after_block_indicator_{false};
  bool separation_tab_after_indicator_{false};
  bool tab_in_line_indent_{false};
  bool crossed_newline_{false};
  // The highest indentation a flow continuation line may share with its
  // enclosing block, captured when the outermost flow collection opens so that
  // inner block-indent updates do not disturb it. A continuation line must be
  // indented with more spaces than this. SIZE_MAX means the flow is not nested
  // in a block, so no requirement applies
  std::size_t flow_base_indent_{SIZE_MAX};
  // The count of leading spaces on the current line, before the first tab or
  // non-space character. Only spaces count as YAML indentation
  std::size_t line_leading_spaces_{0};
  bool roundtrip_{false};
  std::uint64_t comment_reference_line_{0};
  std::optional<std::string> inline_comment_buffer_;
  std::optional<std::string> block_scalar_comment_;
  std::vector<std::string> preceding_comments_buffer_;
  // SIZE_MAX means "not set" (top-level), 0 means parent at indent 0
  std::size_t block_indent_{SIZE_MAX};
  std::deque<std::string> scalar_buffers_;
};

} // namespace sourcemeta::core::yaml

#endif
