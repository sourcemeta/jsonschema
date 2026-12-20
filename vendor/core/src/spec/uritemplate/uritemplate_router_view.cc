#include <sourcemeta/core/io.h>
#include <sourcemeta/core/uritemplate.h>

#include <algorithm>     // std::ranges::sort
#include <array>         // std::array
#include <cassert>       // assert
#include <cstdint>       // std::uint*_t, std::int*_t
#include <cstring>       // std::memcmp, std::memcpy
#include <fstream>       // std::ofstream
#include <limits>        // std::numeric_limits
#include <queue>         // std::queue
#include <string>        // std::string
#include <string_view>   // std::string_view
#include <unordered_map> // std::unordered_map
#include <utility>       // std::pair
#include <vector>        // std::vector

namespace sourcemeta::core {

namespace {

constexpr std::uint32_t ROUTER_MAGIC = 0x52544552; // "RTER"
constexpr std::uint32_t ROUTER_VERSION = 9;
constexpr std::uint32_t NO_CHILD = std::numeric_limits<std::uint32_t>::max();

// Type tags for argument value serialization
constexpr std::uint8_t ARGUMENT_TYPE_STRING = 0x00;
constexpr std::uint8_t ARGUMENT_TYPE_INTEGER = 0x01;
constexpr std::uint8_t ARGUMENT_TYPE_BOOLEAN = 0x02;

struct RouterHeader {
  std::uint32_t magic;
  std::uint32_t version;
  std::uint32_t node_count;
  std::uint32_t string_table_offset;
  std::uint32_t arguments_offset;
  std::uint32_t operations_offset;
  std::uint32_t base_path_offset;
  std::uint32_t base_path_length;
  std::uint32_t otherwise_context;
  std::uint32_t base_url_offset;
  std::uint32_t base_url_length;
  std::uint32_t paths_offset;
};

struct ArgumentEntryHeader {
  std::uint16_t identifier;
  std::uint32_t blob_offset;
  std::uint32_t blob_length;
};

constexpr std::size_t OPERATION_ENTRY_SIZE =
    sizeof(std::uint32_t) + sizeof(std::uint32_t) +
    sizeof(URITemplateRouter::Identifier) +
    sizeof(URITemplateRouter::Identifier);

struct OperationEntry {
  std::uint32_t string_offset;
  std::uint32_t string_length;
  URITemplateRouter::Identifier identifier;
  URITemplateRouter::Identifier context;
};

constexpr std::size_t PATH_ENTRY_SIZE = sizeof(URITemplateRouter::Identifier) +
                                        sizeof(URITemplateRouter::Identifier) +
                                        sizeof(std::uint32_t) +
                                        sizeof(std::uint32_t);

struct PathEntry {
  URITemplateRouter::Identifier identifier;
  URITemplateRouter::Identifier context;
  std::uint32_t string_offset;
  std::uint32_t string_length;
};

struct alignas(8) SerializedNode {
  std::uint32_t string_offset;
  std::uint32_t string_length;
  std::uint32_t first_literal_child;
  std::uint32_t literal_child_count;
  std::uint32_t variable_child;
  URITemplateRouter::NodeType type;
  std::uint8_t padding;
  URITemplateRouter::Identifier identifier;
  URITemplateRouter::Identifier context;
  std::array<std::uint8_t, 6> padding2;
};

// The nodes follow the header contiguously, so the header size must be a
// multiple of the node alignment for the nodes to land on an aligned offset
static_assert(sizeof(RouterHeader) % alignof(SerializedNode) == 0);

inline auto
finalize_match(const URITemplateRouter::Identifier otherwise_context,
               const URITemplateRouter::Identifier identifier,
               const URITemplateRouter::Identifier context)
    -> std::pair<URITemplateRouter::Identifier, URITemplateRouter::Identifier> {
  if (identifier == 0) {
    return {URITemplateRouter::Identifier{0}, otherwise_context};
  }

  return {identifier, context};
}

inline auto is_expansion_type(const URITemplateRouter::NodeType type) noexcept
    -> bool {
  return type == URITemplateRouter::NodeType::Expansion ||
         type == URITemplateRouter::NodeType::OptionalExpansion;
}

inline auto read_path_entry(const std::uint8_t *data, const std::size_t offset)
    -> PathEntry {
  PathEntry entry{};
  std::memcpy(&entry.identifier, data + offset, sizeof(entry.identifier));
  std::memcpy(&entry.context, data + offset + sizeof(entry.identifier),
              sizeof(entry.context));
  std::memcpy(&entry.string_offset,
              data + offset + sizeof(entry.identifier) + sizeof(entry.context),
              sizeof(entry.string_offset));
  std::memcpy(&entry.string_length,
              data + offset + sizeof(entry.identifier) + sizeof(entry.context) +
                  sizeof(entry.string_offset),
              sizeof(entry.string_length));
  return entry;
}

// Binary search for a literal child matching the given segment
inline auto binary_search_literal_children(
    const SerializedNode *nodes, const char *string_table,
    const std::size_t string_table_size, const std::uint32_t first_child,
    const std::uint32_t child_count, const char *segment,
    const std::uint32_t segment_length) noexcept -> std::uint32_t {
  std::uint32_t low = 0;
  std::uint32_t high = child_count;

  while (low < high) {
    const auto middle = low + ((high - low) / 2);
    const auto child_index = first_child + middle;
    const auto &child = nodes[child_index];

    if (child.string_offset > string_table_size ||
        child.string_length > string_table_size - child.string_offset) {
      return NO_CHILD;
    }

    // Compare segments lexicographically (content first, then length)
    const auto min_length = segment_length < child.string_length
                                ? segment_length
                                : child.string_length;
    const auto content_comparison =
        std::memcmp(segment, string_table + child.string_offset, min_length);
    const auto comparison = content_comparison != 0
                                ? content_comparison
                                : static_cast<int>(segment_length) -
                                      static_cast<int>(child.string_length);

    if (comparison < 0) {
      high = middle;
    } else if (comparison > 0) {
      low = middle + 1;
    } else {
      return child_index;
    }
  }

  return NO_CHILD;
}

enum class DescribeWalk : std::uint8_t { NoMatch, Captured, Reached };

// Walk the segments of a rooted path fragment through the serialized trie,
// starting from the given node index. On a successful walk, the node index is
// advanced to where the fragment ends
inline auto walk_describe_fragment(const SerializedNode *nodes,
                                   const std::uint32_t node_count,
                                   const char *string_table,
                                   const std::size_t string_table_size,
                                   std::uint32_t &current_node,
                                   const std::string_view fragment) noexcept
    -> DescribeWalk {
  if (fragment.empty()) {
    return DescribeWalk::Reached;
  }

  if (fragment.front() != '/') {
    return DescribeWalk::NoMatch;
  }

  if (fragment.size() == 1) {
    return DescribeWalk::Reached;
  }

  const char *position = fragment.data();
  const char *const fragment_end = fragment.data() + fragment.size();

  // The separator that opens a segment is stepped over inside the walk, so
  // a cursor still standing on one is what says another segment follows
  while (position < fragment_end) {
    ++position;
    const char *segment_start = position;
    const auto *const separator = static_cast<const char *>(std::memchr(
        position, '/', static_cast<std::size_t>(fragment_end - position)));
    position = separator == nullptr ? fragment_end : separator;
    const auto segment_length =
        static_cast<std::uint32_t>(position - segment_start);

    const auto &node = nodes[current_node];

    std::uint32_t literal_match = NO_CHILD;
    if (node.first_literal_child != NO_CHILD) {
      if (node.first_literal_child >= node_count ||
          node.literal_child_count > node_count - node.first_literal_child) {
        return DescribeWalk::NoMatch;
      }
      literal_match = binary_search_literal_children(
          nodes, string_table, string_table_size, node.first_literal_child,
          node.literal_child_count, segment_start, segment_length);
    }

    if (literal_match != NO_CHILD) {
      current_node = literal_match;
    } else if (segment_length > 0 && node.variable_child != NO_CHILD) {
      if (node.variable_child >= node_count) {
        return DescribeWalk::NoMatch;
      }
      const auto &variable_node = nodes[node.variable_child];
      if (variable_node.string_offset > string_table_size ||
          variable_node.string_length >
              string_table_size - variable_node.string_offset) {
        return DescribeWalk::NoMatch;
      }
      if (is_expansion_type(variable_node.type)) {
        return DescribeWalk::Captured;
      }
      current_node = node.variable_child;
    } else {
      return DescribeWalk::NoMatch;
    }
  }

  return DescribeWalk::Reached;
}

} // namespace

auto URITemplateRouterView::save(const URITemplateRouter &router,
                                 const std::filesystem::path &path) -> void {
  std::vector<SerializedNode> nodes;
  std::string string_table;
  std::queue<const URITemplateRouter::Node *> queue;
  std::unordered_map<const URITemplateRouter::Node *, std::uint32_t>
      node_indices;

  const auto &root = router.root();

  SerializedNode root_serialized{};
  root_serialized.string_offset = 0;
  root_serialized.string_length = 0;
  root_serialized.type = URITemplateRouter::NodeType::Root;
  root_serialized.padding = 0;
  root_serialized.identifier = root.identifier;
  root_serialized.context = root.context;

  if (root.literals.empty()) {
    root_serialized.first_literal_child = NO_CHILD;
    root_serialized.literal_child_count = 0;
  } else {
    root_serialized.first_literal_child = 1;
    root_serialized.literal_child_count =
        static_cast<std::uint32_t>(root.literals.size());
    for (const auto &child : root.literals) {
      node_indices[child.get()] = static_cast<std::uint32_t>(queue.size() + 1);
      queue.push(child.get());
    }
  }

  if (root.variable) {
    root_serialized.variable_child =
        static_cast<std::uint32_t>(queue.size() + 1);
    node_indices[root.variable.get()] = root_serialized.variable_child;
    queue.push(root.variable.get());
  } else {
    root_serialized.variable_child = NO_CHILD;
  }

  nodes.push_back(root_serialized);

  while (!queue.empty()) {
    const auto *node = queue.front();
    queue.pop();

    SerializedNode serialized{};
    serialized.string_offset = static_cast<std::uint32_t>(string_table.size());
    serialized.type = node->type;
    serialized.string_length = static_cast<std::uint32_t>(node->value.size());
    string_table += node->value;

    serialized.padding = 0;
    serialized.identifier = node->identifier;
    serialized.context = node->context;

    const auto first_child_index =
        static_cast<std::uint32_t>(nodes.size() + queue.size() + 1);

    if (!node->literals.empty()) {
      serialized.first_literal_child = first_child_index;
      serialized.literal_child_count =
          static_cast<std::uint32_t>(node->literals.size());
      for (const auto &child : node->literals) {
        node_indices[child.get()] =
            static_cast<std::uint32_t>(nodes.size() + queue.size() + 1);
        queue.push(child.get());
      }
    } else {
      serialized.first_literal_child = NO_CHILD;
      serialized.literal_child_count = 0;
    }

    if (node->variable) {
      serialized.variable_child =
          static_cast<std::uint32_t>(nodes.size() + queue.size() + 1);
      node_indices[node->variable.get()] = serialized.variable_child;
      queue.push(node->variable.get());
    } else {
      serialized.variable_child = NO_CHILD;
    }

    nodes.push_back(serialized);
  }

  // Build the arguments section
  const auto &route_arguments = router.arguments();
  const auto entry_count = static_cast<std::uint16_t>(route_arguments.size());

  // Build per-entry blobs
  std::vector<ArgumentEntryHeader> argument_entries;
  std::vector<std::uint8_t> argument_blob;
  argument_entries.reserve(entry_count);

  for (const auto &[identifier, arguments] : route_arguments) {
    ArgumentEntryHeader entry{};
    entry.identifier = identifier;
    entry.blob_offset = static_cast<std::uint32_t>(argument_blob.size());

    assert(arguments.size() <= std::numeric_limits<std::uint16_t>::max());
    const auto arg_count = static_cast<std::uint16_t>(arguments.size());
    argument_blob.push_back(static_cast<std::uint8_t>(arg_count & 0xFF));
    argument_blob.push_back(static_cast<std::uint8_t>(arg_count >> 8));

    for (const auto &[name, value] : arguments) {
      // Write key_length + key_bytes
      assert(name.size() <= std::numeric_limits<std::uint16_t>::max());
      const auto key_length = static_cast<std::uint16_t>(name.size());
      argument_blob.push_back(static_cast<std::uint8_t>(key_length & 0xFF));
      argument_blob.push_back(static_cast<std::uint8_t>(key_length >> 8));
      argument_blob.insert(argument_blob.end(), name.begin(), name.end());

      // Write type_tag + value_length + value_bytes
      if (std::holds_alternative<std::string_view>(value)) {
        const auto string_value = std::get<std::string_view>(value);
        assert(string_value.size() <=
               std::numeric_limits<std::uint16_t>::max());
        const auto value_length =
            static_cast<std::uint16_t>(string_value.size());
        argument_blob.push_back(ARGUMENT_TYPE_STRING);
        argument_blob.push_back(static_cast<std::uint8_t>(value_length & 0xFF));
        argument_blob.push_back(static_cast<std::uint8_t>(value_length >> 8));
        argument_blob.insert(argument_blob.end(), string_value.begin(),
                             string_value.end());
      } else if (std::holds_alternative<std::int64_t>(value)) {
        const auto integer_value = std::get<std::int64_t>(value);
        argument_blob.push_back(ARGUMENT_TYPE_INTEGER);
        argument_blob.push_back(8);
        argument_blob.push_back(0);
        const auto old_size = argument_blob.size();
        argument_blob.resize(old_size + 8);
        std::memcpy(argument_blob.data() + old_size, &integer_value, 8);
      } else {
        const auto boolean_value = std::get<bool>(value);
        argument_blob.push_back(ARGUMENT_TYPE_BOOLEAN);
        argument_blob.push_back(1);
        argument_blob.push_back(0);
        argument_blob.push_back(boolean_value ? 1 : 0);
      }
    }

    entry.blob_length =
        static_cast<std::uint32_t>(argument_blob.size()) - entry.blob_offset;
    argument_entries.push_back(entry);
  }

  std::vector<OperationEntry> operation_entries;
  operation_entries.reserve(router.operations_.size());
  for (const auto &[operation_id, route] : router.operations_) {
    OperationEntry entry{};
    entry.string_offset = static_cast<std::uint32_t>(string_table.size());
    entry.string_length = static_cast<std::uint32_t>(operation_id.size());
    entry.identifier = route.first;
    entry.context = route.second;
    string_table.append(operation_id.data(), operation_id.size());
    operation_entries.push_back(entry);
  }

  std::ranges::sort(
      operation_entries, {},
      [&string_table](const OperationEntry &entry) -> std::string_view {
        return std::string_view{string_table.data() + entry.string_offset,
                                entry.string_length};
      });

  assert(operation_entries.size() <= std::numeric_limits<std::uint16_t>::max());
  const auto operation_count =
      static_cast<std::uint16_t>(operation_entries.size());

  std::vector<PathEntry> path_entries;
  path_entries.reserve(router.entries_.size());
  for (const auto &[entry_identifier, entry_context, entry_path] :
       router.entries_) {
    PathEntry entry{};
    entry.identifier = entry_identifier;
    entry.context = entry_context;
    entry.string_offset = static_cast<std::uint32_t>(string_table.size());
    entry.string_length = static_cast<std::uint32_t>(entry_path.size());
    string_table.append(entry_path.data(), entry_path.size());
    path_entries.push_back(entry);
  }

  assert(path_entries.size() <= std::numeric_limits<std::uint16_t>::max());
  const auto path_count = static_cast<std::uint16_t>(path_entries.size());

  // Append the base path to the string table
  const auto base_path_string_offset =
      static_cast<std::uint32_t>(string_table.size());
  const auto base_path_value = router.base_path();
  string_table.append(base_path_value.data(), base_path_value.size());

  const auto base_url_string_offset =
      static_cast<std::uint32_t>(string_table.size());
  const auto base_url_value = router.base_url();
  string_table.append(base_url_value.data(), base_url_value.size());

  RouterHeader header{};
  header.magic = ROUTER_MAGIC;
  header.version = ROUTER_VERSION;
  header.node_count = static_cast<std::uint32_t>(nodes.size());
  header.string_table_offset = static_cast<std::uint32_t>(
      sizeof(RouterHeader) + (nodes.size() * sizeof(SerializedNode)));
  header.arguments_offset = static_cast<std::uint32_t>(
      header.string_table_offset + string_table.size());
  header.operations_offset = static_cast<std::uint32_t>(
      header.arguments_offset + sizeof(std::uint16_t) +
      (argument_entries.size() *
       (sizeof(std::uint16_t) + sizeof(std::uint32_t) +
        sizeof(std::uint32_t))) +
      argument_blob.size());
  header.base_path_offset = base_path_string_offset;
  header.base_path_length = static_cast<std::uint32_t>(base_path_value.size());
  header.otherwise_context = router.otherwise_.context;
  header.base_url_offset = base_url_string_offset;
  header.base_url_length = static_cast<std::uint32_t>(base_url_value.size());
  header.paths_offset = static_cast<std::uint32_t>(
      header.operations_offset + sizeof(std::uint16_t) +
      (operation_entries.size() * OPERATION_ENTRY_SIZE));

  std::ofstream file(path, std::ios::binary);
  if (!file) {
    throw URITemplateRouterSaveError{"Failed to open file for writing", path};
  }

  file.write(reinterpret_cast<const char *>(&header), sizeof(header));
  file.write(
      reinterpret_cast<const char *>(nodes.data()),
      static_cast<std::streamsize>(nodes.size() * sizeof(SerializedNode)));
  file.write(string_table.data(),
             static_cast<std::streamsize>(string_table.size()));

  // Write arguments section
  file.write(reinterpret_cast<const char *>(&entry_count), sizeof(entry_count));
  for (const auto &entry : argument_entries) {
    file.write(reinterpret_cast<const char *>(&entry.identifier),
               sizeof(entry.identifier));
    file.write(reinterpret_cast<const char *>(&entry.blob_offset),
               sizeof(entry.blob_offset));
    file.write(reinterpret_cast<const char *>(&entry.blob_length),
               sizeof(entry.blob_length));
  }

  if (!argument_blob.empty()) {
    file.write(reinterpret_cast<const char *>(argument_blob.data()),
               static_cast<std::streamsize>(argument_blob.size()));
  }

  file.write(reinterpret_cast<const char *>(&operation_count),
             sizeof(operation_count));
  for (const auto &entry : operation_entries) {
    file.write(reinterpret_cast<const char *>(&entry.string_offset),
               sizeof(entry.string_offset));
    file.write(reinterpret_cast<const char *>(&entry.string_length),
               sizeof(entry.string_length));
    file.write(reinterpret_cast<const char *>(&entry.identifier),
               sizeof(entry.identifier));
    file.write(reinterpret_cast<const char *>(&entry.context),
               sizeof(entry.context));
  }

  file.write(reinterpret_cast<const char *>(&path_count), sizeof(path_count));
  for (const auto &entry : path_entries) {
    file.write(reinterpret_cast<const char *>(&entry.identifier),
               sizeof(entry.identifier));
    file.write(reinterpret_cast<const char *>(&entry.context),
               sizeof(entry.context));
    file.write(reinterpret_cast<const char *>(&entry.string_offset),
               sizeof(entry.string_offset));
    file.write(reinterpret_cast<const char *>(&entry.string_length),
               sizeof(entry.string_length));
  }

  // Closing is what settles whether the data reached the file, as what the
  // writes above hand over sits in a buffer until then, and a destination that
  // cannot take it says so only once it is handed on. Reading the state of the
  // file before that reports a save that wrote nothing as one that went through
  file.close();
  if (!file) {
    throw URITemplateRouterSaveError{"Failed to write router data to file",
                                     path};
  }
}

URITemplateRouterView::URITemplateRouterView(
    const std::filesystem::path &path) try
    : owner_{std::make_unique<FileView>(path)} {
  this->data_ =
      this->owner_->size() > 0 ? this->owner_->as<std::uint8_t>(0) : nullptr;
  this->size_ = this->owner_->size();
} catch (const FileViewError &) {
  throw URITemplateRouterReadError{path};
}

URITemplateRouterView::URITemplateRouterView(const std::uint8_t *data,
                                             const std::size_t size)
    : data_{data}, size_{size} {
  // The header and serialized nodes are read through over-aligned types, so an
  // unaligned external buffer would make those reads undefined. Keep the
  // zero-copy path when the caller's buffer is already aligned, and otherwise
  // mirror it into aligned storage that outlives the view
  if (data != nullptr && size > 0 &&
      (reinterpret_cast<std::uintptr_t>(data) % alignof(SerializedNode)) != 0) {
    this->owned_.resize((size / sizeof(std::uint64_t)) +
                        (size % sizeof(std::uint64_t) != 0 ? 1 : 0));
    std::memcpy(this->owned_.data(), data, size);
    this->data_ = reinterpret_cast<const std::uint8_t *>(this->owned_.data());
  }
}

URITemplateRouterView::~URITemplateRouterView() = default;

auto URITemplateRouterView::match(
    const std::string_view path,
    const URITemplateRouter::Callback &callback) const
    -> std::pair<URITemplateRouter::Identifier, URITemplateRouter::Identifier> {
  if (this->size_ < sizeof(RouterHeader)) {
    return {};
  }

  const auto *header = reinterpret_cast<const RouterHeader *>(this->data_);
  if (header->magic != ROUTER_MAGIC || header->version != ROUTER_VERSION) {
    return {};
  }

  const auto otherwise_context =
      static_cast<URITemplateRouter::Identifier>(header->otherwise_context);

  if (header->node_count == 0 ||
      header->node_count >
          (this->size_ - sizeof(RouterHeader)) / sizeof(SerializedNode)) {
    return finalize_match(otherwise_context, 0, 0);
  }

  const auto *nodes = reinterpret_cast<const SerializedNode *>(
      this->data_ + sizeof(RouterHeader));
  const auto nodes_size =
      static_cast<std::size_t>(header->node_count) * sizeof(SerializedNode);
  const auto expected_string_table_offset = sizeof(RouterHeader) + nodes_size;
  if (header->string_table_offset < expected_string_table_offset ||
      header->string_table_offset > this->size_) {
    return finalize_match(otherwise_context, 0, 0);
  }

  if (header->arguments_offset < header->string_table_offset ||
      header->arguments_offset > this->size_) {
    return finalize_match(otherwise_context, 0, 0);
  }

  const auto *string_table =
      reinterpret_cast<const char *>(this->data_ + header->string_table_offset);
  const auto string_table_size =
      header->arguments_offset - header->string_table_offset;

  if (path.empty()) {
    return finalize_match(otherwise_context, nodes[0].identifier,
                          nodes[0].context);
  }

  if (path.front() != '/') {
    return finalize_match(otherwise_context, 0, 0);
  }

  std::uint32_t current_node = 0;
  const char *position = path.data();
  const char *const path_end = path.data() + path.size();

  std::size_t variable_index = 0;

  // The separator that opens a segment is stepped over inside the walk, so
  // a cursor still standing on one is what says another segment follows
  while (position < path_end) {
    ++position;
    const char *segment_start = position;
    const auto *const separator = static_cast<const char *>(std::memchr(
        position, '/', static_cast<std::size_t>(path_end - position)));
    position = separator == nullptr ? path_end : separator;
    const auto segment_length =
        static_cast<std::uint32_t>(position - segment_start);

    const auto &node = nodes[current_node];
    const auto node_count = header->node_count;

    std::uint32_t literal_match = NO_CHILD;
    if (node.first_literal_child != NO_CHILD) {
      if (node.first_literal_child >= node_count ||
          node.literal_child_count > node_count - node.first_literal_child) {
        return finalize_match(otherwise_context, 0, 0);
      }
      literal_match = binary_search_literal_children(
          nodes, string_table, string_table_size, node.first_literal_child,
          node.literal_child_count, segment_start, segment_length);
    }

    if (literal_match != NO_CHILD) {
      current_node = literal_match;
    } else if (segment_length > 0 && node.variable_child != NO_CHILD) {
      if (node.variable_child >= node_count ||
          variable_index >
              std::numeric_limits<URITemplateRouter::Index>::max()) {
        return finalize_match(otherwise_context, 0, 0);
      }

      const auto &variable_node = nodes[node.variable_child];

      if (variable_node.string_offset > string_table_size ||
          variable_node.string_length >
              string_table_size - variable_node.string_offset) {
        return finalize_match(otherwise_context, 0, 0);
      }

      if (is_expansion_type(variable_node.type)) {
        const auto remaining_length =
            static_cast<std::uint32_t>(path_end - segment_start);
        callback(static_cast<URITemplateRouter::Index>(variable_index),
                 {string_table + variable_node.string_offset,
                  variable_node.string_length},
                 {segment_start, remaining_length});
        return finalize_match(otherwise_context, variable_node.identifier,
                              variable_node.context);
      }

      callback(static_cast<URITemplateRouter::Index>(variable_index),
               {string_table + variable_node.string_offset,
                variable_node.string_length},
               {segment_start, segment_length});
      ++variable_index;
      current_node = node.variable_child;
    } else {
      return finalize_match(otherwise_context, 0, 0);
    }
  }

  const auto &final_node = nodes[current_node];
  if (final_node.identifier == 0 && final_node.variable_child != NO_CHILD &&
      final_node.variable_child < header->node_count) {
    const auto &variable_node = nodes[final_node.variable_child];
    if (variable_node.type == URITemplateRouter::NodeType::OptionalExpansion) {
      if (variable_node.string_offset > string_table_size ||
          variable_node.string_length >
              string_table_size - variable_node.string_offset ||
          variable_index >
              std::numeric_limits<URITemplateRouter::Index>::max()) {
        return finalize_match(otherwise_context, 0, 0);
      }
      callback(static_cast<URITemplateRouter::Index>(variable_index),
               {string_table + variable_node.string_offset,
                variable_node.string_length},
               std::string_view{});
      return finalize_match(otherwise_context, variable_node.identifier,
                            variable_node.context);
    }
  }

  return finalize_match(otherwise_context, final_node.identifier,
                        final_node.context);
}

auto URITemplateRouterView::describes(
    const std::string_view path,
    const std::string_view base_path) const noexcept -> bool {
  if (this->size_ < sizeof(RouterHeader)) {
    return false;
  }

  const auto *header = reinterpret_cast<const RouterHeader *>(this->data_);
  if (header->magic != ROUTER_MAGIC || header->version != ROUTER_VERSION) {
    return false;
  }

  const auto node_count = header->node_count;
  if (node_count == 0 || node_count > (this->size_ - sizeof(RouterHeader)) /
                                          sizeof(SerializedNode)) {
    return false;
  }

  const auto *nodes = reinterpret_cast<const SerializedNode *>(
      this->data_ + sizeof(RouterHeader));
  const auto nodes_size =
      static_cast<std::size_t>(node_count) * sizeof(SerializedNode);
  const auto expected_string_table_offset = sizeof(RouterHeader) + nodes_size;
  if (header->string_table_offset < expected_string_table_offset ||
      header->string_table_offset > this->size_) {
    return false;
  }

  if (header->arguments_offset < header->string_table_offset ||
      header->arguments_offset > this->size_) {
    return false;
  }

  const auto *string_table =
      reinterpret_cast<const char *>(this->data_ + header->string_table_offset);
  const auto string_table_size =
      header->arguments_offset - header->string_table_offset;

  std::uint32_t current_node = 0;

  // Reaching the end of a fragment settles nothing on its own, so only the
  // other two answers are read here and the walk carries on below
  if (!base_path.empty()) {
    const auto base_walk{walk_describe_fragment(nodes, node_count, string_table,
                                                string_table_size, current_node,
                                                base_path)};
    if (base_walk == DescribeWalk::NoMatch) {
      return false;
    }

    if (base_walk == DescribeWalk::Captured) {
      return true;
    }
  }

  const auto walk{walk_describe_fragment(
      nodes, node_count, string_table, string_table_size, current_node, path)};
  if (walk == DescribeWalk::NoMatch) {
    return false;
  }

  if (walk == DescribeWalk::Captured) {
    return true;
  }

  if (current_node == 0) {
    const auto &root = nodes[0];
    return root.identifier != 0 || root.first_literal_child != NO_CHILD ||
           root.variable_child != NO_CHILD;
  }

  return true;
}

auto URITemplateRouterView::arguments(
    const URITemplateRouter::Identifier identifier,
    const URITemplateRouter::ArgumentCallback &callback) const -> void {
  if (this->size_ < sizeof(RouterHeader)) {
    return;
  }

  const auto *header = reinterpret_cast<const RouterHeader *>(this->data_);
  if (header->magic != ROUTER_MAGIC || header->version != ROUTER_VERSION) {
    return;
  }

  const auto arguments_start =
      static_cast<std::size_t>(header->arguments_offset);
  const auto data_size = this->size_;
  if (arguments_start >= data_size) {
    return;
  }

  const auto section_size = data_size - arguments_start;
  if (section_size < sizeof(std::uint16_t)) {
    return;
  }

  std::uint16_t entry_count = 0;
  std::memcpy(&entry_count, this->data_ + arguments_start, sizeof(entry_count));
  if (entry_count == 0) {
    return;
  }

  constexpr std::size_t ENTRY_SIZE =
      sizeof(std::uint16_t) + sizeof(std::uint32_t) + sizeof(std::uint32_t);
  const auto entries_offset = arguments_start + sizeof(entry_count);
  const auto entries_size = static_cast<std::size_t>(entry_count) * ENTRY_SIZE;
  if (entries_size > data_size - entries_offset) {
    return;
  }

  const auto blob_area_offset = entries_offset + entries_size;

  for (std::uint16_t index = 0; index < entry_count; ++index) {
    const auto entry_offset = entries_offset + (index * ENTRY_SIZE);

    std::uint16_t entry_identifier = 0;
    std::memcpy(&entry_identifier, this->data_ + entry_offset,
                sizeof(entry_identifier));
    if (entry_identifier != identifier) {
      continue;
    }

    std::uint32_t blob_offset = 0;
    std::uint32_t blob_length = 0;
    std::memcpy(&blob_offset,
                this->data_ + entry_offset + sizeof(std::uint16_t),
                sizeof(blob_offset));
    std::memcpy(&blob_length,
                this->data_ + entry_offset + sizeof(std::uint16_t) +
                    sizeof(std::uint32_t),
                sizeof(blob_length));

    const auto blob_abs_offset = blob_area_offset + blob_offset;
    if (blob_offset > data_size - blob_area_offset ||
        blob_length > data_size - blob_abs_offset ||
        blob_length < sizeof(std::uint16_t)) {
      return;
    }

    std::uint16_t arg_count = 0;
    std::memcpy(&arg_count, this->data_ + blob_abs_offset, sizeof(arg_count));
    auto cursor = blob_abs_offset + sizeof(arg_count);
    const auto blob_end = blob_abs_offset + blob_length;

    for (std::uint16_t arg_index = 0; arg_index < arg_count; ++arg_index) {
      if (cursor + sizeof(std::uint16_t) > blob_end) {
        return;
      }

      std::uint16_t key_length = 0;
      std::memcpy(&key_length, this->data_ + cursor, sizeof(key_length));
      cursor += sizeof(key_length);
      if (key_length > blob_end - cursor) {
        return;
      }

      const std::string_view name{
          reinterpret_cast<const char *>(this->data_ + cursor), key_length};
      cursor += key_length;

      if (cursor + sizeof(std::uint8_t) + sizeof(std::uint16_t) > blob_end) {
        return;
      }

      const auto type_tag = this->data_[cursor];
      cursor += sizeof(std::uint8_t);
      std::uint16_t value_length = 0;
      std::memcpy(&value_length, this->data_ + cursor, sizeof(value_length));
      cursor += sizeof(value_length);
      if (value_length > blob_end - cursor) {
        return;
      }

      switch (type_tag) {
        case ARGUMENT_TYPE_STRING:
          callback(name, std::string_view{reinterpret_cast<const char *>(
                                              this->data_ + cursor),
                                          value_length});
          break;

        case ARGUMENT_TYPE_INTEGER: {
          if (value_length != 8) {
            return;
          }

          std::int64_t integer_value = 0;
          std::memcpy(&integer_value, this->data_ + cursor, 8);
          callback(name, integer_value);
          break;
        }

        case ARGUMENT_TYPE_BOOLEAN: {
          if (value_length != 1) {
            return;
          }

          callback(name, this->data_[cursor] != 0);
          break;
        }

        default:
          return;
      }

      cursor += value_length;
    }

    return;
  }
}

auto URITemplateRouterView::base_path() const noexcept -> std::string_view {
  if (this->size_ < sizeof(RouterHeader)) {
    return {};
  }

  const auto *header = reinterpret_cast<const RouterHeader *>(this->data_);
  if (header->magic != ROUTER_MAGIC || header->version != ROUTER_VERSION) {
    return {};
  }

  if (header->base_path_length == 0) {
    return {};
  }

  if (header->string_table_offset > this->size_ ||
      header->arguments_offset < header->string_table_offset ||
      header->arguments_offset > this->size_) {
    return {};
  }

  const auto *string_table =
      reinterpret_cast<const char *>(this->data_ + header->string_table_offset);
  const auto string_table_size =
      header->arguments_offset - header->string_table_offset;
  if (header->base_path_offset > string_table_size ||
      header->base_path_length > string_table_size - header->base_path_offset) {
    return {};
  }

  return {string_table + header->base_path_offset, header->base_path_length};
}

auto URITemplateRouterView::base_url() const noexcept -> std::string_view {
  if (this->size_ < sizeof(RouterHeader)) {
    return {};
  }

  const auto *header = reinterpret_cast<const RouterHeader *>(this->data_);
  if (header->magic != ROUTER_MAGIC || header->version != ROUTER_VERSION) {
    return {};
  }

  if (header->base_url_length == 0) {
    return {};
  }

  if (header->string_table_offset > this->size_ ||
      header->arguments_offset < header->string_table_offset ||
      header->arguments_offset > this->size_) {
    return {};
  }

  const auto *string_table =
      reinterpret_cast<const char *>(this->data_ + header->string_table_offset);
  const auto string_table_size =
      header->arguments_offset - header->string_table_offset;
  if (header->base_url_offset > string_table_size ||
      header->base_url_length > string_table_size - header->base_url_offset) {
    return {};
  }

  return {string_table + header->base_url_offset, header->base_url_length};
}

auto URITemplateRouterView::size() const noexcept -> std::size_t {
  if (this->size_ < sizeof(RouterHeader)) {
    return 0;
  }

  const auto *header = reinterpret_cast<const RouterHeader *>(this->data_);
  if (header->magic != ROUTER_MAGIC || header->version != ROUTER_VERSION) {
    return 0;
  }

  if (header->node_count == 0 ||
      header->node_count >
          (this->size_ - sizeof(RouterHeader)) / sizeof(SerializedNode)) {
    return 0;
  }

  const auto *nodes = reinterpret_cast<const SerializedNode *>(
      this->data_ + sizeof(RouterHeader));

  std::size_t count = 0;
  for (std::uint32_t index = 0; index < header->node_count; ++index) {
    if (nodes[index].identifier != 0) {
      count += 1;
    }
  }

  return count;
}

auto URITemplateRouterView::operation(const std::string_view operation_id) const
    -> std::pair<URITemplateRouter::Identifier, URITemplateRouter::Identifier> {
  constexpr std::pair<URITemplateRouter::Identifier,
                      URITemplateRouter::Identifier>
      MISS{URITemplateRouter::Identifier{0}, URITemplateRouter::Identifier{0}};

  if (this->size_ < sizeof(RouterHeader)) {
    return MISS;
  }

  const auto *header = reinterpret_cast<const RouterHeader *>(this->data_);
  if (header->magic != ROUTER_MAGIC || header->version != ROUTER_VERSION) {
    return MISS;
  }

  const auto operations_start =
      static_cast<std::size_t>(header->operations_offset);
  if (operations_start > this->size_ ||
      this->size_ - operations_start < sizeof(std::uint16_t)) {
    return MISS;
  }

  std::uint16_t entry_count = 0;
  std::memcpy(&entry_count, this->data_ + operations_start,
              sizeof(entry_count));
  if (entry_count == 0) {
    return MISS;
  }

  const auto entries_offset = operations_start + sizeof(entry_count);
  const auto entries_size =
      static_cast<std::size_t>(entry_count) * OPERATION_ENTRY_SIZE;
  if (entries_size > this->size_ - entries_offset) {
    return MISS;
  }

  if (header->string_table_offset > this->size_ ||
      header->arguments_offset < header->string_table_offset ||
      header->arguments_offset > this->size_) {
    return MISS;
  }

  const auto *string_table =
      reinterpret_cast<const char *>(this->data_ + header->string_table_offset);
  const auto string_table_size =
      header->arguments_offset - header->string_table_offset;

  std::uint32_t low = 0;
  std::uint32_t high = entry_count;
  while (low < high) {
    const auto middle = low + ((high - low) / 2);
    const auto entry_offset =
        entries_offset +
        (static_cast<std::size_t>(middle) * OPERATION_ENTRY_SIZE);

    OperationEntry entry{};
    std::memcpy(&entry.string_offset, this->data_ + entry_offset,
                sizeof(entry.string_offset));
    std::memcpy(&entry.string_length,
                this->data_ + entry_offset + sizeof(entry.string_offset),
                sizeof(entry.string_length));
    std::memcpy(&entry.identifier,
                this->data_ + entry_offset + sizeof(entry.string_offset) +
                    sizeof(entry.string_length),
                sizeof(entry.identifier));
    std::memcpy(&entry.context,
                this->data_ + entry_offset + sizeof(entry.string_offset) +
                    sizeof(entry.string_length) + sizeof(entry.identifier),
                sizeof(entry.context));

    if (entry.string_offset > string_table_size ||
        entry.string_length > string_table_size - entry.string_offset) {
      return MISS;
    }

    const auto min_length = operation_id.size() < entry.string_length
                                ? operation_id.size()
                                : entry.string_length;
    const auto content_comparison = std::memcmp(
        operation_id.data(), string_table + entry.string_offset, min_length);
    const auto comparison = content_comparison != 0
                                ? content_comparison
                                : static_cast<int>(operation_id.size()) -
                                      static_cast<int>(entry.string_length);

    if (comparison < 0) {
      high = middle;
    } else if (comparison > 0) {
      low = middle + 1;
    } else {
      return {entry.identifier, entry.context};
    }
  }

  return MISS;
}

auto URITemplateRouterView::at(const std::size_t index) const
    -> URITemplateRouter::Identifier {
  if (this->size_ < sizeof(RouterHeader)) {
    return URITemplateRouter::Identifier{0};
  }

  const auto *header = reinterpret_cast<const RouterHeader *>(this->data_);
  if (header->magic != ROUTER_MAGIC || header->version != ROUTER_VERSION) {
    return URITemplateRouter::Identifier{0};
  }

  const auto paths_start = static_cast<std::size_t>(header->paths_offset);
  if (paths_start > this->size_ ||
      this->size_ - paths_start < sizeof(std::uint16_t)) {
    return URITemplateRouter::Identifier{0};
  }

  std::uint16_t path_count = 0;
  std::memcpy(&path_count, this->data_ + paths_start, sizeof(path_count));
  if (index >= path_count) {
    return URITemplateRouter::Identifier{0};
  }

  const auto entries_offset = paths_start + sizeof(path_count);
  const auto entries_size =
      static_cast<std::size_t>(path_count) * PATH_ENTRY_SIZE;
  if (entries_size > this->size_ - entries_offset) {
    return URITemplateRouter::Identifier{0};
  }

  const auto entry_offset = entries_offset + (index * PATH_ENTRY_SIZE);
  const auto entry = read_path_entry(this->data_, entry_offset);
  return entry.identifier;
}

auto URITemplateRouterView::context(
    const URITemplateRouter::Identifier identifier) const
    -> URITemplateRouter::Identifier {
  if (identifier == 0 || this->size_ < sizeof(RouterHeader)) {
    return URITemplateRouter::Identifier{0};
  }

  const auto *header = reinterpret_cast<const RouterHeader *>(this->data_);
  if (header->magic != ROUTER_MAGIC || header->version != ROUTER_VERSION) {
    return URITemplateRouter::Identifier{0};
  }

  const auto paths_start = static_cast<std::size_t>(header->paths_offset);
  if (paths_start > this->size_ ||
      this->size_ - paths_start < sizeof(std::uint16_t)) {
    return URITemplateRouter::Identifier{0};
  }

  std::uint16_t path_count = 0;
  std::memcpy(&path_count, this->data_ + paths_start, sizeof(path_count));

  const auto entries_offset = paths_start + sizeof(path_count);
  const auto entries_size =
      static_cast<std::size_t>(path_count) * PATH_ENTRY_SIZE;
  if (entries_size > this->size_ - entries_offset) {
    return URITemplateRouter::Identifier{0};
  }

  for (std::uint16_t index = 0; index < path_count; ++index) {
    const auto entry_offset = entries_offset + (index * PATH_ENTRY_SIZE);
    const auto entry = read_path_entry(this->data_, entry_offset);
    if (entry.identifier == identifier) {
      return entry.context;
    }
  }

  return URITemplateRouter::Identifier{0};
}

auto URITemplateRouterView::path(
    const URITemplateRouter::Identifier identifier) const -> std::string {
  if (identifier == 0 || this->size_ < sizeof(RouterHeader)) {
    return {};
  }

  const auto *header = reinterpret_cast<const RouterHeader *>(this->data_);
  if (header->magic != ROUTER_MAGIC || header->version != ROUTER_VERSION) {
    return {};
  }

  const auto paths_start = static_cast<std::size_t>(header->paths_offset);
  if (paths_start > this->size_ ||
      this->size_ - paths_start < sizeof(std::uint16_t)) {
    return {};
  }

  if (header->string_table_offset > this->size_ ||
      header->arguments_offset < header->string_table_offset ||
      header->arguments_offset > this->size_) {
    return {};
  }

  const auto *string_table =
      reinterpret_cast<const char *>(this->data_ + header->string_table_offset);
  const auto string_table_size =
      header->arguments_offset - header->string_table_offset;

  std::uint16_t path_count = 0;
  std::memcpy(&path_count, this->data_ + paths_start, sizeof(path_count));

  const auto entries_offset = paths_start + sizeof(path_count);
  const auto entries_size =
      static_cast<std::size_t>(path_count) * PATH_ENTRY_SIZE;
  if (entries_size > this->size_ - entries_offset) {
    return {};
  }

  for (std::uint16_t index = 0; index < path_count; ++index) {
    const auto entry_offset = entries_offset + (index * PATH_ENTRY_SIZE);
    const auto entry = read_path_entry(this->data_, entry_offset);
    if (entry.identifier == identifier) {
      if (entry.string_offset > string_table_size ||
          entry.string_length > string_table_size - entry.string_offset) {
        return {};
      }
      return std::string{string_table + entry.string_offset,
                         entry.string_length};
    }
  }

  return {};
}

auto URITemplateRouterView::operation_id(
    const URITemplateRouter::Identifier identifier) const -> std::string_view {
  if (identifier == 0) {
    return {};
  }

  if (this->size_ < sizeof(RouterHeader)) {
    return {};
  }

  const auto *header = reinterpret_cast<const RouterHeader *>(this->data_);
  if (header->magic != ROUTER_MAGIC || header->version != ROUTER_VERSION) {
    return {};
  }

  const auto operations_start =
      static_cast<std::size_t>(header->operations_offset);
  if (operations_start > this->size_ ||
      this->size_ - operations_start < sizeof(std::uint16_t)) {
    return {};
  }

  std::uint16_t entry_count = 0;
  std::memcpy(&entry_count, this->data_ + operations_start,
              sizeof(entry_count));
  if (entry_count == 0) {
    return {};
  }

  const auto entries_offset = operations_start + sizeof(entry_count);
  const auto entries_size =
      static_cast<std::size_t>(entry_count) * OPERATION_ENTRY_SIZE;
  if (entries_size > this->size_ - entries_offset) {
    return {};
  }

  if (header->string_table_offset > this->size_ ||
      header->arguments_offset < header->string_table_offset ||
      header->arguments_offset > this->size_) {
    return {};
  }

  const auto *string_table =
      reinterpret_cast<const char *>(this->data_ + header->string_table_offset);
  const auto string_table_size =
      header->arguments_offset - header->string_table_offset;

  for (std::uint16_t index = 0; index < entry_count; ++index) {
    const auto entry_offset =
        entries_offset +
        (static_cast<std::size_t>(index) * OPERATION_ENTRY_SIZE);

    OperationEntry entry{};
    std::memcpy(&entry.string_offset, this->data_ + entry_offset,
                sizeof(entry.string_offset));
    std::memcpy(&entry.string_length,
                this->data_ + entry_offset + sizeof(entry.string_offset),
                sizeof(entry.string_length));
    std::memcpy(&entry.identifier,
                this->data_ + entry_offset + sizeof(entry.string_offset) +
                    sizeof(entry.string_length),
                sizeof(entry.identifier));

    if (entry.identifier != identifier) {
      continue;
    }

    if (entry.string_offset > string_table_size ||
        entry.string_length > string_table_size - entry.string_offset) {
      return {};
    }

    return {string_table + entry.string_offset, entry.string_length};
  }

  return {};
}

} // namespace sourcemeta::core
