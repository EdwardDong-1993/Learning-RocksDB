// coding.h —— 第 8 章新增：字节序编解码（兑现 ch05 思考题 Q1）
//
// 两种编码，两种用途：
//   fixed64 大端   —— 需要"数值序 = 字典序"的场合（internal_key 的版本后缀）
//   varint (LEB128) —— 前缀小数字只要 1 字节（长度字段的高频选择）
// 显式逐字节编解码，与本机字节序无关（可移植）；这也是 LevelDB coding.h 的取舍

#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

// ---- fixed64, 大端（数值大 = 字节序大）----

inline void append_fixed64_be(std::string* s, uint64_t v) {
    char buf[8];
    for (int i = 7; i >= 0; --i) {
        buf[i] = static_cast<char>(v & 0xFF);
        v >>= 8;
    }
    s->append(buf, sizeof(buf));
}

inline uint64_t decode_fixed64_be(const char* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) {
        v = (v << 8) | static_cast<uint8_t>(p[i]);
    }
    return v;
}

// ---- varint32 (LEB128)：每字节 7 位载荷，最高位是"还有后续"标志 ----

inline size_t varint32_len(uint32_t v) {
    size_t n = 1;
    while (v >= 0x80) {
        v >>= 7;
        ++n;
    }
    return n;
}

inline char* encode_varint32(char* dst, uint32_t v) {
    while (v >= 0x80) {
        *dst++ = static_cast<char>((v & 0x7F) | 0x80);
        v >>= 7;
    }
    *dst++ = static_cast<char>(v);
    return dst;
}

// 解出一个 varint；损坏（截断/超长）返回 nullptr
inline const char* decode_varint32(const char* p, const char* limit, uint32_t* out) {
    uint32_t result = 0;
    for (uint32_t shift = 0; shift <= 28 && p < limit; shift += 7) {
        uint8_t b = static_cast<uint8_t>(*p++);
        if (b < 0x80) {
            result |= static_cast<uint32_t>(b) << shift;
            *out = result;
            return p;
        }
        result |= static_cast<uint32_t>(b & 0x7F) << shift;
    }
    return nullptr;
}
