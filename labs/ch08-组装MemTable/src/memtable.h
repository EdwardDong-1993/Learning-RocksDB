// memtable.h —— 第 8 章主角：把 跳表 + Arena + entry 编码 组装成 MemTable
//
// entry 物理布局（arena 内连续字节，自包含——ch07 契约兑现）：
//
//   [ iklen(varint32) | internal_key | vlen(varint32) | value ]
//
// internal_key = user_key + 8B 大端 pack(seq, type)：
//
//   pack = ~((seq << 8) | type)      ← 取反的用处见下
//
//   排序要求: user_key 升序, 同 user_key 内 seq 降序（最新版本排最前）
//   字节序只能表达一维序 —— 取反把"seq 降序"嵌进"字节升序"：
//   seq 越大 → (seq<<8|type) 越大 → ~ 后越小 → 字节序越靠前 ✓
//
// 对比 LevelDB/RocksDB：它们用自定义 comparator（user_key 升 + seq 降）
//   而不是取反技巧 —— 代价是跳表要模板化 key 类型 + 比较器参数。
//   我们保持跳表 "string_view 字节序" 的简单, 用编码技巧达成同一排序。
//   两者的 get 技巧同构: seek 到 user_key + (kMaxSeq|kTypeValue) 后缀。

#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

#include "arena.h"
#include "coding.h"
#include "skiplist.h"

enum ValueType : uint8_t {
    kTypeDeletion = 0x0,   // 墓碑（ch20 的主角, 此处先立语义）
    kTypeValue = 0x1,
};

constexpr uint64_t kMaxSeqNumber = (1ull << 56) - 1;   // 56 位 seq, 留 8 位给 type

class MemTable {
public:
    MemTable() : table_(&arena_) {}
    MemTable(const MemTable&) = delete;
    MemTable& operator=(const MemTable&) = delete;
    // 组装 entry 并插入。DB 的写入路径经 encode_entry + add_entry,
    // 本接口留给直接构造的场景（测试/演示）。
    void add(uint64_t seq, ValueType type, std::string_view key,
             std::string_view value) {
        add_entry(encode_entry(seq, type, key, value));
    }

    // 完整 entry 字节入库（写入路径与恢复路径共用一条 —— 零解码直插）
    void add_entry(std::string_view entry) {
        // 整块拷进 arena, 在 arena 副本上切视图（跳表视图必须指向 arena 内存）
        char* buf = arena_.allocate(entry.size());
        std::memcpy(buf, entry.data(), entry.size());

        // 在 buf 上解析: [iklen varint | ik | vlen varint | value]
        const char* p = buf;
        const char* limit = buf + entry.size();
        uint32_t iklen = 0;
        p = decode_varint32(p, limit, &iklen);
        if (p == nullptr) return;                       // 教学: 损坏防御
        std::string_view ik(p, iklen);
        p += iklen;
        uint32_t vlen = 0;
        p = decode_varint32(p, limit, &vlen);
        if (p == nullptr) return;
        std::string_view val(p, vlen);

        table_.insert(ik, val);

        // 维护 last_seq: ik 尾 8B 是 pack(seq,type), 反解出 seq
        uint64_t seq = unpack_seq(ik.data() + ik.size() - 8);
        if (seq > last_seq_) last_seq_ = seq;
    }

    enum Result { kNotFound, kFound, kDeleted };

    // 查最新可见版本（本引擎单线程, 总是"最新"; snapshot 的完整语义是 ch21）
    Result get(std::string_view key, std::string* value) const {
        // seek target = user_key + pack(kMaxSeq, kTypeValue)
        //   所有合法条目的 (seq<<8|type) ≤ (kMaxSeq<<8|1), 即 pack ≥ target 后缀
        //   → find_ge 命中的同前缀条目, 恰是该 user_key 的最新版本
        std::string target(key);
        append_fixed64_be(&target, pack(kMaxSeqNumber, kTypeValue));

        std::string_view fk, fv;
        if (!table_.find_ge(target, &fk, &fv)) {
            return kNotFound;
        }
        if (fk.size() != key.size() + 8 ||
            fk.compare(0, key.size(), key) != 0) {
            return kNotFound;   // 第一个 >= target 的不是本 key 的版本
        }
        uint64_t packed = decode_fixed64_be(fk.data() + key.size());
        uint64_t orig = ~packed;
        if ((orig & 0xFF) == kTypeDeletion) {
            return kDeleted;
        }
        value->assign(fv.data(), fv.size());
        return kFound;
    }

    // 顺序遍历 entry（恢复校验/未来的 flush 直取字节流）
    template <typename F>
    void for_each_entry(F&& visit) const {
        table_.for_each([&](std::string_view ik, std::string_view val) {
            // 还原 entry: [iklen | ik | vlen | value]
            std::string out;
            out.reserve(ik.size() + val.size() + 10);
            char buf[5];
            char* e = encode_varint32(buf, static_cast<uint32_t>(ik.size()));
            out.append(buf, static_cast<size_t>(e - buf));
            out.append(ik.data(), ik.size());
            e = encode_varint32(buf, static_cast<uint32_t>(val.size()));
            out.append(buf, static_cast<size_t>(e - buf));
            out.append(val.data(), val.size());
            visit(std::string_view(out));
        });
    }

    size_t memory_usage() const { return table_.memory_usage(); }
    size_t entry_count() const { return table_.approx_size(); }
    uint64_t last_seq() const { return last_seq_; }

    // 供 DB 组 entry 包（写入路径: 先编码成完整字节, WAL 与 MemTable 共用）
    static std::string encode_entry(uint64_t seq, ValueType type,
                                    std::string_view key, std::string_view value) {
        std::string ik(key);
        append_fixed64_be(&ik, pack(seq, type));

        std::string out;
        out.reserve(ik.size() + value.size() + 10);
        char buf[5];
        char* e = encode_varint32(buf, static_cast<uint32_t>(ik.size()));
        out.append(buf, static_cast<size_t>(e - buf));
        out.append(ik.data(), ik.size());
        e = encode_varint32(buf, static_cast<uint32_t>(value.size()));
        out.append(buf, static_cast<size_t>(e - buf));
        out.append(value.data(), value.size());
        return out;
    }

    static uint64_t pack(uint64_t seq, ValueType type) {
        return ~((seq << 8) | static_cast<uint64_t>(type));
    }

private:
    static uint64_t unpack_seq(const char* ik_tail) {
        uint64_t orig = ~decode_fixed64_be(ik_tail);
        return orig >> 8;
    }

    // 声明顺序有讲究: arena_ 先声明 → 后析构 → 跳表视图先于 arena 内存失效
    Arena arena_;
    SkipList table_;
    uint64_t last_seq_ = 0;
};
