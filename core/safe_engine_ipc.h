#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

// Format des messages entre le core et le safe-engine.
// Description complète : shared/safe_engine_ipc.md (même format côté Rust :
// safe-engine/src/ipc.rs). Code C++ pur (sans CEF), testé seul.

namespace gotthard::safe_ipc {

constexpr uint32_t kProtocolVersion = 1;
constexpr size_t kHeaderSize = 8;
constexpr uint32_t kMaxJsonSize = 64 * 1024;
constexpr uint32_t kMaxBinaryToEngine = 5 * 1024 * 1024;        // HTML
constexpr uint32_t kMaxBinaryFromEngine = 4096u * 4096u * 4u;   // image BGRA

struct Header {
  uint32_t json_size = 0;
  uint32_t binary_size = 0;
};

// SECURITY: lit et vérifie un en-tête AVANT toute allocation.
// Retourne std::nullopt si une taille dépasse les limites.
std::optional<Header> ParseHeader(std::span<const uint8_t, kHeaderSize> bytes,
                                  uint32_t max_binary);

// Message complet prêt à écrire dans le tube (en-tête + JSON + données).
// Retourne une chaîne vide si une taille dépasse les limites.
std::string EncodeMessage(std::string_view json,
                          std::span<const uint8_t> binary,
                          uint32_t max_binary);

}  // namespace gotthard::safe_ipc
