// db.h —— 第 8 章：第一个"能写入、能恢复、能查询"的引擎门面
//
// 组装图（ch05~ch07 的三块积木 + 本章的胶水）：
//
//   put(key, value)
//     │  ① seq 自增, 编码 entry
//     ├─→ ② WalWriter::append(entry 字节)     ← ch05
//     └─→ ③ MemTable::add_entry(entry 字节)   ← ch08 (内部: 跳表+arena, ch06/ch07)
//
//   open(dir)
//     └─→ WalReader::replay → 逐条 add_entry → last_seq 恢复 → 以 Append 模式重开 WAL
//
//   get(key) → MemTable::get → 找最新版本 (墓碑 → kDeleted)

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include "memtable.h"
#include "wal.h"

class MiniDB {
public:
    // 打开（或新建）一个库。存在 WAL 则重放恢复。
    static bool open(const std::string& wal_path, std::unique_ptr<MiniDB>* out);

    bool put(std::string_view key, std::string_view value);
    bool del(std::string_view key);

    using GetResult = MemTable::Result;   // kNotFound / kFound / kDeleted
    GetResult get(std::string_view key, std::string* value);

    uint64_t last_seq() const { return mem_->last_seq(); }
    size_t entry_count() const { return mem_->entry_count(); }
    size_t mem_usage() const { return mem_->memory_usage(); }

private:
    MiniDB() = default;
    bool write(ValueType type, std::string_view key, std::string_view value);

    std::unique_ptr<MemTable> mem_;
    std::unique_ptr<WalWriter> wal_;
};
