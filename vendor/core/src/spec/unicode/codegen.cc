#include <sourcemeta/core/io.h>
#include <sourcemeta/core/numeric.h>
#include <sourcemeta/core/options.h>
#include <sourcemeta/core/text.h>
#include <sourcemeta/core/unicode_ucd.h>

#include <algorithm>     // std::ranges::sort, std::ranges::find
#include <array>         // std::array, std::to_array
#include <cstddef>       // std::size_t, std::ptrdiff_t
#include <cstdint>       // std::uint8_t, std::uint16_t, std::uint32_t,
                         // std::uint64_t
#include <cstdlib>       // EXIT_FAILURE, EXIT_SUCCESS
#include <exception>     // std::exception
#include <filesystem>    // std::filesystem::path
#include <ios>           // std::hex, std::uppercase, std::dec
#include <iostream>      // std::cerr
#include <map>           // std::map
#include <optional>      // std::optional, std::nullopt
#include <ostream>       // std::ostream
#include <ranges>        // std::views::transform
#include <regex>         // std::regex, std::regex_match, std::smatch,
                         // std::cmatch
#include <span>          // std::span
#include <stdexcept>     // std::runtime_error
#include <string>        // std::string
#include <string_view>   // std::string_view
#include <unordered_map> // std::unordered_map
#include <unordered_set> // std::unordered_set
#include <utility>       // std::move, std::pair
#include <vector>        // std::vector

namespace {

constexpr std::size_t TOTAL_CODEPOINTS{0x110000};
constexpr std::size_t TABLE_PAGE_SHIFT{10};
constexpr std::size_t TABLE_PAGE_SIZE{1 << TABLE_PAGE_SHIFT};
constexpr std::size_t NUM_PAGES{TOTAL_CODEPOINTS / TABLE_PAGE_SIZE};
constexpr std::size_t MAPPING_OFFSET_BITS{14};
constexpr std::size_t MAPPING_OFFSET_MASK{(1U << MAPPING_OFFSET_BITS) - 1U};
constexpr std::size_t MAPPING_LENGTH_MAXIMUM{
    (1U << (16U - MAPPING_OFFSET_BITS)) - 1U};

constexpr auto JOINING_TYPE_ORDER{std::to_array<std::string_view>({
#define SOURCEMETA_CORE_UCD_ALIAS_ENTRY(name, alias) alias,
    SOURCEMETA_CORE_JOINING_TYPE_LIST(SOURCEMETA_CORE_UCD_ALIAS_ENTRY)
#undef SOURCEMETA_CORE_UCD_ALIAS_ENTRY
})};

constexpr auto BIDI_CLASS_ORDER{std::to_array<std::string_view>({
#define SOURCEMETA_CORE_UCD_ALIAS_ENTRY(name, alias) alias,
    SOURCEMETA_CORE_BIDI_CLASS_LIST(SOURCEMETA_CORE_UCD_ALIAS_ENTRY)
#undef SOURCEMETA_CORE_UCD_ALIAS_ENTRY
})};

constexpr auto NFC_QUICK_CHECK_ORDER{std::to_array<std::string_view>({
#define SOURCEMETA_CORE_UCD_ALIAS_ENTRY(name, alias) alias,
    SOURCEMETA_CORE_NFC_QUICK_CHECK_LIST(SOURCEMETA_CORE_UCD_ALIAS_ENTRY)
#undef SOURCEMETA_CORE_UCD_ALIAS_ENTRY
})};

constexpr auto UNICODE_SCRIPT_ORDER{std::to_array<std::string_view>({
#define SOURCEMETA_CORE_UCD_ALIAS_ENTRY(name, alias) alias,
    SOURCEMETA_CORE_UNICODE_SCRIPT_LIST(SOURCEMETA_CORE_UCD_ALIAS_ENTRY)
#undef SOURCEMETA_CORE_UCD_ALIAS_ENTRY
})};

constexpr auto GENERAL_CATEGORY_ORDER{std::to_array<std::string_view>({
#define SOURCEMETA_CORE_UCD_ALIAS_ENTRY(name, alias) alias,
    SOURCEMETA_CORE_GENERAL_CATEGORY_LIST(SOURCEMETA_CORE_UCD_ALIAS_ENTRY)
#undef SOURCEMETA_CORE_UCD_ALIAS_ENTRY
})};

// Per UAX #44, these general category values only group other values together
// and never describe a codepoint on their own
constexpr auto GENERAL_CATEGORY_GROUPS{
    std::to_array<std::string_view>({"LC", "L", "M", "N", "P", "S", "Z", "C"})};

using ValueMap = std::map<std::string, std::uint8_t, std::less<>>;

struct PropertyEntry {
  std::uint32_t first;
  std::uint32_t last;
  std::uint8_t value;
};

struct TwoStageTable {
  std::vector<std::uint16_t> stage1;
  std::vector<std::uint8_t> stage2;
};

struct MappingTable {
  std::vector<char32_t> blob;
  std::vector<std::uint16_t> stage1;
  std::vector<std::uint16_t> stage2;
};

struct CanonicalCompositionTriple {
  std::uint32_t starter;
  std::uint32_t combining;
  std::uint32_t composed;
};

struct UCDEntry {
  std::uint32_t first;
  std::uint32_t last;
  std::string trailing;
  bool is_missing;
};

auto parse_hex_codepoint(const std::string_view token) -> std::uint32_t {
  const auto parsed{sourcemeta::core::to_uint32_t(token, 16)};
  if (!parsed.has_value() || parsed.value() > 0x10FFFF) {
    throw std::runtime_error{std::string{"Invalid codepoint: "}.append(token)};
  }
  return parsed.value();
}

auto canonical_index(const std::span<const std::string_view> order,
                     const std::span<const std::string_view> aliases)
    -> std::uint8_t {
  for (const auto alias : aliases) {
    for (std::size_t index{0}; index < order.size(); index += 1) {
      if (alias == order[index]) {
        return static_cast<std::uint8_t>(index);
      }
    }
  }
  throw std::runtime_error{"Alias not in canonical order"};
}

auto joining_type_index(const std::span<const std::string_view> aliases)
    -> std::uint8_t {
  return canonical_index(JOINING_TYPE_ORDER, aliases);
}

auto bidi_class_index(const std::span<const std::string_view> aliases)
    -> std::uint8_t {
  return canonical_index(BIDI_CLASS_ORDER, aliases);
}

auto unicode_script_index(const std::span<const std::string_view> aliases)
    -> std::uint8_t {
  return canonical_index(UNICODE_SCRIPT_ORDER, aliases);
}

auto nfc_quick_check_index(const std::span<const std::string_view> aliases)
    -> std::uint8_t {
  return canonical_index(NFC_QUICK_CHECK_ORDER, aliases);
}

auto general_category_index(const std::span<const std::string_view> aliases)
    -> std::optional<std::uint8_t> {
  if (std::ranges::find(GENERAL_CATEGORY_GROUPS, aliases.front()) !=
      GENERAL_CATEGORY_GROUPS.end()) {
    return std::nullopt;
  }
  return canonical_index(GENERAL_CATEGORY_ORDER, aliases);
}

template <typename Callback>
auto for_each_ucd_entry(std::istream &stream, Callback callback) -> void {
  static const std::regex LINE_RE{
      R"(^([0-9A-Fa-f]+)(?:\.\.([0-9A-Fa-f]+))?\s*;\s*(.*)$)"};
  static const std::regex MISSING_RE{R"(^#\s*@missing:\s*(.+?)\s*$)"};

  sourcemeta::core::for_each_line(stream, [&](const std::string_view raw_line) {
    const auto trimmed{sourcemeta::core::trim(raw_line)};
    if (trimmed.empty()) {
      return;
    }
    std::string content;
    bool is_missing{false};
    if (trimmed.front() == '#') {
      std::cmatch match;
      if (!std::regex_match(trimmed.data(), trimmed.data() + trimmed.size(),
                            match, MISSING_RE)) {
        return;
      }
      content = match[1].str();
      is_missing = true;
    } else {
      content = std::string{
          sourcemeta::core::trim(sourcemeta::core::take_until(trimmed, '#'))};
    }
    std::smatch match;
    if (!std::regex_match(content, match, LINE_RE)) {
      throw std::runtime_error{
          std::string{"Unparseable UCD line: "}.append(content)};
    }
    UCDEntry entry;
    entry.first = parse_hex_codepoint(match[1].str());
    entry.last =
        match[2].matched ? parse_hex_codepoint(match[2].str()) : entry.first;
    entry.trailing = match[3].str();
    entry.is_missing = is_missing;
    callback(entry);
  });
}

auto parse_property_file(const std::filesystem::path &input_path,
                         const ValueMap &value_map,
                         const std::optional<std::string_view> property_filter,
                         const std::optional<std::string_view> default_value)
    -> std::vector<PropertyEntry> {
  auto stream{sourcemeta::core::read_file(input_path)};
  std::vector<PropertyEntry> missing;
  std::vector<PropertyEntry> data;
  if (default_value.has_value()) {
    const auto default_iterator{value_map.find(default_value.value())};
    if (default_iterator == value_map.end()) {
      throw std::runtime_error{std::string{"Unknown property value: "}.append(
          default_value.value())};
    }
    missing.push_back(
        {.first = 0, .last = 0x10FFFF, .value = default_iterator->second});
  }
  for_each_ucd_entry(stream, [&](const UCDEntry &entry) {
    std::string_view value_token;
    if (property_filter.has_value()) {
      const auto split{sourcemeta::core::split_once(entry.trailing, ';')};
      const auto property_token{split.has_value()
                                    ? sourcemeta::core::trim(split->first)
                                    : std::string_view{entry.trailing}};
      if (property_token != property_filter.value()) {
        return;
      }
      value_token = split.has_value() ? sourcemeta::core::trim(split->second)
                                      : std::string_view{};
    } else {
      value_token = entry.trailing;
    }
    const auto value_it{value_map.find(value_token)};
    if (value_it == value_map.end()) {
      throw std::runtime_error{
          std::string{"Unknown property value: "}.append(value_token)};
    }
    (entry.is_missing ? missing : data)
        .push_back({.first = entry.first,
                    .last = entry.last,
                    .value = value_it->second});
  });
  std::vector<PropertyEntry> result;
  result.reserve(missing.size() + data.size());
  result.insert(result.end(), missing.begin(), missing.end());
  result.insert(result.end(), data.begin(), data.end());
  return result;
}

auto parse_full_composition_exclusions(const std::filesystem::path &input_path)
    -> std::unordered_set<std::uint32_t> {
  auto stream{sourcemeta::core::read_file(input_path)};
  std::unordered_set<std::uint32_t> result;
  for_each_ucd_entry(stream, [&](const UCDEntry &entry) {
    const auto split{sourcemeta::core::split_once(entry.trailing, ';')};
    const auto property{split.has_value() ? sourcemeta::core::trim(split->first)
                                          : std::string_view{entry.trailing}};
    if (property != "Full_Composition_Exclusion") {
      return;
    }
    for (std::uint32_t codepoint{entry.first}; codepoint <= entry.last;
         codepoint += 1) {
      result.insert(codepoint);
    }
  });
  return result;
}

auto parse_explicit_composition_exclusions(
    const std::filesystem::path &input_path)
    -> std::unordered_set<std::uint32_t> {
  auto stream{sourcemeta::core::read_file(input_path)};
  std::unordered_set<std::uint32_t> result;
  sourcemeta::core::for_each_line(stream, [&](const std::string_view raw_line) {
    const auto line{
        sourcemeta::core::trim(sourcemeta::core::take_until(raw_line, '#'))};
    if (line.empty()) {
      return;
    }
    result.insert(parse_hex_codepoint(line));
  });
  return result;
}

template <typename ValueFn>
auto build_alias_map(const std::filesystem::path &aliases_path,
                     const std::string_view property_short, ValueFn value_fn)
    -> ValueMap {
  ValueMap result;
  auto stream{sourcemeta::core::read_file(aliases_path)};
  sourcemeta::core::for_each_line(stream, [&](const std::string_view raw_line) {
    const auto line{
        sourcemeta::core::trim(sourcemeta::core::take_until(raw_line, '#'))};
    if (line.empty()) {
      return;
    }
    std::vector<std::string_view> fields;
    sourcemeta::core::split(line, ';', [&](const std::string_view field) {
      const auto trimmed{sourcemeta::core::trim(field)};
      if (!trimmed.empty()) {
        fields.push_back(trimmed);
      }
    });
    if (fields.empty() || fields.front() != property_short) {
      return;
    }
    if (fields.size() < 2) {
      throw std::runtime_error{std::string{
          "PropertyValueAliases.txt: missing aliases for property: "}
                                   .append(property_short)};
    }
    const std::span<const std::string_view> aliases{fields.begin() + 1,
                                                    fields.end()};
    const std::optional<std::uint8_t> value{value_fn(aliases)};
    if (!value.has_value()) {
      return;
    }
    for (const auto alias : aliases) {
      result[std::string{alias}] = value.value();
    }
  });
  return result;
}

struct UnicodeData {
  std::map<std::uint32_t, std::vector<std::uint32_t>> decompositions;
  std::unordered_map<std::uint32_t, std::uint8_t> ccc;
};

auto parse_unicode_data(const std::filesystem::path &input_path)
    -> UnicodeData {
  auto stream{sourcemeta::core::read_file(input_path)};
  UnicodeData result;
  for_each_ucd_entry(stream, [&](const UCDEntry &entry) {
    if (entry.first != entry.last) {
      throw std::runtime_error{
          "UnicodeData.txt: codepoint range not supported"};
    }
    std::array<std::string_view, 5> rest{};
    std::size_t count{0};
    sourcemeta::core::split(entry.trailing, ';',
                            [&](const std::string_view field) {
                              if (count < rest.size()) {
                                rest[count] = field;
                              }
                              count += 1;
                            });
    if (count < rest.size()) {
      throw std::runtime_error{
          std::string{"UnicodeData.txt: too few fields in line: "}.append(
              entry.trailing)};
    }
    const auto ccc_token{sourcemeta::core::trim(rest[2])};
    const auto ccc_value{sourcemeta::core::to_uint32_t(ccc_token)};
    if (!ccc_value.has_value() || ccc_value.value() > 0xFFU) {
      throw std::runtime_error{
          std::string{"UnicodeData.txt: invalid CCC: "}.append(ccc_token)};
    }
    if (ccc_value.value() != 0) {
      result.ccc[entry.first] = static_cast<std::uint8_t>(ccc_value.value());
    }
    const auto decomp_field{sourcemeta::core::trim(rest[4])};
    if (decomp_field.empty() || decomp_field.front() == '<') {
      return;
    }
    std::vector<std::uint32_t> decomposition;
    sourcemeta::core::split(
        decomp_field, ' ', [&](const std::string_view token) {
          const auto trimmed{sourcemeta::core::trim(token)};
          if (!trimmed.empty()) {
            decomposition.push_back(parse_hex_codepoint(trimmed));
          }
        });
    if (decomposition.size() > 2) {
      throw std::runtime_error{
          std::string{"UnicodeData.txt: canonical decomposition has more than "
                      "2 codepoints"}};
    }
    result.decompositions[entry.first] = std::move(decomposition);
  });
  return result;
}

auto parse_case_folding(const std::filesystem::path &input_path)
    -> std::map<std::uint32_t, std::vector<std::uint32_t>> {
  auto stream{sourcemeta::core::read_file(input_path)};
  std::map<std::uint32_t, std::vector<std::uint32_t>> result;
  for_each_ucd_entry(stream, [&](const UCDEntry &entry) {
    if (entry.first != entry.last) {
      throw std::runtime_error{
          "CaseFolding.txt: codepoint range not supported"};
    }
    std::array<std::string_view, 2> rest{};
    std::size_t count{0};
    sourcemeta::core::split(entry.trailing, ';',
                            [&](const std::string_view field) {
                              if (count < rest.size()) {
                                rest[count] = field;
                              }
                              count += 1;
                            });
    if (count < rest.size()) {
      throw std::runtime_error{
          std::string{"CaseFolding.txt: too few fields in line: "}.append(
              entry.trailing)};
    }
    // Full case folding takes the common and full mappings, leaving out the
    // simple ones and the Turkic ones
    const auto status{sourcemeta::core::trim(rest[0])};
    if (status == "S" || status == "T") {
      return;
    }
    if (status != "C" && status != "F") {
      throw std::runtime_error{
          std::string{"CaseFolding.txt: unknown status: "}.append(status)};
    }
    std::vector<std::uint32_t> folding;
    sourcemeta::core::split(sourcemeta::core::trim(rest[1]), ' ',
                            [&](const std::string_view token) {
                              const auto trimmed{sourcemeta::core::trim(token)};
                              if (!trimmed.empty()) {
                                folding.push_back(parse_hex_codepoint(trimmed));
                              }
                            });
    if (folding.empty()) {
      throw std::runtime_error{
          std::string{"CaseFolding.txt: empty mapping in line: "}.append(
              entry.trailing)};
    }
    if (!result.emplace(entry.first, std::move(folding)).second) {
      throw std::runtime_error{
          std::string{"CaseFolding.txt: more than one full case folding for "
                      "a codepoint"}};
    }
  });
  return result;
}

// The Canonical_Combining_Class of a code point, which is zero for every code
// point the data file gives none to
auto canonical_combining_class(
    const std::unordered_map<std::uint32_t, std::uint8_t> &ccc,
    const std::uint32_t codepoint) -> std::uint8_t {
  const auto found{ccc.find(codepoint)};
  return found == ccc.end() ? std::uint8_t{0} : found->second;
}

auto build_canonical_compositions(
    const std::map<std::uint32_t, std::vector<std::uint32_t>> &decompositions,
    const std::unordered_map<std::uint32_t, std::uint8_t> &ccc,
    const std::unordered_set<std::uint32_t> &full_exclusions,
    const std::unordered_set<std::uint32_t> &explicit_exclusions)
    -> std::vector<CanonicalCompositionTriple> {
  for (const auto codepoint : explicit_exclusions) {
    if (!full_exclusions.contains(codepoint)) {
      throw std::runtime_error{
          std::string{"CompositionExclusions.txt has entries missing from "
                      "Full_Composition_Exclusion"}};
    }
  }
  std::vector<CanonicalCompositionTriple> triples;
  for (const auto &[composed, decomposition] : decompositions) {
    if (decomposition.size() != 2 ||
        canonical_combining_class(ccc, composed) != 0 ||
        canonical_combining_class(ccc, decomposition[0]) != 0 ||
        full_exclusions.contains(composed)) {
      continue;
    }
    triples.push_back({.starter = decomposition[0],
                       .combining = decomposition[1],
                       .composed = composed});
  }
  std::ranges::sort(triples, [](const CanonicalCompositionTriple &left,
                                const CanonicalCompositionTriple &right) {
    return std::tie(left.starter, left.combining, left.composed) <
           std::tie(right.starter, right.combining, right.composed);
  });
  return triples;
}

template <typename T>
auto build_page_table(const std::span<const T> values)
    -> std::pair<std::vector<std::uint16_t>, std::vector<T>> {
  std::unordered_map<std::string, std::uint16_t> page_to_id;
  std::vector<std::uint16_t> stage1;
  std::vector<T> stage2;
  stage1.reserve(NUM_PAGES);
  for (std::size_t page_index{0}; page_index < NUM_PAGES; page_index += 1) {
    const auto page_start{page_index * TABLE_PAGE_SIZE};
    const std::string page_key{
        reinterpret_cast<const char *>(values.data() + page_start),
        TABLE_PAGE_SIZE * sizeof(T)};
    const auto existing{page_to_id.find(page_key)};
    if (existing != page_to_id.end()) {
      stage1.push_back(existing->second);
      continue;
    }
    const auto new_id{
        static_cast<std::uint16_t>(stage2.size() / TABLE_PAGE_SIZE)};
    page_to_id.emplace(page_key, new_id);
    stage2.insert(stage2.end(),
                  values.begin() + static_cast<std::ptrdiff_t>(page_start),
                  values.begin() + static_cast<std::ptrdiff_t>(
                                       page_start + TABLE_PAGE_SIZE));
    stage1.push_back(new_id);
  }
  return {std::move(stage1), std::move(stage2)};
}

auto build_mapping_pages(
    const std::map<std::uint32_t, std::vector<std::uint32_t>> &mappings)
    -> MappingTable {
  std::vector<char32_t> blob;
  std::vector<std::uint16_t> packed(TOTAL_CODEPOINTS, 0);
  for (const auto &[codepoint, mapping] : mappings) {
    const auto offset{blob.size()};
    if (offset > MAPPING_OFFSET_MASK) {
      throw std::runtime_error{std::string{"mapping blob exceeds offset cap"}};
    }
    if (mapping.size() > MAPPING_LENGTH_MAXIMUM) {
      throw std::runtime_error{std::string{"mapping exceeds length cap"}};
    }
    for (const auto value : mapping) {
      blob.push_back(static_cast<char32_t>(value));
    }
    packed[codepoint] = static_cast<std::uint16_t>(
        (mapping.size() << MAPPING_OFFSET_BITS) | offset);
  }
  auto [stage1, stage2] = build_page_table<std::uint16_t>(std::span{packed});
  return {.blob = std::move(blob),
          .stage1 = std::move(stage1),
          .stage2 = std::move(stage2)};
}

auto build_pages(const std::vector<PropertyEntry> &entries) -> TwoStageTable {
  std::vector<std::uint8_t> values(TOTAL_CODEPOINTS, 0);
  for (const auto &entry : entries) {
    for (std::uint32_t codepoint{entry.first}; codepoint <= entry.last;
         codepoint += 1) {
      values[codepoint] = entry.value;
    }
  }
  auto [stage1, stage2] = build_page_table<std::uint8_t>(std::span{values});
  return {.stage1 = std::move(stage1), .stage2 = std::move(stage2)};
}

template <typename T, typename Format>
auto emit_row(std::ostream &stream, const std::span<const T> items,
              const std::size_t row_width, Format format) -> void {
  for (std::size_t offset{0}; offset < items.size(); offset += row_width) {
    stream << "    ";
    const auto upper{offset + row_width < items.size() ? offset + row_width
                                                       : items.size()};
    for (std::size_t column{offset}; column < upper; column += 1) {
      if (column > offset) {
        stream << ", ";
      }
      format(stream, items[column]);
    }
    stream << ",\n";
  }
}

auto emit_decimal(std::ostream &stream, const std::uint64_t value) -> void {
  stream << value;
}

auto emit_hex(std::ostream &stream, const std::uint64_t value) -> void {
  stream << "0x" << std::hex << std::uppercase << value << std::dec;
}

auto emit_property(std::ostream &stream, const std::string_view prefix,
                   const TwoStageTable &table) -> void {
  stream << "constexpr std::uint16_t " << prefix << "_STAGE1["
         << table.stage1.size() << "] = {\n";
  emit_row<std::uint16_t>(stream, table.stage1, 16, emit_decimal);
  stream << "};\n\n";
  stream << "constexpr std::uint8_t " << prefix << "_STAGE2["
         << table.stage2.size() << "] = {\n";
  emit_row<std::uint8_t>(stream, table.stage2, 16, emit_decimal);
  stream << "};\n\n";
}

auto emit_mapping(std::ostream &stream, const std::string_view prefix,
                  const MappingTable &table) -> void {
  stream << "constexpr char32_t " << prefix << "_BLOB[" << table.blob.size()
         << "] = {\n";
  emit_row<char32_t>(stream, table.blob, 8, emit_hex);
  stream << "};\n\n";
  stream << "constexpr std::uint16_t " << prefix << "_STAGE1["
         << table.stage1.size() << "] = {\n";
  emit_row<std::uint16_t>(stream, table.stage1, 16, emit_decimal);
  stream << "};\n\n";
  stream << "constexpr std::uint16_t " << prefix << "_STAGE2["
         << table.stage2.size() << "] = {\n";
  emit_row<std::uint16_t>(stream, table.stage2, 16, emit_decimal);
  stream << "};\n\n";
}

auto emit_canonical_composition(
    std::ostream &stream,
    const std::vector<CanonicalCompositionTriple> &triples) -> void {
  stream << "struct CanonicalCompositionEntry {\n"
         << "  char32_t starter;\n"
         << "  char32_t combining;\n"
         << "  char32_t composed;\n"
         << "};\n\n"
         << "constexpr CanonicalCompositionEntry CANONICAL_COMPOSITIONS["
         << triples.size() << "] = {\n";
  emit_row<CanonicalCompositionTriple>(
      stream, triples, 1,
      [](std::ostream &output, const CanonicalCompositionTriple &triple) {
        output << "{0x" << std::hex << std::uppercase
               << static_cast<std::uint64_t>(triple.starter) << ", 0x"
               << static_cast<std::uint64_t>(triple.combining) << ", 0x"
               << static_cast<std::uint64_t>(triple.composed) << std::dec
               << "}";
      });
  stream << "};\n\n";
}

} // namespace

auto main(const int argc, const char *const argv[]) -> int {
  try {
    sourcemeta::core::Options app;
    app.parse(argc, argv);
    const auto &positional{app.positional()};
    if (positional.size() != 12) {
      std::cerr
          << "Usage: " << (argc > 0 ? argv[0] : "codegen")
          << " <output.h> <PropertyValueAliases.txt>"
             " <DerivedCombiningClass.txt> <DerivedJoiningType.txt>"
             " <DerivedBidiClass.txt> <Scripts.txt>"
             " <DerivedGeneralCategory.txt> <DerivedNormalizationProps.txt>"
             " <UnicodeData.txt> <CompositionExclusions.txt>"
             " <DerivedCoreProperties.txt> <CaseFolding.txt>\n";
      return EXIT_FAILURE;
    }

    const std::filesystem::path output_path{positional.at(0)};
    const std::filesystem::path aliases_path{positional.at(1)};
    const std::filesystem::path normalization_props_path{positional.at(7)};
    const std::filesystem::path unicode_data_path{positional.at(8)};
    const std::filesystem::path composition_exclusions_path{positional.at(9)};
    const std::filesystem::path core_properties_path{positional.at(10)};
    const std::filesystem::path case_folding_path{positional.at(11)};

    const auto combining_class_map{build_alias_map(
        aliases_path, "ccc",
        [](const std::span<const std::string_view> aliases) {
          const auto parsed{sourcemeta::core::to_uint32_t(aliases.front())};
          if (!parsed.has_value() || parsed.value() > 0xFFU) {
            throw std::runtime_error{
                std::string{"Invalid integer property value: "}.append(
                    aliases.front())};
          }
          return static_cast<std::uint8_t>(parsed.value());
        })};
    const auto joining_type_map{
        build_alias_map(aliases_path, "jt", joining_type_index)};
    const auto bidi_class_map{
        build_alias_map(aliases_path, "bc", bidi_class_index)};
    const auto script_map{
        build_alias_map(aliases_path, "sc", unicode_script_index)};
    const auto general_category_map{
        build_alias_map(aliases_path, "gc", general_category_index)};
    const auto combining_mark_map{
        build_alias_map(aliases_path, "gc",
                        [](const std::span<const std::string_view> aliases) {
                          for (const auto alias : aliases) {
                            if (alias == "M" || alias == "Mn" ||
                                alias == "Mc" || alias == "Me") {
                              return std::uint8_t{1};
                            }
                          }
                          return std::uint8_t{0};
                        })};
    const auto nfc_quick_check_map{
        build_alias_map(aliases_path, "NFC_QC", nfc_quick_check_index)};
    // A file of derived core properties names the property but carries no
    // value of its own, so every listed range simply belongs to it
    const ValueMap membership_map{{"", std::uint8_t{1}}};

    struct PropertySpec {
      std::string_view prefix;
      std::filesystem::path input_path;
      std::optional<std::string_view> property_filter;
      // The value of the codepoints that the file does not list, for files
      // that do not declare such a default themselves
      std::optional<std::string_view> default_value;
      const ValueMap &value_map;
    };

    const std::array<PropertySpec, 9> properties{
        {{.prefix = "COMBINING_CLASS",
          .input_path = positional.at(2),
          .property_filter = std::nullopt,
          .default_value = std::nullopt,
          .value_map = combining_class_map},
         {.prefix = "JOINING_TYPE",
          .input_path = positional.at(3),
          .property_filter = std::nullopt,
          .default_value = std::nullopt,
          .value_map = joining_type_map},
         {.prefix = "BIDI_CLASS",
          .input_path = positional.at(4),
          .property_filter = std::nullopt,
          .default_value = std::nullopt,
          .value_map = bidi_class_map},
         {.prefix = "UNICODE_SCRIPT",
          .input_path = positional.at(5),
          .property_filter = std::nullopt,
          .default_value = std::nullopt,
          .value_map = script_map},
         {.prefix = "GENERAL_CATEGORY",
          .input_path = positional.at(6),
          .property_filter = std::nullopt,
          .default_value = std::optional<std::string_view>{"Cn"},
          .value_map = general_category_map},
         {.prefix = "IS_COMBINING_MARK",
          .input_path = positional.at(6),
          .property_filter = std::nullopt,
          .default_value = std::nullopt,
          .value_map = combining_mark_map},
         {.prefix = "NFC_QUICK_CHECK",
          .input_path = normalization_props_path,
          .property_filter = std::optional<std::string_view>{"NFC_QC"},
          .default_value = std::nullopt,
          .value_map = nfc_quick_check_map},
         {.prefix = "IS_ID_START",
          .input_path = core_properties_path,
          .property_filter = std::optional<std::string_view>{"ID_Start"},
          .default_value = std::nullopt,
          .value_map = membership_map},
         {.prefix = "IS_ID_CONTINUE",
          .input_path = core_properties_path,
          .property_filter = std::optional<std::string_view>{"ID_Continue"},
          .default_value = std::nullopt,
          .value_map = membership_map}}};

    const auto unicode_data{parse_unicode_data(unicode_data_path)};
    const auto full_exclusions{
        parse_full_composition_exclusions(normalization_props_path)};
    const auto explicit_exclusions{
        parse_explicit_composition_exclusions(composition_exclusions_path)};
    const auto case_foldings{parse_case_folding(case_folding_path)};

    sourcemeta::core::write_file(output_path, [&](std::ostream &stream) {
      stream << "#include <cstddef>\n";
      stream << "#include <cstdint>\n\n";
      stream << "namespace {\n\n";
      for (const auto &spec : properties) {
        emit_property(stream, spec.prefix,
                      build_pages(parse_property_file(
                          spec.input_path, spec.value_map, spec.property_filter,
                          spec.default_value)));
      }
      emit_mapping(stream, "CANONICAL_DECOMPOSITION",
                   build_mapping_pages(unicode_data.decompositions));
      emit_canonical_composition(stream, build_canonical_compositions(
                                             unicode_data.decompositions,
                                             unicode_data.ccc, full_exclusions,
                                             explicit_exclusions));
      emit_mapping(stream, "CASE_FOLDING", build_mapping_pages(case_foldings));
      stream << "} // namespace\n";
    });
  } catch (const std::exception &error) {
    std::cerr << "codegen: " << error.what() << "\n";
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}
