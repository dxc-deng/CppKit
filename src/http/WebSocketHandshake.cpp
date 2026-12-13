#include <cppkit/http/WebSocket.h>

#include <array>
#include <cstdint>
#include <random>
#include <string>

namespace cppkit::http {
namespace {

constexpr const char* k_websocket_guid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

uint32_t rotate_left(uint32_t value, unsigned bits) {
  return (value << bits) | (value >> (32 - bits));
}

std::array<std::uint8_t, 20> sha1(std::string_view data) {
  std::uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u,
                        0xC3D2E1F0u};

  std::string message(data);
  const std::uint64_t bit_length = static_cast<std::uint64_t>(data.size()) * 8;
  message.push_back(static_cast<char>(0x80));
  while (message.size() % 64 != 56) {
    message.push_back('\0');
  }
  for (int shift = 56; shift >= 0; shift -= 8) {
    message.push_back(static_cast<char>((bit_length >> shift) & 0xFF));
  }

  for (std::size_t offset = 0; offset < message.size(); offset += 64) {
    std::uint32_t words[80] = {};
    for (int i = 0; i < 16; ++i) {
      const auto* bytes = reinterpret_cast<const std::uint8_t*>(message.data() + offset + i * 4);
      words[i] = (static_cast<std::uint32_t>(bytes[0]) << 24) |
                 (static_cast<std::uint32_t>(bytes[1]) << 16) |
                 (static_cast<std::uint32_t>(bytes[2]) << 8) |
                 static_cast<std::uint32_t>(bytes[3]);
    }
    for (int i = 16; i < 80; ++i) {
      words[i] =
          rotate_left(words[i - 3] ^ words[i - 8] ^ words[i - 14] ^ words[i - 16], 1);
    }

    std::uint32_t a = h[0];
    std::uint32_t b = h[1];
    std::uint32_t c = h[2];
    std::uint32_t d = h[3];
    std::uint32_t e = h[4];

    for (int i = 0; i < 80; ++i) {
      std::uint32_t f = 0;
      std::uint32_t k = 0;
      if (i < 20) {
        f = (b & c) | ((~b) & d);
        k = 0x5A827999u;
      } else if (i < 40) {
        f = b ^ c ^ d;
        k = 0x6ED9EBA1u;
      } else if (i < 60) {
        f = (b & c) | (b & d) | (c & d);
        k = 0x8F1BBCDCu;
      } else {
        f = b ^ c ^ d;
        k = 0xCA62C1D6u;
      }
      const std::uint32_t temp = rotate_left(a, 5) + f + e + k + words[i];
      e = d;
      d = c;
      c = rotate_left(b, 30);
      b = a;
      a = temp;
    }

    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
  }

  std::array<std::uint8_t, 20> digest{};
  for (int i = 0; i < 5; ++i) {
    digest[i * 4] = static_cast<std::uint8_t>((h[i] >> 24) & 0xFF);
    digest[i * 4 + 1] = static_cast<std::uint8_t>((h[i] >> 16) & 0xFF);
    digest[i * 4 + 2] = static_cast<std::uint8_t>((h[i] >> 8) & 0xFF);
    digest[i * 4 + 3] = static_cast<std::uint8_t>(h[i] & 0xFF);
  }
  return digest;
}

std::string base64_encode(const std::uint8_t* data, std::size_t length) {
  static constexpr char k_alphabet[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

  std::string output;
  output.reserve(((length + 2) / 3) * 4);
  std::size_t i = 0;
  while (i + 3 <= length) {
    const std::uint32_t value = (static_cast<std::uint32_t>(data[i]) << 16) |
                                (static_cast<std::uint32_t>(data[i + 1]) << 8) |
                                static_cast<std::uint32_t>(data[i + 2]);
    output.push_back(k_alphabet[(value >> 18) & 0x3F]);
    output.push_back(k_alphabet[(value >> 12) & 0x3F]);
    output.push_back(k_alphabet[(value >> 6) & 0x3F]);
    output.push_back(k_alphabet[value & 0x3F]);
    i += 3;
  }

  if (i < length) {
    std::uint32_t value = static_cast<std::uint32_t>(data[i]) << 16;
    output.push_back(k_alphabet[(value >> 18) & 0x3F]);
    if (i + 1 < length) {
      value |= static_cast<std::uint32_t>(data[i + 1]) << 8;
      output.push_back(k_alphabet[(value >> 12) & 0x3F]);
      output.push_back(k_alphabet[(value >> 6) & 0x3F]);
      output.push_back('=');
    } else {
      output.push_back(k_alphabet[(value >> 12) & 0x3F]);
      output.push_back('=');
      output.push_back('=');
    }
  }
  return output;
}

}  // namespace

std::string websocket_accept_key(std::string_view client_key) {
  std::string source(client_key);
  source += k_websocket_guid;
  const auto digest = sha1(source);
  return base64_encode(digest.data(), digest.size());
}

std::string websocket_generate_key() {
  std::random_device device;
  std::mt19937 engine(device());
  std::uniform_int_distribution<int> distribution(0, 255);

  std::array<std::uint8_t, 16> bytes{};
  for (auto& byte : bytes) {
    byte = static_cast<std::uint8_t>(distribution(engine));
  }
  return base64_encode(bytes.data(), bytes.size());
}

}  // namespace cppkit::http
