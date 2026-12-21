#include "core/safe_engine_ipc.h"

namespace gotthard::safe_ipc {

namespace {

uint32_t ReadLe32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}

void AppendLe32(std::string& out, uint32_t value) {
  for (int i = 0; i < 4; ++i) {
    out.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
  }
}

}  // namespace

std::optional<Header> ParseHeader(std::span<const uint8_t, kHeaderSize> bytes,
                                  uint32_t max_binary) {
  Header header;
  header.json_size = ReadLe32(bytes.data());
  header.binary_size = ReadLe32(bytes.data() + 4);
  // Le plus petit JSON avec un champ "type" fait plus de 2 octets.
  if (header.json_size < 2 || header.json_size > kMaxJsonSize ||
      header.binary_size > max_binary) {
    return std::nullopt;
  }
  return header;
}

std::string EncodeMessage(std::string_view json,
                          std::span<const uint8_t> binary,
                          uint32_t max_binary) {
  if (json.size() < 2 || json.size() > kMaxJsonSize ||
      binary.size() > max_binary) {
    return std::string();
  }
  std::string out;
  out.reserve(kHeaderSize + json.size() + binary.size());
  AppendLe32(out, static_cast<uint32_t>(json.size()));
  AppendLe32(out, static_cast<uint32_t>(binary.size()));
  out.append(json);
  out.append(reinterpret_cast<const char*>(binary.data()), binary.size());
  return out;
}

}  // namespace gotthard::safe_ipc
